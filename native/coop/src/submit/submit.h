// Battle-menu requests run as game-thread operations drained in UT-01; the co-op thread collects the result later.
// One slot per seat: IDLE -> QUEUED -> IDLE, or QUARANTINED past the deadline until the late or lost result clears it.
// Before each game call the operation re-proves epoch, issuer, target, status, availability and admission (0x303BD0).
// Dismiss uses the stock 0x3138D0, only for the seat whose summon was queued within 20 s of the Esper appearing.
// Combat indicator: first try 75 ms after submit, retries every 350 ms (400 ms for a starting node), gives up after 30 s.
#pragma once

#include <stdint.h>

#include "ilc/bridge_abi.h"
#include "menu/menus.h"
#include "menu/model.h"
#include "runtime/game_thread.h"
#include "targets/targets.h"

namespace ilc::submit {

constexpr uint32_t SEATS = 4;
constexpr uint16_t OP_MENU_ACTION = 17;      // runtime/game_thread.h table
constexpr uint16_t OP_MENU_GAMBITS = 18;
constexpr uint16_t OP_MENU_DISMISS = 19;
constexpr uint16_t OP_MENU_INDICATOR = 20;
constexpr uint16_t OP_MENU_SOUND = 21;

constexpr uint32_t ACTION_TTL_MS = 400;      // an older job is rejected, never run late
constexpr uint32_t WAIT_MS = ACTION_TTL_MS + gtq::EXPIRY_MARGIN_MS;  // no terminal result by then: quarantine
constexpr uint32_t INDICATOR_TTL_MS = 200;
constexpr uint32_t SOUND_TTL_MS = 100;
constexpr uint32_t INDICATOR_FIRST_MS = 75;
constexpr uint32_t INDICATOR_RETRY_MS = 350;
constexpr uint32_t INDICATOR_GRACE_MS = 400;
constexpr uint32_t INDICATOR_GIVE_UP_MS = 30000;
constexpr uint32_t SUMMON_OWNER_WINDOW_MS = 20000;
constexpr uint32_t HOVER_STALE_MS = 300;     // a hover not noted this long counts as the page closed
constexpr uint8_t OWNER_NONE = 0xFF;

// >= 1 done, <= -16 rejected.
enum op_result : int32_t {
    OPR_DONE = 1,
    OPR_GAMBITS_OFF = 1,
    OPR_GAMBITS_ON = 2,
    OPR_NO_NODE = 2,
    REJ_BAD_ARGS = -16,
    REJ_NO_WORLD = -17,          // session record is not the job's epoch/generation, or no world
    REJ_STALE_ISSUER = -18,      // the seat's character, handle or actor changed
    REJ_STALE_TARGET = -19,      // or the reserve member joined
    REJ_STATUS = -20,            // Berserk: anything but Attack
    REJ_UNAVAILABLE = -21,
    REJ_GAME_REFUSED = -22,
    REJ_NOT_OWNER = -23,         // the seat's character did not summon the Esper
    REJ_NO_SUMMON = -24,
    REJ_DISABLED = -25,          // game functions failed their check at attach
};
constexpr int32_t REJ_ADMISSION = -0x100;  // minus the admission code: -0x112..-0x115
constexpr int32_t REJ_GAMBIT = -0x200;     // minus a menu::gambit_result code: -0x210..-0x216

enum request_kind : uint8_t {
    RK_ACTION = 1,               // the issuer's own handle for self-only actions
    RK_RESERVE = 2,              // no world handle
    RK_DISMISS = 3,
    RK_GAMBITS = 4,
};

enum request_flag : uint8_t {
    RF_LICENSED = 0x01,          // magick or technick: availability check runs before the call
    RF_INDICATOR = 0x02,
    RF_WORLD = 0x04,             // Foes / Neutrals: must still be alive at the call
    RF_REVIVE = 0x08,            // a world target need not be alive
};

struct action_request {
    uint16_t action;
    uint8_t kind;
    uint8_t flags;
    uint32_t target;             // RK_ACTION
    uint64_t target_actor;       // compare only (RK_ACTION, not self)
    uint16_t reserve_member;     // party id (RK_RESERVE)
    uint16_t reserved[3];
};
static_assert(sizeof(action_request) == 24, "action_request layout (host tests build it)");

enum submit_status : int32_t {
    SUB_QUEUED = 1,
    SUB_BUSY = -1,               // previous request has no result yet
    SUB_QUARANTINED = -2,        // previous request timed out and its result has not come back
    SUB_NOT_SEAT = -3,
    SUB_NO_ISSUER = -4,
    SUB_NOT_LIVE = -5,           // subsystem may not act, or game functions failed their check
    SUB_FULL = -6,
    SUB_NO_WORLD = -7,
    SUB_BAD_REQUEST = -8,
    SUB_NOT_OWNER = -9,
    SUB_REFUSED = -10,
    SUB_GAMBITS_REFUSED = -11,   // code in the seat's gambit state
};

enum slot_state : uint8_t {
    SLOT_IDLE = 0,
    SLOT_QUEUED = 1,
    SLOT_QUARANTINED = 2,
};

struct slot_view {
    uint8_t state;
    uint8_t kind;                // in flight, or the last one
    uint16_t action;
    uint32_t ticket;
    uint32_t epoch;
    int32_t last_result;         // operation code or queue rejection
    uint64_t generation;
    uint64_t enqueued_ms;
    uint64_t deadline_ms;
    uint32_t completed;
    uint32_t quarantined;
    uint32_t released;
    uint32_t late_result;
};
static_assert(sizeof(slot_view) == 56, "slot_view layout (host tests read it)");

struct indicator_view {
    uint8_t active;
    uint8_t in_flight;
    uint16_t attempts;
    uint32_t source;
    uint32_t target;
    uint32_t ticket;
    uint64_t node;
    uint64_t next_try_ms;
    uint64_t attempt_ms;
    uint64_t deadline_ms;
    int32_t last;                // 1 shown, 2 expired, 3 cancelled, 0 none yet
    uint32_t reserved;
};
static_assert(sizeof(indicator_view) == 56, "indicator_view layout");

struct summon_view {
    uint8_t active;
    uint8_t owner;               // party id or OWNER_NONE
    uint8_t pending;             // party id from a summon request, or OWNER_NONE
    uint8_t source;              // 0 none, 1 the request, 2 fallback (leader or first regular)
    uint32_t reserved;
    uint64_t pending_until_ms;
};
static_assert(sizeof(summon_view) == 16, "summon_view layout");

struct counters {
    volatile uint64_t requests;
    volatile uint64_t queued;
    volatile uint64_t refused;        // busy, quarantined, no issuer, push refusals
    volatile uint64_t completed;
    volatile uint64_t quarantined;
    volatile uint64_t released;
    volatile uint64_t lost;           // the slot stays quarantined until the next epoch
    volatile uint64_t op_ran;
    volatile uint64_t op_rejected;
    volatile uint64_t indicators_shown;
    volatile uint64_t indicators_expired;
    volatile uint64_t indicators_cancelled;
    volatile uint64_t sounds;
    volatile uint64_t sounds_dropped;
    volatile uint64_t prologue_mismatch;
};

// Before gtq::seal(); false on a byte mismatch or taken op number, leaving every request refused.
bool attach(uintptr_t image_base);
bool enabled();

void start(uintptr_t image_base, uint64_t now_ms);
void configure_from_settings(const ilc_settings& s);   // per-seat menu sounds
void step(uint64_t now_ms);
void stop();

int32_t request(uint32_t seat, const action_request& rq, uint64_t now_ms);
int32_t request_dismiss(uint32_t seat, uint64_t now_ms);
// The result lands in sm->gambits and its sound plays.
int32_t request_gambits(uint32_t seat, menu::seat_menu* sm, uint64_t now_ms);
// EV_SUBMIT or EV_TOGGLE_GAMBITS; other events only play their sound. Returns a submit_status, or 0. A command that is
// refused, here or later on the game thread, plays the refusal sound and is logged.
int32_t handle_event(uint32_t seat, menu::seat_menu* sm, const menu::menu_event& e,
                     const targets::candidate_list& shown, uint64_t now_ms);

// 0 = none.
uint32_t sound_for(uint8_t event_kind);
// Dropped when the seat's sounds are off, the id is not allowed, or one is pending.
void play(uint32_t seat, uint32_t sound_id);
// Treasure-log chest sound, ignoring seat sound settings. False when this beat's slot is taken or the id is not in SOUND_IDS.
bool play_system(uint32_t sound_id);

// A new foe points the indicator at it; closing the page retires it unless a submit is in flight.
void hover(uint32_t seat, uint32_t foe, uint16_t action, uint64_t now_ms);

enum hover_act : uint8_t { HV_NONE = 0, HV_SHOW = 1, HV_RETIRE = 2, HV_FORGET = 3 };
struct hover_in {
    uint32_t shown;              // 0 none
    uint32_t now;                // 0 none or stale
    uint8_t submit_pending;
    uint8_t reserved[7];
};
// HV_FORGET: the submit owns the indicator.
uint8_t hover_decide(const hover_in& in);

struct aim_view {
    uint32_t hovered;            // 0 none or stale
    uint16_t hovered_action;
    uint16_t confirmed_action;   // 0 none
    uint32_t confirmed_target;
    uint32_t reserved;
    uint64_t hovered_ms;
    uint64_t confirmed_ms;
};
static_assert(sizeof(aim_view) == 32, "aim_view layout");
void read_aim(uint32_t seat, uint64_t now_ms, aim_view* out);

// OWNER_NONE if none; that seat's menu shows Dismiss instead of Mist.
uint32_t summon_owner();

const counters* stats();
void read_slot(uint32_t seat, slot_view* out);
void read_indicator(uint32_t seat, indicator_view* out);
void read_summon(summon_view* out);

int32_t op_action(const gtq::job& j);
int32_t op_gambits(const gtq::job& j);
int32_t op_dismiss(const gtq::job& j);
int32_t op_indicator(const gtq::job& j);
int32_t op_sound(const gtq::job& j);

// current = slots 0..3; leader = the native leader.
void summon_update(summon_view* s, bool active, const uint16_t current[4], uint32_t leader, uint64_t now_ms);
// final state 0/1, 0xFF unknown.
void gambit_outcome(int32_t result, int32_t* code, uint32_t* final_enabled);

struct game_fns {
    int32_t (*submit)(uint32_t issuer, uint32_t target, uint16_t action, uint32_t flag);
    int32_t (*reserve)(uint32_t issuer, uint32_t target, uint8_t member, uint16_t action, uint32_t flag);
    void (*dismiss)(uint32_t flag);
    int32_t (*admission)(uintptr_t actor, uint16_t action);
    int32_t (*available)(uint8_t member, uint16_t action, int32_t unused);
    int32_t (*query)(uint8_t member);
    void (*set)(uint8_t member, int32_t on);
    uintptr_t (*record)(uint8_t member);
    uintptr_t (*indicator)(uintptr_t ui, uint32_t source, uint32_t target);
    int32_t (*sound)(uint32_t id);
};
void test_set_game_fns(const game_fns* fns);   // nullptr: the game's own
void test_set_image_base(uintptr_t image_base);
void test_force_enabled(int32_t forced);       // -1 = attach decides
void test_reset();
void test_encode(uint32_t seat, const action_request& rq, uint32_t member, uint32_t handle, uint64_t actor,
                 uint64_t args[gtq::ARG_COUNT]);

}
