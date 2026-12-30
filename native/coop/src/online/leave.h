// Exits online: the first player there starts a countdown. The area changes when everybody stands in an exit or the time is up.
#pragma once

#include <stdint.h>

#include "online/stream.h"

namespace ilc::online {

constexpr uint32_t LEAVE_MS = LEAVE_SECONDS * 1000u;
constexpr uint32_t LEAVE_TICK_MS = 100;   // the most one tick counts: a menu or a slow frame takes nothing off the time

// Host, game thread, every field tick: how many of the players stand in an exit. False = the game must not look for one now.
bool may_leave(uint32_t here, uint32_t of, uint64_t now);
// `of` is 0 while nobody waits.
leave_record leaving();
void leave_clear();

}
