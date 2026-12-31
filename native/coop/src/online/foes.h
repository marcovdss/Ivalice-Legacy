// A friend's game has the foes the host has: the host's come in at their places, others leave. Game thread only.
#pragma once

#include <stdint.h>

#include "online/scene.h"
#include "session/reader.h"

namespace ilc::online {

struct foe_calls {
    void (*use_group)(uintptr_t thread, int32_t group, int32_t keep);
    void (*bind_group)(uintptr_t registry, uintptr_t thread, uint32_t kind, uint32_t group);
    void (*cancel)(uintptr_t thread, int32_t level, int32_t how);
    void (*start)(uintptr_t thread);
    void (*reset_slot)(uintptr_t slot);
    void (*removed)(uintptr_t actor, int32_t by);
    void (*despawn)(uintptr_t actor, int32_t keep);
    void (*rise)(uintptr_t actor);
    void (*unmask)(uintptr_t thread);
    uint32_t (*hidden)(uintptr_t actor);
    void (*show)(uintptr_t thread, uint8_t on);
};
foe_calls foe_calls_at(uintptr_t image_base);

void foes_clear();
// Only while the spawners decide nothing and both games stand in the same area. Looks a few times a second.
void foes_step(session::game_reader& r, const scene& s, const foe_calls& calls, uint64_t now);
// Where the game removes foes nobody is near: takes this one out when the host has none in its slot.
void foe_updated(uintptr_t thread);

}
