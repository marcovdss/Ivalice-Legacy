// Counts how often a world starts: a loaded save or a new game, never a change of area.
#pragma once

#include <stdint.h>

namespace ilc::online {

void world_start_attach(uintptr_t image_base);   // at boot, before the hooks are armed
void world_start_watch(bool on);    // while hosting
uint32_t world_starts();
bool world_starts_seen();           // false while it is off, or another mod owns that place

void test_world_started();   // as if WS-01 had run

}
