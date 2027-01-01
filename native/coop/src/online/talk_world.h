// The host's own talk (people, shops, crystals) stops only the host's character while friends are in this world. A story scene stops everybody.
#pragma once

#include <stdint.h>

namespace ilc::online {

void talk_world_attach(uintptr_t image_base);   // at boot, before the hooks are armed
// Game thread, every frame. `wanted`: friends are in this world.
void talk_world_frame(bool wanted);
// Any thread: the host talks and everybody else goes on.
bool talk_goes_on();
// Game thread: a script of the world runs this command, before it does.
void talk_runs_command(uint32_t word);

void test_talk_stops(void (*hold)(), void (*idle)());   // null = the game's own
// The hook bodies. Each returns what the dispatcher gets.
int32_t test_talk_suspends();
int32_t test_talk_ready(uint32_t* answer);

}
