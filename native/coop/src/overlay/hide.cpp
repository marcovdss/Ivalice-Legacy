// Vanilla HUD pieces hidden by their draw bit (see hide.h).
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include "overlay/hide.h"

#include "control/control.h"
#include "frontend/frontend.h"
#include "frontend/presenter.h"
#include "hud/battle_log.h"
#include "hud/party_rows.h"
#include "hud/target_info.h"
#include "hud/target_info_native.h"
#include "overlay/never_draw.h"
#include "overlay/overlay.h"
#include "patch/patch_engine.h"
#include "runtime/guard.h"
#include "runtime/probe.h"
#include "runtime/tick.h"
#include "session/game_facts.h"
#include "session/session.h"

namespace ilc::overlay::hide {
namespace {

namespace hf = facts;

static_assert(hf::UI_MANAGER_PTR == hud::target_info::giveback::facts::UI_MANAGER_PTR &&
                  hf::UI_HUD == hud::target_info::giveback::facts::UI_HUD &&
                  hf::HUD_HANDLER == hud::target_info::giveback::facts::HUD_HANDLER &&
                  hf::HUD_TARGET == hud::target_info::giveback::facts::UI_OWNER +
                                        hud::target_info::giveback::facts::OWNER_WINDOW -
                                        hud::target_info::giveback::facts::UI_HUD &&
                  hf::TARGET_HANDLER == hud::target_info::giveback::facts::WINDOW_HANDLER,
              "the HUD window and the TARGET INFO window are the give-back module's");
static_assert(hf::COMMAND_ACTOR == session::facts::COMMAND_ACTOR && hf::COMMAND_FLAG == session::facts::COMMAND_FLAG,
              "the frontend flag and id are the session's");

// ---- the HH-V rows ----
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

constexpr uint32_t PIN_COUNT = 8;
constexpr int32_t PIN[PIN_COUNT] = {find_row("HH-V1"), find_row("HH-V2"), find_row("HH-V3"), find_row("HH-V4"),
                                    find_row("HH-V5"), find_row("HH-V6"), find_row("HH-V7"), find_row("HH-V8")};
constexpr uint32_t PIN_RVA[PIN_COUNT] = {0x125E88, 0x16F800, 0x1764F6, 0x19F5C1,
                                         0x19F604, 0x1280DB, 0x19DD9B, 0x12624B};
constexpr uint32_t PIN_BYTES_MAX = 40;
constexpr uint32_t OWN_PIN = 7;   // HH-V8 gates only LOGA (own draw skipped, children drawn); the others every piece

constexpr bool pins_are_info_rows()
{
    for (uint32_t k = 0; k < PIN_COUNT; ++k) {
        if (PIN[k] < 0) {
            return false;
        }
        const patch::site& s = patch::SITES[PIN[k]];
        if (s.kind != ILC_SITE_KIND_VERIFY || s.policy != ILC_SITE_POLICY_INFO || s.rva != PIN_RVA[k] ||
            s.length > PIN_BYTES_MAX || s.subsystem != ILC_SUBSYS_RENDER) {
            return false;
        }
    }
    return true;
}
static_assert(pins_are_info_rows(), "HH-V1..HH-V8: verify-only INFO rows (a mismatch refuses nothing)");
static_assert(hf::PIN_ROWS <= PIN_COUNT, "the header's count is a floor");

constexpr uint64_t HANDLER_OF[PIECE_COUNT] = {hf::PARTY_HANDLER, hf::HELP_HANDLER,   hf::HELP_HANDLER, hf::TARGET_HANDLER,
                                              hf::LOG_B_HANDLER, hf::LOG_A_HANDLER, hf::CHAIN_HANDLER,
                                              hf::MINIMAP_HANDLER};
static_assert(PIECE_COUNT <= never_draw::SLOTS_PER_OWNER, "every piece has a never-draw slot");
static_assert(hf::FLAG_DYING == never_draw::facts::FLAG_DYING && hf::WINDOW_FLAGS == never_draw::facts::WINDOW_FLAGS,
              "the destroyed bit and the flags word are the never-draw switch's");

// ---- state ----
struct held_window {
    uint64_t window;      // the window in the never-draw set (0 = none held)
    uint64_t handler;     // its handler then
};

uintptr_t g_base = 0x120000;   // NOTADDR: the pinned image base until attach
counters g_counters = {};
volatile uint64_t g_presented[ELEM_COUNT] = {};
volatile uint32_t g_pins = 0;          // 0 unknown, 1 ok, 2 off
volatile int32_t g_pin_row = -1;
volatile uint32_t g_own_pin = 0;       // HH-V8 alone: 0 unknown, 1 ok, 2 off
volatile uint32_t g_forced = 1;        // settings vanilla_hud: 1 FORCED_OFF (the default), 0 AUTO
volatile int32_t g_force_present = -1;
constexpr uint64_t PRESENT_FLOOR_MS = frontend::presenter::PRESENT_FLOOR_MS;
volatile uint32_t g_held_mask = 0;
volatile uint32_t g_wanted_mask = 0;
volatile uint32_t g_overhead_off = 0;  // OH-01 skips the HP bars and status icons over heads
volatile int32_t g_force_pins = -1;
volatile int32_t g_force_gate = -1;
volatile int32_t g_force_p1 = -1;
volatile int32_t g_force_live = -1;
volatile int32_t g_force_elements = -1;
volatile int32_t g_force_hud_up = -1;
serve_state g_serve = {};              // game thread, under g_owner
volatile uint32_t g_unserved = 0;      // g_serve.unserved, for the other threads
volatile uint32_t g_esper_out = 0;
uint64_t g_live_ms = 0;                // the last tick overlay::live held (game thread, under g_owner)
uint64_t g_picker_since = 0;           // the tick the stock leader picker was first seen up (game thread)
bool g_pins_once = false;
uint64_t g_pins_ms = 0;
held_window g_held[PIECE_COUNT] = {};  // owned by whoever holds g_owner (tick, stale, watch, the exit restore)
volatile uint32_t g_owner = 0;         // 1 while a thread works on the pieces (a tick never waits: it skips)
volatile uint32_t g_exiting = 0;       // the exit restore ran: ticks do nothing any more
volatile uint64_t g_tick_ms = 0;       // the last UI tick that ran (watch: the tick stopped)
volatile uint32_t g_force_signals = 0; // host tests: the game-progress signals below instead of the live ones
volatile uint64_t g_forced_core_ms = 0;
volatile uint64_t g_forced_frame_ms = 0;

void bump(volatile uint64_t& c) { __atomic_add_fetch(&c, 1, __ATOMIC_RELAXED); }

uint64_t game(uint64_t va) { return g_base + (va - hf::PINNED_BASE); }

template <typename T>
bool load(uint64_t address, T* out)
{
    *out = 0;
    return address != 0 && load_game(out, reinterpret_cast<const void*>(address), sizeof(T));
}

bool row_stock(uint32_t k)
{
    const patch::site& s = patch::SITES[PIN[k]];
    uint8_t bytes[PIN_BYTES_MAX];
    bool same = read_game(bytes, reinterpret_cast<const void*>(g_base + s.rva), s.length);
    for (uint32_t i = 0; same && i < s.length; ++i) {
        same = bytes[i] == static_cast<uint8_t>(s.expected[i]);
    }
    return same;
}

bool rows_stock(int32_t* bad)
{
    for (uint32_t k = 0; k < OWN_PIN; ++k) {
        if (!row_stock(k)) {
            *bad = PIN[k];
            return false;
        }
    }
    *bad = -1;
    return true;
}

bool pins_now()
{
    const int32_t forced = __atomic_load_n(&g_force_pins, __ATOMIC_ACQUIRE);
    if (forced >= 0) {
        return forced != 0;
    }
    return __atomic_load_n(&g_pins, __ATOMIC_ACQUIRE) == 1;
}

volatile int32_t g_force_nd = -1;

bool never_draw_ready()
{
    const int32_t forced = __atomic_load_n(&g_force_nd, __ATOMIC_ACQUIRE);
    if (forced >= 0) {
        return forced != 0;
    }
    return never_draw::ready();
}

bool own_pin_now()
{
    const int32_t forced = __atomic_load_n(&g_force_pins, __ATOMIC_ACQUIRE);
    if (forced >= 0) {
        return forced != 0;
    }
    return __atomic_load_n(&g_own_pin, __ATOMIC_ACQUIRE) == 1;
}

bool gate_now()
{
    const int32_t forced = __atomic_load_n(&g_force_gate, __ATOMIC_ACQUIRE);
    if (forced >= 0) {
        return forced != 0;
    }
    return control::current_state() == control::STATE_ON && patch::subsystem_live(ILC_SUBSYS_RENDER);
}

bool presenting_now(uint64_t now_ms)
{
    const int32_t forced = __atomic_load_n(&g_force_present, __ATOMIC_ACQUIRE);
    if (forced >= 0) {
        return forced != 0;
    }
    const uint64_t at = overlay::presented_ms();
    return at != 0 && now_ms >= at && now_ms - at <= PRESENT_FLOOR_MS;
}

bool live_now(uint64_t now_ms)
{
    const int32_t forced = __atomic_load_n(&g_force_live, __ATOMIC_ACQUIRE);
    if (forced >= 0) {
        return forced != 0;
    }
    return overlay::live(now_ms);
}

// Without a world the overlay has nothing to show and nothing is missing.
bool hud_up_now(uint64_t now_ms, const session::session_record* rec)
{
    const int32_t forced = __atomic_load_n(&g_force_hud_up, __ATOMIC_ACQUIRE);
    if (forced >= 0) {
        return forced != 0;
    }
    return rec != nullptr && rec->head.epoch != 0 && (rec->head.flags & session::GATE_WORLD) != 0 &&
           overlay::hud_beating(now_ms);
}

void serve_reset()
{
    g_serve = serve_state{};
    __atomic_store_n(&g_unserved, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&g_esper_out, 0u, __ATOMIC_RELEASE);
}

// Bit 0 party list, bit 1 Target Info, bit 2 battle log.
uint32_t elements_now()
{
    const int32_t forced = __atomic_load_n(&g_force_elements, __ATOMIC_ACQUIRE);
    if (forced >= 0) {
        return static_cast<uint32_t>(forced);
    }
    return (hud::party_rows::enabled() ? 1u : 0u) | (hud::target_info::enabled() ? 2u : 0u) |
           (hud::battle_log::current().enabled != 0 ? 4u : 0u);
}

bool p1_ours_now()
{
    const int32_t forced = __atomic_load_n(&g_force_p1, __ATOMIC_ACQUIRE);
    if (forced >= 0) {
        return forced != 0;
    }
    return !frontend::p1_native();
}

// *readable false: a read failed; readable with 0: no such window.
uint64_t window_of(uint32_t piece, bool* readable)
{
    *readable = false;
    uint64_t ui = 0;
    if (!load(game(hf::UI_MANAGER_PTR), &ui)) {
        return 0;
    }
    *readable = true;
    if (ui == 0) {
        return 0;
    }
    if (piece == PIECE_MINIMAP) {
        uint64_t map = 0;
        *readable = load(game(hf::MINIMAP_PTR), &map);
        return map;
    }
    if (piece == PIECE_CHAIN) {
        // The chain counter is an embedded window at ui+0x57e0 (lazy HUD sibling); its +0 handler stays 0 until the game
        // creates it.
        *readable = true;
        return ui + hf::UI_CHAIN;
    }
    if (piece == PIECE_PARTY) {
        uint64_t panel = 0;
        *readable = load(ui + hf::UI_PARTY_PANEL, &panel);
        return panel;
    }
    const uint64_t hud = ui + hf::UI_HUD;
    uint64_t hud_handler = 0;
    if (!load(hud, &hud_handler)) {
        *readable = false;
        return 0;
    }
    if (hud_handler != game(hf::HUD_HANDLER)) {
        return 0;
    }
    switch (piece) {
    case PIECE_HELP0: return hud + hf::HUD_HELP0;
    case PIECE_HELP1: return hud + hf::HUD_HELP1;
    case PIECE_TARGET: {
        uint64_t w = 0;
        *readable = load(hud + hf::HUD_TARGET, &w);
        return w;
    }
    case PIECE_LOGB: {
        uint64_t w = 0;
        *readable = load(hud + hf::HUD_LOG_B, &w);
        return w;
    }
    case PIECE_LOGA: {
        uint64_t w = 0;
        *readable = load(hud + hf::HUD_LOG_A, &w);
        return w;
    }
    default: return 0;
    }
}

void publish()
{
    never_draw::entry e[PIECE_COUNT];
    uint32_t n = 0;
    uint32_t mask = 0;
    for (uint32_t p = 0; p < PIECE_COUNT; ++p) {
        if (g_held[p].window != 0) {
            e[n++] = never_draw::entry{g_held[p].window, g_held[p].handler, mode_of(p), 0};
            mask |= 1u << p;
        }
    }
    // A refused set is cleared: nothing is hidden, so nothing is reported held.
    __atomic_store_n(&g_held_mask, never_draw::set(never_draw::OWNER_HUD, e, n) ? mask : 0u, __ATOMIC_RELEASE);
}

void give_back(uint32_t piece)
{
    held_window& h = g_held[piece];
    if (h.window == 0) {
        return;
    }
    bump(g_counters.give_backs[piece]);
    h = held_window{};
    __atomic_and_fetch(&g_held_mask, ~(1u << piece), __ATOMIC_RELEASE);
}

void give_back_all()
{
    __atomic_store_n(&g_overhead_off, 0u, __ATOMIC_RELEASE);
    for (uint32_t p = 0; p < PIECE_COUNT; ++p) {
        give_back(p);
    }
    publish();
}

constexpr int32_t ROW_OH = find_row("OH-01");
static_assert(ROW_OH >= 0 && patch::SITES[ROW_OH].kind == ILC_SITE_KIND_DETOUR &&
                  patch::SITES[ROW_OH].policy == ILC_SITE_POLICY_PATCH &&
                  patch::SITES[ROW_OH].subsystem == ILC_SUBSYS_RENDER &&
                  patch::SITES[ROW_OH].rva == hf::OVERHEAD_SITE - hf::PINNED_BASE,
              "OH-01: HP bars and status icons over heads");

int32_t oh01(patch::ctx* c, uint32_t)
{
    if (__atomic_load_n(&g_overhead_off, __ATOMIC_ACQUIRE) == 0) {
        return patch::RUN_ORIGINAL;
    }
    c->resume = game(hf::OVERHEAD_NONE);
    return patch::RESUME;
}

bool own_try()
{
    uint32_t expected = 0;
    return __atomic_compare_exchange_n(&g_owner, &expected, 1u, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED);
}
bool own_wait(uint32_t tries)
{
    for (uint32_t k = 0; k < tries; ++k) {
        if (own_try()) {
            return true;
        }
        Sleep(1);
    }
    return false;
}
void own_release() { __atomic_store_n(&g_owner, 0u, __ATOMIC_RELEASE); }

// A held window that is no longer the piece's (destroyed, address reused) leaves the set; a failed read
// keeps it held.
void hold(uint32_t piece)
{
    held_window& h = g_held[piece];
    bool readable = false;
    const uint64_t w = window_of(piece, &readable);
    if (!readable) {
        if (h.window != 0) {
            bump(g_counters.kept_unreadable);
        }
        return;
    }
    if (h.window != 0 && h.window != w) {
        bump(g_counters.dropped[piece]);
        h = held_window{};
        __atomic_and_fetch(&g_held_mask, ~(1u << piece), __ATOMIC_RELEASE);
    }
    if (w == 0) {
        return;
    }
    uint64_t handler = 0;
    uint32_t flags = 0;
    if (!load(w, &handler) || !load(w + hf::WINDOW_FLAGS, &flags)) {
        if (h.window != 0) {
            bump(g_counters.kept_unreadable);
        }
        return;
    }
    const uint64_t expected = game(HANDLER_OF[piece]);
    if (h.window == w && handler != h.handler) {
        bump(g_counters.dropped[piece]);
        h = held_window{};
        __atomic_and_fetch(&g_held_mask, ~(1u << piece), __ATOMIC_RELEASE);
    }
    if (h.window == w && handler == h.handler) {
        return;   // held until it is not the piece's window; while dying the draw gate 0x245E88 skips it
    }
    if (!may_hide(handler, expected, flags)) {
        return;
    }
    if (h.window == 0) {
        bump(g_counters.hides[piece]);
    }
    h = held_window{w, handler};
    __atomic_or_fetch(&g_held_mask, 1u << piece, __ATOMIC_RELEASE);
}

}  // namespace

// ---- the rules ----
bool may_hide(uint64_t handler, uint64_t expected, uint32_t flags)
{
    return handler != 0 && handler == expected && (flags & hf::FLAG_DYING) == 0;
}

uint32_t mode_of(uint32_t piece)
{
    return piece == PIECE_LOGA || piece == PIECE_MINIMAP ? never_draw::MODE_OWN : (piece < PIECE_COUNT ? never_draw::MODE_SUBTREE : 0u);
}

bool field_ui(uint32_t command_flag, uint32_t command_actor)
{
    if (command_flag != 1) {
        return true;
    }
    const uint32_t id = command_actor & session::facts::FRONTEND_ID_MASK;
    return command_actor != 0 && (id == session::facts::FRONTEND_BATTLE || id == session::facts::FRONTEND_LEADER ||
                                  id == session::facts::FRONTEND_TREE_ACTIVE);
}

uint32_t wanted(const want_in& in)
{
    const uint64_t t = in.live_ms;
    const bool live = t != 0 && (in.now >= t ? in.now - t <= LIVE_HOLD_MS : t - in.now <= LIVE_HOLD_MS);
    if (in.coop_on == 0 || in.render_live == 0) {
        return 0;
    }
    if (in.forced == 0 && (in.pins_ok == 0 || !live)) {
        return 0;   // AUTO's fail-safe: a pin row off, or not live for longer than LIVE_HOLD_MS, gives everything back
    }
    uint32_t mask = in.own_ok != 0 || in.forced != 0 ? 1u << PIECE_MINIMAP : 0u;
    const auto ours = [&in](uint32_t element) { return (in.unserved & (1u << element)) == 0; };
    if (in.party_on != 0 && in.leader_vanilla == 0 && in.summon == 0 && ours(ELEM_PARTY)) {
        mask |= 1u << PIECE_PARTY;   // not while the stock picker's cursor shows only on its own panel, nor an Esper
    }
    if (in.field != 0 && in.p1_ours != 0 && in.picker == 0) {
        mask |= (1u << PIECE_HELP0) | (1u << PIECE_HELP1);   // the main menu's help is the same window
    }
    if (in.target_on != 0 && ours(ELEM_TARGET)) {
        mask |= 1u << PIECE_TARGET;
    }
    if (in.log_on != 0 && ours(ELEM_LOG)) {
        // LOGA's child, the log manager, runs HD-01: only LOGA's own box is skipped (OWN).
        mask |= (1u << PIECE_LOGB) | (1u << PIECE_CHAIN);
        if (in.own_ok != 0 || in.forced != 0) {
            mask |= 1u << PIECE_LOGA;
        }
    }
    return mask;
}

uint32_t serve_step(serve_state& s, bool hud_up, uint64_t now, const uint64_t (&stamps)[ELEM_COUNT])
{
    if (!hud_up) {
        s.since = 0;
    } else if (s.since == 0) {
        s.since = now != 0 ? now : 1;
        for (uint32_t& t : s.ticks) {
            t = 0;
        }
    }
    for (uint32_t e = 0; e < ELEM_COUNT; ++e) {
        if (stamps[e] != s.seen[e]) {
            s.seen[e] = stamps[e];
            s.ticks[e] = 0;
            s.unserved &= ~(1u << e);
        } else if (hud_up && s.ticks[e] < UNSERVED_TICKS) {
            ++s.ticks[e];
        }
        const uint64_t from = stamps[e] > s.since ? stamps[e] : s.since;
        if (hud_up && s.ticks[e] >= UNSERVED_TICKS && now >= from && now - from >= UNSERVED_MS) {
            s.unserved |= 1u << e;
        }
    }
    return s.unserved;
}

// ---- module ----
void attach(uintptr_t image_base)
{
    g_base = image_base;
    const uint32_t row = static_cast<uint32_t>(ROW_OH);
    if (!patch::set_handler(row, oh01) || !patch::set_site_armed(row, true)) {
        patch::set_site_armed(row, false);
    }
}

void set_forced(bool on)
{
    __atomic_store_n(&g_forced, on ? 1u : 0u, __ATOMIC_RELEASE);
}

bool forced()
{
    return __atomic_load_n(&g_forced, __ATOMIC_ACQUIRE) != 0;
}

void sample(uint64_t now_ms)
{
    if (g_pins_once && now_ms - g_pins_ms < PIN_RECHECK_MS) {
        return;
    }
    g_pins_once = true;
    g_pins_ms = now_ms;
    int32_t bad = -1;
    const bool ok = rows_stock(&bad);
    bump(g_counters.pin_checks);
    if (!ok) {
        bump(g_counters.pin_off);
    }
    __atomic_store_n(&g_pin_row, bad, __ATOMIC_RELAXED);
    __atomic_store_n(&g_own_pin, row_stock(OWN_PIN) ? 1u : 2u, __ATOMIC_RELEASE);
    __atomic_store_n(&g_pins, ok ? 1u : 2u, __ATOMIC_RELEASE);
}

bool pins_ok()
{
    return pins_now();
}

bool own_pin_ok()
{
    return own_pin_now();
}

void note_presented(uint32_t element, uint64_t now_ms)
{
    if (element < ELEM_COUNT) {
        __atomic_store_n(&g_presented[element], now_ms != 0 ? now_ms : uint64_t{1}, __ATOMIC_RELEASE);
    }
}

bool unserved(uint32_t element)
{
    return (__atomic_load_n(&g_unserved, __ATOMIC_ACQUIRE) >> element & 1u) != 0;
}

bool esper_out()
{
    return __atomic_load_n(&g_esper_out, __ATOMIC_ACQUIRE) != 0;
}

uint64_t presented(uint32_t element)
{
    return element < ELEM_COUNT ? __atomic_load_n(&g_presented[element], __ATOMIC_ACQUIRE) : 0;
}

void tick(bool live)
{
    if (__atomic_load_n(&g_exiting, __ATOMIC_ACQUIRE) != 0 || !own_try()) {
        return;   // the exit restore ran, or watch() / the restore holds the pieces this moment: next tick
    }
    want_in in = {};
    in.now = patch::now_ms();
    __atomic_store_n(&g_tick_ms, in.now != 0 ? in.now : uint64_t{1}, __ATOMIC_RELEASE);
    const bool gate = live && gate_now();
    if (gate && live_now(in.now)) {
        g_live_ms = in.now != 0 ? in.now : 1;
    }
    in.live_ms = g_live_ms;
    const bool held_live = g_live_ms != 0 && in.now >= g_live_ms && in.now - g_live_ms <= LIVE_HOLD_MS;
    in.forced = forced() && presenting_now(in.now) ? 1 : 0;
    // Not live past the hysteresis or the gate shut: give everything back with no other game read.
    if (!gate || (!held_live && in.forced == 0)) {
        serve_reset();
        __atomic_store_n(&g_wanted_mask, 0u, __ATOMIC_RELEASE);
        __atomic_store_n(&g_overhead_off, 0u, __ATOMIC_RELEASE);
        if (__atomic_load_n(&g_held_mask, __ATOMIC_ACQUIRE) != 0) {
            give_back_all();
        }
        own_release();
        return;
    }
    in.coop_on = gate ? 1 : 0;
    in.render_live = gate ? 1 : 0;
    // The window pointer and its handler come from the TI-V rows.
    in.pins_ok = pins_now() && never_draw_ready() ? 1 : 0;
    in.own_ok = own_pin_now() ? 1 : 0;
    uint32_t flag = 0;
    uint32_t actor = 0;
    uint64_t pause_a = 1;
    uint64_t pause_b = 1;
    in.field = load(game(hf::COMMAND_FLAG), &flag) && load(game(hf::COMMAND_ACTOR), &actor) && field_ui(flag, actor) &&
                       load(game(hf::PAUSE_PRIMARY), &pause_a) && pause_a == 0 &&
                       load(game(hf::PAUSE_SECONDARY), &pause_b) && pause_b == 0
                   ? 1
                   : 0;
    const uint32_t elements = elements_now();
    in.party_on = (elements & 1u) != 0 ? 1 : 0;
    in.target_on = (elements & 2u) != 0 ? 1 : 0;
    in.log_on = (elements & 4u) != 0 ? 1 : 0;
    in.p1_ours = p1_ours_now() ? 1 : 0;
    // Frontend 3 open is always the stock picker (FG-03 refuses it while the co-op selector can show), whoever owns P1.
    // Its panel stays hidden through the grace and while our list shows its cursor row; else it is given back.
    in.picker = flag == 1 && (actor & session::facts::FRONTEND_ID_MASK) == session::facts::FRONTEND_LEADER ? 1 : 0;
    if (in.picker == 0) {
        g_picker_since = 0;
    } else if (g_picker_since == 0) {
        g_picker_since = in.now != 0 ? in.now : 1;
    }
    const bool grace = in.picker != 0 && in.now >= g_picker_since && in.now - g_picker_since < PICKER_GRACE_MS;
    in.leader_vanilla = in.picker != 0 && !grace && !overlay::picker_shown(in.now) ? 1 : 0;
    session::session_record rec;
    const bool have_session = session::read(&rec);
    in.summon = have_session && (rec.facts & session::FACT_SUMMON) != 0 ? 1 : 0;
    __atomic_store_n(&g_esper_out, uint32_t{in.summon}, __ATOMIC_RELEASE);
    uint64_t stamps[ELEM_COUNT];
    for (uint32_t e = 0; e < ELEM_COUNT; ++e) {
        stamps[e] = presented(e);
    }
    in.unserved = static_cast<uint8_t>(serve_step(g_serve, hud_up_now(in.now, have_session ? &rec : nullptr), in.now, stamps));
    __atomic_store_n(&g_unserved, uint32_t{in.unserved}, __ATOMIC_RELEASE);
    uint32_t want = gate ? wanted(in) : 0u;
    if (in.forced == 0 && !hud::target_info::giveback::pins_ok() && __atomic_load_n(&g_force_pins, __ATOMIC_ACQUIRE) < 0) {
        want &= ~(1u << PIECE_TARGET);
    }
    __atomic_store_n(&g_wanted_mask, want, __ATOMIC_RELEASE);
    __atomic_store_n(&g_overhead_off, want != 0 ? 1u : 0u, __ATOMIC_RELEASE);
    for (uint32_t p = 0; p < PIECE_COUNT; ++p) {
        if ((want & (1u << p)) != 0) {
            hold(p);
        } else {
            give_back(p);
        }
    }
    publish();
    own_release();
}

void stale()
{
    __atomic_store_n(&g_wanted_mask, 0u, __ATOMIC_RELEASE);
    if (!own_try()) {
        return;   // another thread gives the pieces back this moment
    }
    give_back_all();
    own_release();
}

void restore_at_exit()
{
    __atomic_store_n(&g_exiting, 1u, __ATOMIC_RELEASE);   // no tick starts from here on
    __atomic_store_n(&g_overhead_off, 0u, __ATOMIC_RELEASE);
    // Wait for a tick in flight first: the mask read before the wait could miss a piece it was hiding.
    if (!own_wait(200)) {
        return;
    }
    if (__atomic_load_n(&g_held_mask, __ATOMIC_ACQUIRE) == 0) {
        own_release();
        return;
    }
    give_back_all();
    own_release();
    bump(g_counters.exit_restores);
}

bool stale_for(uint64_t stamp, uint64_t now_ms, uint64_t limit)
{
    return stamp == 0 || (now_ms >= stamp && now_ms - stamp >= limit);
}

// A stopped UI tick alone is not enough (a closed gate stops it while the game runs on), so the UT-01 handler and the
// OV-01 frame stamp must be stale too. A signal that never fired (0) is no sign of life.
bool game_thread_stopped(uint64_t now_ms)
{
    uint64_t core = 0;
    uint64_t frame = 0;
    if (__atomic_load_n(&g_force_signals, __ATOMIC_ACQUIRE) != 0) {
        core = __atomic_load_n(&g_forced_core_ms, __ATOMIC_ACQUIRE);
        frame = __atomic_load_n(&g_forced_frame_ms, __ATOMIC_ACQUIRE);
    } else {
        core = __atomic_load_n(&tick::stats()->last_tick_ms, __ATOMIC_ACQUIRE);
        frame = overlay::last_frame_ms();
    }
    return stale_for(core, now_ms, TICK_LOST_MS) && stale_for(frame, now_ms, TICK_LOST_MS);
}

bool tick_lost(uint64_t now_ms)
{
    const uint64_t last = __atomic_load_n(&g_tick_ms, __ATOMIC_ACQUIRE);
    return last != 0 && now_ms >= last && now_ms - last >= TICK_LOST_MS;
}

void watch(uint64_t now_ms)
{
    // The common case takes no ownership, so a tick never skips a frame for the watch.
    if (__atomic_load_n(&g_held_mask, __ATOMIC_ACQUIRE) == 0 || !tick_lost(now_ms) || !own_try()) {
        return;
    }
    // While owned no tick can touch the pieces or stamp g_tick_ms, so the look below holds for the act.
    if (!tick_lost(now_ms)) {
        own_release();
        return;
    }
    if ((patch::faulted_mask() & patch::FAULT_CORE) != 0) {
        // A latched CORE fault stops UT-01 and its stale handler for good while RENDER still ticks: the set is
        // cleared once from here and nothing puts it back.
        give_back_all();
        own_release();
        bump(g_counters.core_fault_restores);
        return;
    }
    if (!game_thread_stopped(now_ms)) {
        // A closed gate: UT-01's stale handler or the next tick gives back.
        own_release();
        bump(g_counters.watch_deferred);
        return;
    }
    give_back_all();
    own_release();
    bump(g_counters.orphan_restores);
}

const counters* stats()
{
    return &g_counters;
}

status_view status()
{
    status_view v = {};
    v.held = __atomic_load_n(&g_held_mask, __ATOMIC_ACQUIRE);
    v.wanted = __atomic_load_n(&g_wanted_mask, __ATOMIC_ACQUIRE);
    v.pins = static_cast<uint8_t>(__atomic_load_n(&g_pins, __ATOMIC_ACQUIRE));
    v.pin_row = __atomic_load_n(&g_pin_row, __ATOMIC_RELAXED);
    v.own = static_cast<uint8_t>(__atomic_load_n(&g_own_pin, __ATOMIC_ACQUIRE));
    v.unserved = static_cast<uint8_t>(__atomic_load_n(&g_unserved, __ATOMIC_ACQUIRE));
    v.overhead = __atomic_load_n(&g_overhead_off, __ATOMIC_ACQUIRE);
    return v;
}

// ---- host tests ----
uint64_t test_overhead()
{
    patch::ctx c = {};
    return oh01(&c, 0) == patch::RESUME ? c.resume - game(0) : 0;
}

void test_reset()
{
    g_picker_since = 0;
    volatile uint64_t* field = &g_counters.hides[0];
    for (uint32_t k = 0; k < sizeof(counters) / sizeof(uint64_t); ++k) {
        field[k] = 0;
    }
    for (uint32_t e = 0; e < ELEM_COUNT; ++e) {
        g_presented[e] = 0;
    }
    for (uint32_t p = 0; p < PIECE_COUNT; ++p) {
        g_held[p] = held_window{};
    }
    g_pins = 0;
    g_pin_row = -1;
    g_own_pin = 0;
    g_forced = 1;
    g_force_present = -1;
    g_held_mask = 0;
    g_wanted_mask = 0;
    g_overhead_off = 0;
    g_force_pins = -1;
    g_force_gate = -1;
    g_force_p1 = -1;
    g_force_live = -1;
    g_force_elements = -1;
    g_force_hud_up = -1;
    serve_reset();
    g_live_ms = 0;
    g_pins_once = false;
    g_pins_ms = 0;
    g_owner = 0;
    g_exiting = 0;
    g_tick_ms = 0;
    g_force_signals = 0;
    g_forced_core_ms = 0;
    g_forced_frame_ms = 0;
    g_force_nd = -1;
    never_draw::clear(never_draw::OWNER_HUD);
}

void test_force_never_draw(int32_t ready)
{
    __atomic_store_n(&g_force_nd, ready, __ATOMIC_RELEASE);
}

void test_set_tick_ms(uint64_t ms)
{
    __atomic_store_n(&g_tick_ms, ms, __ATOMIC_RELEASE);
}

void test_set_game_signals(int32_t forced, uint64_t core_ms, uint64_t frame_ms)
{
    __atomic_store_n(&g_forced_core_ms, core_ms, __ATOMIC_RELEASE);
    __atomic_store_n(&g_forced_frame_ms, frame_ms, __ATOMIC_RELEASE);
    __atomic_store_n(&g_force_signals, forced != 0 ? 1u : 0u, __ATOMIC_RELEASE);
}

void test_set_image_base(uintptr_t image_base)
{
    g_base = image_base;
}

void test_force_present(int32_t state)
{
    __atomic_store_n(&g_force_present, state, __ATOMIC_RELEASE);
}

void test_force_pins(int32_t state)
{
    __atomic_store_n(&g_force_pins, state, __ATOMIC_RELEASE);
}

void test_force_gate(int32_t coop_and_render)
{
    __atomic_store_n(&g_force_gate, coop_and_render, __ATOMIC_RELEASE);
}

void test_force_p1_ours(int32_t ours)
{
    __atomic_store_n(&g_force_p1, ours, __ATOMIC_RELEASE);
}

void test_force_live(int32_t live)
{
    __atomic_store_n(&g_force_live, live, __ATOMIC_RELEASE);
}

void test_force_hud_up(int32_t up)
{
    __atomic_store_n(&g_force_hud_up, up, __ATOMIC_RELEASE);
}

void test_force_elements(int32_t mask)
{
    __atomic_store_n(&g_force_elements, mask, __ATOMIC_RELEASE);
}

uint64_t test_presented(uint32_t element)
{
    return element < ELEM_COUNT ? __atomic_load_n(&g_presented[element], __ATOMIC_ACQUIRE) : 0;
}

}  // namespace ilc::overlay::hide
