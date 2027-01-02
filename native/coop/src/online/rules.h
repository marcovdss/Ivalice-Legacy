// The host's game settings. The scripts read and write them in the words behind the looks; see world_share.lua for the slots.
#pragma once

#include <stdint.h>

#include "online/scene.h"

namespace ilc::online {

enum rule_slot : uint32_t { RULE_JOB_GROWTH = 1 };   // the others mean something to the scripts only

// Host: whether the scripts have to fill the table. rules_here is false until they have.
void rules_want(bool want);
bool rules_here(rules_record* out);

// Friend. They stay through a change of area and count for as long as this game shows the host's world.
void rules_show(const scene& s);
void rules_skip();

// Any thread: this player's own value, or the host's while this game shows their world.
bool rule_on(uint32_t slot, bool own);

}
