// Co-op battle menus (FIREWALL_MENUS; Wait requests for WAIT). Runs after the session step and before interactions,
// isolation and the firewall, so its decisions land the same beat. Owns P1's battle UI only while the presenter is
// live. Calls no game function and writes no game memory.
#pragma once

#include <stdint.h>

#include "frontend/presenter.h"
#include "frontend/rules.h"
#include "menu/catalog.h"
#include "menu/menus.h"
#include "menu/model.h"
#include "menu/tables.h"
#include "session/session.h"
#include "targets/targets.h"

namespace ilc::frontend {

constexpr uint32_t SEATS = 4;
constexpr uint64_t TABLES_EVERY_MS = 2000;   // and on a new epoch
constexpr uint64_t SHARED_EVERY_MS = 250;    // inventory, ownership and seals
constexpr uint64_t SEAT_EVERY_MS = 250;      // each open menu's character
constexpr uint64_t PICK_EVERY_MS = 100;      // target candidates while a target page is up
constexpr uint64_t REOPEN_QUIET_MS = 80;     // a closed menu cannot reopen sooner
constexpr uint64_t RELEASE_GUARD_MS = 150;   // after a close the menu still holds the seat's directions this long
constexpr uint32_t PAGE_SIZE = 8;            // rows per page jump
// P1's window left out of a presented frame returns the stock frontends for this long, so a menu that keeps being
// left out cannot take P1's buttons back on every press.
constexpr uint64_t P1_GIVEBACK_MS = 4 * presenter::LIVE_MS;

void start(uintptr_t image_base, uint64_t now_ms);
void step(uint64_t now_ms);
void stop();   // closes every menu, posts an empty report, withdraws the Wait request
bool menus_open();   // any thread: a battle menu or selector was open at the last step

struct seat_view {
    uint8_t mode;              // menu::menu_mode
    uint8_t eligible;          // the seat may use a battle menu this beat
    uint8_t member_known;
    uint8_t group;             // target group while on a target page
    uint16_t member;
    uint16_t target_index;
    uint16_t target_count;
    uint16_t page;             // menu::PG_NONE when closed
    uint16_t cursor;
    uint8_t selector_kind;     // SEL_NONE: no selector up
    uint8_t selector_index;
    uint32_t last_commands;    // command bits applied this beat
    int32_t last_submit;       // last submit::handle_event status (0 none)
    uint32_t opens;
    uint32_t submits;
    uint64_t reopen_at;
    uint64_t guard_until;
};
static_assert(sizeof(seat_view) == 48, "seat_view layout (host tests read it)");

struct state_view {
    uint8_t owns_p1;           // the report's p1_menus
    uint8_t recovery;
    uint8_t tables_ready;
    uint8_t wait_requested;
    uint8_t party_state;
    uint8_t party_seat;
    uint8_t party_last;        // party_result
    uint8_t interaction_mask;  // seats reported to guest interactions
    suspension susp;
    uint32_t epoch;
    uint32_t roles;
    int32_t tables_status;
    uint8_t presenter_live;    // without it the layer idles
    uint8_t p1_ko;             // P1's character is down and still leads
    uint8_t ko_live;           // ... and the KO selector has a character to offer (stock id 3 refused)
    uint8_t quickening;
    uint8_t report[16];        // the last firewall::menu_report posted
};
static_assert(sizeof(state_view) == 72, "state_view layout");

void read_seat(uint32_t seat, seat_view* out);
void read_state(state_view* out);
const targets::candidate_list* candidates(uint32_t seat);   // host tests
const selector* selector_of(uint32_t seat);                   // host tests
// As this beat left it; the HUD reads it on the co-op thread after step().
const menu::seat_menu* seat_menu_of(uint32_t seat);

struct counters {
    volatile uint64_t steps;
    volatile uint64_t opens;
    volatile uint64_t closes;
    volatile uint64_t hard_closes;       // character change, abort, recovery, co-op off
    volatile uint64_t submits;           // any status
    volatile uint64_t suspended;
    volatile uint64_t resumed;
    volatile uint64_t aborted;
    volatile uint64_t party_requests;
    volatile uint64_t party_opened;
    volatile uint64_t party_cancelled;
    volatile uint64_t party_pulses;
    volatile uint64_t recoveries;
    volatile uint64_t table_reads;
    volatile uint64_t table_failures;
    volatile uint64_t seat_refreshes;
    volatile uint64_t picks;
    volatile uint64_t selector_opens;     // Change Leader / Change Character
    volatile uint64_t selector_choices;   // the KO recovery included
    volatile uint64_t selector_requests;  // ... that asked for another character than its own
    volatile uint64_t ko_opens;
    volatile uint64_t p1_givebacks;       // P1's window left out of a presented frame
};
const counters* stats();

// P1 on the game's own battle frontends: the layer never takes P1 and Wait counts only the guests. Follows
// rules.h p1_arm_step every beat; starts on. Any thread.
void set_p1_native(bool on);
bool p1_native();
void set_p1_arming(bool on);
bool p1_arming();
void read_p1_arm(p1_arm* out);   // host tests, diagnostics

// As the last beat left it.
struct p1_diag {
    uint32_t why;              // p1_arm_why bits (0 = armed)
    uint8_t blocked;           // menu_report.vanilla_block
    uint8_t quick;
    uint8_t latch_pending;     // an open press waits for P1 to arm
    uint8_t field_open;        // the field gate the block counts from is open
    uint64_t streak_ms;        // overlay_live streak age (0 none)
    uint64_t hold_ms;          // 0 none
    uint64_t latch_age_ms;     // 0 none
    uint64_t unowned_ms;       // the block lifts past P1_BLOCK_FLOOR_MS
    p1_latch latch;
};
static_assert(sizeof(p1_diag) == 64, "p1_diag layout (host tests read it)");
void read_p1_diag(p1_diag* out);

// Replaceable inputs (nullptr: the live readers).
enum screen_bit : uint32_t {
    SCREEN_PAUSED = 0x1,
    SCREEN_TREE = 0x2,
    SCREEN_QUICKENING = 0x4,
    SCREEN_P1_BATTLE = 0x8,   // P1's own battle frontend is up: battle menu (1), leader select (3), tree (4)
    SCREEN_P1_LEADER = 0x10,  // ... the leader select (3): a race needs the leader gate too
};
struct sources {
    int32_t (*tables)(menu::catalog_tables* out);
    int32_t (*shared)(menu::shared_state* out);
    int32_t (*seat)(uint32_t seat, const session::seat_entry& e, uint8_t esper_owner, menu::seat_state* out);
    int32_t (*picker)(uint32_t seat, const session::session_record& rec, targets::picker_input* out);
    uint32_t (*screen)(const session::session_record& rec);                // screen_bit
};
void test_set_sources(const sources* s);
void test_set_image_base(uintptr_t image_base);
uint32_t test_live_screen();   // the live reader at the test image base
void test_reset();
// -1 overlay::live_track; 0 / 1 forced; 2 live while the presenter's last frame is within overlay::LIVE_MS.
void test_set_overlay_live(int32_t state);
// -1 overlay::usable(); 0 / 1 forced.
void test_set_overlay_usable(int32_t state);
uint32_t roles_of(const session::session_record& rec);   // exposed for tests

}
