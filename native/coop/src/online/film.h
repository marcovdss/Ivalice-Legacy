// A friend sees the films of the story when the host does. The host decides when one is skipped. Game thread only.
#pragma once

#include <stdint.h>

#include "online/scene.h"
#include "session/reader.h"

namespace ilc::online {

struct film_calls {
    int32_t (*state)();                        // film_state
    void (*load)(uint32_t number);
    void (*loaded)();                          // goes on from FILM_LOADS once picture and sound are there
    void (*start)();
    void (*stop)(int32_t fade);
    void (*hud)(int32_t show, uint32_t group);
    int32_t (*music_setting)();                // 0 to 100
    void (*volume)(float part, int32_t kind);
    void (*fade)(int32_t slot, int32_t frames, int32_t in, int32_t white);
};
film_calls film_calls_at(uintptr_t image_base);

// The host's. True when friends have to hear of it.
bool film_here(session::game_reader& r, bool at_title, film_record* out);
// The last one friends heard of still runs.
bool film_told();
// `shown`: this friend stands in a world of the host's. `loads`: an area does, or there is no world.
void film_step(const scene& s, bool shown, bool loads, const film_calls& calls, uint64_t now);
// A film of the host's still runs here.
bool film_busy();

}
