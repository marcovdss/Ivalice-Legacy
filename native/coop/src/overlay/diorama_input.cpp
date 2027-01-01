// Main menu input while the diorama draws it (see diorama_input.h).
#include "overlay/diorama_input.h"

#include "control/control.h"
#include "input/edge_history.h"
#include "input/input_service.h"
#include "input/keyboard.h"
#include "online/page_world.h"
#include "overlay/hide.h"
#include "overlay/never_draw.h"
#include "patch/call_island.h"
#include "patch/patch_engine.h"
#include "runtime/log.h"
#include "runtime/probe.h"

namespace ilc::overlay::diorama_input {
namespace {

namespace nf = facts;
namespace df = diorama::facts;

static_assert(df::LIST_HANDLER == 0x280DE0 && df::PANEL_HANDLER == 0x285290 && df::FRAMED_HANDLER == nf::FRAMED_HANDLER,
              "the list, the panel and the framed child are the diorama's pieces");
static_assert(df::WINDOW_FLAGS == never_draw::facts::WINDOW_FLAGS && nf::FLAG_DYING == never_draw::facts::FLAG_DYING,
              "the flags word and the destroyed bit are the never-draw switch's");

constexpr bool same_id(const char* a, const char* b)
{
    while (*a != '\0' && *a == *b) {
        ++a;
        ++b;
    }
    return *a == *b;
}

constexpr int32_t find_row(const char* id)
{
    for (uint32_t row = 0; row < patch::SITE_COUNT; ++row) {
        if (same_id(patch::SITES[row].id, id)) {
            return static_cast<int32_t>(row);
        }
    }
    return -1;
}

constexpr bool input_row(int32_t row, uint64_t va, uint64_t callee)
{
    if (row < 0) {
        return false;
    }
    const patch::site& s = patch::SITES[row];
    return s.kind == ILC_SITE_KIND_CALL && s.policy == ILC_SITE_POLICY_PATCH && s.subsystem == ILC_SITE_SUBSYS_RENDER &&
           (s.flags & ILC_SITE_FLAG_OPTIONAL) != 0 && s.rva == va - nf::PINNED_BASE &&
           patch::island::is_call_row(static_cast<uint32_t>(row)) &&
           patch::island::callee_rva(static_cast<uint32_t>(row)) == callee - nf::PINNED_BASE;
}

constexpr int32_t ROW_ING = find_row("IN-G");
constexpr int32_t ROW_ING_B = find_row("IN-G2");
constexpr int32_t ROW_HAND = find_row("HN-1");
static_assert(input_row(ROW_ING, nf::DISPATCH_SITE, nf::DISPATCHER) &&
                  input_row(ROW_ING_B, nf::DISPATCH_SITE_B, nf::DISPATCHER) && input_row(ROW_HAND, nf::HAND_SITE, nf::HAND_DRAW),
              "IN-G and HN-1: optional RENDER call rows at the dispatcher call and the hand draw call");

uintptr_t g_base = 0x120000;   // NOTADDR: the pinned image base until attach
counters g_counters = {};
volatile int32_t g_force_armed = -1;
volatile int32_t g_force_coop = -1;
volatile int32_t g_force_drawing = -1;
volatile int32_t g_force_pad = -1;
const test_calls* volatile g_test_calls = nullptr;
volatile uint32_t g_test_input_set = 0;
pad_in g_test_input = {};

// Main-loop thread (IN-G).
driver g_driver = {};
queue g_queue = {};
edges::edge_cursor g_edges = {};
uint64_t g_polled_ms = 0;
hold_state g_hold = {};
uint32_t g_seen_seq = 0;
uint32_t g_seen_run = 0;
uint64_t g_tick_ms = 0;
uint32_t g_owning_now = 0;
uint64_t g_stall_ms = 0;
uint32_t g_stall_noted = 0;
uint32_t g_reopen_tried = 0;
volatile uint32_t g_reopen_seq = 0;
uint64_t g_expect_ms = 0;      // since when the list waits greyed with a pick command chosen (0 not)
uint64_t g_reconfirm_ms = 0;   // when the last re-confirm was sent, until its member pick is ours (0 none)
volatile uint32_t g_pick_open_seq = 0;
uint32_t g_logged_pick_open = 0;
uint32_t g_resync_top = 0;     // a give-back ran the dispatcher: our top cursor goes back to the list once ours again
// The code-site checks (another mod may own them), read at most every CODE_MS.
uint64_t g_code_ms = 0;
uint8_t g_code_close = 0;
uint8_t g_code_eligible = 0;
uint8_t g_code_guests = 0;

// Last stall and X views for the co-op thread (seqlock: odd while written).
struct stall_view {
    uint32_t list_state, list_flags, framed_state;
    uint16_t panel_mode, panel_pick, panel_party;
    uint8_t focus, deliver;
};
volatile uint32_t g_stall_seq = 0;
stall_view g_stall = {};

struct remove_view {
    uint32_t row_flags, info_flags, locks;
    uint16_t member;
    uint8_t result, why, calls, box, mark, actives;
};
volatile uint32_t g_remove_seq = 0;
remove_view g_remove = {};
uint32_t counted_actives(const view& v);

// Published for status(), cursor() and the co-op thread.
volatile uint32_t g_why = WHY_MENU;
volatile uint64_t g_decided_ms = 0;
volatile uint64_t g_cursor = 0;            // top | focus << 8 | page << 16 | member << 24 | mark << 40
volatile uint64_t g_cursor_ms = 0;
volatile uint32_t g_last_give_back = 0;

// Co-op thread.
uint32_t g_logged_armed = 2;
uint32_t g_logged_owning = 0;
uint64_t g_logged_give_backs = 0;
uint64_t g_settle_ms = 0;
uint32_t g_settle_key = 0;
uint64_t g_mark_sent = 0;
uint64_t g_mark_refused = 0;
uint64_t g_mark_dropped = 0;
uint64_t g_mark_gated = 0;
uint32_t g_logged_stall = 0;
uint32_t g_logged_remove = 0;
uint32_t g_logged_reopen = 0;

void bump(volatile uint64_t& c) { __atomic_add_fetch(&c, 1, __ATOMIC_RELAXED); }

uint64_t game(uint64_t va) { return g_base + (va - nf::PINNED_BASE); }

template <typename T>
bool load_at(uint64_t address, T* out)
{
    *out = 0;
    return address != 0 && load_game(out, reinterpret_cast<const void*>(address), sizeof(T));
}

bool fresh(uint64_t stamp, uint64_t now, uint64_t limit)
{
    return stamp != 0 && (now >= stamp ? now - stamp <= limit : stamp - now <= limit);
}

test_calls calls()
{
    const test_calls* t = __atomic_load_n(&g_test_calls, __ATOMIC_ACQUIRE);
    if (t != nullptr) {
        return *t;
    }
    test_calls g = {};
    g.notify = reinterpret_cast<int32_t (*)(uint64_t, uint64_t, uint64_t)>(game(nf::NOTIFY));
    g.panel_row = reinterpret_cast<void (*)(int32_t)>(game(nf::PANEL_ROW));
    g.panel_mode = reinterpret_cast<void (*)(int32_t, int32_t)>(game(nf::PANEL_MODE));
    g.toggle = reinterpret_cast<void (*)(uint64_t, uint64_t)>(game(nf::PARTY_TOGGLE));
    g.memory = reinterpret_cast<void (*)(int32_t, int32_t, int32_t)>(game(nf::MEMORY_SET));
    g.sound = reinterpret_cast<int32_t (*)(uint32_t)>(game(nf::UI_SOUND));
    return g;
}

bool row_armed(int32_t row)
{
    const uint32_t r = static_cast<uint32_t>(row);
    return patch::trampoline(r) != nullptr && patch::gate(r) != 0;
}

bool rows_armed(int32_t row)
{
    const int32_t forced = __atomic_load_n(&g_force_armed, __ATOMIC_ACQUIRE);
    return forced >= 0 ? forced != 0 : row_armed(row);
}

bool coop_now()
{
    const int32_t forced = __atomic_load_n(&g_force_coop, __ATOMIC_ACQUIRE);
    if (forced >= 0) {
        return forced != 0;
    }
    return control::current_state() == control::STATE_ON && patch::subsystem_live(ILC_SUBSYS_RENDER);
}

bool drawing_now(uint64_t now)
{
    const int32_t forced = __atomic_load_n(&g_force_drawing, __ATOMIC_ACQUIRE);
    return forced >= 0 ? forced != 0 : diorama::drawing_now(now, LIVE_MS);
}

bool menu_now()
{
    uint8_t mode = 0;
    uint32_t id = 0;
    uint32_t flag = 0;
    return load_at(game(df::GAME_MODE), &mode) && load_at(game(df::FRONTEND_ID), &id) &&
           load_at(game(df::FRONTEND_FLAG), &flag) && online::mode_shown(mode) == df::MODE_FULLMENU && flag == 1 &&
           (id & df::FRONTEND_ID_MASK) == df::FRONTEND_MAIN_MENU;
}

// ---- the window chain ----
bool known_child(uint64_t handler)
{
    return handler == game(nf::FRAMED_HANDLER) || handler == game(nf::LABEL_HANDLER) ||
           handler == game(nf::FRAMED_EXTRA_HANDLER) || handler == game(nf::PORTRAIT_HANDLER) ||
           handler == game(nf::STATS_HANDLER);
}

// The piece `w` is or belongs to: a never-draw entry with the list's or the panel's handler at most CHAIN_MAX parents
// up. With focus rules every window below the piece must be one of its known children (a popup is never ours).
uint8_t ours_of(uint64_t w, bool focus_rules)
{
    for (uint32_t hop = 0; hop <= CHAIN_MAX && w != 0; ++hop) {
        uint64_t handler = 0;
        uint32_t flags = 0;
        if (!load_at(w, &handler) || !load_at(w + df::WINDOW_FLAGS, &flags) || (flags & nf::FLAG_DYING) != 0) {
            return OURS_NONE;
        }
        never_draw::entry e;
        if (never_draw::find(w, &e) && never_draw::decide(&e, handler) != never_draw::MODE_NONE) {
            if (handler == game(df::LIST_HANDLER)) {
                return OURS_LIST;
            }
            if (handler == game(df::PANEL_HANDLER)) {
                return OURS_PANEL;
            }
            if (handler == game(hide::facts::PARTY_HANDLER)) {
                return OURS_HUD_PARTY;
            }
            return OURS_NONE;
        }
        if (focus_rules && !known_child(handler)) {
            return OURS_NONE;
        }
        if (!load_at(w + df::WINDOW_PARENT, &w)) {
            return OURS_NONE;
        }
    }
    return OURS_NONE;
}

// The dispatcher's own test: every window up the chain has bits 0 and 3, and none is opening.
bool deliverable(uint64_t w)
{
    for (uint32_t hop = 0; hop < ROOT_MAX; ++hop) {
        if (w == 0) {
            return true;
        }
        uint32_t flags = 0;
        if (!load_at(w + df::WINDOW_FLAGS, &flags) || (flags & nf::FLAG_DRAWN) == 0 || (flags & nf::FLAG_INPUT) == 0 ||
            (flags & nf::FLAG_OPENING) != 0) {
            return false;
        }
        if (!load_at(w + df::WINDOW_PARENT, &w)) {
            return false;
        }
    }
    return false;
}

// A window on the focus chain is opening (bit 0x200): the dispatcher would send msg 0xB instead (deliverable's walk).
bool opening_chain(uint64_t w)
{
    for (uint32_t hop = 0; hop < ROOT_MAX && w != 0; ++hop) {
        uint32_t flags = 0;
        if (!load_at(w + df::WINDOW_FLAGS, &flags) || (flags & nf::FLAG_OPENING) != 0) {
            return true;
        }
        if (!load_at(w + df::WINDOW_PARENT, &w)) {
            return true;
        }
    }
    return w != 0;
}

bool code_is(uint64_t va, const uint8_t* stock, uint32_t n)
{
    uint8_t now[16] = {};
    if (n > sizeof(now) || !read_game(now, reinterpret_cast<const void*>(game(va)), n)) {
        return false;
    }
    for (uint32_t k = 0; k < n; ++k) {
        if (now[k] != stock[k]) {
            return false;
        }
    }
    return true;
}

void seq_open(volatile uint32_t& seq) { __atomic_add_fetch(&seq, 1u, __ATOMIC_ACQ_REL); }
void seq_close(volatile uint32_t& seq) { __atomic_add_fetch(&seq, 1u, __ATOMIC_RELEASE); }

void read_code(uint64_t now, view* v)
{
    if (g_code_ms == 0 || !fresh(g_code_ms, now, CODE_MS)) {
        constexpr uint8_t STOCK_CLOSE[] = {0x33, 0xED, 0x40, 0x88, 0xA9, 0x7C, 0x02, 0x00, 0x00};
        constexpr uint8_t STOCK_ELIGIBLE[] = {0x83, 0xF8, 0x01};
        constexpr uint8_t STOCK_GUEST_TOGGLE[] = {0xF6, 0x06, 0x02};
        g_code_guests = code_is(nf::TOGGLE_GUEST_CHECK, STOCK_GUEST_TOGGLE, sizeof(STOCK_GUEST_TOGGLE)) ? 1 : 0;
        g_code_close = code_is(nf::CLOSE_CHECK, STOCK_CLOSE, sizeof(STOCK_CLOSE)) ? 1 : 0;
        g_code_eligible = code_is(nf::ELIGIBLE_CHECK, STOCK_ELIGIBLE, sizeof(STOCK_ELIGIBLE)) ? 0 : 1;
        g_code_ms = now != 0 ? now : 1;
    }
    v->toggle_guests = g_code_guests;
    v->close_stock = g_code_close;
    v->eligible_any = g_code_eligible;
}

bool read_view(view* v, uint64_t now)
{
    *v = view{};
    for (uint32_t k = 0; k < ROWS; ++k) {
        v->member[k] = -1;
    }
    v->panel_cursor = -1;
    uint64_t mgr = 0;
    uint64_t focus = 0;
    if (!load_at(game(nf::MANAGER_PTR), &mgr) || mgr == 0 || !load_at(mgr + nf::MGR_LIST, &v->list) || v->list == 0 ||
        !load_at(game(nf::FOCUS_PTR), &focus)) {
        return false;
    }
    uint64_t handler = 0;
    uint64_t framed = 0;
    uint64_t records = 0;
    uint16_t count16 = 0;
    if (!load_at(v->list, &handler) || handler != game(df::LIST_HANDLER) ||
        !load_at(v->list + nf::LIST_STATE, &v->list_state) || !load_at(v->list + df::WINDOW_FLAGS, &v->list_flags) ||
        !load_at(v->list + nf::LIST_FRAMED, &framed) || !load_at(v->list + nf::LIST_COUNT_AT, &count16) ||
        !load_at(v->list + df::LIST_RECORDS, &records)) {
        return false;
    }
    v->count = count16;
    v->refused_sound = -1;
    int16_t scroll = 0;
    int16_t row = 0;
    int8_t refused = 0;
    if (framed != 0 && load_at(framed + nf::FRAMED_STATE, &v->framed_state) &&
        load_at(framed + nf::FRAMED_SCROLL, &scroll) && load_at(framed + nf::FRAMED_ROW, &row) &&
        load_at(framed + nf::FRAMED_REFUSED, &refused)) {
        const int32_t at = static_cast<int32_t>(scroll) + row;
        v->framed_cursor = at >= 0 ? static_cast<uint32_t>(at) : 0;
        const int16_t id = refused != 0 ? static_cast<int16_t>(refused) : static_cast<int16_t>(nf::SOUND_REFUSED);
        v->refused_sound = (v->framed_state & nf::FRAMED_MUTE) != 0 ? -1 : id;
    }
    uint64_t chosen = 0;
    uint32_t chosen_text = 0;
    if (load_at(v->list + nf::LIST_CHOSEN, &chosen) && chosen != 0 &&
        load_at(chosen + df::RECORD_TEXT_ID, &chosen_text)) {
        v->chosen_text = static_cast<uint16_t>(chosen_text);
    }
    load_at(mgr + nf::MGR_LOCKS, &v->locks);
    if (v->count > diorama::LABELS_MAX) {
        v->count = 0;
    }
    for (uint32_t k = 0; k < v->count; ++k) {
        uint32_t id = 0;
        if (records == 0 || !load_at(records + static_cast<uint64_t>(k) * df::RECORD_STRIDE + df::RECORD_TEXT_ID, &id)) {
            v->count = k;
            break;
        }
        v->text_id[k] = static_cast<uint16_t>(id);
    }
    uint64_t panel = 0;
    if (load_at(mgr + nf::MGR_PANEL, &panel) && panel != 0 && load_at(panel, &handler) &&
        handler == game(df::PANEL_HANDLER) && load_at(panel + nf::PANEL_MODE_AT, &v->panel_mode) &&
        load_at(panel + nf::PANEL_PENDING, &v->panel_pending) && load_at(panel + nf::PANEL_PICK, &v->panel_pick) &&
        load_at(panel + nf::PANEL_PARTY, &v->panel_party) && load_at(panel + nf::PANEL_CURSOR, &v->panel_cursor)) {
        v->panel = panel;
        v->panel_ok = 1;
        bool rows = true;
        for (uint32_t k = 0; k < ROWS; ++k) {
            uint64_t info = 0;
            int16_t member = -1;
            if (!load_at(panel + nf::PANEL_ROWS + 8u * k, &v->row_window[k]) || v->row_window[k] == 0 ||
                !load_at(v->row_window[k] + nf::ROW_INDEX, &v->row_index[k]) ||
                !load_at(v->row_window[k] + nf::ROW_FLAGS, &v->row_flags[k]) ||
                !load_at(mgr + nf::MGR_INFO + 8u * k, &info) || info == 0 || !load_at(info, &v->info_flags[k]) ||
                !load_at(info + nf::INFO_MEMBER, &member)) {
                rows = false;
                v->member[k] = -1;
                continue;
            }
            v->member[k] = member;
        }
        v->rows_ok = rows ? 1 : 0;
    }
    v->focus = ours_of(focus, true);
    v->deliver = deliverable(focus) ? 1 : 0;
    read_code(now, v);
    return true;
}

// ---- player 1's edges ----
// Commands since the last call; an old backlog (a gap, a new run, an overrun) is dropped.
uint32_t arrows_held()
{
    ilc_seat_action_frame a;
    input::keyboard_api* k = input::live_keyboard();
    if (k == nullptr || !input::local_actions().latest(1, &a) || (a.flags & ILC_ACTF_KBM) == 0 ||
        (a.flags & ILC_ACTF_FOCUSED) == 0 || (a.flags & ILC_ACTF_SUPPRESSED) != 0 || !k->focused()) {
        return 0;
    }
    constexpr uint8_t VK_LEFT_ARROW = 0x25;   // NOTADDR
    constexpr uint8_t VK_UP_ARROW = 0x26;     // NOTADDR
    constexpr uint8_t VK_RIGHT_ARROW = 0x27;  // NOTADDR
    constexpr uint8_t VK_DOWN_ARROW = 0x28;   // NOTADDR
    return (k->down(VK_UP_ARROW) ? DIR_UP : 0u) | (k->down(VK_DOWN_ARROW) ? DIR_DOWN : 0u) |
           (k->down(VK_LEFT_ARROW) ? DIR_LEFT : 0u) | (k->down(VK_RIGHT_ARROW) ? DIR_RIGHT : 0u);
}

// The keys any player has, whatever player 1's own device is: arrows, W, S, Enter and Space.
constexpr uint32_t KEY_CONFIRM = 0x10;
constexpr uint32_t KEY_BACK = 0x20;
uint32_t g_keys = 0;

uint32_t plain_keys()
{
    input::keyboard_api* const k = input::live_keyboard();
    if (k == nullptr || !k->focused()) {
        return 0;
    }
    constexpr uint8_t VK_ENTER = 0x0D, VK_ESC = 0x1B, VK_SPACEBAR = 0x20, VK_UP_ARROW = 0x26, VK_DOWN_ARROW = 0x28;   // NOTADDR
    return (k->down(VK_UP_ARROW) || k->down('W') ? DIR_UP : 0u) | (k->down(VK_DOWN_ARROW) || k->down('S') ? DIR_DOWN : 0u) |
           (k->down(VK_ENTER) || k->down(VK_SPACEBAR) ? KEY_CONFIRM : 0u) | (k->down(VK_ESC) ? KEY_BACK : 0u);
}

uint32_t poll(uint64_t now, uint8_t out[3], bool any_keyboard = false)
{
    if (__atomic_load_n(&g_force_pad, __ATOMIC_ACQUIRE) >= 0) {
        if (__atomic_exchange_n(&g_test_input_set, 0u, __ATOMIC_ACQ_REL) == 0) {
            pad_in none = {};
            none.act_held = g_test_input.act_held;
            none.pad_held = g_test_input.pad_held;
            none.keys_held = g_test_input.keys_held;
            return commands_of(none, g_hold, now, out);
        }
        return commands_of(g_test_input, g_hold, now, out);
    }
    const uint32_t seq = edges::newest_seq();
    const uint32_t run = edges::current_run();
    if (seq != g_seen_seq || run != g_seen_run) {
        g_seen_seq = seq;
        g_seen_run = run;
        g_tick_ms = now != 0 ? now : 1;
    }
    edges::edge_delta d;
    const bool gap = !fresh(g_polled_ms, now, QUEUE_AGE_MS);
    g_polled_ms = now != 0 ? now : 1;
    const bool pad = edges::since(g_edges, 1, &d) && d.reseeded == 0 && d.overrun == 0;
    const uint32_t keys = any_keyboard ? plain_keys() : 0u;
    const uint32_t keys_pressed = keys & ~g_keys;
    g_keys = keys;
    if (gap || (!pad && !any_keyboard)) {
        g_hold = hold_state{};
        return 0;
    }
    if (!pad) {
        d = edges::edge_delta{};
    }
    pad_in in = {};
    in.act_pressed = d.act_pressed;
    in.act_repeated = d.act_repeated;
    in.act_held = d.act_held;
    in.pad_held = d.pad_held;
    in.pad_pressed = d.pad_pressed;
    in.keys_held = any_keyboard ? keys & (DIR_UP | DIR_DOWN) : arrows_held();
    in.act_pressed |= (keys_pressed & KEY_CONFIRM) != 0 ? 1u << ILC_ACTION_CONFIRM : 0u;
    in.act_pressed |= (keys_pressed & KEY_BACK) != 0 ? 1u << ILC_ACTION_CANCEL : 0u;
    return commands_of(in, g_hold, now, out);
}

// Player 1's input service ticks and the seat has a device: a configured pad (connected or not) or the keyboard.
bool pad_live(uint64_t now)
{
    const int32_t forced = __atomic_load_n(&g_force_pad, __ATOMIC_ACQUIRE);
    if (forced >= 0) {
        return forced != 0;
    }
    if (!fresh(g_tick_ms, now, LIVE_MS)) {
        return false;
    }
    ilc_seat_input_frame f;
    ilc_seat_action_frame a;
    const uint32_t frame = input::local_frames().latest(1, &f) ? f.flags : 0u;
    const uint32_t actions = input::local_actions().latest(1, &a) ? a.flags : 0u;
    return seat_live(frame, actions);
}

// ---- the driver's calls ----
uint32_t run_plan(const plan& p)
{
    const test_calls g = calls();
    uint32_t game_calls = 0;
    bool refused = false;
    if (p.result == RES_DONE && p.why != DROP_NONE) {
        bump(g_counters.refused);
    }
    for (uint32_t k = 0; k < p.n && k < PLAN_CALLS; ++k) {
        const call& c = p.calls[k];
        if (((c.flags & CF_IF_REFUSED) != 0) != refused) {
            continue;
        }
        ++game_calls;
        switch (c.id) {
        case CALL_NOTIFY: {
            const int32_t r = g.notify(c.a, c.b, c.c);
            if (c.b == nf::EV_CONFIRM && r == 1) {
                bump(g_counters.refused);
                refused = (c.flags & CF_STOP_IF_REFUSED) != 0;
            }
            break;
        }
        case CALL_PANEL_ROW:
            g.panel_row(static_cast<int32_t>(c.a));
            break;
        case CALL_PANEL_MODE:
            g.panel_mode(static_cast<int32_t>(c.a), static_cast<int32_t>(c.b));
            break;
        case CALL_TOGGLE:
            g.toggle(c.a, c.b);
            break;
        case CALL_MEMORY:
            g.memory(static_cast<int32_t>(c.a), static_cast<int32_t>(c.b), static_cast<int32_t>(c.c));
            break;
        case CALL_SOUND:
            g.sound(static_cast<uint32_t>(c.a));
            break;
        default:
            --game_calls;
            break;
        }
    }
    return game_calls;
}

// A busy frame keeps the last page's focus and member, so the highlight does not flick to the list between pages.
void publish_cursor(const view& v, const boxes& b, uint64_t now)
{
    driver& d = g_driver;
    uint8_t p = page_of(v);
    if (p != PAGE_BUSY) {
        d.shown_page = p;
    } else if (d.shown_page != PAGE_BUSY) {
        p = d.shown_page;
    }
    const bool members = d.sub == SUB_LICENSES || p == PAGE_PICK || p == PAGE_PARTY;
    const uint16_t member = members && d.box < BOXES ? b.member[d.box] : NO_MEMBER;
    const uint16_t mark = p == PAGE_PARTY ? d.mark : NO_MEMBER;
    const uint64_t packed = static_cast<uint64_t>(d.top) |
                            static_cast<uint64_t>(members ? diorama::FOCUS_PARTY : diorama::FOCUS_LIST) << 8 |
                            static_cast<uint64_t>(p) << 16 | static_cast<uint64_t>(member) << 24 |
                            static_cast<uint64_t>(mark) << 40;
    __atomic_store_n(&g_cursor, packed, __ATOMIC_RELEASE);
    __atomic_store_n(&g_cursor_ms, now != 0 ? now : uint64_t{1}, __ATOMIC_RELEASE);
}

void decided(uint32_t why, uint64_t now)
{
    __atomic_store_n(&g_why, why, __ATOMIC_RELEASE);
    __atomic_store_n(&g_decided_ms, now != 0 ? now : uint64_t{1}, __ATOMIC_RELEASE);
}

// Back from a member screen (Status, Equip, Gambits) the list waits greyed with the command chosen and the game's
// return confirms it again (+0xC0 = 1 reopens the pick, 0x28114D). The chosen row, else -1.
int32_t reopen_row(const view& v)
{
    const bool pick_command = v.chosen_text == nf::TEXT_STATUS || v.chosen_text == nf::TEXT_EQUIP ||
                              v.chosen_text == nf::TEXT_GAMBITS;
    if (g_driver.pick_text == 0 || g_driver.pick_text != v.chosen_text || g_driver.list != v.list) {
        return -1;
    }
    if (v.focus != OURS_LIST || v.deliver == 0 || v.list_state != 0 || (v.framed_state & nf::FRAMED_IDLE) != 0 ||
        v.panel_ok == 0 || v.panel_mode != 0 || v.panel_pick == 0 || !pick_command) {
        return -1;
    }
    for (uint32_t k = 0; k < v.count; ++k) {
        if (v.text_id[k] == v.chosen_text) {
            return static_cast<int32_t>(k);
        }
    }
    return -1;
}

// The member pick is on its way: the list in state 4 or the panel focused, the panel not taking input yet.
bool pick_opening(const view& v)
{
    return v.panel_ok != 0 && v.panel_mode == 1 && (v.list_state == 4 || v.focus == OURS_PANEL);
}

// Kept ours for at most EXPECT_MS between a member screen and the next diorama draw, so P1's pad never moves the
// vanilla list.
bool expecting(const view& v, uint64_t now)
{
    if (reopen_row(v) < 0 && !(g_expect_ms != 0 && pick_opening(v))) {
        g_expect_ms = 0;
        return false;
    }
    if (g_expect_ms == 0) {
        g_expect_ms = now != 0 ? now : 1;
    }
    return fresh(g_expect_ms, now, EXPECT_MS);
}

void give_back(uint32_t why)
{
    if (why == WHY_MENU) {
        g_resync_top = 0;
    } else if (g_owning_now != 0) {
        g_resync_top = 1;
        if ((why & (WHY_DRAWING | WHY_PAD)) != 0) {
            bump(g_counters.give_backs);
            __atomic_store_n(&g_last_give_back, why, __ATOMIC_RELEASE);
        }
    }
    g_owning_now = 0;
    g_queue = queue{};
    paused(g_driver);
}

void dropped_by_gate(uint32_t n)
{
    for (uint32_t k = 0; k < n; ++k) {
        bump(g_counters.gate_dropped);
    }
}

// IN-G and IN-G2: the dispatcher takes no argument and its result is unused.
int32_t ing(patch::ctx* c, uint64_t resume)
{
    const uint64_t now = patch::now_ms();
    uint8_t cmds[3];
    const uint32_t n = poll(now, cmds);
    ing_in in = {};
    in.rows_armed = rows_armed(ROW_ING) && rows_armed(ROW_ING_B) ? 1 : 0;
    in.option_on = diorama::enabled() ? 1 : 0;
    in.coop_on = coop_now() ? 1 : 0;
    in.menu = menu_now() ? 1 : 0;
    uint64_t focus = 0;
    in.focus = in.menu != 0 && load_at(game(nf::FOCUS_PTR), &focus) ? ours_of(focus, true) : static_cast<uint8_t>(OURS_NONE);
    in.drawing = drawing_now(now) ? 1 : 0;
    in.pad_live = pad_live(now) ? 1 : 0;
    uint32_t why = ing_gate(in);
    view v;
    bool have_view = false;
    bool latched = false;
    if (why == WHY_DRAWING) {
        have_view = read_view(&v, now) && v.focus != OURS_NONE;
        if (have_view && expecting(v, now)) {
            why = 0;
            latched = true;
            bump(g_counters.expected);
        }
    } else if (why == 0 && in.drawing != 0) {
        g_expect_ms = 0;
    }
    decided(why, now);
    if (why != 0) {
        dropped_by_gate(n);
        if (why == WHY_FOCUS || why == WHY_MENU) {
            g_expect_ms = 0;
        }
        give_back(why);
        g_stall_ms = 0;
        return patch::RUN_ORIGINAL;
    }
    if (!have_view && !read_view(&v, now)) {
        v.focus = OURS_NONE;
    }
    if (v.focus == OURS_NONE) {
        decided(WHY_FOCUS, now);
        dropped_by_gate(n);
        give_back(WHY_FOCUS);
        g_stall_ms = 0;
        return patch::RUN_ORIGINAL;
    }
    const bool stalled = (v.deliver == 0 || page_of(v) == PAGE_BUSY) && v.panel_pending == 0 &&
                         (g_driver.list != v.list || g_driver.held == NO_MEMBER);
    const int32_t reopen = stalled && g_reopen_tried == 0 ? reopen_row(v) : -1;
    const bool waiting_pick = stalled && (g_reopen_tried != 0 || pick_opening(v) || g_expect_ms != 0);
    const uint64_t limit = g_driver.swapping != SWAP_NONE ? SWAP_WAIT_MS : (waiting_pick ? PICK_OPEN_MS : STALL_MS);
    if (!stalled) {
        g_stall_ms = 0;
        g_stall_noted = 0;
        g_reopen_tried = 0;
    } else if (reopen >= 0 && (latched || (g_stall_ms != 0 && !fresh(g_stall_ms, now, REOPEN_MS)))) {
        // Before the diorama draws (the latch) at once; with it drawing after the greyed list held REOPEN_MS.
        g_reopen_tried = 1;
        g_stall_ms = now != 0 ? now : 1;
        g_reconfirm_ms = now != 0 ? now : 1;
        plan rp = {};
        rp.n = 1;
        rp.calls[0].id = CALL_NOTIFY;
        rp.calls[0].a = v.list;
        rp.calls[0].b = nf::EV_CONFIRM;
        rp.calls[0].c = static_cast<uint64_t>(reopen);
        rp.result = RES_DONE;
        run_plan(rp);
        bump(g_counters.reopens);
        __atomic_add_fetch(&g_reopen_seq, 1u, __ATOMIC_RELEASE);
    } else if (g_stall_ms == 0) {
        g_stall_ms = now != 0 ? now : 1;
    } else if (!fresh(g_stall_ms, now, limit)) {
        if (g_stall_noted == 0) {
            g_stall_noted = 1;
            seq_open(g_stall_seq);
            g_stall.list_state = v.list_state;
            g_stall.list_flags = v.list_flags;
            g_stall.framed_state = v.framed_state;
            g_stall.panel_mode = v.panel_mode;
            g_stall.panel_pick = v.panel_pick;
            g_stall.panel_party = v.panel_party;
            g_stall.focus = v.focus;
            g_stall.deliver = v.deliver;
            seq_close(g_stall_seq);
        }
        decided(WHY_STALLED, now);
        dropped_by_gate(n);
        give_back(WHY_STALLED);
        g_expect_ms = 0;
        g_reconfirm_ms = 0;
        g_driver.page = PAGE_BUSY;
        return patch::RUN_ORIGINAL;
    }
    g_owning_now = 1;
    bump(g_counters.owned);
    for (uint32_t k = 0; k < n; ++k) {
        bump(g_counters.commands);
        if (!push(g_queue, cmds[k], now)) {
            bump(g_counters.dropped);
        }
    }
    // The reopening panel itself has the focus and is not in mode 2: its msg 0xA handler reads no pad then (0x28553B),
    // so the dispatcher may run, in case the open needs it, while the queued commands wait for the pick.
    if (waiting_pick && focus == v.panel && v.panel_ok != 0 && v.panel_mode != 2 && !opening_chain(focus)) {
        restamp(g_queue, now);
        bump(g_counters.passed);
        boxes held = {};
        diorama::party_record cards;
        boxes_of(diorama::read_party(&cards) ? &cards : nullptr, &held);
        publish_cursor(v, held, now);
        return patch::RUN_ORIGINAL;
    }
    if (g_reconfirm_ms != 0 && page_of(v) == PAGE_PICK) {
        __atomic_store_n(&g_counters.pick_open_ms, now - g_reconfirm_ms, __ATOMIC_RELAXED);
        __atomic_add_fetch(&g_pick_open_seq, 1u, __ATOMIC_RELEASE);
        g_reconfirm_ms = 0;
    }
    boxes b = {};
    for (uint32_t k = 0; k < BOXES; ++k) {
        b.member[k] = NO_MEMBER;
    }
    diorama::party_record party;
    boxes_of(diorama::read_party(&party) ? &party : nullptr, &b);
    // Vanilla may have moved the list's cursor during a give-back: with the same list and labels ours stands.
    const uint64_t list_before = g_driver.list;
    const uint8_t count_before = g_driver.count;
    const uint16_t first_before = g_driver.first_text;
    sync(g_driver, v, b);
    bool acted = false;
    if (g_resync_top != 0 && page_of(v) == PAGE_TOP) {
        g_resync_top = 0;
        const uint16_t first = v.count != 0 ? v.text_id[0] : 0;
        if (list_before == v.list && count_before == v.count && first_before == first && g_driver.top < v.count &&
            v.framed_cursor != g_driver.top && v.deliver != 0) {
            plan rp = {};
            rp.n = 1;
            rp.calls[0].id = CALL_NOTIFY;
            rp.calls[0].a = v.list;
            rp.calls[0].b = nf::EV_MOVE;
            rp.calls[0].c = g_driver.top;
            rp.result = RES_DONE;
            acted = run_plan(rp) != 0;
            bump(g_counters.top_restored);
        }
    } else if (g_resync_top != 0 && page_of(v) != PAGE_BUSY) {
        g_resync_top = 0;
    }
    if (waiting_pick) {
        restamp(g_queue, now);
    }
    const uint32_t expired = expire(g_queue, now);
    for (uint32_t k = 0; k < expired; ++k) {
        bump(g_counters.dropped);
    }
    if (!acted) {
        plan p;
        plan_pending(g_driver, v, b, now, &p);
        if (p.result == RES_DROP) {
            bump(g_counters.dropped);
        } else if (p.result == RES_DONE) {
            acted = run_plan(p) != 0;
            if (acted && p.why == DROP_NONE) {
                bump(g_counters.sent);
            }
        }
    }
    const uint8_t head = front(g_queue);
    if (head != CMD_NONE && v.deliver != 0 && !acted) {
        plan p;
        const uint8_t mark = g_driver.mark != NO_MEMBER ? 1 : 0;
        plan_command(g_driver, v, b, head, now, &p);
        if (p.result != RES_WAIT) {
            pop(g_queue);
        }
        if ((head & CMD_MASK) == CMD_REMOVE && page_of(v) == PAGE_PARTY && p.result != RES_WAIT) {
            remove_view r = {};
            r.member = g_driver.box < BOXES ? b.member[g_driver.box] : NO_MEMBER;
            const int32_t row = row_of(v, r.member);
            if (row >= 0) {
                r.row_flags = v.row_flags[row];
                r.info_flags = v.info_flags[row];
            }
            r.locks = v.locks;
            r.result = p.result;
            r.why = p.why;
            r.calls = static_cast<uint8_t>(p.n);
            r.box = g_driver.box;
            r.mark = mark;
            r.actives = static_cast<uint8_t>(counted_actives(v));
            seq_open(g_remove_seq);
            g_remove = r;
            seq_close(g_remove_seq);
        }
        if (p.result == RES_DROP) {
            bump(g_counters.dropped);
        } else if (p.result == RES_DONE && run_plan(p) != 0 && p.why == DROP_NONE) {
            bump(g_counters.sent);
        }
    }
    publish_cursor(v, b, now);
    c->resume = game(resume);
    return patch::RESUME;
}

int32_t ing_paused(patch::ctx* c, uint32_t) { return ing(c, nf::DISPATCH_RESUME); }
int32_t ing_unpaused(patch::ctx* c, uint32_t) { return ing(c, nf::DISPATCH_RESUME_B); }

// HN-1: rcx is the pass's draw context; the drawer returns nothing the caller reads.
int32_t hand(patch::ctx* c, uint32_t)
{
    hand_in in = {};
    in.rows_armed = rows_armed(ROW_HAND) ? 1 : 0;
    in.option_on = diorama::enabled() ? 1 : 0;
    in.coop_on = coop_now() ? 1 : 0;
    uint64_t owner = 0;
    in.owner = load_at(game(nf::HAND_OWNER_PTR), &owner) ? ours_of(owner, false) : static_cast<uint8_t>(OURS_NONE);
    if (hand_gate(in) != 0) {
        return patch::RUN_ORIGINAL;
    }
    bump(g_counters.hand_skipped);
    c->resume = game(nf::HAND_RESUME);
    return patch::RESUME;
}

const char* why_text(uint32_t why)
{
    constexpr struct {
        uint32_t bit;
        const char* text;
    } WHY[] = {
        {WHY_ROWS, "IN-G is not armed"},
        {WHY_OPTION, "the main menu option is Vanilla"},
        {WHY_COOP, "co-op or RENDER is off"},
        {WHY_MENU, "not the main menu"},
        {WHY_FOCUS, "another window has the input"},
        {WHY_DRAWING, "the diorama has not drawn for 250 ms"},
        {WHY_PAD, "player 1's input has not ticked for 250 ms"},
        {WHY_STALLED, "the menu is on no page the diorama drives"},
    };
    for (const auto& w : WHY) {
        if ((why & w.bit) != 0) {
            return w.text;
        }
    }
    return "unknown";
}

// Between two pages a page's input is briefly another window's: a state is logged once it held SETTLE_MS.
void log_changes(uint64_t now)
{
    constexpr uint64_t SETTLE_MS = 500;
    const status_view v = status();
    const uint32_t key = v.owning;
    if (key == g_logged_owning) {
        g_settle_ms = 0;
        return;
    }
    if (g_settle_ms == 0 || key != g_settle_key) {
        g_settle_key = key;
        g_settle_ms = now != 0 ? now : 1;
        return;
    }
    if (now - g_settle_ms < SETTLE_MS) {
        return;
    }
    g_settle_ms = 0;
    g_logged_owning = key;
    const uint64_t sent = __atomic_load_n(&g_counters.sent, __ATOMIC_RELAXED);
    const uint64_t refused = __atomic_load_n(&g_counters.refused, __ATOMIC_RELAXED);
    const uint64_t dropped = __atomic_load_n(&g_counters.dropped, __ATOMIC_RELAXED);
    const uint64_t gated = __atomic_load_n(&g_counters.gate_dropped, __ATOMIC_RELAXED);
    log::line l;
    if (key != 0) {
        l.s("main menu input: the diorama's (the vanilla list and panel get no pad)");
        g_mark_sent = sent;
        g_mark_refused = refused;
        g_mark_dropped = dropped;
        g_mark_gated = gated;
    } else {
        l.s("main menu input: stock (").s(why_text(v.why)).s("), ").u(sent - g_mark_sent).s(" commands sent, ")
            .u(refused - g_mark_refused).s(" refused, ").u(dropped - g_mark_dropped).s(" dropped, ")
            .u(gated - g_mark_gated).s(" read while stock");
    }
    log::post(log::INFO, l);
}

}  // namespace

// ---- the rules ----
uint32_t ing_gate(const ing_in& in)
{
    if (in.rows_armed == 0) {
        return WHY_ROWS;
    }
    if (in.option_on == 0) {
        return WHY_OPTION;
    }
    if (in.coop_on == 0) {
        return WHY_COOP;
    }
    if (in.menu == 0) {
        return WHY_MENU;
    }
    if (in.focus == OURS_NONE) {
        return WHY_FOCUS;
    }
    if (in.drawing == 0) {
        return WHY_DRAWING;
    }
    return in.pad_live == 0 ? WHY_PAD : 0u;
}

uint32_t hand_gate(const hand_in& in)
{
    if (in.rows_armed == 0) {
        return WHY_ROWS;
    }
    if (in.owner == OURS_HUD_PARTY) {
        return in.coop_on != 0 ? 0u : WHY_COOP;   // the HUD's own hide, not the main menu option
    }
    if (in.option_on == 0) {
        return WHY_OPTION;
    }
    if (in.coop_on == 0) {
        return WHY_COOP;
    }
    return in.owner == OURS_NONE ? WHY_FOCUS : 0u;
}

uint32_t commands_of(const pad_in& in, hold_state& h, uint64_t now, uint8_t out[3])
{
    const auto act = [](uint32_t mask, uint32_t a) { return (mask & (1u << a)) != 0; };
    const auto pad = [](uint32_t mask, uint32_t control) { return (mask & (1u << (control - 1u))) != 0; };
    constexpr uint32_t VERTICAL = DIR_UP | DIR_DOWN;
    constexpr uint32_t HORIZONTAL = DIR_LEFT | DIR_RIGHT;
    // Stick, MOVE_* (one axis: the held one, else vertical) and arrows: a step on the press, then the repeat.
    uint32_t stick = (pad(in.pad_held, ILC_PAD_LS_UP) || act(in.act_held, ILC_ACTION_MOVE_UP) ? DIR_UP : 0u) |
                     (pad(in.pad_held, ILC_PAD_LS_DOWN) || act(in.act_held, ILC_ACTION_MOVE_DOWN) ? DIR_DOWN : 0u) |
                     (pad(in.pad_held, ILC_PAD_LS_LEFT) || act(in.act_held, ILC_ACTION_MOVE_LEFT) ? DIR_LEFT : 0u) |
                     (pad(in.pad_held, ILC_PAD_LS_RIGHT) || act(in.act_held, ILC_ACTION_MOVE_RIGHT) ? DIR_RIGHT : 0u);
    if ((stick & VERTICAL) != 0 && (stick & HORIZONTAL) != 0) {
        stick &= (h.held & HORIZONTAL) != 0 && (h.held & VERTICAL) == 0 ? HORIZONTAL : VERTICAL;
    }
    const uint32_t held = stick | in.keys_held;
    const uint32_t fresh_steps = held & ~h.held;
    uint32_t repeat_steps = 0;
    if (held == 0) {
        h.next_ms = 0;
    } else if (held != h.held) {
        h.next_ms = now + REPEAT_FIRST_MS;
    } else if (h.next_ms != 0 && now >= h.next_ms) {
        repeat_steps = held;
        h.next_ms = now + REPEAT_NEXT_MS;
    }
    h.held = held;
    const auto menu_dirs = [&](uint32_t mask) {
        return (act(mask, ILC_ACTION_MENU_UP) ? DIR_UP : 0u) | (act(mask, ILC_ACTION_MENU_DOWN) ? DIR_DOWN : 0u) |
               (act(mask, ILC_ACTION_MENU_LEFT) ? DIR_LEFT : 0u) | (act(mask, ILC_ACTION_MENU_RIGHT) ? DIR_RIGHT : 0u);
    };
    const uint32_t pressed = fresh_steps | menu_dirs(in.act_pressed);
    const uint32_t steps = pressed | repeat_steps | menu_dirs(in.act_repeated);
    const uint32_t down = held | (act(in.act_held, ILC_ACTION_MENU_UP) ? DIR_UP : 0u) |
                          (act(in.act_held, ILC_ACTION_MENU_DOWN) ? DIR_DOWN : 0u);
    const auto tag = [&](uint8_t cmd, uint32_t dir) {
        return static_cast<uint8_t>((pressed & dir) != 0 ? cmd : cmd | CMD_REPEAT);
    };
    uint32_t n = 0;
    const bool up = (steps & DIR_UP) != 0 && (down & DIR_DOWN) == 0 && (steps & DIR_DOWN) == 0;
    const bool dn = (steps & DIR_DOWN) != 0 && (down & DIR_UP) == 0 && (steps & DIR_UP) == 0;
    if (up || dn) {
        out[n++] = up ? tag(CMD_UP, DIR_UP) : tag(CMD_DOWN, DIR_DOWN);
    }
    const bool left = (steps & DIR_LEFT) != 0 && (steps & DIR_RIGHT) == 0;
    const bool right = (steps & DIR_RIGHT) != 0 && (steps & DIR_LEFT) == 0;
    if (left || right) {
        out[n++] = left ? tag(CMD_LEFT, DIR_LEFT) : tag(CMD_RIGHT, DIR_RIGHT);
    }
    if (act(in.act_pressed, ILC_ACTION_CONFIRM)) {
        out[n++] = CMD_CONFIRM;
    } else if (act(in.act_pressed, ILC_ACTION_CANCEL)) {
        out[n++] = CMD_BACK;
    } else if (act(in.act_pressed, ILC_ACTION_PARTY)) {
        out[n++] = CMD_CLOSE;
    } else if (act(in.act_pressed, ILC_ACTION_BATTLE_MENU) || pad(in.pad_pressed, ILC_PAD_X)) {
        out[n++] = CMD_REMOVE;
    }
    return n;
}

bool push(queue& q, uint8_t cmd, uint64_t now)
{
    if (cmd == CMD_NONE || q.n >= QUEUE) {
        return false;
    }
    const uint32_t at = (q.head + q.n) % QUEUE;
    q.cmd[at] = cmd;
    q.at[at] = now != 0 ? now : 1;
    ++q.n;
    return true;
}

uint32_t expire(queue& q, uint64_t now)
{
    uint32_t gone = 0;
    while (q.n != 0) {
        const uint8_t cmd = q.cmd[q.head] & CMD_MASK;
        const uint64_t age = cmd == CMD_CONFIRM || cmd == CMD_BACK ? CONFIRM_AGE_MS : QUEUE_AGE_MS;
        if (fresh(q.at[q.head], now, age)) {
            break;
        }
        pop(q);
        ++gone;
    }
    return gone;
}

void restamp(queue& q, uint64_t now)
{
    for (uint32_t k = 0; k < q.n; ++k) {
        const uint32_t at = (q.head + k) % QUEUE;
        const uint8_t cmd = q.cmd[at] & CMD_MASK;
        if (cmd >= CMD_UP && cmd <= CMD_RIGHT) {
            q.at[at] = now != 0 ? now : 1;
        }
    }
}

uint8_t front(const queue& q)
{
    return q.n != 0 ? q.cmd[q.head] : static_cast<uint8_t>(CMD_NONE);
}

void pop(queue& q)
{
    if (q.n != 0) {
        q.head = static_cast<uint8_t>((q.head + 1) % QUEUE);
        --q.n;
    }
}

void boxes_of(const diorama::party_record* p, boxes* out)
{
    *out = boxes{};
    for (uint32_t k = 0; k < BOXES; ++k) {
        out->member[k] = NO_MEMBER;
        out->slot[k] = 0xFF;
    }
    if (p == nullptr) {
        return;
    }
    out->drawn = 1;
    const uint32_t actives = p->active_count < diorama::ACTIVE_MAX ? p->active_count : diorama::ACTIVE_MAX;
    for (uint32_t k = 0; k < actives; ++k) {
        out->member[k] = p->active[k].m.member;
        out->slot[k] = p->active[k].m.slot;
    }
    const uint32_t reserves = p->reserve_count < diorama::RESERVE_MAX ? p->reserve_count : diorama::RESERVE_MAX;
    for (uint32_t k = 0; k < reserves; ++k) {
        out->member[diorama::ACTIVE_MAX + k] = p->reserve[k].member;
        out->slot[diorama::ACTIVE_MAX + k] = p->reserve[k].slot;
    }
}

uint8_t page_of(const view& v)
{
    if (v.focus == OURS_LIST && v.list_state == 0 && (v.framed_state & nf::FRAMED_IDLE) != 0) {
        return PAGE_TOP;
    }
    if (v.focus != OURS_PANEL || v.panel_ok == 0 || v.panel_mode != 2) {
        return PAGE_BUSY;
    }
    if (v.list_state == 4 && (v.list_flags & nf::LIST_PICKING) != 0 && v.panel_pick != 0) {
        return PAGE_PICK;
    }
    if (v.list_state == 0 && v.panel_pick == 0 && v.panel_party != 0) {
        return PAGE_PARTY;
    }
    return PAGE_BUSY;
}

int32_t row_of(const view& v, uint16_t member)
{
    if (member == NO_MEMBER) {
        return -1;
    }
    for (uint32_t k = 0; k < ROWS; ++k) {
        if (v.member[k] >= 0 && static_cast<uint16_t>(v.member[k]) == member) {
            return static_cast<int32_t>(k);
        }
    }
    return -1;
}

int32_t toggle_row(const view& v, uint16_t member)
{
    const int32_t row = row_of(v, member);
    if (row < 0 || v.rows_ok == 0 || v.row_window[row] == 0 || v.row_index[row] != row) {
        return -1;
    }
    return row;
}

bool eligible(const view& v, uint32_t row, uint16_t text_id)
{
    if (row >= ROWS || v.member[row] < 0) {
        return false;
    }
    if ((text_id != nf::TEXT_LICENSES && text_id != nf::TEXT_EQUIP) || v.eligible_any != 0) {
        return true;
    }
    return v.member[row] <= nf::MEMBER_LAST_MAIN && (v.info_flags[row] & nf::INFO_GUEST) == 0;
}

uint32_t player_commands(uint64_t now, uint8_t out[3])
{
    return poll(now, out, true);
}

bool player_connected(uint64_t now)
{
    input::keyboard_api* const k = input::live_keyboard();
    return pad_live(now) || (k != nullptr && k->focused());
}

bool seat_live(uint32_t frame_flags, uint32_t action_flags)
{
    return (frame_flags & ILC_FRAMEF_CONNECTED) != 0 || (action_flags & (ILC_ACTF_PAD | ILC_ACTF_KBM)) != 0;
}

namespace {

bool in_party(const view& v, uint32_t row)
{
    return row < ROWS && (v.row_flags[row] & nf::ROW_IN_PARTY) != 0;
}

// The close check counts every active, or (stock) only the non-guests.
bool counted(const view& v, uint32_t row)
{
    return v.close_stock == 0 || (v.info_flags[row] & nf::INFO_GUEST) == 0;
}

uint32_t counted_actives(const view& v)
{
    uint32_t n = 0;
    for (uint32_t k = 0; k < ROWS; ++k) {
        if (v.member[k] >= 0 && in_party(v, k) && counted(v, k)) {
            ++n;
        }
    }
    return n;
}

}  // namespace

bool toggle_refused(const view& v, uint32_t row)
{
    if (row >= ROWS || v.member[row] < 0) {
        return true;
    }
    if (v.toggle_guests != 0 && (v.info_flags[row] & nf::INFO_GUEST) != 0) {
        return true;
    }
    if ((v.locks & nf::LOCK_PARTY) != 0 ||
        ((v.locks & nf::LOCK_FIXED) != 0 && (v.row_flags[row] & nf::ROW_FIXED) != 0)) {
        return true;
    }
    return (v.info_flags[row] & nf::INFO_TARGETED) != 0;
}

bool join_fits(const view& v, uint32_t row)
{
    if (row >= ROWS || v.member[row] < 0) {
        return false;
    }
    const uint32_t most = v.close_stock != 0 ? 3u : diorama::ACTIVE_MAX;
    return !counted(v, row) || counted_actives(v) < most;
}

bool toggle_ok(const view& v, uint32_t row)
{
    return !toggle_refused(v, row) && (in_party(v, row) || join_fits(v, row));
}

uint8_t swap_order_of(const view& v, uint16_t a, uint16_t b, swap_order* out)
{
    *out = swap_order{};
    out->first = NO_MEMBER;
    out->second = NO_MEMBER;
    const auto result = [out](uint8_t why) {
        out->why = why;
        return why;
    };
    if (a == NO_MEMBER || b == NO_MEMBER || a == b || row_of(v, a) < 0 || row_of(v, b) < 0) {
        return result(SW_EMPTY);
    }
    const int32_t ra = toggle_row(v, a);
    const int32_t rb = toggle_row(v, b);
    if (ra < 0 || rb < 0) {
        return result(SW_ROW);
    }
    const uint32_t ua = static_cast<uint32_t>(ra);
    const uint32_t ub = static_cast<uint32_t>(rb);
    if (in_party(v, ua) == in_party(v, ub)) {
        return result(SW_SAME_SIDE);
    }
    if (toggle_refused(v, ua) || toggle_refused(v, ub)) {
        return result(SW_REFUSED);
    }
    const bool a_leaves = in_party(v, ua);
    const uint32_t leave = a_leaves ? ua : ub;
    const uint32_t join = a_leaves ? ub : ua;
    const uint16_t leaving = a_leaves ? a : b;
    const uint16_t joining = a_leaves ? b : a;
    if (join_fits(v, join)) {
        out->first = joining;
        out->second = leaving;
        return result(SW_OK);
    }
    view after = v;
    after.row_flags[leave] &= ~nf::ROW_IN_PARTY;
    if (counted_actives(after) == 0 || !join_fits(after, join)) {
        return result(SW_LIMIT);
    }
    out->first = leaving;
    out->second = joining;
    return result(SW_OK);
}

// The list's close-time check, as stock does it (or a looser bound when another mod owns it): unreadable rows let the
// game decide.
bool close_ok(const view& v)
{
    if (v.rows_ok == 0) {
        return true;
    }
    uint32_t actives = 0;
    bool all_held = true;
    for (uint32_t k = 0; k < ROWS; ++k) {
        if (v.member[k] < 0 || (v.row_flags[k] & nf::ROW_IN_PARTY) == 0) {
            continue;
        }
        if (v.close_stock != 0 && (v.info_flags[k] & nf::INFO_GUEST) != 0) {
            continue;
        }
        ++actives;
        all_held = all_held && (v.row_flags[k] & nf::ROW_HELD_BACK) != 0;
    }
    const uint32_t most = v.close_stock != 0 ? 3u : diorama::ACTIVE_MAX;
    return actives != 0 && actives <= most && !all_held;
}

namespace {

bool active_box(uint32_t k) { return k < diorama::ACTIVE_MAX; }

bool shown(const boxes& b, uint32_t k)
{
    return k < BOXES && b.member[k] != NO_MEMBER && b.slot[k] != 0xFF;
}

int32_t box_of(const boxes& b, uint16_t member)
{
    for (uint32_t k = 0; k < BOXES && member != NO_MEMBER; ++k) {
        if (shown(b, k) && b.member[k] == member) {
            return static_cast<int32_t>(k);
        }
    }
    return -1;
}

// 1 drawn as an active cluster, 0 as a reserve card, -1 not drawn.
int32_t drawn_active(const boxes& b, uint16_t member)
{
    const int32_t k = box_of(b, member);
    return k < 0 ? -1 : (active_box(static_cast<uint32_t>(k)) ? 1 : 0);
}

uint8_t first_box(const boxes& b, const view* v, uint16_t text_id)
{
    for (uint32_t k = 0; k < BOXES; ++k) {
        if (!shown(b, k)) {
            continue;
        }
        const int32_t row = v != nullptr ? row_of(*v, b.member[k]) : 0;
        if (v == nullptr || (row >= 0 && eligible(*v, static_cast<uint32_t>(row), text_id))) {
            return static_cast<uint8_t>(k);
        }
    }
    return 0xFF;
}

// Left and Right: the clusters left to right, then the reserve cards top to bottom, wrapping on a fresh press only.
uint8_t step_box(const boxes& b, uint8_t from, int32_t dir, bool wrap)
{
    for (uint32_t k = 1; k <= BOXES; ++k) {
        const int32_t raw = static_cast<int32_t>(from) + dir * static_cast<int32_t>(k);
        if (!wrap && (raw < 0 || raw >= static_cast<int32_t>(BOXES))) {
            return from;
        }
        const uint32_t at = static_cast<uint32_t>(raw + static_cast<int32_t>(BOXES) * 2) % BOXES;
        if (shown(b, at)) {
            return static_cast<uint8_t>(at);
        }
    }
    return from;
}

// Up and Down: the reserve column sits above and right of the cluster row. Up from the row enters the column (the
// card last visited, else the bottom one); Down off the column's bottom returns to the row (the cluster last visited,
// else the rightmost).
uint8_t column_box(const driver& d, const boxes& b, uint8_t from, bool up)
{
    if (active_box(from)) {
        if (!up) {
            return from;
        }
        const int32_t back = box_of(b, d.last_reserve);
        if (back >= 0 && !active_box(static_cast<uint32_t>(back))) {
            return static_cast<uint8_t>(back);
        }
        for (uint32_t k = BOXES; k-- > diorama::ACTIVE_MAX;) {
            if (shown(b, k)) {
                return static_cast<uint8_t>(k);
            }
        }
        return from;
    }
    if (up) {
        for (uint32_t k = from; k-- > diorama::ACTIVE_MAX;) {
            if (shown(b, k)) {
                return static_cast<uint8_t>(k);
            }
        }
        return from;
    }
    for (uint32_t k = from + 1u; k < BOXES; ++k) {
        if (shown(b, k)) {
            return static_cast<uint8_t>(k);
        }
    }
    const int32_t back = box_of(b, d.last_active);
    if (back >= 0 && active_box(static_cast<uint32_t>(back))) {
        return static_cast<uint8_t>(back);
    }
    for (uint32_t k = diorama::ACTIVE_MAX; k-- > 0;) {
        if (shown(b, k)) {
            return static_cast<uint8_t>(k);
        }
    }
    return from;
}

void add(plan* p, uint8_t id, uint64_t a, uint64_t b = 0, uint64_t c = 0, uint8_t flags = 0)
{
    if (p->n < PLAN_CALLS) {
        call& k = p->calls[p->n++];
        k = call{};
        k.id = id;
        k.flags = flags;
        k.a = a;
        k.b = b;
        k.c = c;
    }
}

void set_box(driver& d, const boxes& b, uint8_t box)
{
    d.box = box < BOXES ? box : 0;
    d.box_member = box < BOXES ? b.member[box] : NO_MEMBER;
    if (box < BOXES && b.member[box] != NO_MEMBER) {
        (active_box(box) ? d.last_active : d.last_reserve) = b.member[box];
    }
}

bool move_box(driver& d, const boxes& b, uint8_t cmd, bool repeat)
{
    const uint8_t from = shown(b, d.box) ? d.box : first_box(b, nullptr, 0);
    if (from >= BOXES) {
        return false;
    }
    uint8_t to = from;
    if (cmd == CMD_LEFT || cmd == CMD_RIGHT) {
        to = step_box(b, from, cmd == CMD_LEFT ? -1 : 1, !repeat);
    } else if (cmd == CMD_UP || cmd == CMD_DOWN) {
        to = column_box(d, b, from, cmd == CMD_UP);
    }
    set_box(d, b, to);
    return to != from;
}

void reset(driver& d, uint64_t list)
{
    d = driver{};
    d.list = list;
    d.page = PAGE_BUSY;
    d.box_member = NO_MEMBER;
    d.mark = NO_MEMBER;
    d.swap_first = NO_MEMBER;
    d.swap_second = NO_MEMBER;
    d.last_active = NO_MEMBER;
    d.last_reserve = NO_MEMBER;
    d.held = NO_MEMBER;
}

void end_swap(driver& d)
{
    d.swapping = SWAP_NONE;
    d.first_was_in = 0;
    d.swap_ms = 0;
    d.swap_first = NO_MEMBER;
    d.swap_second = NO_MEMBER;
}

uint8_t done(plan* p) { p->result = RES_DONE; return RES_DONE; }
uint8_t wait(plan* p) { p->result = RES_WAIT; p->n = 0; return RES_WAIT; }
uint8_t drop(plan* p, uint8_t why) { p->result = RES_DROP; p->why = why; p->n = 0; return RES_DROP; }
uint8_t buzz(plan* p, uint8_t why)
{
    p->n = 0;
    add(p, CALL_SOUND, nf::SOUND_REFUSED);
    p->why = why;
    p->result = RES_DONE;
    return RES_DONE;
}

void confirm(plan* p, const view& v, uint32_t index)
{
    add(p, CALL_NOTIFY, v.list, nf::EV_CONFIRM, index, CF_STOP_IF_REFUSED);
    add(p, CALL_SOUND, nf::SOUND_CONFIRM);
    if (v.refused_sound >= 0) {
        add(p, CALL_SOUND, static_cast<uint64_t>(v.refused_sound), 0, 0, CF_IF_REFUSED);
    }
}

void member_moves(driver& d, const boxes& b, uint8_t cmd, bool repeat, plan* p)
{
    if (move_box(d, b, cmd, repeat)) {
        add(p, CALL_SOUND, nf::SOUND_CURSOR);
    }
}

// The Party page's A: mark a member, A on it again unmarks, A on another swaps the two. True (nothing planned) while
// the cards still lag the rows.
bool party_confirm(driver& d, const view& v, const boxes& b, uint16_t member, plan* p)
{
    if (member == NO_MEMBER || row_of(v, member) < 0) {
        drop(p, DROP_EMPTY);
        return false;
    }
    const int32_t row = toggle_row(v, member);
    if (row < 0) {
        drop(p, DROP_ROW);
        return false;
    }
    if (d.mark == NO_MEMBER) {
        if (toggle_refused(v, static_cast<uint32_t>(row))) {
            buzz(p, DROP_REFUSED);
            return false;
        }
        if (drawn_active(b, member) != (in_party(v, static_cast<uint32_t>(row)) ? 1 : 0)) {
            drop(p, DROP_ROW);   // the cards lag a toggle just made: this A is dropped, never turned into a mark
            return false;
        }
        if (!in_party(v, static_cast<uint32_t>(row)) && join_fits(v, static_cast<uint32_t>(row))) {
            add(p, CALL_TOGGLE, v.panel, v.row_window[row]);
            done(p);
            return false;
        }
        d.mark = member;
        add(p, CALL_SOUND, nf::SOUND_CONFIRM);
        done(p);
        return false;
    }
    if (d.mark == member) {
        d.mark = NO_MEMBER;
        add(p, CALL_SOUND, nf::SOUND_BACK);
        done(p);
        return false;
    }
    const int32_t marked = toggle_row(v, d.mark);
    if (marked < 0) {
        d.mark = NO_MEMBER;
        drop(p, DROP_ROW);
        return false;
    }
    // The cards follow the rows one party sample late after a toggle: act once both are drawn where the rows put them.
    if (drawn_active(b, d.mark) != (in_party(v, static_cast<uint32_t>(marked)) ? 1 : 0) ||
        drawn_active(b, member) != (in_party(v, static_cast<uint32_t>(row)) ? 1 : 0)) {
        wait(p);
        return true;
    }
    swap_order o;
    const uint8_t why = swap_order_of(v, d.mark, member, &o);
    if (why == SW_EMPTY || why == SW_ROW) {
        drop(p, why == SW_EMPTY ? DROP_EMPTY : DROP_ROW);
        return false;
    }
    if (why != SW_OK) {
        buzz(p, DROP_REFUSED);
        return false;
    }
    const uint32_t first = static_cast<uint32_t>(toggle_row(v, o.first));
    add(p, CALL_TOGGLE, v.panel, v.row_window[first]);
    d.swapping = SWAP_SECOND;
    d.swap_first = o.first;
    d.swap_second = o.second;
    d.first_was_in = in_party(v, first) ? 1 : 0;
    d.swap_ms = 0;
    d.mark = NO_MEMBER;
    done(p);
    return false;
}

// The Party page's X: the active member under the cursor goes to the reserve; never the last counted one.
void party_remove(driver& d, const view& v, const boxes& b, uint16_t member, plan* p)
{
    if (v.panel_pending != 0) {
        wait(p);
        return;
    }
    const int32_t row = member != NO_MEMBER && active_box(d.box) ? toggle_row(v, member) : -1;
    if (row < 0) {
        buzz(p, DROP_EMPTY);
        return;
    }
    const uint32_t r = static_cast<uint32_t>(row);
    view after = v;
    after.row_flags[r] &= ~nf::ROW_IN_PARTY;
    if (d.mark != NO_MEMBER || !in_party(v, r) || drawn_active(b, member) != 1 || toggle_refused(v, r) ||
        (counted(v, r) && counted_actives(v) <= 1) || !close_ok(after)) {
        buzz(p, DROP_REFUSED);
        return;
    }
    d.mark = NO_MEMBER;
    add(p, CALL_TOGGLE, v.panel, v.row_window[r]);
    done(p);
}

// The swap's clock, running only while the Party page is ready: true until SWAP_WAIT_MS of it have passed.
bool within_wait(driver& d, uint64_t now)
{
    if (d.swap_ms == 0) {
        d.swap_ms = now != 0 ? now : 1;
    }
    return fresh(d.swap_ms, now, SWAP_WAIT_MS);
}

// A swap that cannot finish: the first member toggles back, so the party is as it was before the first A.
void swap_back(driver& d, const view& v, int32_t first, uint64_t now, plan* p)
{
    if (first >= 0 && (in_party(v, static_cast<uint32_t>(first)) ? 1 : 0) == d.first_was_in) {
        end_swap(d);
        drop(p, DROP_SWAP);
        return;
    }
    if (first >= 0 && toggle_ok(v, static_cast<uint32_t>(first))) {
        add(p, CALL_TOGGLE, v.panel, v.row_window[first]);
        add(p, CALL_SOUND, nf::SOUND_REFUSED);
        p->why = DROP_REFUSED;
        end_swap(d);
        done(p);
        return;
    }
    if (within_wait(d, now)) {
        wait(p);
        return;
    }
    end_swap(d);
    buzz(p, DROP_SWAP);
}

void swap_step(driver& d, const view& v, uint64_t now, plan* p)
{
    if (v.deliver == 0 || page_of(v) != PAGE_PARTY || v.panel_pending != 0) {
        d.swap_ms = 0;
        wait(p);
        return;
    }
    const int32_t first = toggle_row(v, d.swap_first);
    if (d.swapping == SWAP_SECOND) {
        const int32_t second = toggle_row(v, d.swap_second);
        if (first < 0) {
            if (within_wait(d, now)) {
                wait(p);
            } else {
                end_swap(d);
                buzz(p, DROP_ROW);
            }
            return;
        }
        // 0x284C90 flips row +0xFC bit 3 before it returns: unflipped with nothing pending, the game refused it.
        if ((in_party(v, static_cast<uint32_t>(first)) ? 1 : 0) == d.first_was_in) {
            end_swap(d);
            drop(p, DROP_SWAP);
            return;
        }
        if (second >= 0 && toggle_ok(v, static_cast<uint32_t>(second))) {
            add(p, CALL_TOGGLE, v.panel, v.row_window[second]);
            end_swap(d);
            done(p);
            return;
        }
        d.swapping = SWAP_UNDO;
        d.swap_ms = 0;
    }
    swap_back(d, v, first, now, p);
}

}  // namespace

void sync(driver& d, const view& v, const boxes& b)
{
    const uint8_t p = page_of(v);
    if (v.list != d.list) {
        reset(d, v.list);
        set_box(d, b, first_box(b, nullptr, 0));
    }
    const uint16_t first = v.count != 0 ? v.text_id[0] : 0;
    if (d.count != v.count || d.first_text != first) {
        d.count = static_cast<uint8_t>(v.count);
        d.first_text = first;
        d.top = v.framed_cursor < v.count ? static_cast<uint8_t>(v.framed_cursor) : 0;
    }
    if (p != PAGE_BUSY && p != d.page) {
        if (p == PAGE_PICK || p == PAGE_PARTY) {
            const int16_t c = v.panel_cursor;
            const int32_t info = c >= 0 && c < static_cast<int16_t>(ROWS) && v.member[c] >= 0 ? v.row_index[c] : -1;
            const uint16_t m = info >= 0 && info < static_cast<int32_t>(ROWS) && v.member[info] >= 0
                                   ? static_cast<uint16_t>(v.member[info]) : NO_MEMBER;
            const int32_t box = box_of(b, m);
            set_box(d, b, box >= 0 ? static_cast<uint8_t>(box) : first_box(b, nullptr, 0));
        }
        if (p != PAGE_TOP || d.page != PAGE_TOP) {
            d.sub = SUB_NONE;
        }
        d.mark = NO_MEMBER;
        d.held = NO_MEMBER;
        if (d.swapping == SWAP_SECOND) {
            d.swapping = SWAP_UNDO;
        }
        d.swap_ms = 0;
        d.page = p;
    }
    if (d.mark != NO_MEMBER && v.rows_ok != 0 && row_of(v, d.mark) < 0) {
        d.mark = NO_MEMBER;
    }
    if (d.box_member != NO_MEMBER && (d.box >= BOXES || b.member[d.box] != d.box_member)) {
        const int32_t box = box_of(b, d.box_member);
        if (box >= 0) {
            set_box(d, b, static_cast<uint8_t>(box));
        }
    }
    if (!shown(b, d.box)) {
        const uint8_t any = first_box(b, nullptr, 0);
        if (any < BOXES) {
            set_box(d, b, any);
        }
    }
    if (v.count != 0 && d.top >= v.count) {
        d.top = static_cast<uint8_t>(v.count - 1);
    }
}

void paused(driver& d)
{
    // Stock input owns the Party page meanwhile: its Left/Right may move either member, so no second toggle follows.
    if (d.swapping == SWAP_SECOND) {
        d.swapping = SWAP_UNDO;
    }
    d.swap_ms = 0;
    d.held = NO_MEMBER;
}

void plan_pending(driver& d, const view& v, const boxes& b, uint64_t now, plan* out)
{
    *out = plan{};
    plan* p = out;
    if (d.swapping != SWAP_NONE) {
        swap_step(d, v, now, p);
        return;
    }
    if (d.held == NO_MEMBER) {
        wait(p);
        return;
    }
    if (!fresh(d.held_ms, now, CARDS_WAIT_MS)) {
        d.held = NO_MEMBER;
        buzz(p, DROP_REFUSED);
        return;
    }
    if (v.deliver == 0 || page_of(v) != PAGE_PARTY || v.panel_pending != 0) {
        wait(p);
        return;
    }
    const uint16_t member = d.held;
    if (party_confirm(d, v, b, member, p)) {
        return;
    }
    d.held = NO_MEMBER;
}

void plan_command(driver& d, const view& v, const boxes& b, uint8_t tagged, uint64_t now, plan* out)
{
    *out = plan{};
    plan* p = out;
    const bool repeat = (tagged & CMD_REPEAT) != 0;
    const uint8_t cmd = tagged & CMD_MASK;
    const uint8_t page = page_of(v);
    if (v.deliver == 0 || page == PAGE_BUSY) {
        wait(p);
        return;
    }
    const uint16_t member = d.box < BOXES ? b.member[d.box] : NO_MEMBER;
    const int32_t row = row_of(v, member);
    if (page == PAGE_TOP && d.sub == SUB_LICENSES) {
        if (cmd == CMD_CONFIRM) {
            if (member == NO_MEMBER || row < 0) {
                buzz(p, DROP_EMPTY);
                return;
            }
            if (!eligible(v, static_cast<uint32_t>(row), nf::TEXT_LICENSES)) {
                buzz(p, DROP_INELIGIBLE);
                return;
            }
            add(p, CALL_MEMORY, static_cast<uint64_t>(nf::MEMORY_MENU), static_cast<uint64_t>(nf::MEMORY_MEMBER),
                static_cast<uint64_t>(row));
            confirm(p, v, d.top);
            d.sub = SUB_NONE;
        } else if (cmd == CMD_BACK || cmd == CMD_CLOSE) {
            d.sub = SUB_NONE;
            add(p, CALL_SOUND, nf::SOUND_BACK);
        } else {
            member_moves(d, b, cmd, repeat, p);
        }
        done(p);
        return;
    }
    if (page == PAGE_TOP) {
        if (cmd == CMD_UP || cmd == CMD_DOWN) {
            if (v.count == 0) {
                drop(p, DROP_EMPTY);
                return;
            }
            const bool at_end = cmd == CMD_UP ? d.top == 0 : d.top + 1u >= v.count;
            if (repeat && at_end) {
                done(p);
                return;
            }
            d.top = static_cast<uint8_t>((d.top + (cmd == CMD_UP ? v.count - 1 : 1)) % v.count);
            add(p, CALL_NOTIFY, v.list, nf::EV_MOVE, d.top);
            add(p, CALL_SOUND, nf::SOUND_CURSOR);
        } else if (cmd == CMD_CONFIRM) {
            if (d.top >= v.count) {
                buzz(p, DROP_EMPTY);
                return;
            }
            const uint16_t text = v.text_id[d.top];
            if (text == nf::TEXT_LICENSES) {
                if (v.rows_ok == 0) {
                    drop(p, DROP_NO_ROWS);
                    return;
                }
                const uint8_t first = first_box(b, &v, nf::TEXT_LICENSES);
                if (first >= BOXES) {
                    buzz(p, DROP_INELIGIBLE);
                    return;
                }
                if (row < 0 || !eligible(v, static_cast<uint32_t>(row), nf::TEXT_LICENSES)) {
                    set_box(d, b, first);
                }
                d.sub = SUB_LICENSES;
                add(p, CALL_SOUND, nf::SOUND_CONFIRM);
            } else {
                d.pick_text = text;
                confirm(p, v, d.top);
            }
        } else if (cmd == CMD_BACK || cmd == CMD_CLOSE) {
            d.pick_text = 0;
            // The close itself plays the game's sound (0x28254B); a refusal buzzes once.
            if (!close_ok(v) && !fresh(d.close_refused_ms, now, CLOSE_AGAIN_MS)) {
                d.close_refused_ms = now != 0 ? now : 1;
                buzz(p, DROP_PARTY);
                return;
            }
            d.close_refused_ms = 0;
            add(p, CALL_NOTIFY, v.list, nf::EV_BACK, 0);
        }
        done(p);
        return;
    }
    const bool direction = cmd >= CMD_UP && cmd <= CMD_RIGHT;
    if (page == PAGE_PARTY && (d.swapping != SWAP_NONE || d.held != NO_MEMBER) && !direction) {
        wait(p);
        return;
    }
    if (page == PAGE_PARTY && cmd == CMD_BACK && d.mark != NO_MEMBER) {
        d.mark = NO_MEMBER;
        add(p, CALL_SOUND, nf::SOUND_BACK);
        done(p);
        return;
    }
    if (cmd == CMD_REMOVE) {
        if (page == PAGE_PARTY) {
            party_remove(d, v, b, member, p);
        } else {
            done(p);
        }
        return;
    }
    // The member pick and the Party page: the panel takes nothing while a toggle slide runs.
    if ((cmd == CMD_CONFIRM || cmd == CMD_BACK) && v.panel_pending != 0) {
        wait(p);
        return;
    }
    if (cmd == CMD_CLOSE) {
        done(p);
        return;
    }
    if (cmd == CMD_BACK) {
        add(p, CALL_SOUND, nf::SOUND_BACK);
        add(p, CALL_PANEL_MODE, static_cast<uint64_t>(nf::PANEL_LEFT), static_cast<uint64_t>(-1));
        done(p);
        return;
    }
    if (cmd != CMD_CONFIRM) {
        member_moves(d, b, cmd, repeat, p);
        done(p);
        return;
    }
    if (page == PAGE_PARTY) {
        if (party_confirm(d, v, b, member, p)) {
            d.held = member;
            d.held_ms = now != 0 ? now : 1;
            done(p);
        }
        return;
    }
    if (member == NO_MEMBER || row < 0) {
        buzz(p, DROP_EMPTY);
        return;
    }
    if (v.rows_ok == 0) {
        drop(p, DROP_NO_ROWS);
        return;
    }
    const uint16_t text = v.chosen_text != 0 ? v.chosen_text : d.pick_text;
    if (text == nf::TEXT_EQUIP && !eligible(v, static_cast<uint32_t>(row), nf::TEXT_EQUIP)) {
        buzz(p, DROP_INELIGIBLE);
        return;
    }
    add(p, CALL_PANEL_ROW, static_cast<uint64_t>(row));
    add(p, CALL_SOUND, nf::SOUND_CONFIRM);
    add(p, CALL_PANEL_MODE, static_cast<uint64_t>(nf::PANEL_CONFIRMED), static_cast<uint64_t>(-1));
    done(p);
}

// ---- module ----
void attach(uintptr_t image_base)
{
    g_base = image_base;
    const uint32_t a = static_cast<uint32_t>(ROW_ING);
    const uint32_t a2 = static_cast<uint32_t>(ROW_ING_B);
    const uint32_t h = static_cast<uint32_t>(ROW_HAND);
    const bool ok = patch::set_handler(a, ing_paused) && patch::set_handler(a2, ing_unpaused) &&
                    patch::set_handler(h, hand) && patch::set_site_armed(a, true) && patch::set_site_armed(a2, true) &&
                    patch::set_site_armed(h, true);
    if (!ok) {
        patch::set_site_armed(a, false);
        patch::set_site_armed(a2, false);
        patch::set_site_armed(h, false);
    }
}

bool armed()
{
    return rows_armed(ROW_ING) && rows_armed(ROW_ING_B) && rows_armed(ROW_HAND);
}

status_view status()
{
    status_view v = {};
    v.armed = armed() ? 1 : 0;
    const uint64_t now = patch::now_ms();
    const bool recent = fresh(__atomic_load_n(&g_decided_ms, __ATOMIC_ACQUIRE), now, LIVE_MS);
    v.why = recent ? __atomic_load_n(&g_why, __ATOMIC_ACQUIRE) : WHY_MENU;
    v.owning = recent && v.why == 0 ? 1 : 0;
    v.page = static_cast<uint8_t>(__atomic_load_n(&g_cursor, __ATOMIC_ACQUIRE) >> 16);
    return v;
}

bool cursor(uint64_t now_ms, cursor_view* out)
{
    if (!fresh(__atomic_load_n(&g_cursor_ms, __ATOMIC_ACQUIRE), now_ms, LIVE_MS) ||
        !fresh(__atomic_load_n(&g_decided_ms, __ATOMIC_ACQUIRE), now_ms, LIVE_MS) ||
        __atomic_load_n(&g_why, __ATOMIC_ACQUIRE) != 0) {
        return false;
    }
    const uint64_t packed = __atomic_load_n(&g_cursor, __ATOMIC_ACQUIRE);
    out->top = static_cast<uint8_t>(packed);
    out->focus = static_cast<uint8_t>(packed >> 8);
    out->page = static_cast<uint8_t>(packed >> 16);
    out->reserved = 0;
    out->member = static_cast<uint16_t>(packed >> 24);
    out->mark = static_cast<uint16_t>(packed >> 40);
    return true;
}

void step(uint64_t now)
{
    const uint32_t a = armed() ? 1u : 0u;
    if (a != g_logged_armed) {
        g_logged_armed = a;
        log::post(log::INFO, a != 0 ? "main menu input (IN-G, HN-1): armed"
                                    : "main menu input (IN-G, HN-1): not armed, the vanilla menu keeps its input and hand");
    }
    const uint64_t backs = __atomic_load_n(&g_counters.give_backs, __ATOMIC_RELAXED);
    if (backs != g_logged_give_backs) {
        g_logged_give_backs = backs;
        log::line l;
        l.s("main menu input: given back to stock (")
            .s(why_text(__atomic_load_n(&g_last_give_back, __ATOMIC_ACQUIRE))).s("), ").u(backs).s(" so far");
        log::post(log::WARNING, l);
    }
    const uint32_t stall = __atomic_load_n(&g_stall_seq, __ATOMIC_ACQUIRE);
    const stall_view s = g_stall;
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    if (stall != g_logged_stall && (stall & 1u) == 0 && __atomic_load_n(&g_stall_seq, __ATOMIC_ACQUIRE) == stall) {
        g_logged_stall = stall;
        log::line l;
        l.s("main menu input: no page to drive, the dispatcher runs: focus ").u(s.focus).s(" deliver ").u(s.deliver)
            .s(", list state ").u(s.list_state).s(" flags ").x(s.list_flags).s(" framed ").x(s.framed_state)
            .s(", panel mode ").u(s.panel_mode).s(" pick ").x(s.panel_pick).s(" party ").x(s.panel_party);
        log::post(log::INFO, l);
    }
    const uint32_t opened = __atomic_load_n(&g_pick_open_seq, __ATOMIC_ACQUIRE);
    if (opened != g_logged_pick_open) {
        g_logged_pick_open = opened;
        log::line l;
        l.s("main menu input: the member pick opened ").u(__atomic_load_n(&g_counters.pick_open_ms, __ATOMIC_RELAXED))
            .s(" ms after the re-confirm (").u(__atomic_load_n(&g_counters.passed, __ATOMIC_RELAXED))
            .s(" dispatcher frames let through so far)");
        log::post(log::INFO, l);
    }
    const uint32_t reopened = __atomic_load_n(&g_reopen_seq, __ATOMIC_ACQUIRE);
    if (reopened != g_logged_reopen) {
        g_logged_reopen = reopened;
        log::post(log::INFO, "main menu input: back from a member screen, the command is confirmed again (the pick reopens)");
    }
    const uint32_t removed = __atomic_load_n(&g_remove_seq, __ATOMIC_ACQUIRE);
    const remove_view r = g_remove;
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    if (removed != g_logged_remove && (removed & 1u) == 0 &&
        __atomic_load_n(&g_remove_seq, __ATOMIC_ACQUIRE) == removed) {
        g_logged_remove = removed;
        log::line l;
        l.s("main menu input: X on box ").u(r.box).s(" member ").u(r.member).s(": result ").u(r.result).s(" why ")
            .u(r.why).s(" calls ").u(r.calls).s("; row ").x(r.row_flags).s(" info ").x(r.info_flags).s(" locks ")
            .x(r.locks).s(", mark ").u(r.mark).s(", counted actives ").u(r.actives);
        log::post(log::INFO, l);
    }
    log_changes(now);
}

const counters* stats()
{
    return &g_counters;
}

// ---- host tests ----
void test_reset()
{
    volatile uint64_t* field = &g_counters.owned;
    for (uint32_t k = 0; k < sizeof(counters) / sizeof(uint64_t); ++k) {
        field[k] = 0;
    }
    g_force_armed = -1;
    g_force_coop = -1;
    g_force_drawing = -1;
    g_force_pad = -1;
    g_test_calls = nullptr;
    g_test_input_set = 0;
    g_test_input = pad_in{};
    g_hold = hold_state{};
    g_driver = driver{};
    g_queue = queue{};
    g_edges = edges::edge_cursor{};
    g_polled_ms = 0;
    g_seen_seq = 0;
    g_seen_run = 0;
    g_tick_ms = 0;
    g_owning_now = 0;
    g_stall_ms = 0;
    g_stall_noted = 0;
    g_reopen_tried = 0;
    g_reopen_seq = 0;
    g_expect_ms = 0;
    g_reconfirm_ms = 0;
    g_pick_open_seq = 0;
    g_logged_pick_open = 0;
    g_resync_top = 0;
    g_code_ms = 0;
    g_stall_seq = 0;
    g_stall = stall_view{};
    g_remove_seq = 0;
    g_remove = remove_view{};
    g_why = WHY_MENU;
    g_decided_ms = 0;
    g_cursor = 0;
    g_cursor_ms = 0;
    g_last_give_back = 0;
    g_logged_armed = 2;
    g_logged_owning = 0;
    g_logged_give_backs = 0;
    g_settle_ms = 0;
    g_settle_key = 0;
    g_mark_sent = 0;
    g_mark_refused = 0;
    g_mark_dropped = 0;
    g_mark_gated = 0;
    g_logged_stall = 0;
    g_logged_remove = 0;
    g_logged_reopen = 0;
}

void test_set_base(uintptr_t image_base) { g_base = image_base; }
void test_set_calls(const test_calls* c) { __atomic_store_n(&g_test_calls, c, __ATOMIC_RELEASE); }
void test_force_armed(int32_t s) { __atomic_store_n(&g_force_armed, s, __ATOMIC_RELEASE); }
void test_force_coop(int32_t s) { __atomic_store_n(&g_force_coop, s, __ATOMIC_RELEASE); }
void test_force_drawing(int32_t s) { __atomic_store_n(&g_force_drawing, s, __ATOMIC_RELEASE); }
void test_force_pad(int32_t s) { __atomic_store_n(&g_force_pad, s, __ATOMIC_RELEASE); }

void test_push_input(const pad_in& in)
{
    g_test_input = in;
    __atomic_store_n(&g_test_input_set, 1u, __ATOMIC_RELEASE);
}

int32_t test_ing(patch::ctx* c) { return ing_paused(c, 1); }
int32_t test_ing_unpaused(patch::ctx* c) { return ing_unpaused(c, 1); }
int32_t test_hand(patch::ctx* c) { return hand(c, 1); }
bool test_view(view* out) { return read_view(out, patch::now_ms()); }
uint8_t test_ours_of(uint64_t window, bool focus_rules) { return ours_of(window, focus_rules); }
void test_driver(driver* out) { *out = g_driver; }

}  // namespace ilc::overlay::diorama_input
