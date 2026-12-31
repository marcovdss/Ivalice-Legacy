// A friend's game has the traps the host's game has. Game thread only.
#pragma once

#include <stdint.h>

#include "online/scene.h"
#include "session/reader.h"

namespace ilc::online {

struct trap_calls {
    uintptr_t (*data)(int32_t registry, uint32_t block);           // the area's list of traps
    void (*place)(int32_t trap, float x, float z);
    void (*face)(int32_t trap, uint32_t face);
    uint64_t (*keep)(uintptr_t rolled, uint32_t area, uint32_t stand);
};
trap_calls trap_calls_at(uintptr_t image_base);

// The host's: one bit a trap that can still go off here. False while this area has not rolled any.
bool traps_here(session::game_reader& r, uint32_t* stand);
void traps_step(session::game_reader& r, const scene& s, const trap_calls& calls);

}
