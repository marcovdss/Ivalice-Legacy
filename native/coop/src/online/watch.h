// Reads the host's world and tells what changed as records. No game writes or calls. Game thread only.
#pragma once

#include <stdint.h>

#include "online/stream.h"
#include "session/reader.h"

namespace ilc::online {

constexpr uint64_t WATCH_SCAN_MS = 100;    // everything
constexpr uint64_t WATCH_PLACES_MS = 50;   // where everybody stands
constexpr uint64_t WATCH_AGAIN_MS = 1000;  // unchanged units too: a lost last step heals
constexpr uint64_t WATCH_CHECK_MS = 5000;

using tell_fn = void (*)(void* self, const record& r);

// The next step tells everything from the start, for a friend who just came.
void watch_restart();
// The host loaded a save or started a new game.
void watch_new_world();
// Every step of a host: an area can change while nobody watches, even to itself. True while one loads.
bool watch_jumps(session::game_reader& r);
// Call it only while there is a world; tells nothing while an area loads.
void watch_step(session::game_reader& r, uint64_t now, tell_fn tell, void* self);
// Units beyond UNITS_MAX, which friends never hear of.
uint32_t watch_left_out();
// The area friends were told last. False before the first.
// The number the next area gets that the host enters.
uint8_t watch_next_world();
bool watch_area(uint32_t* location, uint32_t* world);
uint8_t watch_visit();
// Friends hear once more what this member wears.
void watch_gear_again(uint16_t member);
void watch_member_again(uint16_t member);
void watch_sheet_again(uint16_t member);

}
