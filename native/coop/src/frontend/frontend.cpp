#include "frontend/frontend.h"

#include <string.h>

#include "control/control.h"
#include "firewall/firewall.h"
#include "firewall/firewall_facts.h"
#include "frontend/presenter.h"
#include "ilc/bridge_abi.h"
#include "input/edge_history.h"
#include "interaction/interaction.h"
#include "menu/live.h"
#include "menu/menu_facts.h"
#include "menu/menus.h"
#include "online/friends.h"
#include "online/online.h"
#include "online/roster.h"
#include "online/units_here.h"
#include "party/party_facts.h"
#include "overlay/hide.h"
#include "overlay/overlay.h"
#include "party/party.h"
#include "patch/patch_engine.h"
#include "runtime/log.h"
#include "runtime/options.h"
#include "runtime/tick.h"
#include "session/reader.h"
#include "session/world.h"
#include "skills/skills.h"
#include "submit/submit.h"
#include "targets/live.h"
#include "targets/targets_facts.h"
#include "wait/wait.h"

namespace ilc::frontend {
namespace {

using session::seat_entry;
using session::session_record;
namespace ff = firewall::facts;

constexpr uint32_t ACTIVE = ILC_ACTIVE_SEATS_MAX < SEATS ? ILC_ACTIVE_SEATS_MAX : SEATS;
constexpr uint32_t ACTOR_ACTION = 0x714;  // u16, 0xFFFF none

struct seat_rt {
    menu::seat_menu sm;
    selector sel;               // Change Leader, Change Character, KO recovery
    uint64_t sel_next;
    uint64_t sel_logged;        // rate limit for the "stock select won the race" line
    targets::target_cursor cursor;
    uint64_t next_refresh;
    uint64_t next_pick;
    uint64_t reopen_at;
    uint64_t guard_until;
    uint32_t handle;
    uint16_t member;
    uint8_t bound;
    uint8_t eligible;
    uint32_t last_commands;
    int32_t last_submit;
    uint32_t opens;
    uint32_t submits;
};

struct core {
    bool started;
    uintptr_t image_base;
    edges::edge_cursor cursor;
    uint32_t cursor_epoch;
    uint32_t epoch;
    uint32_t roles;
    bool tables_ready;
    int32_t tables_status;
    uint64_t next_tables;
    bool shared_ok;
    uint64_t next_shared;
    suspension susp;
    party_request party;
    recovery rec;
    bool recovering;
    bool owns_p1;
    bool wait_requested;
    bool presenter_live;
    bool p1_down;               // the party not, whoever leads
    bool p1_ko;                 // and still the native leader
    bool ko_live;               // and the KO selector has a living character to offer
    uint64_t p1_out_ms;         // P1 keeps the stock frontends until seat 0 shows again and P1_GIVEBACK_MS passes (0 = not)
    uint8_t interaction_mask;
    uint8_t quickening;
    firewall::menu_report report;
    uint32_t report_epoch;
    bool vanilla_prev;
    bool leader_up_prev;
    uint64_t leader_up_ms;
    uint64_t field_since;       // 0 = closed
    bool field_now;
    bool down_only;             // P1 is left to the game only because its character is down
    uint64_t now;               // post() steps the floor with it
    block_floor floor;
    p1_latch latch;             // seat 0's open press made while P1 was not armed
};

core g = {};
seat_rt g_seat[SEATS];
targets::candidate_list g_cands[SEATS];
targets::picker_input g_picker;                 // one scratch for every seat's scan
menu::catalog_tables g_tables;
menu::catalog_tables g_tables_next;             // a read lands here before it is committed
menu::shared_state g_shared;
counters g_counters;
const sources* g_test_sources = nullptr;
uintptr_t g_test_image_base = 0;
// Host tests clear it with test_reset() and set it themselves.
volatile uint32_t g_arming = 1;
p1_arm g_arm = {};
uint64_t g_givebacks_seen = 0;
uint64_t g_failed_seen = 0;
volatile int32_t g_test_live = -1;      // host tests: -1 overlay::live_track; 0 / 1 forced; 2 the presenter's frames
overlay::live_streak g_test_streak = {};
uint32_t g_arm_logged = 0;      // once per event per launch
p1_arm_in g_arm_in = {};        // for the 30 s report
uint64_t g_arm_now = 0;
volatile int32_t g_test_usable = -1;    // host tests: -1 overlay::usable; 0 / 1 forced

void bump(volatile uint64_t& c) { __atomic_add_fetch(&c, 1, __ATOMIC_RELAXED); }

uintptr_t image_base()
{
    if (g_test_image_base != 0) {
        return g_test_image_base;
    }
    return g.image_base != 0 ? g.image_base : ff::IMAGE_VA;
}

// Co-op thread, fault-safe.
int32_t live_tables(menu::catalog_tables* out)
{
    session::game_reader r(image_base());
    return menu::read_tables(r, menu::known_table_globals(), out);
}

int32_t live_shared(menu::shared_state* out)
{
    session::game_reader r(image_base());
    return menu::read_shared(r, out);
}

int32_t live_seat(uint32_t seat, const seat_entry& e, uint8_t esper_owner, menu::seat_state* out)
{
    (void)seat;
    session::game_reader r(image_base());
    return menu::read_seat(r, static_cast<uintptr_t>(e.actor), e.handle, e.member, esper_owner, out);
}

int32_t live_picker(uint32_t seat, const session_record& rec, targets::picker_input* out)
{
    session::game_reader r(image_base());
    return targets::read_picker(r, rec, seat, out);
}

// Stock command tree active: its slot holds the tree's callback and the active-menu global names that slot.
uint32_t live_screen(const session_record& rec)
{
    (void)rec;
    session::game_reader r(image_base());
    uint32_t out = 0;
    // The chain's buttons exist only in the cinematic; a class skill on the same rows has none.
    uint32_t presentation = 0;
    if (r.u32(r.global(ff::PRESENTATION_STATE), &presentation) && presentation >= ff::PRESENTATION_FIRST &&
        presentation <= ff::PRESENTATION_LAST) {
        session::party_actors pa;
        session::scan_party(r, &pa);
        for (const session::party_actor& a : pa.slot) {
            uint16_t action = 0;
            if (a.actor != 0 && r.u16(a.actor + ACTOR_ACTION, &action) && action >= menu::facts::QUICKENING_FIRST &&
                action <= menu::facts::QUICKENING_LAST && !skills::class_skill(r, action)) {
                out |= SCREEN_QUICKENING;
            }
        }
    }
    uintptr_t p = 0;
    if ((r.ptr(r.global(ff::PAUSE_PRIMARY), &p) && p != 0) || (r.ptr(r.global(ff::PAUSE_SECONDARY), &p) && p != 0)) {
        out |= SCREEN_PAUSED;
    }
    uintptr_t ui = 0;
    uint64_t callback = 0;
    uintptr_t active = 0;
    if (r.ptr(r.global(ff::UI_MANAGER), &ui) && ui != 0 && r.u64(ui + ff::UI_TREE_SLOT, &callback) &&
        callback == r.global(ff::CB_COMMAND_TREE) && r.ptr(r.global(ff::ACTIVE_MENU), &active) &&
        active == ui + ff::UI_TREE_SLOT) {
        out |= SCREEN_TREE;
    }
    // P1's own battle frontend: id 0x2092730 (masked), open flag 0x2092734.
    uint32_t frontend_id = 0;
    uint32_t frontend_open = 0;
    if (r.u32(r.global(session::facts::COMMAND_ACTOR), &frontend_id) &&
        r.u32(r.global(session::facts::COMMAND_FLAG), &frontend_open) && frontend_open == 1) {
        const uint32_t id = frontend_id & ff::FRONTEND_ID_MASK;
        if (id == ff::FRONTEND_BATTLE || id == ff::FRONTEND_LEADER || id == ff::FRONTEND_TREE_ACTIVE) {
            out |= SCREEN_P1_BATTLE;
        }
        if (id == ff::FRONTEND_LEADER) {
            out |= SCREEN_P1_LEADER;
        }
    }
    return out;
}

sources live_sources()
{
    if (g_test_sources != nullptr) {
        return *g_test_sources;
    }
    sources s;
    s.tables = live_tables;
    s.shared = live_shared;
    s.seat = live_seat;
    s.picker = live_picker;
    s.screen = live_screen;
    return s;
}

bool is_open(uint32_t s)
{
    return g_seat[s].sm.model.mode != menu::MODE_CLOSED;
}

bool selecting(uint32_t s)
{
    return g_seat[s].sel.kind != SEL_NONE;
}

bool busy(uint32_t s)
{
    return is_open(s) || selecting(s);
}

volatile uint32_t g_menus_open = 0;

// 0: none, page closed, or the seat takes no input.
uint32_t hovered_foe(uint32_t s, bool hidden)
{
    const seat_rt& st = g_seat[s];
    if (hidden || st.sm.model.mode != menu::MODE_TARGET || st.cursor.group != menu::TG_FOES ||
        st.cursor.handle == st.handle) {
        return 0;
    }
    return st.cursor.handle;
}

uint8_t open_mask()
{
    uint8_t m = 0;
    for (uint32_t s = 0; s < ACTIVE; ++s) {
        m = static_cast<uint8_t>(m | (busy(s) ? 1u << s : 0u));
    }
    return m;
}

void hard_close(uint32_t s)
{
    seat_rt& st = g_seat[s];
    if (st.sm.model.mode != menu::MODE_CLOSED) {
        menu::model_close(&st.sm.model);
        bump(g_counters.hard_closes);
    }
    if (st.sel.kind != SEL_NONE) {
        selector_close(&st.sel);
        bump(g_counters.hard_closes);
    }
    targets::cursor_reset(&st.cursor);
}

void close_all()
{
    for (uint32_t s = 0; s < SEATS; ++s) {
        hard_close(s);
    }
}

bool alive_ok(const seat_entry& e)
{
    return (e.flags & session::SEATF_ALIVE) != 0 || (e.flags & session::SEATF_ALIVE_KNOWN) == 0;
}

bool has_character(const seat_entry& e)
{
    return (e.flags & session::SEATF_ACTOR) != 0 && e.member != targets::MEMBER_NONE && e.handle != 0;
}

// A failed read keeps what the seat was shown; the transaction re-checks on the game thread.
void fill_selector(uint32_t s, const session_record& rec, uint8_t kind, uint64_t now, bool force)
{
    seat_rt& st = g_seat[s];
    if (!force && now < st.sel_next) {
        return;
    }
    st.sel_next = now + PICK_EVERY_MS;
    const sources src = live_sources();
    if (src.picker(s, rec, &g_picker) != targets::PICK_OK) {
        if (force) {
            selector_build(&st.sel, SEL_NONE, selector_in{});
        }
        return;
    }
    selector_in in = {};
    in.seat = static_cast<uint8_t>(s);
    in.own = rec.seat[s].member;
    in.own_able = 0;
    for (uint32_t k = 0; k < SELECTOR_SLOTS; ++k) {
        in.slot[k].member = SEL_NO_MEMBER;
        in.slot[k].holder = SEL_NO_SEAT;
        if (k >= g_picker.party_count) {
            continue;
        }
        const targets::party_member& pm = g_picker.party[k];
        const bool able = pm.present != 0 && pm.hp != 0 &&
                          (pm.status & targets::facts::ST_NO_LEAD) == 0;
        in.slot[k].member = pm.member;
        in.slot[k].able = able ? 1 : 0;
        for (uint32_t q = 0; q < ACTIVE; ++q) {
            const seat_entry& e = rec.seat[q];
            const bool seated = q == 0 || (e.flags & session::SEATF_IN_SESSION) != 0;
            if (seated && e.member == pm.member) {
                in.slot[k].holder = static_cast<uint8_t>(q);
            }
        }
        if (pm.member == in.own) {
            in.own_able = able ? 1 : 0;
        }
    }
    selector_build(&st.sel, kind, in);
}

void run_selector(uint32_t s, const session_record& rec, uint32_t cmds, uint64_t now)
{
    seat_rt& st = g_seat[s];
    fill_selector(s, rec, st.sel.kind, now, false);
    if (st.sel.count == 0) {
        selector_close(&st.sel);  // the KO recovery is retried while P1 is down
    }
    const uint8_t kind = st.sel.kind;
    uint16_t chosen = SEL_NO_MEMBER;
    const int32_t ev = selector_command(&st.sel, cmds, &chosen);
    if (ev == SELE_MOVED) {
        submit::play(s, submit::sound_for(menu::EV_TARGET_MOVED));
    } else if (ev == SELE_CLOSED) {
        submit::play(s, submit::sound_for(menu::EV_CLOSED));
    } else if (ev == SELE_CHOSEN) {
        submit::play(s, submit::sound_for(menu::EV_SUBMIT));
        bump(g_counters.selector_choices);
        if (chosen != rec.seat[s].member) {
            party::request_change(s, chosen);
            bump(g_counters.selector_requests);
        }
    }
    if (kind != SEL_NONE && st.sel.kind == SEL_NONE) {
        st.reopen_at = now + REOPEN_QUIET_MS;
        st.guard_until = now + RELEASE_GUARD_MS;
    }
}

void read_edges(uint32_t epoch, seat_edges out[SEATS])
{
    memset(out, 0, sizeof(seat_edges) * SEATS);
    const bool new_epoch = epoch != g.cursor_epoch;
    g.cursor_epoch = epoch;
    for (uint32_t s = 0; s < ACTIVE; ++s) {
        edges::edge_delta d;
        if (edges::since(g.cursor, s + 1, &d) && !d.reseeded && !d.overrun && !new_epoch) {
            out[s].pressed = d.act_pressed;
            out[s].repeated = d.act_repeated;
            out[s].held = d.act_held;
        }
    }
}

targets::action_rules rules_for(const menu::entry& pending)
{
    targets::action_rules ar = {};
    ar.action = pending.action;
    ar.groups = pending.groups;
    ar.revive = (pending.flags & menu::EF_REVIVE) != 0 ? 1 : 0;
    if (pending.action < menu::ACTION_CAP && g_tables.actions[pending.action].present != 0) {
        ar.rules = g_tables.actions[pending.action].rules;
    }
    return ar;
}

void forget_candidates(uint32_t s)
{
    targets::candidate_list& l = g_cands[s];
    memset(l.first, 0, sizeof(l.first));
    memset(l.count, 0, sizeof(l.count));
    memset(l.selectable, 0, sizeof(l.selectable));
    l.used = 0;
    l.truncated = 0;
}

void pick(uint32_t s, const session_record& rec, uint64_t now, bool force)
{
    seat_rt& st = g_seat[s];
    if (st.sm.model.mode != menu::MODE_TARGET || (!force && now < st.next_pick)) {
        return;
    }
    st.next_pick = now + PICK_EVERY_MS;
    const sources src = live_sources();
    if (src.picker(s, rec, &g_picker) != targets::PICK_OK) {
        return;  // a submit re-checks everything on the game thread
    }
    targets::build_candidates(g_picker, rules_for(st.sm.model.pending), &g_cands[s]);
    targets::sync(&st.sm.model, &st.cursor, g_cands[s]);
    bump(g_counters.picks);
}

void refresh_seat(uint32_t s, const session_record& rec, uint64_t now, bool force)
{
    seat_rt& st = g_seat[s];
    if (!force && now < st.next_refresh) {
        return;
    }
    st.next_refresh = now + SEAT_EVERY_MS;
    const seat_entry& e = rec.seat[s];
    const uint8_t owner = submit::summon_owner() == e.member ? 1 : 0;
    menu::seat_state ss;
    const sources src = live_sources();
    if (src.seat(s, e, owner, &ss) != menu::SAMPLE_OK) {
        return;
    }
    menu::commit_result cr;
    const uint8_t was = st.sm.model.mode;
    menu::seat_menu_refresh(&st.sm, g_tables, g_shared, ss, &cr);
    bump(g_counters.seat_refreshes);
    if (st.sm.model.mode == menu::MODE_TARGET) {
        targets::sync(&st.sm.model, &st.cursor, g_cands[s]);  // the pending action's data may have changed
    } else if (was == menu::MODE_TARGET) {
        targets::cursor_reset(&st.cursor);
    }
}

void handle(uint32_t s, const menu::menu_event& e, uint64_t now)
{
    if (e.kind == menu::EV_IGNORED) {
        return;
    }
    seat_rt& st = g_seat[s];
    const int32_t r = submit::handle_event(s, &st.sm, e, g_cands[s], now);
    if (e.kind == menu::EV_SUBMIT || e.kind == menu::EV_TOGGLE_GAMBITS) {
        st.last_submit = r;
        ++st.submits;
        bump(g_counters.submits);
    }
}

const menu::entry* action_entry(const menu::catalog& c, uint16_t action)
{
    for (uint32_t page = 0; page < menu::PG_COUNT; ++page) {
        for (uint32_t k = 0; k < menu::page_count(c, page); ++k) {
            const menu::entry& en = c.entries[c.pages[page].first + k];
            if (en.kind == menu::EK_ACTION && en.action == action && (en.flags & menu::EF_ENABLED) != 0) {
                return &en;
            }
        }
    }
    return nullptr;
}

// The host's own list of targets for that action, as a guest on this couch would see it. Not there: an index nothing has.
void aim(uint32_t s, const session_record& rec, const menu::entry& en, const online::wish_record& w, menu::menu_event* ev)
{
    ev->group = menu::TG_FOES;
    ev->index = 0xFFFF;
    if (live_sources().picker(s, rec, &g_picker) != targets::PICK_OK) {
        return;
    }
    const targets::candidate_list& l = g_cands[s];
    targets::build_candidates(g_picker, rules_for(en), &g_cands[s]);
    for (uint8_t group = 0; group < menu::TG_COUNT; ++group) {
        for (uint16_t k = 0; k < l.selectable[group]; ++k) {
            const targets::candidate* const c = targets::selectable_at(l, group, k);
            if (c != nullptr && (w.target != 0 ? c->handle == w.target : group == menu::TG_RESERVE && c->member == w.reserve)) {
                ev->group = group;
                ev->index = k;
                return;
            }
        }
    }
}

bool nobody_plays(const session_record& rec, uint16_t member)
{
    for (uint32_t s = 0; s < ACTIVE; ++s) {
        if (rec.seat[s].member == member && (s == 0 || (rec.seat[s].flags & session::SEATF_IN_SESSION) != 0)) {
            return false;
        }
    }
    return true;
}

// Somebody of the party in the field who stands and whom nobody plays. NO_MEMBER: everybody is down or taken.
uint16_t free_member(const session_record& rec)
{
    session::game_reader r(image_base());
    uint16_t layout[online::PARTY_LAYOUT];
    if (!online::layout_here(r, layout)) {
        return online::NO_MEMBER;
    }
    for (uint32_t i = 0; i < party::facts::SLOTS; ++i) {
        if (layout[i] < online::REGULAR_MEMBERS && nobody_plays(rec, layout[i]) && online::member_stands(r, layout[i])) {
            return layout[i];
        }
    }
    return online::NO_MEMBER;
}

// Whom a friend may play. Their own character is down: another one that is free will do.
uint16_t for_friend(const session_record& rec, uint32_t s, uint16_t wanted)
{
    if (nobody_plays(rec, wanted)) {
        return wanted;
    }
    session::game_reader r(image_base());
    return online::member_stands(r, rec.seat[s].member) ? online::NO_MEMBER : free_member(rec);
}

// What a friend chose in the menus of their own game goes through this seat's menu here, with the same checks as a guest's choice.
void run_friend(uint32_t s, const session_record& rec, uint64_t now)
{
    menu::seat_menu& sm = g_seat[s].sm;
    online::wish_record w;
    while (online::take_wish(s, &w)) {
        if (w.kind == online::WISH_CHARACTER) {
            if (const uint16_t member = for_friend(rec, s, w.what); member != online::NO_MEMBER) {
                party::request_change(s, member);
            } else {
                online::refuse_wish(s);
            }
            continue;
        }
        refresh_seat(s, rec, now, true);
        menu::menu_event ev = {menu::EV_SUBMIT, menu::PG_NONE, 0, w.what, menu::TG_COUNT, 0};
        if (w.kind == online::WISH_GAMBITS) {
            if (sm.gambits.known != 0 && sm.gambits.enabled == w.what) {
                continue;
            }
            ev.kind = menu::EV_TOGGLE_GAMBITS;
        } else if (const menu::entry* const en = action_entry(sm.model.pages, w.what)) {
            if ((en->flags & menu::EF_SELF_ONLY) == 0) {
                aim(s, rec, *en, w, &ev);
            }
        }
        handle(s, ev, now);
    }
}

bool menu_pressed(const seat_edges& e)
{
    return (e.pressed & (1u << ILC_ACTION_BATTLE_MENU)) != 0;
}

void note_refused(uint32_t s, const char* gate)
{
    log::line l;
    l.s("guest battle menu: Player ").u(s + 1).s(" press refused: ").s(gate);
    log::post(log::INFO, l, log::VERBOSE);
}

void note_refused_all(const seat_edges* edges, const char* gate)
{
    if (!log::verbose()) {
        return;
    }
    for (uint32_t s = 1; s < ACTIVE; ++s) {
        if (menu_pressed(edges[s])) {
            note_refused(s, gate);
        }
    }
}

const char* seat_gate(const seat_entry& e, bool hidden, bool control_ok)
{
    if ((e.flags & session::SEATF_IN_SESSION) == 0) {
        return "not in session (no controller and not the keyboard seat, or not joined)";
    }
    if ((e.flags & session::SEATF_MANUAL) == 0) {
        return "not under manual control (parked or AI)";
    }
    if ((e.flags & session::SEATF_BENCHED) != 0) {
        return "its character is benched";
    }
    if ((e.flags & session::SEATF_ACTOR) == 0 || e.member == targets::MEMBER_NONE || e.handle == 0) {
        return "no character actor bound (not in the active party, or the actor handle reads 0)";
    }
    if (hidden) {
        return "hidden (menus suspended, party recovery, or its window not in the presented frame)";
    }
    if ((e.flags & session::SEATF_MENU) == 0) {
        return "menus not allowed now (town, native menu, modal, chocobo or no control)";
    }
    if (!control_ok) {
        return "the game does not give control (FACT_CONTROL clear)";
    }
    return nullptr;
}

void refresh_tables(const sources& src, uint64_t now)
{
    if (g.tables_ready && now < g.next_tables) {
        return;
    }
    g.next_tables = now + TABLES_EVERY_MS;
    bump(g_counters.table_reads);
    g.tables_status = src.tables(&g_tables_next);
    if (g.tables_status == menu::TABLES_OK) {
        memcpy(&g_tables, &g_tables_next, sizeof(g_tables));
        g.tables_ready = true;
    } else {
        bump(g_counters.table_failures);  // the committed tables stay
    }
}

void refresh_shared(const sources& src, uint64_t now)
{
    if (g.shared_ok && now < g.next_shared) {
        return;
    }
    g.next_shared = now + SHARED_EVERY_MS;
    menu::shared_state next;
    if (src.shared(&next) == menu::SAMPLE_OK) {
        g_shared = next;
        g.shared_ok = true;
    }
}

// Returns the seat (1..) asking for the native Party screen, else 0. confirm_open opens a closed menu only.
uint8_t run_seat(uint32_t s, const session_record& rec, const seat_edges& edges, bool hidden, bool control_ok,
                 uint64_t now, bool confirm_open = false)
{
    seat_rt& st = g_seat[s];
    const seat_entry& e = rec.seat[s];
    const bool in_session = s == 0 || (e.flags & session::SEATF_IN_SESSION) != 0;
    // A downed P1 without a body still runs its KO selector. It keeps the handle it was bound with (0 if none),
    // and a handle of 0 is adopted, not a character change, once the same member's body is scanned again.
    const bool bodiless = s == 0 && g.p1_down && session::down_without_body(e);
    const bool bound = bodiless || (in_session && (s == 0 || (e.flags & session::SEATF_MANUAL) != 0) &&
                                    (e.flags & session::SEATF_ACTOR) != 0 && (e.flags & session::SEATF_BENCHED) == 0 &&
                                    e.member != targets::MEMBER_NONE && e.handle != 0);
    const uint32_t bound_handle = bodiless ? (st.bound ? st.handle : 0u) : e.handle;
    const bool adopt = !bodiless && st.bound && st.handle == 0 && st.member == e.member;
    if (!bound || (st.bound && (st.member != e.member || (st.handle != bound_handle && !adopt)))) {
        hard_close(s);  // another character, or none: restart from the new character's root
    }
    st.bound = bound ? 1 : 0;
    st.member = e.member;
    st.handle = bound_handle;
    st.eligible = bound && (e.flags & session::SEATF_MENU) != 0 && control_ok ? 1 : 0;
    st.last_commands = 0;
    const bool fallback = s != 0 && confirm_open && st.sm.model.mode == menu::MODE_CLOSED && st.sel.kind == SEL_NONE;
    const bool guest_press = s != 0 && (menu_pressed(edges) || fallback) && st.sm.model.mode == menu::MODE_CLOSED;
    if (guest_press && (!bound || hidden || st.eligible == 0)) {
        const char* gate = seat_gate(e, hidden, control_ok);
        note_refused(s, gate != nullptr ? gate : "not bound");
    }
    if (!bound || hidden) {
        return 0;  // a suspended menu keeps its place and takes no input
    }
    if ((e.flags & session::SEATF_REMOTE) != 0) {
        if (st.eligible != 0) {
            run_friend(s, rec, now);
        }
        return 0;
    }
    if (st.sel.kind != SEL_NONE) {
        if (guest_press && st.eligible != 0) {
            note_refused(s, "its character selector is open");
        }
        // Cancel is not offered in the KO recovery.
        const uint32_t cmds = commands(s == 0, menu::MODE_TARGET, false, edges);
        st.last_commands = cmds;
        if (st.eligible != 0 || st.sel.kind == SEL_KO) {
            run_selector(s, rec, cmds, now);
        }
        return 0;
    }
    const uint8_t mode = st.sm.model.mode;
    const bool prompt = s == 0 && firewall::p1_prompt_ready();
    uint32_t cmds = commands(s == 0, mode, prompt, edges);
    if (fallback && mode == menu::MODE_CLOSED) {
        cmds |= CMD_OPEN;
    }
    st.last_commands = cmds;
    menu::menu_model* m = &st.sm.model;
    if (mode == menu::MODE_CLOSED) {
        const bool may_open = st.eligible != 0 && now >= st.reopen_at && !(s == 0 && (g.p1_down || online::only_watches()));
        if (guest_press && st.eligible != 0 && now < st.reopen_at) {
            note_refused(s, "the reopen delay after a close");
        }
        if ((cmds & CMD_OPEN) != 0 && may_open) {
            refresh_seat(s, rec, now, true);
            const menu::menu_event ev = menu::model_open(m);
            if (ev.kind == menu::EV_OPENED) {
                ++st.opens;
                bump(g_counters.opens);
                handle(s, ev, now);
            }
        } else if ((cmds & CMD_SELECT) != 0 && may_open && alive_ok(e)) {
            fill_selector(s, rec, s == 0 ? SEL_LEADER : SEL_CHARACTER, now, true);
            if (st.sel.kind != SEL_NONE && st.sel.count > 0) {
                bump(g_counters.selector_opens);
                submit::play(s, submit::sound_for(menu::EV_OPENED));
            } else {
                selector_close(&st.sel);
            }
        }
        // A guest's PARTY needs settings guest_pause.
        const bool party_allowed = s == 0 || options::guest_pause();
        return (cmds & CMD_PARTY) != 0 && party_allowed ? static_cast<uint8_t>(s + 1) : 0;
    }
    if (st.eligible == 0) {
        return 0;  // a native screen is opening or control is gone
    }
    refresh_seat(s, rec, now, false);
    pick(s, rec, now, false);
    if ((cmds & CMD_CLOSE) != 0) {
        handle(s, menu::model_close(m), now);
    } else {
        if (m->mode == menu::MODE_LIST) {
            if ((cmds & CMD_PAGE_UP) != 0) {
                handle(s, menu::model_navigate_page(m, -1, PAGE_SIZE), now);
            } else if ((cmds & CMD_PAGE_DOWN) != 0) {
                handle(s, menu::model_navigate_page(m, 1, PAGE_SIZE), now);
            } else if ((cmds & CMD_UP) != 0) {
                handle(s, menu::model_navigate(m, -1, (cmds & CMD_REPEAT) == 0), now);
            } else if ((cmds & CMD_DOWN) != 0) {
                handle(s, menu::model_navigate(m, 1, (cmds & CMD_REPEAT) == 0), now);
            }
        } else if (m->mode == menu::MODE_TARGET) {
            if ((cmds & (CMD_UP | CMD_DOWN)) != 0) {
                handle(s, menu::model_navigate(m, (cmds & CMD_UP) != 0 ? -1 : 1, (cmds & CMD_REPEAT) == 0), now);
                targets::note_selection(*m, &st.cursor, g_cands[s]);
            }
            if ((cmds & (CMD_GROUP_PREV | CMD_GROUP_NEXT)) != 0) {
                const menu::menu_event ev = menu::model_cycle_group(m, (cmds & CMD_GROUP_PREV) != 0 ? -1 : 1,
                                                                    targets::available_groups(g_cands[s]));
                targets::sync(m, &st.cursor, g_cands[s]);
                targets::note_selection(*m, &st.cursor, g_cands[s]);
                handle(s, ev, now);
            }
        }
        if ((cmds & CMD_CONFIRM) != 0) {
            const menu::menu_event ev = menu::model_confirm(m);
            if (ev.kind == menu::EV_TARGET_OPENED) {
                targets::cursor_reset(&st.cursor);
                forget_candidates(s);     // never a list built for another action
                pick(s, rec, now, true);
            }
            handle(s, ev, now);
        }
        if ((cmds & CMD_BACK) != 0 && m->mode != menu::MODE_CLOSED) {
            const uint8_t was = m->mode;
            handle(s, menu::model_back(m), now);
            if (was == menu::MODE_TARGET) {
                targets::cursor_reset(&st.cursor);
            }
        }
    }
    if (m->mode == menu::MODE_CLOSED) {
        bump(g_counters.closes);
        st.reopen_at = now + REOPEN_QUIET_MS;
        st.guard_until = now + RELEASE_GUARD_MS;
        targets::cursor_reset(&st.cursor);
    }
    return 0;
}

bool open_or_guarded(uint32_t s, uint64_t now)
{
    return busy(s) || now < g_seat[s].guard_until;
}

// A menu left out of the last presented frame takes no input and does not block P1's PARTY.
bool shown_open(uint32_t s, uint64_t now)
{
    return open_or_guarded(s, now) && (!busy(s) || presenter::seat_shown(s));
}

// A disarm starts the floor on its own beat.
void post(const firewall::menu_report& m)
{
    g.report = m;
    g.report_epoch = g.epoch;
    floor_step(&g.floor, g.field_now, m.p1_menus != 0 || g.down_only, g.now);
    firewall::post_menus(m);
}

// `base` keeps only what needs no drawn menu (a Quickening chain passthrough).
// The world runs on while the host is in a menu or a talk: orders from friends count there although nothing of ours is on the screen.
void friends_go_on(const sources& src, const session_record& rec, uint64_t now)
{
    if ((rec.facts & session::FACT_GOES_ON) == 0) {
        return;
    }
    refresh_tables(src, now);
    refresh_shared(src, now);
    for (uint32_t s = 1; s < ACTIVE && g.tables_ready; ++s) {
        if ((rec.seat[s].flags & session::SEATF_REMOTE) != 0) {
            run_seat(s, rec, seat_edges{}, false, true, now);
        }
    }
}

void idle(bool rec_ok, const session_record& rec, uint64_t now, const firewall::menu_report& base = {})
{
    (void)now;
    close_all();
    party_cancel(&g.party, PRR_CANCEL_GATE);
    suspension_clear(&g.susp);
    memset(&g.rec, 0, sizeof(g.rec));
    g.recovering = false;
    g.owns_p1 = false;
    g.p1_down = false;
    g.down_only = false;
    g.p1_ko = false;
    g.ko_live = false;
    g.p1_out_ms = 0;
    g.wait_requested = false;
    g.interaction_mask = 0;
    g.quickening = base.quickening;
    post(base);
    const uint32_t epoch = rec_ok ? rec.head.epoch : 0;
    interaction::set_menu_seats(epoch, 0);
    if (rec_ok && epoch != 0) {
        wait::publish(epoch, rec.head.generation, false, now);
    } else {
        wait::withdraw();
    }
}

overlay::live_streak live_streak_now(uint64_t now)
{
    const int32_t forced = __atomic_load_n(&g_test_live, __ATOMIC_ACQUIRE);
    if (forced < 0) {
        return overlay::live_track(now);
    }
    // Mode 2: a presented frame within LIVE_MS stands for an overlay frame; OV-01 stamps both.
    const presenter::run_view r = presenter::run();
    // A frame reached but not presented breaks the run, as when a menu hides the HUD.
    const bool on = forced == 1 || (forced == 2 && r.frames != 0 && r.last_ms != 0 && now >= r.last_ms &&
                                    now - r.last_ms <= overlay::LIVE_MS);
    if (on) {
        if (g_test_streak.since == 0 || g_test_streak.last == 0 || now < g_test_streak.last ||
            now - g_test_streak.last > overlay::LIVE_MS) {
            g_test_streak.since = now != 0 ? now : 1;
        }
        g_test_streak.last = now != 0 ? now : 1;
    } else if (g_test_streak.last == 0 || now < g_test_streak.last || now - g_test_streak.last > overlay::LIVE_MS) {
        g_test_streak.since = 0;
    }
    return g_test_streak;
}

bool overlay_usable()
{
    const int32_t forced = __atomic_load_n(&g_test_usable, __ATOMIC_ACQUIRE);
    return forced >= 0 ? forced != 0 : overlay::usable();
}

// Field gate: FG-01's pad handler can open a battle menu now.
void track_field(bool field, uint64_t now)
{
    g.field_now = field;
    if (!field) {
        g.field_since = 0;
    } else if (g.field_since == 0) {
        g.field_since = now != 0 ? now : 1;
    }
}

bool block_now(uint64_t now)
{
    block_in b = {};
    b.forced = overlay::hide::forced() ? 1 : 0;
    b.arming = __atomic_load_n(&g_arming, __ATOMIC_ACQUIRE) != 0 ? 1 : 0;
    b.latched = g_arm.latched;
    b.overlay_ok = overlay_usable() ? 1 : 0;
    b.tables_ok = g.tables_ready ? 1 : 0;
    b.lifted = g.floor.lifted;
    (void)now;
    return vanilla_blocked(b);
}

// A on a world prompt belongs to the prompt.
latch_in latch_inputs(const seat_edges& e, bool native_up)
{
    const auto pressed = [&](uint32_t a) { return (e.pressed & (1u << a)) != 0; };
    latch_in li = {};
    li.blocked = g.report_epoch == g.epoch && g.report.vanilla_block != 0 ? 1 : 0;
    li.press = pressed(ILC_ACTION_BATTLE_MENU) || (pressed(ILC_ACTION_CONFIRM) && !firewall::p1_prompt_near()) ? 1 : 0;
    li.cancel = pressed(ILC_ACTION_CANCEL) ? 1 : 0;
    li.native_up = native_up ? 1 : 0;
    return li;
}

// race: P1's vanilla frontend came up although last beat's report refused it. seat0_busy: a refused frame is a give-back.
void p1_owner(uint64_t now, bool layer, bool native_up, bool race = false, bool seat0_busy = false)
{
    if (__atomic_load_n(&g_arming, __ATOMIC_ACQUIRE) == 0) {
        return;
    }
    const presenter::run_view r = presenter::run();
    p1_arm_in in = {};
    in.wanted = 1;   // no settings field yet: always wanted
    in.live = presenter::live(now) ? 1 : 0;
    in.layer = layer ? 1 : 0;
    in.native_up = native_up ? 1 : 0;
    in.vanilla_race = race ? 1 : 0;
    const uint64_t givebacks = __atomic_load_n(&g_counters.p1_givebacks, __ATOMIC_RELAXED);
    in.gave_back = givebacks != g_givebacks_seen ? 1 : 0;
    g_givebacks_seen = givebacks;
    if (r.failed_ms != 0 && r.failed_ms != g_failed_seen) {
        if (g_arm.armed != 0 && seat0_busy) {
            in.gave_back = 1;
        }
        g_failed_seen = r.failed_ms;
    }
    in.drawn_ok = r.gpu_drawn_ms != 0 && r.gpu_drawn_ms > r.failed_ms ? 1 : 0;
    const overlay::live_streak ls = live_streak_now(now);
    in.live_since = ls.since;
    in.live_last = ls.last;
    in.failed_ms = r.failed_ms;
    const uint8_t ev = p1_arm_step(&g_arm, in, now);
    g_arm_in = in;
    g_arm_now = now;
    if (ev == PA_DISARMED || ev == PA_HELD || ev == PA_LATCHED) {
        // A re-arm needs a fresh 250 ms of overlay_live.
        overlay::live_restart();
        g_test_streak = overlay::live_streak{};
    }
    session::set_p1_native(g_arm.armed == 0);
    if (ev == PA_NONE || (g_arm_logged & (1u << ev)) != 0) {
        return;
    }
    g_arm_logged |= 1u << ev;
    log::line l;
    switch (ev) {
    case PA_ARMED:
        l.s("P1 menu: on the overlay after ").u(now - ls.since).s(" ms live (first time this launch)");
        log::post(log::INFO, l);
        break;
    case PA_DISARMED:
        l.s("P1 menu: back on the vanilla menu (first time this launch): presenter ").s(in.live != 0 ? "live" : "not live")
            .s(", layer ").s(layer ? "runs" : "idle").s(", overlay live ")
            .s(ls.last != 0 && now >= ls.last && now - ls.last <= P1_LIVE_HOLD_MS ? "yes" : "no").s(", refused frame ")
            .s(r.failed_ms != 0 && now >= r.failed_ms && now - r.failed_ms <= P1_FAILED_MS ? "recent" : "none");
        log::post(log::INFO, l);
        break;
    case PA_LATCHED:
        l.s("P1 menu: Player 1's window was given back ").u(g_arm.holds)
            .s(" times; Player 1 stays on the vanilla menu for the rest of this launch");
        log::post(log::WARNING, l);
        break;
    default:
        l.s("P1 menu: Player 1's window was given back (").s(race ? "the vanilla battle menu won a race" : "left out")
            .s("); vanilla menu for ").u((g_arm.hold_until - now) / 1000).s(" s (first time this launch)");
        log::post(log::WARNING, l);
        break;
    }
}

// Presenter lost during a suspension: menus keep their models but own nothing; a resume with nothing drawn closes all.
void hold(const session_record& rec, uint64_t now, const firewall::menu_report& base, const screen_in& si)
{
    switch (suspension_step(&g.susp, si, now)) {
    case SE_SUSPENDED: bump(g_counters.suspended); break;
    case SE_RESUMED: bump(g_counters.resumed); break;
    case SE_ABORTED:
        bump(g_counters.aborted);
        close_all();
        break;
    default: break;
    }
    if (g.susp.suspended == 0 && si.native_open == 0) {
        idle(true, rec, now, base);
        return;
    }
    g.recovering = false;
    g.owns_p1 = false;
    g.p1_down = false;
    g.down_only = false;
    g.p1_ko = false;
    g.ko_live = false;
    g.wait_requested = false;
    g.interaction_mask = 0;
    g.quickening = base.quickening;
    firewall::menu_report m = base;
    m.suppressed = 1;
    post(m);
    interaction::set_menu_seats(rec.head.epoch, 0);
    wait::publish(rec.head.epoch, rec.head.generation, false, now);
}

// Party slot 1 links on COMMAND, slot 2 on CONFIRM (P1's pad then never fires that link); slot 3 has no button.
firewall::menu_report quickening_report(const session_record& rec, bool chain)
{
    firewall::menu_report m = {};
    if (!chain) {
        return m;
    }
    m.quickening = firewall::QB_CHAIN;
    for (uint32_t s = 1; s < ACTIVE; ++s) {
        const seat_entry& e = rec.seat[s];
        if ((e.flags & session::SEATF_IN_SESSION) == 0 || (e.flags & session::SEATF_MANUAL) == 0 ||
            (e.flags & session::SEATF_BENCHED) != 0 || !has_character(e)) {
            continue;
        }
        if (e.party_slot == 1 && m.quickening_command_seat == 0) {
            m.quickening |= firewall::QB_COMMAND;
            m.quickening_command_seat = static_cast<uint8_t>(s + 1);
        } else if (e.party_slot == 2 && m.quickening_confirm_seat == 0) {
            m.quickening |= firewall::QB_CONFIRM;
            m.quickening_confirm_seat = static_cast<uint8_t>(s + 1);
        }
    }
    return m;
}

}

uint32_t roles_of(const session_record& rec)
{
    uint32_t h = 0x811C9DC5u;  // NOTADDR: FNV-1a 32 offset basis
    for (uint32_t s = 0; s < SEATS; ++s) {
        const uint32_t f = rec.seat[s].flags &
                           (session::SEATF_IN_SESSION | session::SEATF_MANUAL | session::SEATF_BENCHED);
        const uint32_t words[2] = {f, rec.seat[s].member};
        for (uint32_t w : words) {
            for (uint32_t k = 0; k < 4; ++k) {
                h ^= (w >> (8 * k)) & 0xFF;
                h *= 0x01000193u;
            }
        }
    }
    return h;
}

void start(uintptr_t image_base, uint64_t now_ms)
{
    (void)now_ms;
    g = core{};
    g.image_base = image_base;
    for (uint32_t s = 0; s < SEATS; ++s) {
        memset(&g_seat[s], 0, sizeof(g_seat[s]));
        menu::seat_menu_reset(&g_seat[s].sm);
        selector_close(&g_seat[s].sel);
        targets::cursor_reset(&g_seat[s].cursor);
        memset(&g_cands[s], 0, sizeof(g_cands[s]));
    }
    g_arm = p1_arm{};
    g_givebacks_seen = __atomic_load_n(&g_counters.p1_givebacks, __ATOMIC_RELAXED);
    if (__atomic_load_n(&g_arming, __ATOMIC_ACQUIRE) != 0) {
        session::set_p1_native(true);   // the overlay earns it in p1_owner
    }
    g.started = true;
}

void step(uint64_t now)
{
    if (!g.started) {
        __atomic_store_n(&g_menus_open, 0u, __ATOMIC_RELEASE);
        return;
    }
    __atomic_store_n(&g_menus_open, uint32_t{open_mask()}, __ATOMIC_RELEASE);
    bump(g_counters.steps);
    g.now = now;
    session_record rec;
    const bool rec_ok = session::read(&rec);
    const uint32_t epoch = rec_ok ? rec.head.epoch : 0;
    seat_edges edges[SEATS];
    read_edges(epoch, edges);
    // Taken every beat so a press never opens a menu late.
    const uint32_t menu_opens = interaction::take_menu_opens(epoch);
    // Unless the applied report gave P1 to the co-op menus, P1's presses also reached the game: seat 0 takes none.
    const bool p1_owned_last = epoch != 0 && g.report_epoch == epoch && g.report.p1_menus != 0 &&
                               g.report.presenter_live != 0;
    if (epoch != g.epoch) {
        close_all();
        party_cancel(&g.party, PRR_CANCEL_GATE);
        suspension_clear(&g.susp);
        g.epoch = epoch;
        g.next_tables = 0;
        g.shared_ok = false;
        g.p1_out_ms = 0;
    }
    const bool live = rec_ok && epoch != 0 && patch::subsystem_live(ILC_SUBSYS_FIREWALL_MENUS) &&
                      control::current_state() == control::STATE_ON && submit::enabled();
    if (!live || (rec.head.flags & session::GATE_WORLD) == 0) {
        note_refused_all(edges, !rec_ok || epoch == 0 ? "no session record"
                                : !live ? "the co-op menus are not live (FIREWALL_MENUS, co-op off, or submit off)"
                                        : "no world");
        p1_owner(now, false, false);
        track_field(false, now);
        g.latch.at = 0;
        idle(rec_ok, rec, now);
        return;
    }
    const sources src = live_sources();
    friends_go_on(src, rec, now);
    const uint32_t screen = src.screen(rec);
    firewall::menu_report qk = quickening_report(rec, (screen & SCREEN_QUICKENING) != 0);
    // While the co-op menus own P1 the gate refuses these, so one that is up is P1's own.
    qk.p1_battle = (screen & SCREEN_P1_BATTLE) != 0 ? 1 : 0;
    // One that opened while the layer did not own P1 (KO path, promotion) is not a race.
    const bool vanilla_now = qk.p1_battle != 0;
    const bool vanilla_race = vanilla_now && !g.vanilla_prev && p1_owned_last &&
                              ((screen & SCREEN_P1_LEADER) == 0 || g.report.leader_gate != 0);
    g.vanilla_prev = vanilla_now;
    const bool paused = (screen & SCREEN_PAUSED) != 0;
    const bool tree = (screen & SCREEN_TREE) != 0;
    // Otherwise P1 picking an action would suspend the guests' menus every time.
    const bool frontend_up = (rec.facts & session::FACT_MENU) != 0 && qk.p1_battle == 0;
    const bool native_open = frontend_up || paused;
    const bool modal = (rec.facts & session::FACT_MODAL) != 0;
    const bool control_ok = (rec.facts & session::FACT_CONTROL) != 0;
    const bool settling = rec.phase == session::PHASE_NO_WORLD || rec.phase == session::PHASE_LOADING ||
                          rec.phase == session::PHASE_CUTSCENE;
    const bool down = (rec.head.flags & session::GATE_PARTY_DOWN) != 0 || rec.phase == session::PHASE_PARTY_DOWN;
    const uint32_t roles = roles_of(rec);
    // P1's own vanilla battle frontend keeps the field open.
    track_field(rec.phase == session::PHASE_FIELD && control_ok && !modal && !paused &&
                    ((rec.facts & session::FACT_MENU) == 0 || qk.p1_battle != 0),
                now);
    qk.vanilla_block = block_now(now) || online::only_watches() ? 1 : 0;
    const latch_in li = latch_inputs(edges[0], native_open || modal || (rec.facts & session::FACT_MENU) != 0);
    // Menus suspended for a native screen keep their place, owning nothing, until it closes.
    g.presenter_live = presenter::live(now);
    if (!g.presenter_live) {
        presenter_in pin = {};
        pin.suspended = g.susp.suspended;
        pin.source = g.susp.source;
        pin.observed_open = g.susp.observed_open;
        pin.native_open = native_open ? 1 : 0;
        pin.settling = settling ? 1 : 0;
        pin.down = down || g.recovering ? 1 : 0;
        pin.party_busy = g.party.state != PR_IDLE ? 1 : 0;
        note_refused_all(edges, "the co-op HUD layer was not presented in the last 250 ms (presenter not live)");
        p1_latch_step(&g.latch, li, now);
        p1_owner(now, false, native_open);
        if (presenter_mode_of(pin) == PM_HOLD) {
            screen_in si = {};
            si.native_open = native_open ? 1 : 0;
            si.modal = modal ? 1 : 0;
            si.control = control_ok ? 1 : 0;
            si.settling = settling ? 1 : 0;
            si.roles = roles;
            hold(rec, now, qk, si);
            return;
        }
        idle(rec_ok, rec, now, qk);
        return;
    }
    refresh_tables(src, now);
    if (!g.tables_ready) {
        note_refused_all(edges, "the menu tables could not be read");
        p1_latch_step(&g.latch, li, now);
        p1_owner(now, false, native_open);
        idle(rec_ok, rec, now, qk);  // the stock menus stay P1's
        return;
    }
    // Never armed under an open stock frontend or the pause screen; P1's vanilla frontend up while armed is a give-back.
    p1_owner(now, true, (rec.facts & session::FACT_MENU) != 0 || paused, vanilla_race, busy(0));
    if (p1_native() && busy(0)) {
        hard_close(0);
    }
    refresh_shared(src, now);

    g.roles = roles;
    const uint8_t open_before = open_mask();

    const bool recovering = recovery_step(&g.rec, down, native_open, now);
    if (recovering && !g.recovering) {
        bump(g_counters.recoveries);
        close_all();
        party_cancel(&g.party, PRR_CANCEL_GATE);
        suspension_clear(&g.susp);
    }
    g.recovering = recovering;

    uint8_t pulse_seat = 0;
    if (!recovering) {
        if (g.party.state != PR_IDLE) {
            party_in pi = {};
            pi.native_open = frontend_up ? 1 : 0;
            pi.paused = paused ? 1 : 0;
            pi.modal = modal ? 1 : 0;
            pi.gate_ok = control_ok && !settling ? 1 : 0;
            pi.tree_active = tree ? 1 : 0;
            pi.wait_owned = wait::owned() ? 1 : 0;
            const party_out po = party_step(&g.party, pi, now);
            if (po.pulse != 0) {
                pulse_seat = g.party.seat;
                bump(g_counters.party_pulses);
            }
            if (po.result == PRR_OPENED) {
                bump(g_counters.party_opened);
                g.susp.observed_open = 1;
            } else if (po.result != PRR_NONE) {
                bump(g_counters.party_cancelled);
                if (g.susp.suspended != 0 && g.susp.source == SRC_PARTY && g.susp.observed_open == 0) {
                    suspension_clear(&g.susp);  // nothing opened: the menus come back as they were
                }
            }
        }
        screen_in si = {};
        si.native_open = native_open ? 1 : 0;
        si.modal = modal ? 1 : 0;
        si.control = control_ok ? 1 : 0;
        si.settling = settling ? 1 : 0;
        si.party_transfer = g.party.state != PR_IDLE ? 1 : 0;
        si.roles = roles;
        switch (suspension_step(&g.susp, si, now)) {
        case SE_SUSPENDED: bump(g_counters.suspended); break;
        case SE_RESUMED: bump(g_counters.resumed); break;
        case SE_ABORTED:
            bump(g_counters.aborted);
            close_all();
            party_cancel(&g.party, PRR_CANCEL_GATE);
            break;
        default: break;
        }
    }
    const bool hidden = recovering || g.susp.suspended != 0;

    // P1 down: the co-op selector offers free living characters; the stock leader select runs only if none. Once the game
    // promoted someone, the stock select and battle menu are P1's (FORCED_OFF: no battle menu while down).
    const seat_entry& p1e = rec.seat[0];
    g.p1_down = !recovering && (has_character(p1e) || session::down_without_body(p1e)) &&
                (p1e.flags & session::SEATF_ALIVE_KNOWN) != 0 && (p1e.flags & session::SEATF_ALIVE) == 0;
    g.p1_ko = g.p1_down && rec.leader == p1e.member;
    seat_rt& p1s = g_seat[0];

    if ((screen & SCREEN_P1_LEADER) != 0 && !g.leader_up_prev) {
        log::line l;
        l.s("stock leader select up: p1_ko ");
        l.u(g.p1_ko);
        l.s(", p1_down ");
        l.u(g.p1_down);
        l.s(", ko_live ");
        l.u(g.ko_live);
        l.s(", owns_p1 ");
        l.u(g.owns_p1);
        l.s(", gate ");
        l.u(g.report.leader_gate);
        l.s(", pending ");
        l.u(g.report.leader_pending);
        l.s(", susp ");
        l.u(g.susp.suspended);
        l.s(", recovering ");
        l.u(recovering);
        l.s(", presenter ");
        l.u(presenter::live(now));
        l.s(", seat0 shown ");
        l.u(presenter::seat_shown(0));
        l.s(", p1 native ");
        l.u(session::p1_native());
        l.s(", armed ");
        l.u(g_arm.armed);
        log::post(log::INFO, l);
        g.leader_up_ms = now != 0 ? now : 1;
    } else if ((screen & SCREEN_P1_LEADER) == 0 && g.leader_up_prev) {
        log::line l;
        l.s("stock leader select closed after ");
        l.u(now != 0 && g.leader_up_ms != 0 && now > g.leader_up_ms ? now - g.leader_up_ms : 0);
        l.s(" ms");
        log::post(log::INFO, l);
        g.leader_up_ms = 0;
    }
    g.leader_up_prev = (screen & SCREEN_P1_LEADER) != 0;

    // An invisible P1 window must not hold P1's buttons.
    if (busy(0) && (!presenter::seat_shown(0) || presenter::seat_lost(0, now))) {
        hard_close(0);
        g.p1_out_ms = now != 0 ? now : 1;
        bump(g_counters.p1_givebacks);
    }
    if (g.p1_out_ms != 0 && presenter::seat_shown(0) && now >= g.p1_out_ms && now - g.p1_out_ms >= P1_GIVEBACK_MS) {
        g.p1_out_ms = 0;
    }
    const bool p1_out = g.p1_out_ms != 0 || p1_native();
    const bool watches = online::only_watches();
    if ((g.p1_down || watches) && is_open(0)) {
        menu::model_close(&p1s.sm.model);
        bump(g_counters.hard_closes);
    }
    // The stock KO select hides the field HUD and always wins the open race; opening ours then would hold the masks
    // until the presenter's 250 ms expiry.
    const bool stock_select_up = (screen & SCREEN_P1_LEADER) != 0;
    if (g.p1_ko && !p1_out && !stock_select_up) {
        if (p1s.sel.kind != SEL_KO && now >= p1s.sel_next) {
            // Retried every PICK_EVERY_MS until a character is free.
            fill_selector(0, rec, SEL_KO, now, true);
            if (p1s.sel.kind == SEL_KO && p1s.sel.count > 0) {
                bump(g_counters.ko_opens);
            } else {
                selector_close(&p1s.sel);
            }
        }
    } else {
        if (stock_select_up && p1s.sel.kind == SEL_KO && now >= p1s.sel_logged) {
            p1s.sel_logged = now != 0 ? now + 1000 : 1001;   // one line per second while the race is lost
            log::line l;
            l.s("ko selector: the stock select is up, ours closed (count was ");
            l.u(p1s.sel.count);
            l.s(")");
            log::post(log::INFO, l);
        }
        if (p1s.sel.kind == SEL_KO || ((g.p1_down || watches) && p1s.sel.kind != SEL_NONE)) {
            selector_close(&p1s.sel);
        }
    }

    {
        latch_in l0 = li;
        l0.owned = !hidden && !p1_out && p1_owned_last ? 1 : 0;
        l0.closed = !is_open(0) && p1s.sel.kind == SEL_NONE && !g.p1_down && !watches && control_ok &&
                            (p1e.flags & session::SEATF_MENU) != 0 && now >= p1s.reopen_at &&
                            !firewall::p1_prompt_near()
                        ? 1
                        : 0;
        if (p1_latch_step(&g.latch, l0, now)) {
            edges[0].pressed |= 1u << ILC_ACTION_BATTLE_MENU;
        }
    }
    uint8_t party_seat = 0;
    for (uint32_t s = 0; s < ACTIVE; ++s) {
        if ((rec.facts & session::FACT_GOES_ON) != 0 && (rec.seat[s].flags & session::SEATF_REMOTE) != 0) {
            continue;   // friends_go_on had it
        }
        // Left out for over LIVE_MS closes; left out of the last frame only takes no input.
        if (busy(s) && presenter::seat_lost(s, now)) {
            hard_close(s);
        }
        const bool unseen = busy(s) && !presenter::seat_shown(s);
        const bool given_back = s == 0 && (p1_out || !p1_owned_last);
        const uint8_t asked = run_seat(s, rec, edges[s], hidden || unseen || given_back, control_ok, now,
                                       s != 0 && (menu_opens & (1u << s)) != 0);
        if (asked != 0 && party_seat == 0) {
            party_seat = asked;
        }
        submit::hover(s, hovered_foe(s, hidden || unseen || given_back), g_seat[s].sm.model.pending.action, now);
    }
    for (uint32_t s = ACTIVE; s < SEATS; ++s) {
        hard_close(s);
    }
    for (uint32_t s = 0; s < ACTIVE; ++s) {
        if (party::take_refused(s, now)) {
            submit::play(s, submit::sound_for(menu::EV_DENIED));
        }
    }
    __atomic_store_n(&g_menus_open, uint32_t{open_mask()}, __ATOMIC_RELEASE);   // the beat after an opening is a quick one
    // owns_p1 is last beat's value: the report the firewall applied to this press.
    if (party_seat != 0 && !hidden && g.party.state == PR_IDLE && control_ok && !native_open && !modal && !settling &&
        rec.phase == session::PHASE_FIELD) {
        bool any_open = false;
        for (uint32_t s = 0; s < ACTIVE; ++s) {
            any_open = any_open || shown_open(s, now);
        }
        if ((party_seat != 1 || (any_open && g.owns_p1)) && party_begin(&g.party, party_seat, now)) {
            bump(g_counters.party_requests);
            suspension_begin(&g.susp, SRC_PARTY, roles, now);
        }
    }

    const bool hidden_now = recovering || g.susp.suspended != 0;
    const seat_entry& p1 = rec.seat[0];
    g.ko_live = g.p1_ko && !hidden_now && p1s.sel.kind == SEL_KO && p1s.sel.count > 0;
    // A downed P1 is owned only while the KO selector is live.
    const bool p1_body = ((p1.flags & session::SEATF_ACTOR) != 0 || g.p1_down) && p1.member != targets::MEMBER_NONE;
    g.owns_p1 = !recovering && !p1_out && p1_body && (!g.p1_down || g.ko_live);
    g.down_only = !g.owns_p1 && !recovering && !p1_out && p1_body && g.p1_down;
    firewall::menu_report m = qk;
    g.quickening = m.quickening;
    m.p1_menus = g.owns_p1 ? 1 : 0;
    m.presenter_live = 1;
    m.leader_gate = g.owns_p1 ? 1 : 0;
    m.leader_pending = g.ko_live ? 1 : 0;
    if (!hidden_now) {
        m.leader_selector = !p1_out && selecting(0) ? 1 : 0;
        m.p1_open = !p1_out && shown_open(0, now) ? 1 : 0;
        m.p1_target = !p1_out && g_seat[0].sm.model.mode == menu::MODE_TARGET ? 1 : 0;
        for (uint32_t s = 1; s < ACTIVE; ++s) {
            m.guests_open = static_cast<uint8_t>(m.guests_open | (shown_open(s, now) ? 1u << s : 0u));
        }
    }
    m.party_request = g.party.state != PR_IDLE ? 1 : 0;
    // A held alias must not reach a stock menu during a Party transfer.
    m.suppressed = recovering || (g.susp.suspended != 0 && !(g.susp.source == SRC_PARTY && m.party_request != 0)) ? 1
                                                                                                                 : 0;
    m.party_pulse = pulse_seat;
    post(m);

    g.interaction_mask = static_cast<uint8_t>((open_before | open_mask()) & ~1u);
    interaction::set_menu_seats(epoch, g.interaction_mask);

    wait::seat_view views[wait::SEATS] = {};
    for (uint32_t s = 0; s < ACTIVE && s < wait::SEATS; ++s) {
        if (s == 0 && p1_native()) {
            continue;   // P1's stock battle menu pauses as the game does: count the guests
        }
        const seat_entry& e = rec.seat[s];
        const bool in = s == 0 || ((e.flags & session::SEATF_IN_SESSION) != 0 && (e.flags & session::SEATF_MANUAL) != 0);
        if (!in) {
            continue;
        }
        if ((e.flags & session::SEATF_BENCHED) != 0) {
            views[s].role = wait::ROLE_BENCHED;
        } else if (g_seat[s].bound != 0 && (e.flags & session::SEATF_MENU) != 0 && alive_ok(e)) {
            views[s].role = wait::ROLE_PARTICIPANT;
        }
        views[s].open = busy(s) && presenter::seat_shown(s) ? 1 : 0;   // a menu nobody sees holds no Wait
    }
    g.wait_requested = (g.owns_p1 || p1_native()) && !hidden_now && g.party.state == PR_IDLE && rec.phase == session::PHASE_FIELD &&
                       control_ok && !online::shared_world() && wait::pause_wanted(views, options::wait_pause());
    wait::publish(epoch, rec.head.generation, g.wait_requested, now);
}

bool menus_open()
{
    return __atomic_load_n(&g_menus_open, __ATOMIC_ACQUIRE) != 0;
}

void stop()
{
    __atomic_store_n(&g_menus_open, 0u, __ATOMIC_RELEASE);
    if (!g.started) {
        return;
    }
    close_all();
    party_cancel(&g.party, PRR_CANCEL_GATE);
    suspension_clear(&g.susp);
    post(firewall::menu_report{});
    interaction::set_menu_seats(0, 0);
    wait::withdraw();
    if (__atomic_load_n(&g_arming, __ATOMIC_ACQUIRE) != 0) {
        g_arm = p1_arm{};
        session::set_p1_native(true);
    }
    g.started = false;
}

void read_seat(uint32_t seat, seat_view* out)
{
    memset(out, 0, sizeof(*out));
    if (seat >= SEATS) {
        return;
    }
    const seat_rt& st = g_seat[seat];
    const menu::menu_model& m = st.sm.model;
    out->mode = m.mode;
    out->eligible = st.eligible;
    out->member_known = st.sm.member_known ? 1 : 0;
    out->group = m.target_group;
    out->member = st.member;
    out->selector_kind = st.sel.kind;
    out->selector_index = st.sel.index;
    out->target_index = m.target_index;
    out->target_count = m.target_count;
    out->page = m.mode != menu::MODE_CLOSED && m.depth > 0 ? m.stack[m.depth - 1].page : uint16_t{menu::PG_NONE};
    out->cursor = m.mode != menu::MODE_CLOSED && m.depth > 0 ? m.stack[m.depth - 1].index : 0;
    out->last_commands = st.last_commands;
    out->last_submit = st.last_submit;
    out->opens = st.opens;
    out->submits = st.submits;
    out->reopen_at = st.reopen_at;
    out->guard_until = st.guard_until;
}

void read_state(state_view* out)
{
    memset(out, 0, sizeof(*out));
    out->owns_p1 = g.owns_p1 ? 1 : 0;
    out->recovery = g.recovering ? 1 : 0;
    out->tables_ready = g.tables_ready ? 1 : 0;
    out->wait_requested = g.wait_requested ? 1 : 0;
    out->party_state = g.party.state;
    out->party_seat = g.party.seat;
    out->party_last = g.party.last;
    out->interaction_mask = g.interaction_mask;
    out->susp = g.susp;
    out->epoch = g.epoch;
    out->roles = g.roles;
    out->tables_status = g.tables_status;
    out->presenter_live = g.presenter_live ? 1 : 0;
    out->p1_ko = g.p1_ko ? 1 : 0;
    out->ko_live = g.ko_live ? 1 : 0;
    out->quickening = g.quickening;
    static_assert(sizeof(out->report) == sizeof(g.report), "report copy");
    memcpy(out->report, &g.report, sizeof(out->report));
}

const targets::candidate_list* candidates(uint32_t seat)
{
    return seat < SEATS ? &g_cands[seat] : nullptr;
}

const selector* selector_of(uint32_t seat)
{
    return seat < SEATS ? &g_seat[seat].sel : nullptr;
}

const menu::seat_menu* seat_menu_of(uint32_t seat)
{
    return seat < SEATS ? &g_seat[seat].sm : nullptr;
}

void set_p1_native(bool on)
{
    session::set_p1_native(on);   // the session owns it; it gates the guests' menus too
}

bool p1_native()
{
    return session::p1_native();
}

void set_p1_arming(bool on)
{
    __atomic_store_n(&g_arming, on ? 1u : 0u, __ATOMIC_RELEASE);
    g_arm = p1_arm{};
    g_givebacks_seen = __atomic_load_n(&g_counters.p1_givebacks, __ATOMIC_RELAXED);
}

bool p1_arming()
{
    return __atomic_load_n(&g_arming, __ATOMIC_ACQUIRE) != 0;
}

void read_p1_arm(p1_arm* out)
{
    *out = g_arm;
}

void read_p1_diag(p1_diag* out)
{
    memset(out, 0, sizeof(*out));
    const uint64_t now = g_arm_now;
    out->why = p1_arm_why(g_arm, g_arm_in, now);
    out->blocked = g.report.vanilla_block;
    out->quick = g_arm.quick;
    out->latch_pending = g.latch.at != 0 ? 1 : 0;
    out->field_open = g.field_since != 0 ? 1 : 0;
    out->unowned_ms = g.floor.unowned_ms;
    out->streak_ms = g_arm_in.live_since != 0 && now >= g_arm_in.live_since ? now - g_arm_in.live_since : 0;
    out->hold_ms = now < g_arm.hold_until ? g_arm.hold_until - now : 0;
    out->latch_age_ms = g.latch.at != 0 && now >= g.latch.at ? now - g.latch.at : 0;
    out->latch = g.latch;
}

const counters* stats()
{
    return &g_counters;
}

void test_set_sources(const sources* s)
{
    g_test_sources = s;
}

void test_set_image_base(uintptr_t image_base)
{
    g_test_image_base = image_base;
}

uint32_t test_live_screen()
{
    return live_screen(session_record{});
}

void test_reset()
{
    g = core{};
    for (uint32_t s = 0; s < SEATS; ++s) {
        memset(&g_seat[s], 0, sizeof(g_seat[s]));
        menu::seat_menu_reset(&g_seat[s].sm);
        selector_close(&g_seat[s].sel);
        targets::cursor_reset(&g_seat[s].cursor);
        memset(&g_cands[s], 0, sizeof(g_cands[s]));
    }
    presenter::test_reset();
    memset(&g_tables, 0, sizeof(g_tables));
    memset(&g_shared, 0, sizeof(g_shared));
    memset(const_cast<counters*>(&g_counters), 0, sizeof(g_counters));
    g_test_sources = nullptr;
    g_test_image_base = 0;
    __atomic_store_n(&g_arming, 0u, __ATOMIC_RELEASE);
    g_arm = p1_arm{};
    g_givebacks_seen = 0;
    g_failed_seen = 0;
    g_test_streak = overlay::live_streak{};
    __atomic_store_n(&g_test_live, -1, __ATOMIC_RELEASE);
    g_arm_logged = 0;
    g_arm_in = p1_arm_in{};
    g_arm_now = 0;
    __atomic_store_n(&g_test_usable, -1, __ATOMIC_RELEASE);
    session::set_p1_native(false);
}

}

namespace ilc::frontend {
void test_set_overlay_live(int32_t state)
{
    __atomic_store_n(&g_test_live, state, __ATOMIC_RELEASE);
}

void test_set_overlay_usable(int32_t state)
{
    __atomic_store_n(&g_test_usable, state < 0 ? -1 : (state != 0 ? 1 : 0), __ATOMIC_RELEASE);
}
}
