// Stops this game's own decisions while another host's world is shown: choices of foes and gambits, rolls, hits, costs, rewards,
// distance removal and exits. Orders, walking and animations go on. Released, the game's own code runs untouched.
#pragma once

#include <stdint.h>

namespace ilc::online {

void world_hold_attach(uintptr_t image_base);   // at boot, before the hooks are armed
// All or none: false when another mod owns one of the points, and then nothing is held.
bool hold_world();
void release_world();
bool world_held();

}
