// Doors, gates and switches of an area stand in a friend's game as they do in the host's. Game thread only.
#pragma once

#include <stdint.h>

#include "online/scene.h"
#include "session/reader.h"

namespace ilc::online {

struct door_calls {
    void (*range)(int32_t part, float from, float to);
    void (*time)(int32_t part, float at);
    void (*repeat)(int32_t part, uint32_t on);
    void (*rate)(int32_t part, float rate);
    void (*on)(int32_t part, uint32_t on);
    void (*play)(uint8_t registry, int32_t mover);
    void (*stop)(int32_t mover);
    void (*allow)(int32_t effect, int32_t on);
    void (*allow_far)(int32_t effect, uint8_t on);
    void (*effect)(int32_t effect, int32_t on, uint32_t registry);
    uint64_t (*send)(uint16_t effect, int32_t event);
    void (*sign)(uintptr_t object, uint32_t kind);
    void (*no_sign)(uintptr_t object, int32_t kind);
    void (*paths)();            // whoever walks looks for a new way
};
door_calls door_calls_at(uintptr_t image_base);

// How everything stands in this game. False while there is no area to read.
bool doors_here(session::game_reader& r, door_states* out);
using tell_doors_fn = void (*)(void* self, const record& r);
void doors_tell(const door_states& here, door_states* told, bool fresh, tell_doors_fn tell, void* self);
// `world` is another number for every area the friend is brought to.
void doors_step(session::game_reader& r, const scene& s, uint32_t world, const door_calls& calls, uint64_t now);

}
