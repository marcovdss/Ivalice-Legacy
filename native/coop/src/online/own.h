// A friend's own character: the leader of their own game. Their pad moves it at once, and the host's game follows.
// What they choose in a menu goes to the host as a wish. Their own order charges here meanwhile, and its stroke waits for the host's.
#pragma once

#include <stdint.h>

#include "online/scene.h"
#include "session/reader.h"

namespace ilc::online {

constexpr uint64_t STEER_MS = 33;
constexpr uint64_t STEER_STANDING_MS = 250;
constexpr uint64_t DOWN_AGAIN_MS = 3000;     // their character is down, and the host had no other one
constexpr uint64_t LEADER_AGAIN_MS = 1000;   // the game may refuse a change of leader for a while, and the host takes a moment to agree to one

constexpr uintptr_t SET_GAMBITS = 0x311AF0;  // VA
constexpr uintptr_t UI_SOUND = 0x249C60;     // VA
constexpr uint32_t SOUND_NO = 5;             // the menus' answer to what cannot be done

// The game's own functions.
struct own_calls {
    void (*gambits)(uint8_t member, int32_t on);
    int32_t (*sound)(uint32_t id);
};
// STEER may be lost, a WISH not.
using send_fn = void (*)(void* self, const record& r);

void own_clear();
// Only while the host's world is shown. Asks this game for the right leader, tells the host where they stand and what else the player changed.
void own_step(session::game_reader& r, const scene& s, const own_calls& calls, uint64_t now, send_fn send, void* self);
// NO_MEMBER unless the leader of this game is the character the host gave.
uint16_t own_member(session::game_reader& r, const scene& s);
// What stands in front of them: the host's game looks for it. False: not their character.
bool own_use(session::game_reader& r, const scene& s, record* out);
// Handles of this game. False: not their character, or the host has no such target.
bool own_order(session::game_reader& r, const scene& s, uint32_t source, uint32_t target, uint8_t reserve, uint16_t action, record* out);

}
