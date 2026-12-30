// Requested character changes and atomic hand-overs (PARTY). The co-op thread plans requests and queues one
// OP_PARTY_CHANGE job; the game thread re-plans, then in one callback calls leader setter 0x327850, publishes the
// steering remap and posts the change to the session. In towns an unseated roster member is planned from the default
// layout and given a body by the town rebuild in the same callback. The leader watcher catches external leader
// writes; one onto a guest's character while P1's can still lead becomes a P1/guest exchange.
#pragma once

#include <stdint.h>

#include "party/assign.h"
#include "party/remap.h"
#include "patch/detour.h"
#include "runtime/game_thread.h"

namespace ilc::party {

constexpr uint16_t OP_PARTY_CHANGE = 16;   // runtime/game_thread.h table
constexpr uint32_t CHANGE_TTL_MS = 200;
constexpr uint64_t REFUSED_NEWS_MS = 300;
constexpr uint64_t REQUEST_WAIT_MS = 5000; // a request that could not run by then ends (TIMED_OUT)
// Each town try runs the leader setter and its undo, both re-selecting the controlled actor (0x326500), so a failing
// rebuild is not retried every beat. The rebuild cannot go first: its bind (0x233CF0 -> TW-01) reads the leader.
constexpr uint64_t TOWN_RETRY_MS = 1000;
constexpr uint8_t TOWN_TRIES = 3;

// >= 1 done, assign.h refusals (-16..-23), and these.
enum op_result : int32_t {
    CHANGE_APPLIED = 1,
    CHANGE_ALREADY = 2,
    OP_NO_WORLD = -32,          // record missing, of another epoch, or no valid world
    OP_AREA_PENDING = -33,      // area change requested or in progress
    OP_ROSTER_EDIT = -34,       // a script is editing the party
    OP_NOT_FIELD = -35,         // field not ready, or a frontend menu is open
    OP_APPLY_PENDING = -36,     // a controlled-actor change already waits for this frame's end
    OP_MODE = -37,              // summon, chocobo or a scripted mode
    OP_LOCATION_MOVED = -38,    // location changed or reloading since the plan
    OP_STALE = -39,             // party, leader or seats differ from the plan
    OP_UNREADABLE = -40,
    OP_BAD_ARGS = -41,
    OP_SETTER_FAILED = -42,     // the leader did not read back as written
    OP_TOWN_BUSY = -43,         // town take: a re-materialize task is in flight, or no player control
    OP_TOWN_REBUILD = -44,      // town take: rebuild did not run (leader write undone);
                                // retried after TOWN_RETRY_MS, at most TOWN_TRIES times
};

enum request_state : uint8_t {
    REQ_IDLE = 0,
    REQ_WAITING = 1,            // planned again each step until it can be queued
    REQ_QUEUED = 2,
    REQ_DONE = 3,               // applied, or already so
    REQ_REFUSED = 4,            // a refusal waiting cannot fix
    REQ_TIMED_OUT = 5,
};

struct counters {
    volatile uint64_t steps;
    volatile uint64_t requests;
    volatile uint64_t pushed;
    volatile uint64_t push_refused;
    volatile uint64_t applied;           // game thread
    volatile uint64_t already;
    volatile uint64_t refused;           // game thread
    volatile uint64_t requests_refused;  // co-op thread
    volatile uint64_t requests_timed_out;
    volatile uint64_t leader_writes;     // game thread
    volatile uint64_t remaps;            // game thread
    volatile uint64_t remaps_retired;    // co-op thread
    volatile uint64_t remaps_expired;    // co-op thread, after REMAP_MAX_MS
    volatile uint64_t watcher_changes;   // game thread: the leader changed outside our jobs
    volatile uint64_t external_swaps;    // onto a guest's character: P1/guest exchange
    volatile uint64_t external_left;     // onto anyone else: left to the session's adoption
    volatile uint64_t ko_promotions;     // onto a guest's character while P1's could not lead
    volatile uint64_t watcher_after;     // after the stock UI tick
    volatile uint64_t town_rebuilds;     // rebuild for a member without a body
    volatile uint64_t town_takes;        // town take: a body first, then the change
};

// Before gtq::seal. False if registration fails (the boot then latches PARTY faulted).
bool attach();

void start(uintptr_t image_base, uint64_t now_ms);
void step(uint64_t now_ms);
void stop();
bool change_open();            // co-op thread: a request waits or its job is in flight
// Co-op thread: true once, within REFUSED_NEWS_MS, when a request_change was refused. A time out is not news.
bool take_refused(uint32_t seat, uint64_t now_ms);

// Any thread. Seat 0 is a leader change. The newest request per seat wins.
void request_change(uint32_t seat, uint32_t member);
const counters* stats();

// Game thread (UI tick).
void tick_before();            // before the drain, LIVE only
bool after_wanted();           // LIVE and PARTY may act
void tick_after(patch::ctx* c, uint32_t epoch);
int32_t op_change(const gtq::job& j);

struct request_view {
    uint8_t state;
    uint8_t target;
    uint8_t attempts;
    uint8_t town_fails;        // TOWN_TRIES ends the request
    int32_t last_result;       // last plan refusal, push status or job result
    uint32_t ticket;
    uint32_t reserved2;
};
struct debug_view {
    request_view seat[SEATS];
    uint32_t watcher_leader;   // 0xFFFF unknown
    uint32_t watcher_epoch;
    uint32_t remap_seq;
    uint32_t remap_retired;
    uint32_t adopted_seq;
    uint32_t posted_seq;
};
using setter_fn = void (*)(uint8_t member);
using ready_fn = int32_t (*)();
void test_set_game_fns(setter_fn setter, ready_fn field_ready);  // nullptr = the game's functions
void test_set_image_base(uintptr_t image_base);
void test_force_live(int32_t forced);  // -1 = the patch layer decides; 0/1 forced
void test_debug(debug_view* out);
void test_reset();
const volatile uint32_t* test_posted_seq();  // emulator tests read it
// Sequence 0 = never asked.
void test_api_request(uint32_t seat, uint32_t* seq, uint32_t* member);
void test_refuse(uint32_t seat, uint64_t now_ms);

}
