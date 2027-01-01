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

// An order of this player that the host's unit has not begun yet.
struct own_order_here {
    bool on;
    uint16_t action;
    uint32_t target;        // this game's handle
    uint64_t since;
};

struct perform_state {
    uint32_t acts;          // the last action that was dealt with
    uint8_t tries;
    bool stopped;
    bool rolled;            // the outcome went in
    own_order_here next;    // the brain has not taken it yet
    own_order_here runs;    // charges, and strikes only once the host says so
    bool refused;           // by the host: the last one ends
};

constexpr uint64_t ALONE_MS = 2000;   // an order the host says nothing about ends then

// `target`: this game's handle, 0 not here, and its actor.
void perform(session::game_reader& r, perform_state& p, const scene_unit& u, uintptr_t actor, uint32_t target, uintptr_t target_actor, const perform_calls& calls, uint64_t ms);
struct own_orders {
    uint32_t begun;         // the host began them too
    uint32_t after_ms;      // all of them together
    uint32_t refused;
    uint32_t alone;         // no word from the host
};
// Since the last call.
own_orders perform_counts();
// This player's own order, before the host has heard of it. `target`: this game's handle.
void perform_first(session::game_reader& r, perform_state& p, uintptr_t actor, uint32_t target, uint16_t action, const perform_calls& calls);

}
