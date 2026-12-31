// What the party owns: items, equipment, loot, gil, and the bits of magicks, technicks, gambits, key items and Espers.
#pragma once

#include <stdint.h>

#include "online/scene.h"
#include "session/reader.h"

namespace ilc::online {

constexpr uint32_t BAG_BYTES = 0x83C;
constexpr uint64_t BAG_LOOK_MS = 300;

struct bag_block {
    uint8_t bytes[BAG_BYTES];
    uint32_t gil;
};
bool bag_here(session::game_reader& r, bag_block* out);
uint16_t bag_amount(const bag_block& b, uint32_t place);

using tell_bag_fn = void (*)(void* self, const record& r);
// Host. `told` is what the friends know; `fresh` sends all of it.
void bag_tell(const bag_block& here, bag_block* told, bool fresh, tell_bag_fn tell, void* self);

// The game's own function, which keeps the lists of the menus right. It never goes below what is worn.
using bag_add_fn = int32_t (*)(uint16_t id, int32_t amount, int32_t set, int32_t mode, int32_t flags);
// Friend, only while the host's world is shown and after its gear.
void bag_follow(session::game_reader& r, const scene& s, bag_add_fn add, uint64_t now);
void bag_skip();

}
