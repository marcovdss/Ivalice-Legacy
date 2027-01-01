// Groups: Foes and Neutrals (world actors), Party (HUD order), Reserve. Foes are unit types 1, 4 (mimics) and 7 (hunts),
// Neutrals type 3; active, not hidden, not blocked by the extended battle block, alive, within 24 units on X/Z.
// Copies get the game's letter (instance 1..26 = A..Z), else A, B, ... by scan order. A revival targets only KO members;
// KO and stoned members need rule bits 6 and 7. Reserve comes from the default and menu layouts only while both agree.
// The cursor keeps its candidate across refreshes; remedies start on the first member carrying a status they cure.
#pragma once

#include <stdint.h>

#include "menu/catalog.h"
#include "menu/model.h"

namespace ilc::targets {

constexpr uint32_t ACTOR_CAP = 256;      // nearest first after filtering
constexpr uint16_t INSTANCE_UNREAD = 0xFFFF;
constexpr uint32_t CANDIDATE_CAP = 96;   // all groups together
constexpr uint32_t PARTY_SLOTS = 4;
constexpr uint32_t RESERVE_SLOTS = 5;    // layout slots 4..8
constexpr uint32_t LAYOUT_ENTRIES = 9;
constexpr uint16_t MEMBER_NONE = 0xFFFF;

enum snapshot_flag : uint8_t {
    SNAP_ACTIVE = 0x01,
    SNAP_HIDDEN = 0x02,
    SNAP_BLOCKED = 0x04,     // extended battle block says untargetable
    SNAP_RECORDS = 0x08,     // battle record and extended block present
};

struct actor_snapshot {
    uint32_t handle;
    uint8_t unit_type;       // low nibble of the unit block's type
    uint8_t flags;
    uint16_t instance;       // the copy number the game shows, 0 = none
    uint32_t hp;
    uint32_t status;         // timed | lasting
    float x, y, z;
    uint32_t reserved;
    uint64_t actor;
    uint64_t name;           // shared by copies of one foe
};
static_assert(sizeof(actor_snapshot) == 48, "actor_snapshot layout (host tests build it)");

// HUD order.
struct party_member {
    uint32_t handle;
    uint16_t member;
    uint8_t present;         // actor and record were read
    uint8_t reserved;
    uint32_t hp;
    uint32_t status;
    uint64_t actor;
};
static_assert(sizeof(party_member) == 24, "party_member layout");

struct picker_input {
    float issuer_x, issuer_y, issuer_z;
    uint32_t issuer_handle;
    uint32_t actor_count;
    uint32_t party_count;
    uint32_t reserve_count;
    uint32_t reserved;
    party_member party[PARTY_SLOTS];
    uint16_t reserve[RESERVE_SLOTS];
    uint16_t reserved2[3];
    actor_snapshot actors[ACTOR_CAP];
};

// From the pending action's catalog entry and action rule.
struct action_rules {
    uint16_t action;
    uint16_t rules;          // 0x40 KO allies, 0x80 stoned allies
    uint8_t groups;          // bit = menu::target_group
    uint8_t revive;          // only KO members are selectable
    uint8_t reserved[2];
};
static_assert(sizeof(action_rules) == 8, "action_rules layout");

enum candidate_flag : uint8_t {
    CF_SELECTABLE = 0x01,
    CF_ISSUER = 0x02,
};

struct candidate {
    uint32_t handle;         // 0 for a reserve member
    uint16_t member;         // MEMBER_NONE for world actors
    uint8_t group;
    uint8_t flags;
    uint8_t letter;          // 'A'..'Z' or 0
    uint8_t reserved;
    uint16_t number;         // a copy number past Z, or 0
    float distance;          // ground distance from the issuer, world actors only
    uint32_t status;
    uint64_t actor;          // compare only
    uint64_t name;           // world actors only
};
static_assert(sizeof(candidate) == 40, "candidate layout (host tests read it)");

struct candidate_list {
    uint16_t first[menu::TG_COUNT];
    uint16_t count[menu::TG_COUNT];
    uint16_t selectable[menu::TG_COUNT];
    uint16_t used;
    uint8_t truncated;                   // more than CANDIDATE_CAP
    uint8_t reserved;
    uint32_t reserved2;
    candidate c[CANDIDATE_CAP];
};

// Foes/Neutrals nearest first; Party in HUD order; Reserve in layout order.
void build_candidates(const picker_input& in, const action_rules& act, candidate_list* out);

// nullptr if none.
const candidate* selectable_at(const candidate_list& l, uint32_t group, uint32_t k);
// bit = target_group.
uint8_t available_groups(const candidate_list& l);

// 0 = not a remedy.
uint32_t remedy_mask(uint32_t action);

struct target_cursor {
    uint16_t action;         // 0xFFFF none
    uint8_t group;           // TG_COUNT none
    uint8_t fresh;           // the next refresh picks the default (issuer or remedy)
    uint8_t issuer_locked;   // resting on the issuer: follows it
    uint8_t reserved;
    uint16_t member;         // reserve: party id
    uint32_t handle;         // otherwise the handle
};
static_assert(sizeof(target_cursor) == 12, "target_cursor layout");

void cursor_reset(target_cursor* c);

enum sync_result : int32_t {
    SYNC_IDLE = 0,
    SYNC_OK = 1,
    SYNC_EMPTY = 2,          // no group of the action has a selectable candidate
};

// Moves to the first group with candidates when the current has none. Run after every refresh and target-mode event.
int32_t sync(menu::menu_model* m, target_cursor* c, const candidate_list& l);

// So the next refresh keeps a cursor move the model made.
void note_selection(const menu::menu_model& m, target_cursor* c, const candidate_list& l);

}
