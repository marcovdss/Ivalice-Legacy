// The units this game has on the field right now. Read only, game thread.
#pragma once

#include <stdint.h>

#include "online/stream.h"
#include "session/reader.h"

namespace ilc::online {

struct unit_here {
    uint32_t number;        // this game's handle
    uint8_t slot;           // party slot, above 3 for everybody else
    uintptr_t actor;
    uintptr_t battle;
};

using unit_fn = void (*)(void* self, const unit_here& u);

// From the start of an area change until the new area starts. The game names the new place at once, with the old units still there.
bool area_loads(session::game_reader& r);
// The place everybody stands in. False while an area loads.
bool area_here(session::game_reader& r, uint32_t* location);
// False when the list cannot be read. Nobody is gone then.
bool each_unit(session::game_reader& r, unit_fn visit, void* self);
// Everything but the place. `layout` names the party members.
bool who_is(session::game_reader& r, const unit_here& u, const uint16_t* layout, unit_in_record* out);
// The place in the area's list of foes this actor fills now. NO_SLOT for the party and everybody else without one.
// The covers of foe_facts.h that are still on this foe.
uint8_t cover_of(session::game_reader& r, uintptr_t actor);
uint8_t slot_of(session::game_reader& r, uintptr_t actor);
bool layout_here(session::game_reader& r, uint16_t* out);
bool roster_here(session::game_reader& r, uint16_t* out);
bool leader_here(session::game_reader& r, uint16_t* member);
bool gambits_here(session::game_reader& r, uint16_t member, uint8_t* on);
// Status time counts 300 a second, times the timing scale.
uint32_t time_scale(session::game_reader& r);
bool read_place(session::game_reader& r, uintptr_t actor, move_entry* out);
// The row of an action in this game's table, 0 none.
uintptr_t action_row(session::game_reader& r, uint16_t action);
constexpr uint32_t ROW_EFFECT = 0x24;        // u16
bool is_class_skill(uint16_t action);
// What a class skill looks like now: the chain it would close changes it. 0 for any other action.
uint16_t skill_effect(session::game_reader& r, uint16_t action);

struct action_here {
    uint16_t action;        // above ACTION_LAST: walks, waits or nothing
    uint8_t phase;
    uint32_t target;
};
bool read_action(session::game_reader& r, uintptr_t actor, action_here* out);
// The word an action keeps for one of its targets, the outcome in its low byte. 0: `target` is not one of them.
uintptr_t outcome_of(session::game_reader& r, uintptr_t actor, uintptr_t target);
bool read_values(session::game_reader& r, uintptr_t battle, uint32_t scale, unit_record* out);

}
