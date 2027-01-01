// Speed Mode of the two games. A friend's game runs at the host's, or everything in it falls behind.
#pragma once

#include <stdint.h>

#include "session/reader.h"

namespace ilc::online {

constexpr uint8_t PACE_MODES = 3;   // normal, x2, x4

// The mode this game runs in now.
uint8_t pace_here(session::game_reader& r);
// Game steps per frame in that mode.
uint32_t pace_rate(uint8_t mode);
void pace_set(session::game_reader& r, uint8_t mode);
// Every step of a friend's game, `held` while the host's world is shown. Afterwards the friend's own game goes on at normal speed.
void pace_follow(session::game_reader& r, uint8_t mode, bool held);

}
