// What the player reads about Online, and names from Steam and from other computers made harmless.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "ilc/bridge_abi.h"

namespace ilc::online {

// At most ILC_ONLINE_NAME_CHARS ASCII characters. Accented letters lose the accent; other letters, control codes and the
// signs of text tags, Lua patterns and markup become "?". A name without a letter or digit becomes "Player".
void clean_name(const char* raw, size_t cap, uint8_t (&out)[ILC_ONLINE_NAME_MAX]);

// The same for a line of any length, which keeps its letters or gets a "?". Always ends with a zero byte.
void clean_line(char* text, size_t size);

template <size_t N>
void clean_line(char (&text)[N])
{
    clean_line(text, N);
}

// What a player reads about their own session.
const char* sentence(uint32_t reason);

// What a player reads while a session has nothing else to say.
const char* state_sentence(uint32_t state);

// What the host reads about one friend: the name, then this. nullptr for a reason without one.
const char* about_friend(uint32_t reason);

template <size_t N>
void set_text(uint8_t (&out)[N], const char* a, const char* b = "")
{
    const char* const parts[] = {a, b};
    size_t n = 0;
    for (const char* part : parts) {
        for (; *part != '\0' && n + 1 < N; ++part) {
            out[n++] = static_cast<uint8_t>(*part);
        }
    }
    for (; n < N; ++n) {
        out[n] = 0;
    }
}

}
