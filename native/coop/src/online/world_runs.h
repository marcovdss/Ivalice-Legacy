// What a stop of the host's game still stops: a friend goes on, only the clock of the host's world waits here.
#pragma once

#include <stdint.h>

namespace ilc::online {

void world_runs_attach(uintptr_t image_base);   // at boot, before the hooks are armed
// A friend's game: the host's battle clock stands. Game thread, every frame.
void clock_waits(bool on);
bool clock_waiting();
// Where the game goes on after it asked, 0 = with its own answer.
uintptr_t test_clock_asked();

}
