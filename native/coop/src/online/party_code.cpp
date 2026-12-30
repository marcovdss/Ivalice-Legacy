#include "online/party_code.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <bcrypt.h>
#include <string.h>

#include "online/online.h"

namespace ilc::online {
namespace {

constexpr char LETTERS[] = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";
constexpr char PREFIX[] = "ILC";
constexpr size_t LONGEST_TEXT = 4096;
static_assert(sizeof(LETTERS) == 33);

bool blank(wchar_t c)
{
    return c <= 0x20 || c == 0xA0 || c == 0x200B || c == 0xFEFF;
}

char upper(wchar_t c)
{
    return c >= L'a' && c <= L'z' ? static_cast<char>(c - 32) : c < 0x80 ? static_cast<char>(c) : '\0';
}

// O, I and L are read as the digits they look like, as Crockford's alphabet has it. '\0' = not a letter of it.
char letter(char c)
{
    c = c == 'O' ? '0' : c == 'I' || c == 'L' ? '1' : c;
    return c != '\0' && strchr(LETTERS, c) != nullptr ? c : '\0';
}

void write(const char (&letters)[CODE_LETTERS], party_code* out)
{
    memcpy(out->text, "ILC", 3);
    char* p = out->text + 3;
    for (size_t i = 0; i < CODE_LETTERS; ++i) {
        if (i % 5 == 0) {
            *p++ = '-';
        }
        *p++ = letters[i];
    }
    *p = '\0';
}

}

bool new_code(party_code* out)
{
    uint8_t random[CODE_LETTERS];
    char letters[CODE_LETTERS];
    if (BCryptGenRandom(nullptr, random, sizeof(random), BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) {
        return false;
    }
    for (size_t i = 0; i < CODE_LETTERS; ++i) {
        letters[i] = LETTERS[random[i] & 31];
    }
    write(letters, out);
    wipe(random, sizeof(random));
    wipe(letters, sizeof(letters));
    return true;
}

bool read_code(const wchar_t* text, size_t n, party_code* out)
{
    if (n > LONGEST_TEXT) {
        return false;
    }
    while (n != 0 && blank(text[n - 1])) {
        --n;
    }
    size_t i = 0;
    while (i < n && blank(text[i])) {
        ++i;
    }
    char letters[CODE_LETTERS] = {};
    size_t prefix = 0;
    size_t count = 0;
    bool good = true;
    for (; i < n && good; ++i) {
        if (text[i] == L'-') {
            continue;
        }
        const char c = upper(text[i]);
        if (prefix < 3) {
            good = c == PREFIX[prefix++];
        } else {
            good = count < CODE_LETTERS && letter(c) != '\0';
            if (good) {
                letters[count++] = letter(c);
            }
        }
    }
    good = good && count == CODE_LETTERS;
    if (good) {
        write(letters, out);
    }
    wipe(letters, sizeof(letters));
    return good;
}

}
