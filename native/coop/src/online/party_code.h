// The party code: "ILC-" and 20 characters of Crockford base32 in groups of five, 100 random bits.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace ilc::online {

constexpr size_t CODE_LETTERS = 20;
constexpr size_t CODE_CHARS = 4 + CODE_LETTERS + 3;

struct party_code {
    char text[CODE_CHARS + 1];
};

bool new_code(party_code* out);   // false: Windows gave no random bytes

// Clipboard text: spaces around it, lower case and missing dashes are fine, anything else is refused.
bool read_code(const wchar_t* text, size_t n, party_code* out);

}
