// Pure seat rules, run on the co-op thread and again on the game thread. P1 always has a character; a held one is swapped;
// a benched seat takes only a free one. A member that is acting can be taken, as in the stock leader select.
#pragma once

#include <stdint.h>

#include "ilc/bridge_abi.h"

namespace ilc::party {

constexpr uint32_t SEATS = ILC_SEATS;
constexpr uint32_t ACTIVE_SEATS = ILC_ACTIVE_SEATS_MAX;
constexpr uint32_t SLOTS = 4;            // active party slots
constexpr uint16_t MEMBER_NONE = 0xFFFF;
constexpr uint16_t REGULARS = 6;         // party ids 0..5
constexpr uint8_t NO_SEAT = 0xFF;

constexpr bool is_regular(uint32_t member) { return member < REGULARS; }

// flags: SEATF_*.
struct seats_view {
    uint16_t member[SEATS];
    uint16_t flags[SEATS];
};

// able per slot: unknown counts as 0 (a change needs proof).
struct party_view {
    uint16_t current[SLOTS];
    uint16_t ui[SLOTS];
    uint32_t leader;          // 0xFFFF none
    uint8_t able[SLOTS];      // alive, not KO, Stone or X-Zone
};

enum change_kind : uint8_t {
    KIND_NONE = 0,
    KIND_ALREADY = 1,
    KIND_LEADER = 2,          // leader change
    KIND_SWAP_P1 = 3,         // leader change
    KIND_SWAP_GUESTS = 4,
    KIND_TAKE_FREE = 5,       // its previous member goes back to the AI
};

// Also the game-thread operation's own result codes (<= -16).
enum change_refusal : int32_t {
    CHANGE_OK = 0,
    REFUSE_BAD_SEAT = -16,
    REFUSE_NOT_REGULAR = -17,
    REFUSE_NOT_IN_PARTY = -18,      // both layouts
    REFUSE_UNAVAILABLE = -19,       // the member, or the one handed over in a swap, cannot lead now
    REFUSE_BENCHED = -21,
    REFUSE_P1_UNSTABLE = -22,       // P1's character is not the native leader (KO promotion, pending change)
    REFUSE_DUPLICATE = -23,         // seats are not one member each (stale record)
};

struct change_plan {
    uint8_t kind;
    uint8_t seat;
    uint8_t other;            // the seat that gives the member up, NO_SEAT otherwise
    uint8_t target_slot;
    uint16_t target;
    uint16_t released;        // MEMBER_NONE when benched
    uint16_t new_leader;      // MEMBER_NONE: no leader change
    uint16_t reserved;
    uint32_t mask;            // bit s: seat s gets after[s]
    uint16_t after[SEATS];
};
static_assert(sizeof(change_plan) == 24, "change_plan layout (host tests read it)");

// Takes part but controls nothing because no member was free.
bool benched(const seats_view& s, uint32_t seat);
bool picker_allows(uint32_t seat, uint32_t member, uint32_t p1_member);
// -1 if not in both layouts.
int32_t slot_in_party(const party_view& p, uint32_t member);
// On refusal the plan is zeroed apart from seat/target.
int32_t plan_change(const seats_view& s, const party_view& p, uint32_t seat, uint32_t target, change_plan* out);
bool same_plan(const change_plan& a, const change_plan& b);

}
