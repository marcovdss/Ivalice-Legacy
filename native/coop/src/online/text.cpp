#include "online/text.h"

#include <string.h>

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

// One character per UTF-8 sequence: continuation bytes vanish. Returns the length.
size_t reduce(const char* raw, size_t cap, char (&out)[ILC_ONLINE_NAME_MAX])
{
    size_t n = 0;
    for (size_t i = 0; i < cap && raw[i] != '\0' && n < ILC_ONLINE_NAME_CHARS; ++i) {
        const uint8_t c = static_cast<uint8_t>(raw[i]);
        if ((c & 0xC0) == 0x80 || (c == ' ' && n == 0)) {
            continue;
        }
        out[n++] = harmless(c) ? static_cast<char>(c) : '?';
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

const char* sentence(uint32_t reason)
{
    switch (reason) {
    case ILC_ONLINE_REASON_LEFT: return "The host left.";
    case ILC_ONLINE_REASON_LOST: return "The connection was lost.";
    case ILC_ONLINE_REASON_KICKED: return "The host removed you.";
    case ILC_ONLINE_REASON_REFUSED: return "The host said no.";
    case ILC_ONLINE_REASON_NO_ANSWER: return "The host did not answer.";
    case ILC_ONLINE_REASON_WRONG_PASSWORD: return "The code is wrong. Copy it from your friend again.";
    case ILC_ONLINE_REASON_VERSION: return "You and the host have different versions of the mod.";
    case ILC_ONLINE_REASON_FULL: return "The party is full.";
    case ILC_ONLINE_REASON_NOT_FOUND: return "No game answered. Check that the host is open and the code is the same.";
    case ILC_ONLINE_REASON_BAD_DATA: return "The other game sent something wrong. Try again.";
    case ILC_ONLINE_REASON_NO_STEAM: return "Steam is not running.";
    case ILC_ONLINE_REASON_STEAM_FAILED: return "Steam could not connect. Try again.";
    case ILC_ONLINE_REASON_PORT_TAKEN: return "Another program on this PC is in the way. Close other copies of the game.";
    case ILC_ONLINE_REASON_SOCKET: return "Windows did not allow the connection.";
    case ILC_ONLINE_REASON_MEMORY: return "The PC has no memory left for this.";
    case ILC_ONLINE_REASON_CRYPTO: return "Windows could not protect the connection.";
    case ILC_ONLINE_REASON_MISSING: return "Online files are missing or from another version.";
    case ILC_ONLINE_REASON_COOP_OFF: return "Online needs co-op to be on.";
    case ILC_ONLINE_REASON_NO_CODE: return "Copy your friend's party code first.";
    case ILC_ONLINE_REASON_CLIPBOARD_HELD: return "Another program is using the clipboard. Try again.";
    case ILC_ONLINE_REASON_IN_SESSION: return "Leave the current session first.";
    case ILC_ONLINE_REASON_LOCAL_OFF: return "This way to join is only for tests.";
    case ILC_ONLINE_REASON_NO_PLAYER: return "That player is no longer there.";
    case ILC_ONLINE_REASON_IN_GAME: return "Connect on the title screen, before you load a save.";
    case ILC_ONLINE_REASON_NOT_HOSTING: return "Host a game first.";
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
