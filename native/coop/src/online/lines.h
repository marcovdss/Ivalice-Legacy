// Lines of the game's battle log that only the host's game writes: rewards, thefts, traps, magick fields, what foes say.
#pragma once

#include <stdint.h>

#include "online/scene.h"
#include "session/reader.h"

namespace ilc::online {

// A line as the host's game posts it: battle records instead of numbers.
struct posted_line {
    uint8_t id;
    uint16_t quiet;
    uintptr_t who;
    uintptr_t a;
    uintptr_t b;
    int32_t values[LINE_VALUES];
};
using line_fn = void (*)(void* self, const posted_line& l);

// Host. Any thread; off forgets what was noted.
void lines_listen(bool on);
// Game thread: every line once, in order.
void lines_take(line_fn each, void* self);

// The game's own function: whom it is about, the number of the line, its values.
using post_fn = void (*)(uintptr_t who, uint32_t id, const void* values);
post_fn post_at(uintptr_t image);
// Friend, after the hits.
void lines_show(session::game_reader& r, const scene& s, post_fn post);
void lines_skip(const scene& s);

}
