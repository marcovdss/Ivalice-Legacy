// A unit of a friend's game does what the host's unit does. Nothing it does has an effect while the world is held.
#pragma once

#include <stdint.h>

#include "online/scene.h"
#include "session/reader.h"

namespace ilc::online {

// The game's order for later, which its brain takes, and its start of an action at once. Both know the target by its handle.
using order_fn = int32_t (*)(uintptr_t actor, uint32_t target, uint32_t seat, uint32_t action, uint32_t follow);
using start_fn = int32_t (*)(uintptr_t actor, uintptr_t command, uint32_t action, uint32_t target, uint32_t cancel);

struct perform_calls {
    order_fn order;
    start_fn start;
    uintptr_t wait_command;
};

struct perform_state {
    uint32_t acts;          // the last action that was dealt with
    uint8_t tries;
    bool stopped;
    bool rolled;            // the outcome went in
};

// `target`: this game's handle, 0 not here, and its actor.
void perform(session::game_reader& r, perform_state& p, const scene_unit& u, uintptr_t actor, uint32_t target, uintptr_t target_actor, const perform_calls& calls);

}
