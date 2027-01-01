// What a friend's game does differently while an area of the host's world starts. Game thread.
#pragma once

#include <stdint.h>

namespace ilc::online {

void area_start_attach(uintptr_t image_base);   // at boot, before the hooks are armed

constexpr int8_t ANY_WEATHER = -1;
// Every area that starts has this weather of its map. ANY_WEATHER: the game rolls it, and may keep a script's.
void start_with_weather(int8_t slot);

}
