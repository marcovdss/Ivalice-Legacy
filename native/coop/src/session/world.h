// Read-only world sampling; untrusted values are UNKNOWN, never a new fact.
#pragma once

#include <stdint.h>

#include "session/reader.h"

namespace ilc::session {

// UNKNOWN is a transient read gap, not a "no".
enum tri : int8_t { T_UNKNOWN = -1, T_NO = 0, T_YES = 1 };

constexpr tri tri_of(bool b) { return b ? T_YES : T_NO; }

struct world_sample {
    uint8_t roots;           // battle state, location and control blocks all read
    uint8_t control_enabled; // 0 during cutscenes and scripted dialogue
    uint8_t menu_open;
    uint8_t modal_active;    // dialog, shop, chest message
    uint8_t town;            // runtime flag or area metadata
    uint8_t chocobo;
    uint8_t location_read;
    uint8_t p1_battle_menu;  // the open frontend is P1's own battle menu, leader select or command tree
    uint32_t leader;         // 0xFFFF = none, also when unread
    uint32_t kept;           // bit s: this friend goes on while P1 is in a menu or a talk. The session's, not read from the game
    uint64_t battle_state;   // 0 = none
    uint16_t current[facts::LAYOUT_ENTRIES];  // MEMBER_NONE = empty
    uint16_t ui[facts::LAYOUT_ENTRIES];
    uint32_t location_current;                // LOCATION_NONE when unread
    uint32_t location_ui;
    uint8_t p1_native;       // the session's switch, not read from the game (diagnostic)
    uint8_t reserved2[3];
};
static_assert(sizeof(world_sample) == 72, "world_sample layout (host tests read it)");

void sample_world(game_reader& r, world_sample* out);
// 0 while a script has taken the control away. False when it cannot be read.
bool control_here(game_reader& r, uint8_t* on);

struct party_actor {
    uint32_t index;   // = the low 16 bits of its handle
    uint32_t handle;
    uint64_t actor;
    uint64_t phys;
};
static_assert(sizeof(party_actor) == 24, "party_actor layout");

// By party slot; a slot with no actor or two claimants (rebuild) is empty.
struct party_actors {
    party_actor slot[4];
    uint32_t found;
    uint32_t scanned;
    uint8_t manager_ok;  // pointer and count read and plausible
    uint8_t reserved[7];
};
static_assert(sizeof(party_actors) == 112, "party_actors layout");

void scan_party(game_reader& r, party_actors* out);

// O(1) re-check of a cached slot: same entry, actor, handle and party slot. False means rescan.
bool party_slot_holds(game_reader& r, uint32_t slot, const party_actor& cached);

// NO: the manager is stable and no entry vouches for it. UNKNOWN: a read failed where it could be listed.
tri actor_in_party(game_reader& r, uintptr_t actor);

// 0 when unreadable.
uintptr_t actor_physics(game_reader& r, uintptr_t actor);

// The timed word read before and after the lasting word must agree.
bool battle_status(game_reader& r, uintptr_t battle, uint32_t* status_out);

tri actor_alive(game_reader& r, uintptr_t actor);          // HP > 0 and no KO bit
// The same test on the member's record in the battle state; UNKNOWN for a blank or unread record.
tri member_alive(game_reader& r, uintptr_t battle_state, uint16_t member);
tri actor_walks(game_reader& r, uintptr_t actor);          // no status that stops walking
tri actor_command_blocked(game_reader& r, uintptr_t actor); // a status that refuses ordinary commands
tri actor_berserk(game_reader& r, uintptr_t actor);
// HP > 0 and no command-refusing status. Berserk blocks unless berserk_steerable (the movement gate patch is live).
tri actor_leads(game_reader& r, uintptr_t actor, bool berserk_steerable);

}
