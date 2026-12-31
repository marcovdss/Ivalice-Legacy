#include "online/text.h"

#include <string.h>

#include "online/password_file.h"

namespace ilc::online {
namespace {

bool letter_or_digit(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
}

bool harmless(uint8_t c)
{
    return c >= 0x20 && c < 0x7F && strchr("{}<>\\%$|^`\"", c) == nullptr;
}

// The plain letter of each accented one from `first` on; a digit names an entry of PAIRS.
struct letters {
    uint32_t first;
    uint32_t count;
    const char* plain;
};

template <size_t N>
constexpr letters range(uint32_t first, const char (&plain)[N])
{
    return {first, N - 1, plain};
}

constexpr letters LETTERS[] = {
    range(0xC0, "AAAAAA1CEEEEIIIIDNOOOOO?OUUUUY65aaaaaa2ceeeeiiiidnooooo?ouuuuy7y"
                "AaAaAaCcCcCcCcDdDdEeEeEeEeEeGgGgGgGgHhHhIiIiIiIiIi??JjKkkLlLlLl?"
                "?LlNnNnNn?NnOoOoOo34RrRrRrSsSsSsSsTtTtTtUuUuUuUuUuUuWwYyYZzZzZz?"),
    range(0x1CD, "AaIiOoUuUuUuUuUu?AaAa????GgKkOoOo??j???Gg??NnAa????AaAaEeEeIiIiO"
                 "oOoRrRrUuUuSsTt??Hh??????AaEeOoOoOoOoYy"),
    range(0x1E00, "AaBbBbBbCcDdDdDdDdDdEeEeEeEeEeFfGgHhHhHhHhHhIiIiKkKkKkLlLlLlLlMm"
                  "MmMmNnNnNnNnOoOoOoOoPpPpRrRrRrRrSsSsSsSsSsTtTtTtTtUuUuUuUuUuVvVv"
                  "WwWwWwWwWwXxXxYyZzZzZzhtwy????8?AaAaAaAaAaAaAaAaAaAaAaAaEeEeEeEe"
                  "EeEeEeEeIiIiOoOoOoOoOoOoOoOoOoOoOoOoUuUuUuUuUuUuUuYyYyYyYy??????"),
};
constexpr char PAIRS[][3] = {"AE", "ae", "OE", "oe", "ss", "Th", "th", "SS"};

char plain_letter(uint32_t code)
{
    for (const letters& l : LETTERS) {
        if (code - l.first < l.count) {
            return l.plain[code - l.first];
        }
    }
    return '?';
}

// The character that starts at raw[0], 0 for a broken or a longer one.
uint32_t decode(const char* raw, size_t left)
{
    const auto next = [&](size_t i) { return i < left && (raw[i] & 0xC0) == 0x80 ? raw[i] & 0x3Fu : 0x100u; };
    const uint8_t c = static_cast<uint8_t>(raw[0]);
    if (c < 0x80) {
        return c;
    }
    const uint32_t second = next(1);
    if (c >= 0xC2 && c < 0xE0 && second < 0x100) {
        return (c & 0x1Fu) << 6 | second;
    }
    const uint32_t third = second < 0x100 ? next(2) : 0x100u;
    return c >= 0xE0 && c < 0xF0 && third < 0x100 ? (c & 0x0Fu) << 12 | second << 6 | third : 0;
}

// One character per UTF-8 sequence: continuation bytes and combining accents vanish. Returns the length.
size_t reduce(const char* raw, size_t cap, char (&out)[ILC_ONLINE_NAME_MAX])
{
    size_t n = 0;
    for (size_t i = 0; i < cap && raw[i] != '\0' && n < ILC_ONLINE_NAME_CHARS; ++i) {
        const uint8_t c = static_cast<uint8_t>(raw[i]);
        if ((c & 0xC0) == 0x80 || (c == ' ' && n == 0)) {
            continue;
        }
        const uint32_t code = decode(raw + i, cap - i);
        if (code >= 0x300 && code < 0x370) {
            continue;
        }
        const char plain = c < 0x80 ? static_cast<char>(c) : plain_letter(code);
        if (c >= 0x80 && plain >= '1' && plain <= '8') {
            const char* const pair = PAIRS[plain - '1'];
            out[n++] = pair[0];
            if (n < ILC_ONLINE_NAME_CHARS) {
                out[n++] = pair[1];
            }
        } else {
            out[n++] = harmless(static_cast<uint8_t>(plain)) ? plain : '?';
        }
    }
    while (n != 0 && out[n - 1] == ' ') {
        --n;
    }
    out[n] = '\0';
    return n;
}

bool readable(const char* text)
{
    for (; *text != '\0'; ++text) {
        if (letter_or_digit(*text)) {
            return true;
        }
    }
    return false;
}

}

void clean_name(const char* raw, size_t cap, uint8_t (&out)[ILC_ONLINE_NAME_MAX])
{
    char name[ILC_ONLINE_NAME_MAX];
    reduce(raw, cap, name);
    set_text(out, readable(name) ? name : "Player");
}

void clean_line(char* text, size_t size)
{
    size_t n = 0;
    for (; n + 1 < size && text[n] != '\0'; ++n) {
        text[n] = harmless(static_cast<uint8_t>(text[n])) ? text[n] : '?';
    }
    memset(text + n, 0, size - n);
}

const char* sentence(uint32_t reason)
{
    switch (reason) {
    case ILC_ONLINE_REASON_LEFT: return "The host left.";
    case ILC_ONLINE_REASON_LOST: return "The connection was lost.";
    case ILC_ONLINE_REASON_KICKED: return "The host removed you.";
    case ILC_ONLINE_REASON_REFUSED: return "The host said no.";
    case ILC_ONLINE_REASON_NO_ANSWER: return "The host did not answer.";
    case ILC_ONLINE_REASON_WRONG_PASSWORD: return "Your password is not the same as the host's.";
    case ILC_ONLINE_REASON_VERSION: return "You and the host have different versions of the mod.";
    case ILC_ONLINE_REASON_FULL: return "The party is full.";
    case ILC_ONLINE_REASON_NOT_FOUND: return "No game answered. Check that the host is open and the password is the same.";
    case ILC_ONLINE_REASON_BAD_DATA: return "The other game sent something wrong. Try again.";
    case ILC_ONLINE_REASON_NO_STEAM: return "Steam is not running.";
    case ILC_ONLINE_REASON_STEAM_FAILED: return "Steam could not connect. Try again.";
    case ILC_ONLINE_REASON_PORT_TAKEN: return "Another program on this PC is in the way. Close other copies of the game.";
    case ILC_ONLINE_REASON_SOCKET: return "Windows did not allow the connection.";
    case ILC_ONLINE_REASON_MEMORY: return "The PC has no memory left for this.";
    case ILC_ONLINE_REASON_CRYPTO: return "Windows could not protect the connection.";
    case ILC_ONLINE_REASON_MISSING: return "Online files are missing or from another version.";
    case ILC_ONLINE_REASON_COOP_OFF: return "Online needs co-op to be on.";
    case ILC_ONLINE_REASON_NO_PASSWORD: return "Write a password in " ILC_PASSWORD_FILE " in the game folder first.";
    case ILC_ONLINE_REASON_BAD_PASSWORD: return "The password is too long, or " ILC_PASSWORD_FILE " was not saved as UTF-8.";
    case ILC_ONLINE_REASON_IN_SESSION: return "Leave the current session first.";
    case ILC_ONLINE_REASON_LOCAL_OFF: return "This way to join is only for tests.";
    case ILC_ONLINE_REASON_NO_PLAYER: return "That player is no longer there.";
    case ILC_ONLINE_REASON_NO_WORLD: return "Load one of your saves first, then connect. You come back to it when you leave.";
    case ILC_ONLINE_REASON_NOT_HOME: return "Wait until you are back in your own game.";
    case ILC_ONLINE_REASON_BLOCKED: return "Another mod changes a part of the game that this needs.";
    default: return "";
    }
}

const char* state_sentence(uint32_t state)
{
    switch (state) {
    case ILC_ONLINE_STATE_FINDING: return "Looking for your friend's game.";
    case ILC_ONLINE_STATE_PROVING: return "Checking the password.";
    case ILC_ONLINE_STATE_ASKING: return "Waiting for the host to let you in.";
    case ILC_ONLINE_STATE_JOINED: return "Waiting for the host's world.";
    default: return "";
    }
}

const char* about_friend(uint32_t reason)
{
    switch (reason) {
    case ILC_ONLINE_REASON_LEFT: return " left.";
    case ILC_ONLINE_REASON_LOST: return " lost the connection.";
    case ILC_ONLINE_REASON_KICKED: return " was removed.";
    case ILC_ONLINE_REASON_REFUSED: return " was not let in.";
    case ILC_ONLINE_REASON_NO_ANSWER: return " got no answer.";
    case ILC_ONLINE_REASON_VERSION: return " has another version of the mod.";
    case ILC_ONLINE_REASON_BAD_DATA: return " was removed: that game sent something wrong.";
    default: return nullptr;
    }
}

}
