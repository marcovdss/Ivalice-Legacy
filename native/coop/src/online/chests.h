// A friend's game has the chests the host's game has. Game thread only.
#pragma once

#include <stdint.h>

#include "online/scene.h"
#include "session/reader.h"

namespace ilc::online {

struct chest_calls {
    void (*show)(uintptr_t thread, uint8_t on);
    void (*no_sign)(uintptr_t thread, int32_t kind);
};
chest_calls chest_calls_at(uintptr_t image_base);

// The host's: one bit for the number of every chest that stands here and is still closed.
uint32_t chests_here(session::game_reader& r);
// An area of a friend's game sets one up: true = it stands. `visit` is another number for every area the friend is brought to.
bool chest_comes(const scene& s, uint32_t visit, uintptr_t row, uintptr_t thread);
// Takes away those the host has opened.
void chests_step(const scene& s, uint32_t visit, const chest_calls& calls);

}
