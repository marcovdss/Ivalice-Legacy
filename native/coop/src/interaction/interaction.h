// Guests and the world: gateways, doors, chests, crystals, NPC talk, shops, loot. The game has one interaction source,
// target descriptor and consumer per frame; detours let a guest use them without taking P1's. P1 always takes the stock
// path. A pending area change (0x1EED064 != -1) refuses the window.
#pragma once

#include <stdint.h>

#include "ilc/bridge_abi.h"
#include "patch/detour.h"

namespace ilc::session {
class game_reader;
}

namespace ilc::interaction {

constexpr uint32_t SEATS = ILC_SEATS;
constexpr uint32_t ACTIVE_SEATS = ILC_ACTIVE_SEATS_MAX;
constexpr uint32_t SLOTS = ACTIVE_SEATS - 1;  // guest seats 1..ACTIVE_SEATS-1 -> slot seat-1

enum record_flag : uint32_t {
    IXF_GATEWAYS = 0x01,  // gateway passes and the collision class
    IXF_ROUTING = 0x02,   // private passes
    IXF_LOOT = 0x04,      // walk-over loot
};

struct ix_entry {
    uint64_t entry;       // compare only
    uint64_t skeleton;    // compare only
    uint32_t handle;
    uint16_t member;
    uint8_t seat;         // 1..ACTIVE_SEATS-1
    uint8_t active;
};
static_assert(sizeof(ix_entry) == 24, "ix_entry layout (host tests read it)");

struct ix_record {
    patch::record_head head;  // epoch = session epoch, flags = record_flag, generation = session generation
    uint32_t active;          // bit k: slot k is active
    uint32_t reserved;
    ix_entry slot[SLOTS];
};
static_assert(sizeof(ix_record) == 24 + 24 * SLOTS && sizeof(ix_record) <= 256,
              "small: copied at mid-function sites (inline copy limit: movement/planner.h)");

// Publication slots of the guest's last private pass that found anything.
struct ix_private {
    uint64_t resource[8];
    uint64_t text[8];
    uint32_t state[8];
    uint32_t handle[8];
    uint32_t tick;            // every registry pass counts
    uint32_t mark;            // 0 = never
    uint32_t source_handle;
    uint32_t epoch;
};
static_assert(sizeof(ix_private) == 208, "ix_private layout (host tests read it)");
constexpr uint32_t PRIVATE_STALE_PASSES = 4;  // a find older than this many registry passes is gone

enum policy : uint32_t {
    POLICY_LEADER = 1,    // door, crystal, switch: P1's leader must be free (the game animates it)
    POLICY_TREASURE = 2,  // a chest: only the guest's own entry is needed
    POLICY_NPC = 3,       // talk and its shops: the exact NPC scan from the guest
};

enum request_state : uint32_t { REQ_IDLE = 0, REQ_ARMED = 1, REQ_CLAIMED = 2, REQ_DONE = 3 };

enum window_result : int32_t {
    WR_NONE = 0,
    WR_CONSUMED = 1,
    WR_TALK = 2,           // and the NPC is now in conversation
    WR_STALE = -16,        // another world or seat layout, or past its deadline
    WR_BLOCKED = -17,      // area change, UI off, interactions suppressed, event busy
    WR_P1_BUSY = -18,      // the consumer's gate refuses P1's actor (acting, menu up)
    WR_LEADER_BUSY = -19,  // P1's leader handles a weapon or plays an execution motion
    WR_OWNER_BUSY = -20,
    WR_SOURCE_GONE = -21,  // handle unresolved or no physics object
    WR_NO_TARGET = -22,
    WR_TARGET_STALE = -23, // target entry gone or torn down: the consumer was not called
    WR_GUARDS_OFF = -24,   // NPC guards not armed: no exact scan from a guest
};

struct request {
    volatile uint32_t state;
    uint32_t ticket;
    uint32_t epoch;
    uint32_t policy;
    uint32_t seat;
    uint32_t source_handle;
    uint32_t object_handle;   // object policies
    uint32_t object_state;
    uint64_t deadline_ms;     // module clock
    volatile int32_t result;  // written before state = DONE
    uint32_t target_handle;
    uint32_t touched;         // wrote (and restored) the game's interaction state
    uint32_t generation;      // low 32 bits of the session generation
};
static_assert(sizeof(request) == 56, "request layout (host tests read it)");
constexpr uint32_t REQUEST_TTL_MS = 250;

// Host tests may replace them.
struct game_calls {
    uint64_t (*resolve)(uint32_t handle);
    void (*generic_scan)(int32_t registry);
    void (*exact_scan)(int32_t registry);
    void (*build_handle)();
    void (*consumer)();
    int32_t (*gate)(int32_t mode);
    uint64_t (*auxiliary)(uint64_t entry);
    void (*gateway)();
    void (*update_object)(uint64_t registry, uint64_t entry);
    void (*update_actor)(uint64_t registry, uint64_t entry);
};

struct counters {
    volatile uint64_t steps;
    volatile uint64_t published;
    volatile uint64_t presses;
    volatile uint64_t requests;
    volatile uint64_t requests_expired;   // never claimed before the deadline
    volatile uint64_t results[12];        // index = result >= 0 ? result : -result - 13
    volatile uint64_t holds;
    volatile uint64_t holds_ended[5];     // by hold_end
    volatile uint64_t gateway_passes;     // MV-07
    volatile uint64_t gateway_skipped;    // MV-07: P1's handle, area pending, no handle
    volatile uint64_t class_rewritten;    // MV-08
    volatile uint64_t private_passes;     // IX-01
    volatile uint64_t private_finds;
    volatile uint64_t windows;            // IX-20
    volatile uint64_t guard_hits;         // IX-17..19
    volatile uint64_t loot_owned;         // LT-01
    volatile uint64_t menu_opens;         // CONFIRM that found nothing and asked for the guest's menu
};

// Before gtq::seal. All or nothing: on failure nothing stays armed.
bool attach();

void start(uintptr_t image_base, uint64_t now_ms);
void step(uint64_t now_ms);
void stop();  // also cancels a waiting request and ends the hold

patch::record_slot<ix_record>& slot();
// 0 = Player 1 / nobody; input isolation reads it.
uint32_t menu_driver();
// Those CONFIRM presses go to the menu, never to interaction. Counts only for `epoch`.
void set_menu_seats(uint32_t epoch, uint32_t seats);
uint32_t menu_seats(uint32_t epoch);  // 0 for any other epoch
// Order: interaction, NPC talk, then the guest's battle menu. Taking clears it; counts only for `epoch`.
uint32_t take_menu_opens(uint32_t epoch);
// Bit s: held still by a request in flight or a hold.
uint32_t hold_seats(uint32_t epoch);
// Frontend id 10 active, read through the probe.
bool shop_open_now();
// 0 = none.
uintptr_t resolve_handle(session::game_reader& r, uint32_t handle);
bool sleeping_mimic_handle(session::game_reader& r, uint32_t handle);
const counters* stats();

int32_t mv07(patch::ctx* c, uint32_t epoch);
void mv07_after(patch::ctx* c, uint32_t epoch);
int32_t mv08(patch::ctx* c, uint32_t epoch);
int32_t ix01(patch::ctx* c, uint32_t epoch);
int32_t ix02(patch::ctx* c, uint32_t epoch);
int32_t ix03(patch::ctx* c, uint32_t epoch);
int32_t ix04(patch::ctx* c, uint32_t epoch);
int32_t ix05(patch::ctx* c, uint32_t epoch);
int32_t ix06(patch::ctx* c, uint32_t epoch);
int32_t ix07(patch::ctx* c, uint32_t epoch);
int32_t ix08(patch::ctx* c, uint32_t epoch);
int32_t ix09(patch::ctx* c, uint32_t epoch);
int32_t ix10(patch::ctx* c, uint32_t epoch);
int32_t ix17(patch::ctx* c, uint32_t epoch);
int32_t ix18(patch::ctx* c, uint32_t epoch);
int32_t ix19(patch::ctx* c, uint32_t epoch);
int32_t ix20(patch::ctx* c, uint32_t epoch);
int32_t lt01(patch::ctx* c, uint32_t epoch);
void guest_scan(int32_t registry);
int32_t row_of(const char* id);

struct debug_view {
    uint32_t pass_active;     // game thread
    uint32_t pass_slot;
    uint64_t pass_entry;
    uint32_t guard_active;
    uint32_t driver;
    uint32_t hold_active;
    uint32_t hold_seat;
    uint32_t hold_opened;
    uint32_t hold_target;
    uint32_t last_end;
    int32_t last_result;
    uint32_t last_policy;
};
void test_debug(debug_view* out);
void test_reset();
void test_set_image_base(uintptr_t image_base);
void test_set_calls(const game_calls* calls);           // nullptr = the game's functions
void test_set_presses(uint32_t (*source)(uint32_t epoch)); // bit s = seat s pressed CONFIRM; nullptr = live input
void test_set_pass(uint32_t active, uint32_t slot, uint64_t entry);
void test_set_guard(uint32_t active);
void test_publish(const ix_record& r);
void test_withdraw();
bool test_private(uint32_t slot, ix_private* out);
void test_publish_private(uint32_t slot, const ix_private& p);
request* test_request();
void test_fail_attach(bool fail);  // arms its rows, then fails and disarms them (the boot's fallback)
void test_note_menu_open(uint32_t epoch, uint32_t seats);  // as a CONFIRM that found nothing

}
