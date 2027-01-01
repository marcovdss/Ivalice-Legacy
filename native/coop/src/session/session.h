// Session core, co-op thread only. The session epoch moves at every world boundary in either direction, so an epoch
// match does not mean the world is valid: anything touching world objects must check GATE_WORLD. Exceptions that read
// no world object through the record: input isolation and TW-01 (each documents it). Seats beyond ILC_ACTIVE_SEATS_MAX stay empty.
#pragma once

#include <stdint.h>

#include "ilc/bridge_abi.h"
#include "patch/detour.h"
#include "session/game_facts.h"
#include "session/handoff.h"
#include "session/policy.h"

namespace ilc::session {

constexpr uint64_t SCAN_INTERVAL_MS = 250;   // full actor scans while nothing changes
constexpr uint32_t FIRST_EPOCH = 1;          // never 0 once started

enum phase : uint8_t {
    PHASE_STOPPED = 0,
    PHASE_NO_WORLD = 1,   // title screen, boot, game over, quitting
    PHASE_LOADING = 2,    // party or area still settling
    PHASE_CUTSCENE = 3,
    PHASE_MENU = 4,       // a native menu or modal interaction owns the screen
    PHASE_FIELD = 5,
    PHASE_PARTY_DOWN = 6, // every active party actor is down
};
// GET_SEATS reports the phase as ilc_session_state.
static_assert(static_cast<uint32_t>(PHASE_STOPPED) == static_cast<uint32_t>(ILC_SESSION_NOT_RUNNING), "phase value");
static_assert(static_cast<uint32_t>(PHASE_NO_WORLD) == static_cast<uint32_t>(ILC_SESSION_NO_WORLD), "phase value");
static_assert(static_cast<uint32_t>(PHASE_LOADING) == static_cast<uint32_t>(ILC_SESSION_LOADING), "phase value");
static_assert(static_cast<uint32_t>(PHASE_CUTSCENE) == static_cast<uint32_t>(ILC_SESSION_CUTSCENE), "phase value");
static_assert(static_cast<uint32_t>(PHASE_MENU) == static_cast<uint32_t>(ILC_SESSION_MENU), "phase value");
static_assert(static_cast<uint32_t>(PHASE_FIELD) == static_cast<uint32_t>(ILC_SESSION_FIELD), "phase value");
static_assert(static_cast<uint32_t>(PHASE_PARTY_DOWN) == static_cast<uint32_t>(ILC_SESSION_PARTY_DOWN), "phase value");
static_assert(ILC_ENUM_COUNT(ILC_SESSION_STATES) == 7, "every phase has a session state");

// record_head.flags
enum gate_bit : uint32_t {
    GATE_WORLD = 0x0001,          // coherent world, not loading, no cutscene
    GATE_P1_GAMEPLAY = 0x0002,
    GATE_GAMEPLAY = 0x0004,       // P1 and every guest character in session are present
    GATE_MOVEMENT = 0x0008,       // session rule; per-seat steering is in the seat flags
    GATE_CAMERA = 0x0010,
    GATE_P1_MENU = 0x0020,
    GATE_GUEST_MENU = 0x0040,     // per seat: SEATF_MENU
    GATE_LOGICAL = 0x0080,        // co-op on and some guest is under manual control
    GATE_SHARED_CAMERA = 0x0100,  // at least two live roles to frame
    GATE_GUESTS_MOVE = 0x0200,    // some guest steers
    GATE_INTERACTION = 0x0400,    // towns included
    GATE_PARTY_DOWN = 0x0800,     // the game's recovery owns input
};

enum fact_bit : uint32_t {
    FACT_TOWN = 0x01,
    FACT_CHOCOBO = 0x02,
    FACT_MENU = 0x04,
    FACT_MODAL = 0x08,
    FACT_CONTROL = 0x10,
    FACT_SUMMON = 0x20,
    FACT_SCAN_OK = 0x40,
    FACT_GOES_ON = 0x80,          // friends play on while P1 is in a menu or a talk
};

enum seat_flag : uint16_t {
    SEATF_IN_SESSION = 0x0001,    // P1 always; a guest that is configured and playing
    SEATF_MANUAL = 0x0002,        // playing, not parked, not toggled off
    SEATF_COHERENT = 0x0004,      // in both party layouts
    SEATF_ACTOR = 0x0008,         // actor and physics pointers valid for this pass
    SEATF_ALIVE = 0x0010,         // clear + SEATF_ALIVE_KNOWN = down
    SEATF_ALIVE_KNOWN = 0x0020,   // without SEATF_ACTOR: read from the member's battle record
    SEATF_WALKS = 0x0040,         // valid with SEATF_ACTOR
    SEATF_STEERS = 0x0080,        // committed to steer this pass
    SEATF_LEADER = 0x0100,
    SEATF_MENU = 0x0200,
    SEATF_KO_PROMOTED = 0x0400,   // the game made it leader because P1 is down
    SEATF_BENCHED = 0x0800,       // playing but no character was free
    SEATF_REMOTE = 0x1000,        // played by a friend in a game of their own
};

struct seat_entry {
    uint16_t flags;
    uint16_t member;           // party id, MEMBER_NONE
    uint8_t party_slot;        // 0..3, 0xFF unknown
    uint8_t reserved[3];
    uint32_t handle;
    uint32_t actor_generation; // 0 = no incarnation
    uint64_t actor;            // compare only; never dereference outside the probe
    uint64_t phys;
};
static_assert(sizeof(seat_entry) == 32, "seat_entry layout");

// Down by its battle record while the scan has no body for it (a fallen body drifts off its physics).
inline bool down_without_body(const seat_entry& e)
{
    return (e.flags & SEATF_ACTOR) == 0 && e.member != facts::MEMBER_NONE &&
           (e.flags & (SEATF_ALIVE_KNOWN | SEATF_ALIVE)) == SEATF_ALIVE_KNOWN;
}

// Wait-free via record_slot.
struct session_record {
    patch::record_head head;   // epoch = session epoch, flags = gate bits, generation = session generation
    uint32_t world_epoch;
    uint32_t facts;
    uint32_t location;         // LOCATION_NONE
    uint16_t leader;           // MEMBER_NONE
    uint8_t phase;
    uint8_t reason;
    seat_entry seat[SEATS];
};
static_assert(offsetof(session_record, head) == 0 && sizeof(session_record) == 32 + 32 * SEATS,
              "session_record layout");

// character: ilc_character (0..5, AUTO, NONE).
struct seat_config {
    uint8_t character[SEATS];
    uint8_t has_input;         // bit s: seat has a pad or the keyboard
    uint8_t parked;
    uint8_t enabled;           // the kill switch clears it
    uint8_t remote;            // bit s: a friend in another game has the seat
};
static_assert(sizeof(seat_config) == 8, "seat_config layout");

// Co-op thread.
void start(uintptr_t image_base, uint64_t now_ms);   // epoch FIRST_EPOCH, phase NO_WORLD, record published
void configure(const seat_config& cfg);              // applied at the next step
void configure_from_settings(const ilc_settings& s);
void set_live_parked(uint32_t parked_seats);         // bit s = seat s
void set_live_enabled(bool enabled);                 // false = co-op off from the next step
// `remote`: bit s, seats of friends in games of their own; they need no pad. `alone`: this game is such a friend's.
void set_online_seats(uint32_t remote, bool alone);
uint32_t seats_with_pad();                           // bit s, from the settings
void step(uint64_t now_ms);
void stop();                                         // detours fall back to stock

// Any thread.
uint32_t epoch();                                    // 0 before start
// epoch_cause bits, world_reason in bits 8..15 (0 before the first bump).
enum epoch_cause_bit : uint32_t {
    EPOCH_NOW_VALID = 0x01, EPOCH_WAS_VALID = 0x02, EPOCH_NEW_WORLD = 0x04, EPOCH_LOADING = 0x08, EPOCH_CUTSCENE = 0x10,
};
uint32_t epoch_cause();
uint64_t generation();
bool read(session_record* out);
patch::record_slot<session_record>& slot();
// Bit m = member m (0..5) is controlled by a person: the leader and every manual seat's member. 0 without a record.
uint8_t human_members(const session_record& rec);
uint8_t human_members();

// Game-thread follow requests for released characters; the movement subsystem drains them.
struct pending_effect {
    uint32_t epoch;
    uint32_t reserved;
    effect fx;
};
uint32_t take_effects(pending_effect* out, uint32_t max);

// A seat change the party subsystem made on the game thread, adopted without the identity settle if the world agrees
// (same epoch and leader, members in both layouts). A read that still shows the old leader holds it for a few steps.
struct adoption {
    uint32_t seq;              // non-zero
    uint32_t epoch;
    uint32_t mask;             // bit s: seat s now controls member[s]
    uint16_t member[SEATS];
    uint16_t leader;
    uint16_t reserved;
};
constexpr uint32_t ADOPTION_TRIES = 5;   // steps a lagging world read may hold a posted change
void post_adoption(const adoption& a);   // any thread; a newer post replaces an unapplied one
uint32_t adopted_seq();                  // any thread; 0 none
uint32_t adoptions_dropped();

struct counters {
    volatile uint64_t steps;
    volatile uint64_t scans;
    volatile uint64_t epoch_bumps;
    volatile uint64_t generation_bumps;
    volatile uint64_t identity_adoptions;
    volatile uint64_t acquires_refused;
    volatile uint64_t effects_dropped;
    volatile uint64_t reads;
    volatile uint64_t read_failures;
};
const counters* stats();

// P1 on the game's own battle frontends; the frontend's arming rule drives it. P1's own frontends never stop the
// guests' menus or steering. Any thread.
void set_p1_native(bool on);
bool p1_native();

struct debug_view {
    world_sample world;
    world_view view;
    identity configured;
    identity live;
    lifecycle life;
    uint32_t world_epoch;
    uint32_t session_epoch;
    uint64_t generation;
    uint32_t effects_total;
    uint32_t phase;
    party_actors party;
    ownership owners;
};
void test_debug(debug_view* out);
void test_reset();
// -1 = follow the patch layer; 0 / 1 = forced.
void test_force_movement_live(int32_t value);

}
