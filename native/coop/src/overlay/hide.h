// Keeps the vanilla HUD pieces the overlay replaces in the never-draw set (never_draw.h); no flag is ever written.
// While the HUD is up, an element the overlay stops serving gets its own pieces back until it is served again.
#pragma once

#include <stdint.h>

namespace ilc::overlay::hide {

enum piece : uint32_t {
    PIECE_PARTY = 0,
    PIECE_HELP0 = 1,
    PIECE_HELP1 = 2,
    PIECE_TARGET = 3,
    PIECE_LOGB = 4,
    PIECE_LOGA = 5,
    PIECE_CHAIN = 6,      // the native chain counter
    PIECE_MINIMAP = 7,
    PIECE_COUNT = 8,
};

// The overlay elements whose presentation hides a piece (the render thread stamps them).
enum element : uint32_t {
    ELEM_PARTY = 0,      // the overlay's party list   -> PARTY
    ELEM_HELP = 1,       // the overlay's footer help  -> HELP0, HELP1 (while P1's menu is the overlay's)
    ELEM_TARGET = 2,     // the overlay's Target Info  -> TARGET
    ELEM_LOG = 3,        // the overlay's battle log   -> LOGB, LOGA's box (and HD-01 skips the stock log text)
    ELEM_COUNT = 4,
};

constexpr uint64_t FRESH_MS = 100;          // an element presented this recently (informational stamps)
constexpr uint64_t LIVE_HOLD_MS = 250;      // the fail-safe: not live for longer than this gives every piece back
constexpr uint64_t UNSERVED_MS = 250;       // 7 frames at 30 fps, 15 at 60; the records an element needs go stale at 250
constexpr uint32_t UNSERVED_TICKS = 8;      // and this many UI ticks, so one long frame never shows a vanilla piece
constexpr uint64_t PICKER_GRACE_MS = 250;   // the picker panel stays hidden this long after the picker opens
constexpr uint64_t PIN_RECHECK_MS = 5000;   // the HH-V rows are compared again this often

// ---- game facts (FFXII_TZA.exe 1.0.4.0, VAs at the pinned base 0x120000; HH-V1..HH-V8) -----------------------------
namespace facts {
constexpr uint64_t PINNED_BASE = 0x120000;
constexpr uint64_t UI_MANAGER_PTR = 0x209BE80;   // VA: pointer to the UI manager
constexpr uint32_t UI_PARTY_PANEL = 0x10F78;     // u64: the party list panel (HH-V2), 0 while none
constexpr uint64_t PARTY_HANDLER = 0x29BE50;     // VA (HH-V3)
constexpr uint32_t UI_HUD = 0x8FA0;              // the HUD window, embedded
constexpr uint64_t HUD_HANDLER = 0x2BE490;       // VA
constexpr uint32_t HUD_HELP0 = 0x0C0;            // embedded help window, slot 0 (HH-V4)
constexpr uint32_t HUD_HELP1 = 0x5C0;            // slot 1
constexpr uint64_t HELP_HANDLER = 0x2BF690;      // VA (HH-V5)
constexpr uint32_t HUD_TARGET = 0x1030;          // u64: the TARGET INFO window (owner +0xac0 +0x570)
constexpr uint64_t TARGET_HANDLER = 0x2C0870;    // VA
constexpr uint32_t HUD_LOG_B = 0x1078;           // u64: the second combat-log window (group 8)
constexpr uint64_t LOG_B_HANDLER = 0x2C0B40;     // VA
constexpr uint32_t HUD_LOG_A = 0x1080;           // u64: the first combat-log window (group 0, the log manager inside)
constexpr uint64_t LOG_A_HANDLER = 0x2C0BE0;     // VA
constexpr uint32_t UI_CHAIN = 0x57E0;            // the chain counter window, embedded at ui+0x57E0 (no pointer)
constexpr uint64_t CHAIN_HANDLER = 0x3FAF10;     // VA
constexpr uint64_t MINIMAP_PTR = 0x2B476B0;      // VA: u64, the small map's window, 0 while none
constexpr uint64_t MINIMAP_HANDLER = 0x3C5910;   // VA
constexpr uint64_t OVERHEAD_SITE = 0x2C7857;     // VA: OH-01, one unit's HP bar and status icon
constexpr uint64_t OVERHEAD_NONE = 0x2C78DC;     // VA: where the game goes for a unit without them
constexpr uint32_t WINDOW_FLAGS = 0x40;          // u32
constexpr uint32_t FLAG_DRAWN = 0x001;           // NOTADDR
constexpr uint32_t FLAG_DYING = 0x400;           // NOTADDR: being destroyed
constexpr uint64_t COMMAND_ACTOR = 0x2092730;    // VA: u32 frontend id (masked 0x7fff)
constexpr uint64_t COMMAND_FLAG = 0x2092734;     // VA: u32, 1 while a frontend is open
constexpr uint64_t PAUSE_PRIMARY = 0x209AD28;    // VA: pointer, non-null while the native pause is up
constexpr uint64_t PAUSE_SECONDARY = 0x209AD30;  // VA: pointer, same
constexpr uint32_t PIN_ROWS = 8;
}  // namespace facts

// ---- the rules (pure; tested directly) --------------------------------------------------------------------------------
// May the window be in the never-draw set: its handler is the expected one and it is not being destroyed.
bool may_hide(uint64_t handler, uint64_t expected, uint32_t flags);
// The piece's never-draw mode (never_draw::MODE_*): OWN for LOGA and the minimap, else SUBTREE.
uint32_t mode_of(uint32_t piece);
// The field gate: no frontend, or only Player 1's own battle frontends.
bool field_ui(uint32_t command_flag, uint32_t command_actor);

struct want_in {
    uint64_t now;
    uint64_t live_ms;                 // the last tick overlay::live held (0 never)
    uint8_t coop_on;
    uint8_t render_live;
    uint8_t pins_ok;
    uint8_t field;                    // field_ui now, and no pause
    uint8_t p1_ours;                  // Player 1's menu is the overlay's (frontend::p1_native false)
    uint8_t leader_vanilla;           // the stock leader picker is up and our list has not shown its cursor row
    uint8_t summon;                   // an Esper is summoned (session FACT_SUMMON)
    uint8_t party_on;                 // the overlay's party list element is switched on
    uint8_t target_on;                // the overlay's Target Info element is switched on
    uint8_t log_on;                   // the overlay's battle log element is switched on
    uint8_t own_ok;                   // HH-V8 stock: the draw code around DN-01's own-draw resume is the pinned one
    uint8_t forced;                   // FORCED_OFF and presenting: pin rows and the heartbeat do not give pieces back
    uint8_t picker;                   // the stock leader picker (frontend 3) is up: its "Select Leader" prompt stays
    uint8_t unserved;                 // bit per element whose vanilla pieces are given back (serve_step)
    uint8_t reserved[2];
};
// Bit per piece that should be hidden now.
uint32_t wanted(const want_in& in);

struct serve_state {
    uint64_t since;                   // the HUD has been up since this tick (0 not up)
    uint64_t seen[ELEM_COUNT];        // the last stamp a tick saw
    uint32_t ticks[ELEM_COUNT];       // ticks since that stamp changed, while the HUD is up
    uint32_t unserved;
};
// One UI tick. An element's bit is set once the HUD has been up without a new stamp for UNSERVED_MS and UNSERVED_TICKS,
// and cleared by a new stamp. With the HUD down nothing is counted and the bits stay.
uint32_t serve_step(serve_state& s, bool hud_up, uint64_t now, const uint64_t (&stamps)[ELEM_COUNT]);

// ---- module -----------------------------------------------------------------------------------------------------------
void attach(uintptr_t image_base);            // arms OH-01
void set_forced(bool forced);                 // co-op thread: settings vanilla_hud == FORCED_OFF
bool forced();
void sample(uint64_t now_ms);                 // co-op thread: compare the HH-V rows (first call, then every recheck)
bool pins_ok();
bool own_pin_ok();                            // HH-V8 holds its pinned bytes (test_force_pins overrides it too)
void note_presented(uint32_t element, uint64_t now_ms);   // render thread: presented, even with nothing to show
bool unserved(uint32_t element);                          // any thread: its vanilla pieces are given back
bool esper_out();                                         // any thread: the game's party list has the Esper's row and timer
uint64_t presented(uint32_t element);                    // any thread: the element's last stamp (0 never)
void tick(bool live);                         // game thread, every UI tick (live = LIVE mode)
void stale();                                 // game thread, UT-01's stale handler: give everything back
void restore_at_exit();                       // cleanup thread, hooks disarmed: give everything back
// Co-op thread, once the UI tick has been silent for TICK_LOST_MS with pieces held. On a latched CORE fault UT-01
// never runs again, so every held piece is given back from here once. Otherwise only when the game thread is really
// stopped (UT-01 and the frame hook both silent); with only the tick silent nothing is written from here.
void watch(uint64_t now_ms);
constexpr uint64_t TICK_LOST_MS = 1000;

struct counters {
    volatile uint64_t hides[PIECE_COUNT];     // entered the never-draw set
    volatile uint64_t give_backs[PIECE_COUNT];// left it
    volatile uint64_t dropped[PIECE_COUNT];   // a held window the game closed or replaced: forgotten, not touched
    volatile uint64_t pin_checks;
    volatile uint64_t pin_off;
    volatile uint64_t exit_restores;
    volatile uint64_t kept_unreadable;        // a held piece kept because a read failed (retried next tick)
    volatile uint64_t orphan_restores;        // give-backs by watch() after the game thread stopped
    volatile uint64_t watch_deferred;         // watch() saw the tick silent but the game still running: no write
    volatile uint64_t core_fault_restores;    // give-back passes by watch() after a latched CORE fault
};
const counters* stats();

struct status_view {
    uint32_t held;                            // bit per piece hidden by us now
    uint32_t wanted;                          // bit per piece wanted at the last tick
    uint8_t pins;                             // 0 unknown, 1 ok, 2 a row off
    uint8_t own;                              // HH-V8: 0 unknown, 1 ok, 2 off
    uint8_t unserved;                         // bit per element whose pieces are given back
    uint8_t reserved;
    int32_t pin_row;                          // the first HH-V row off (site index), -1 none
    uint32_t overhead;                        // 1 while HP bars and status icons over heads are not drawn
};
status_view status();

// ---- host tests ---------------------------------------------------------------------------------------------------------
uint64_t test_overhead();   // VA where the game goes on, 0: its own code runs
void test_reset();
void test_set_image_base(uintptr_t image_base);
void test_force_pins(int32_t state);
void test_force_present(int32_t state);       // -1 the overlay's present clock; 0 silent; 1 presenting
void test_force_gate(int32_t coop_and_render);// -1 the live gate; 0 shut; 1 open
void test_force_p1_ours(int32_t ours);        // -1 frontend::p1_native; 0 / 1 forced
void test_force_live(int32_t live);           // -1 overlay::live; 0 / 1 forced
void test_force_hud_up(int32_t up);           // -1 a world and overlay::hud_beating; 0 / 1 forced
void test_force_elements(int32_t mask);       // -1 the elements' own switches; else bit 0 party, 1 target, 2 log
uint64_t test_presented(uint32_t element);
void test_set_tick_ms(uint64_t ms);           // the last UI tick, as watch() sees it
// watch()'s game-progress signals (UT-01's last run, the frame hook's last call) forced to these values (forced 1), or
// the live ones again (forced 0). test_reset() goes back to the live ones.
void test_set_game_signals(int32_t forced, uint64_t core_ms, uint64_t frame_ms);
void test_force_never_draw(int32_t ready);    // -1 never_draw::ready(); 0 / 1 forced

}  // namespace ilc::overlay::hide
