// Size, colour, effect and name that the scripts gave a foe. Each player's own game would roll them anew, so the host's are told.
// The scripts read and write them in the words behind those of visit.h; see foe_looks.lua.
#pragma once

#include <stdint.h>

#include "online/scene.h"

namespace ilc::online {

constexpr uint32_t LOOKS = UNITS_MAX;

// Host: whether the scripts have to fill the table, and what is in it.
void looks_want(bool want);
uint32_t looks_here(look_record* out);   // LOOKS of them; one may be half written, and is whole at the next look

// Friend.
void looks_show(const scene& s);
void looks_skip();

}
