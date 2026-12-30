// Pure per-seat planner. No input keeps the last heading with a zero command; a newly steered actor starts from its
// own headings so the body never snaps round. Outside the move gate the seat keeps its actor with a zero command.
#pragma once

#include <stdint.h>

#include "ilc/bridge_abi.h"
#include "movement/steering.h"
#include "patch/detour.h"
#include "session/session.h"

namespace ilc::movement {

constexpr uint32_t SEATS = ILC_SEATS;
constexpr uint32_t ACTIVE_SEATS = ILC_ACTIVE_SEATS_MAX;
constexpr uint32_t SLOTS = ACTIVE_SEATS - 1;  // guest seats 1..ACTIVE_SEATS-1 -> slot seat-1

enum steer_record_flag : uint32_t {
    STEERF_MOVE = 0x01,     // the session's guests-move gate
    STEERF_LOGICAL = 0x02,  // controlled actors are kept from the native follower AI
};

enum steer_entry_flag : uint8_t {
    ENTRY_ACTIVE = 0x01,
    ENTRY_MOVING = 0x02,
};

struct steer_entry {
    uint64_t actor;            // compare only
    uint64_t phys;             // compare only
    uint64_t root;             // compare only (actor +0x10 when sampled)
    float heading;             // physics +0xA4
    float visual;              // actor +0x15C, physics +0xA8
    float magnitude;           // physics +0xD0
    uint16_t member;
    uint8_t seat;              // 1..ACTIVE_SEATS-1
    uint8_t flags;
    uint32_t handle;
    uint32_t actor_generation;
};
static_assert(sizeof(steer_entry) == 48, "steer_entry layout (host tests read it)");

// head.flags = steer_record_flag.
struct steer_record {
    patch::record_head head;
    uint32_t active;           // bit k: slot k is ENTRY_ACTIVE
    uint32_t reserved;
    steer_entry slot[SLOTS];
};
static_assert(sizeof(steer_record) == 24 + 48 * SLOTS, "steer_record layout (host tests read it)");
// g++ -O2 inlines a fixed __builtin_memcpy up to 256 bytes as XMM moves; 512 becomes a UCRT call.
static_assert(sizeof(steer_record) <= 256, "kept small: copied at mid-function detour sites");

struct seat_input {
    uint8_t present;
    uint8_t walk_toggle;       // an edge, never an absorbed hold
    uint8_t flee;
    uint8_t hold;              // an interaction holds the character: no command
    uint16_t up, down, left, right;  // 0..65535
};
static_assert(sizeof(seat_input) == 12, "seat_input layout");

// Co-op thread, this tick.
struct actor_facts {
    uint8_t ok;                // the reads succeeded and the physics object is the session's
    uint8_t armed;             // actor +0x02 bit 7
    uint8_t execution;         // actor +0x00 bit 46, or its own class skill holds the battle
    uint8_t has_target;
    uint8_t headings_ok;       // finite; used when a seat starts steering
    uint8_t reserved[3];
    uint64_t root;             // actor +0x10
    float target_heading;      // toward the execution target
    float phys_heading;        // physics +0xA4
    float phys_visual;         // physics +0xA8
    uint32_t reserved2;
};
static_assert(sizeof(actor_facts) == 32, "actor_facts layout");

// A friend in another game: the way to where they stand, not a stick.
struct remote_input {
    uint8_t present;
    uint8_t reserved[3];
    float heading;
    float speed;               // physics +0xD0, 0 stands
};
static_assert(sizeof(remote_input) == 12, "remote_input layout");

struct plan_inputs {
    session::session_record session;
    seat_input input[SEATS];
    actor_facts actor[SEATS];
    uint8_t camera_ok;
    uint8_t reserved[3];
    float view[16];
    uint64_t now_ms;
    remote_input remote[SEATS];
};

struct slot_state {
    uint64_t actor;            // 0 = none
    uint64_t phys;
    uint32_t actor_generation;
    uint32_t world_epoch;
    double last_heading;
    double visual;
    uint8_t walk;              // survives losing and regaining the actor
    uint8_t reserved[7];
};

struct planner_state {
    uint64_t last_ms;          // 0 = no tick yet
    basis camera;
    camera_filter filter;
    slot_state slot[SLOTS];
};

struct plan_outputs {
    steer_record record;
    uint32_t flee_seats;       // bit s: seat s asks for flee
    uint32_t started;          // bit k: slot k started steering a new incarnation
    uint32_t waiting;          // bit k: actor facts missing, entry withheld
    uint32_t camera_accepted;  // 1 when the basis came from this tick's matrix
};

void planner_reset(planner_state& st);
void plan(planner_state& st, const plan_inputs& in, plan_outputs& out);

// -1 = none.
int32_t slot_of_root(const steer_record& r, uint64_t root);
int32_t slot_of_phys(const steer_record& r, uint64_t phys);
int32_t slot_of_actor(const steer_record& r, uint64_t actor);

}
