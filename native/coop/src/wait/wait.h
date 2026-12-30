// Wait-mode rule: battle time stops while every participating seat has its co-op menu open (ALL), or any (ANY).
// Active mode never pauses for co-op menus. The co-op thread publishes a request; UT-01 takes or gives back the game's
// pause reason 0 before the job drain. The bit has no reference count and stock frontends hold reason 0 too, so the
// engine releases only a reason it took itself, and hands over to a stock reason-0 frontend instead of releasing.
// Every release also clears the Wait input lock, even in Active mode. release_if_owned() covers a stalled co-op thread.
#pragma once

#include <stdint.h>

#include "patch/detour.h"

namespace ilc::wait {

constexpr uint32_t SEATS = 4;
constexpr uint64_t FRESH_MS = 100;  // about five co-op beats
constexpr uint64_t HOST_FRESH_MS = 500;

enum seat_role : uint8_t {
    ROLE_ABSENT = 0,       // not in session, parked, toggled off, no character, or down
    ROLE_PARTICIPANT = 1,
    ROLE_BENCHED = 2,      // playing but no character was free: never counts
};
struct seat_view {
    uint8_t role;
    uint8_t open;          // a list page or a target page
};
static_assert(sizeof(seat_view) == 2, "seat_view layout (host tests build it)");

// ALL needs at least one participant and every participant's menu open; any other rule reads as ALL.
bool pause_wanted(const seat_view seats[SEATS], uint8_t rule = 0);

// 0x255290's table restated: -1 = no reason. Ids 1 and 4 depend on the mode.
int32_t reason_of(uint32_t id, bool active_mode);

struct engine_in {
    uint8_t owned;         // taken earlier and not given back
    uint8_t readable;      // every game read succeeded
    uint8_t held;          // reason 0's bit is set
    uint8_t requested;     // set and fresh
    uint8_t live;
    uint8_t active_mode;   // an unreadable setting reads Active
    uint8_t in_play;       // game mode 2
    uint8_t frontend_on;
    int8_t frontend_reason;// -1 none
    uint8_t skill;         // reason 10 is held
    uint8_t host;          // online: the host's world stands still
    uint8_t reserved;
};
static_assert(sizeof(engine_in) == 12, "engine_in layout (host tests build it)");

enum action : uint8_t {
    ACT_NONE = 0,
    ACT_ACQUIRE = 1,
    ACT_RELEASE = 2,
    ACT_HANDOVER = 3,      // ownership dropped, nothing released
};
struct engine_out {
    uint8_t action;
    uint8_t owned;         // after this call
    uint8_t wanted;
    uint8_t revalidated;   // the bit had been cleared by someone else
    uint8_t borrowed;      // wanted, but held by someone else: nothing done
    uint8_t reserved[3];
};
static_assert(sizeof(engine_out) == 8, "engine_out layout");

engine_out decide(const engine_in& in);

struct request_record {
    patch::record_head head;   // flags = 1 when requested
    uint64_t published_ms;     // module clock
};
static_assert(sizeof(request_record) == 24, "request_record layout");

void publish(uint32_t epoch, uint64_t generation, bool requested, uint64_t now_ms);
void withdraw();               // the engine releases what it holds at its next call
// Online, game thread, every frame: this world waits with the host's, in Active mode too.
void hold_for_host(bool on);
bool held_for_host();          // asked for within HOST_FRESH_MS

// Any thread.
bool owned();                  // game thread writes, others read
bool enabled();                // attach found the game's functions as pinned

// frozen: reason 0 held after this tick with Wait set and in play, whoever holds it. p1_stock: the stock frontend up
// pauses with reason 0. at_ms: 0 never.
struct freeze_view {
    uint8_t frozen;
    uint8_t p1_stock;
    uint8_t reserved[6];
    uint64_t at_ms;
};
static_assert(sizeof(freeze_view) == 16, "freeze_view layout");
freeze_view freeze();
// held = reason 0's bit before the action.
bool frozen_after(const engine_in& in, const engine_out& out);

// Game thread, LIVE. `epoch` = the liveness epoch the dispatcher sampled.
void step(uint32_t epoch);
// Calls no game function; only counts a reason still held.
void step_dry();
// Stale liveness: give back or hand over a held reason; nothing is acquired. True when it held the reason on entry.
bool release_if_owned();

// False: the engine never calls anything and co-op menus never pause Wait.
bool attach(uintptr_t image_base);

struct counters {
    volatile uint64_t steps;
    volatile uint64_t acquired;
    volatile uint64_t released;
    volatile uint64_t handed_over;
    volatile uint64_t borrowed;
    volatile uint64_t revalidated;
    volatile uint64_t unreadable;   // nothing done
    volatile uint64_t stale;        // another epoch, or too old
    volatile uint64_t dry_owned;
    volatile uint64_t prologue_mismatch;
    volatile uint64_t published;
    volatile uint64_t stale_released;  // by release_if_owned()
};
const counters* stats();

struct game_fns {
    void (*acquire)(int32_t reason, int32_t a, int32_t b, int32_t c, int32_t d, int32_t e);
    void (*release)(int32_t reason, int32_t all);
    void (*aggregate)();
    void (*clear_lock)();
};
void test_set_game_fns(const game_fns* fns);   // nullptr: the game's own
void test_set_image_base(uintptr_t image_base);
void test_set_owned(bool owned);
void test_force_enabled(int32_t forced);       // -1 = attach decides
void test_reset();
engine_out test_last();
const volatile uint32_t* test_owned_address(); // emulator tests read the flag out of module memory
patch::record_slot<request_record>& slot();

}
