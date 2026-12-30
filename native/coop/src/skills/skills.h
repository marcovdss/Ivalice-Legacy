// Class skills on the Quickening rows: a row whose cinematic flag is clear gets its targets and hits like any other
// action (SK-01). A vanilla row keeps the vanilla path.
#pragma once

#include <stdint.h>

#include "patch/patch_engine.h"
#include "session/reader.h"

namespace ilc::skills {

// False when the site is not hooked: Lua then converts no row.
bool attach(uintptr_t image_base);
// The site is hooked, armed and not faulted now. Any thread.
bool live();
// Category 6 without the cinematic flag, read from the row the game uses. False when unreadable.
bool class_skill(session::game_reader& r, uint16_t action);

// Whether the actor stands still because the battle waits for its class skill.
bool holds_battle(uint64_t actor_flags, uint16_t action);

// Game thread, mid-function: touches only its registers and the action row.
int32_t sk01(patch::ctx* c, uint32_t epoch);
// The leader's stick stays locked for the whole class skill, not only for its motion.
int32_t sk02(patch::ctx* c, uint32_t epoch);

int32_t test_row();
int32_t test_lock_row();
void test_reset();

}
