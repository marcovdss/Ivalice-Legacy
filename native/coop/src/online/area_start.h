// What a friend's game does differently while an area of the host's world starts. Game thread.
#pragma once

#include <stdint.h>

namespace ilc::online {

void area_start_attach(uintptr_t image_base);   // at boot, before the hooks are armed

constexpr int8_t ANY_WEATHER = -1;
// Every area that starts has this weather of its map. ANY_WEATHER: the game rolls it, and may keep a script's.
void start_with_weather(int8_t slot);

enum start_hold : uint32_t {
    START_FREE = 0,
    START_LOADS = 1,       // it will wait
    START_WAITS = 2,       // every file is there, and no script of the area has run
};
// The next area that starts waits before its first script. False when another mod owns that point.
bool hold_start();
// On every step of a hold, or the area goes on by itself. False when it did.
bool keep_start_held();
// Any thread.
void let_start_go();
start_hold start_held();

// Co-op thread: whoever waits longer than DARK_MS can hold B or Esc for LEAVE_HOLD_MS to go home. Nothing can be drawn while an area loads.
constexpr uint64_t DARK_MS = 5000;
constexpr uint64_t LEAVE_HOLD_MS = 3000;
void leave_from_wait(uint64_t now);
bool test_leave_from_wait(bool waits, bool down, uint64_t now);

// Host tests: the game asks which files are left.
uint32_t test_files_left(uint32_t left);

}
