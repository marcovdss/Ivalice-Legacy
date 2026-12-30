// What the party wears. The host's game decides, and a friend's own choice in the Equip page is a wish.
#pragma once

#include <stdint.h>

#include "online/scene.h"
#include "session/reader.h"

namespace ilc::online {

constexpr uint64_t GEAR_LOOK_MS = 100;
constexpr uint32_t BODIES_TRIES = 5;

// The game's own functions. An id of 0xFFFF or 0x1000 (bare hands) counts as nothing in the bag.
struct gear_calls {
    int64_t (*put_on)(uint8_t member, int32_t slot, uint16_t item);   // asks for licence, stock and free hands
    int64_t (*put_on_listed)(int32_t place, int32_t slot, uint16_t item, uint32_t flags);   // the same by place in the party list
    int64_t (*back_in_bag)(uint16_t item);
    int64_t (*out_of_bag)(uint16_t item);
    int32_t (*in_bag)(uint16_t item);                                 // owned and worn by nobody
    int32_t (*add)(uint16_t item, int32_t count, int32_t set, int32_t mode, int32_t flags);
    uint64_t (*count_again)(uintptr_t record, uint32_t what);
    uintptr_t (*body_of)(uintptr_t record);
    void (*changed)(uintptr_t actor);                                 // drops its command, as in the menus
    void (*bodies)();                                                 // the models follow, over some frames
};
gear_calls gear_calls_at(uintptr_t image);

bool gear_here(session::game_reader& r, uint16_t member, uint16_t* worn);
bool same_gear(const uint16_t* a, const uint16_t* b);   // a slot one of the games does not have is no difference

// Host. A later wish for the same member takes the place of one that still waits.
void gear_wished(uint8_t seat, const gear_record& wish);
void gear_grant(session::game_reader& r, const gear_calls& c);

// Friend, only while the host's world is shown. gear_skip: it is not.
using tell_gear_fn = void (*)(void* self, const record& r);
void gear_follow(session::game_reader& r, const scene& s, const gear_calls& c, uint64_t now, tell_gear_fn tell, void* self);
void gear_skip();

void gear_clear();

}
