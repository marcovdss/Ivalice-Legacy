// The music of the host's world, also what an event starts.
#pragma once

#include <stdint.h>

#include "online/scene.h"
#include "session/reader.h"

namespace ilc::online {

constexpr uint32_t MUSIC_TRIES = 3;
constexpr uint64_t MUSIC_AGAIN_MS = 3000;
constexpr uint32_t MUSIC_SURE = 3;      // looks with the same answer
constexpr uint32_t SILENCE_SURE = 10;   // it is also quiet for a moment between two tracks

// The game's own functions.
struct music_calls {
    int64_t (*change)(int32_t track, int32_t fade, int32_t free_old, int32_t volume, int32_t resume);
    void (*fade_out)(int32_t track, int32_t frames, uint8_t volume);
    void (*free_later)(int32_t track, int32_t frames, int32_t faded);
    void (*free)(int32_t track);
};
music_calls music_calls_at(uintptr_t image);

// Host: true when friends have to hear of `out`.
struct music_told {
    bool told;
    int16_t track;
    int16_t seen;
    uint32_t looks;
};
bool music_tell(session::game_reader& r, music_told& t, int16_t* out);

// Friend, only while the host's world is shown. A script of this game may start its own a moment later, so it is looked at again.
void music_follow(session::game_reader& r, const scene& s, const music_calls& c, uint64_t now);
void music_skip();

}
