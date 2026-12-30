// A friend's own character: the leader of their own game. Their pad moves it at once, and the host's game follows.
#pragma once

#include <stdint.h>

#include "online/scene.h"
#include "session/reader.h"

namespace ilc::online {

constexpr uint64_t STEER_MS = 33;
constexpr uint64_t STEER_STANDING_MS = 250;
constexpr uint64_t LEADER_AGAIN_MS = 1000;   // the game may refuse a change of leader for a while

using send_fn = void (*)(void* self, const record& r);

void own_clear();
// Only while the host's world is shown. Asks this game for the right leader, and tells the host where they stand.
void own_step(session::game_reader& r, const scene& s, uint64_t now, send_fn send, void* self);
// NO_MEMBER unless the leader of this game is the character the host gave.
uint16_t own_member(session::game_reader& r, const scene& s);

}
