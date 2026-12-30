#include "online/password_file.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <string.h>

#include "ilc/bridge_abi.h"
#include "online/online.h"

namespace ilc::online {
namespace {

constexpr wchar_t NAME[] = L"\\" ILC_PASSWORD_FILE;
constexpr char FRESH[] = "; The online password. You and your friends write the same one here, save the file, then host or connect.\r\n"
                         "password = \r\n";
constexpr char KEY[] = "password";
constexpr DWORD LONGEST_FILE = 4096;

wchar_t g_path[600];   // "" = unknown

struct piece {
    const char* at;
    size_t n;
};

bool blank(char c)
{
    return c == ' ' || c == '\t' || c == '\r';
}

// All of it when the character is not there.
size_t length_to(piece p, char c)
{
    size_t n = 0;
    while (n < p.n && p.at[n] != c) {
        ++n;
    }
    return n;
}

piece trimmed(piece p)
{
    while (p.n != 0 && blank(p.at[0])) {
        ++p.at;
        --p.n;
    }
    while (p.n != 0 && blank(p.at[p.n - 1])) {
        --p.n;
    }
    return p;
}

// The rest of a "password = ..." line.
bool after_key(piece line, piece* value)
{
    constexpr size_t N = sizeof(KEY) - 1;
    if (line.n < N || _strnicmp(line.at, KEY, N) != 0) {
        return false;
    }
    const piece rest = trimmed({line.at + N, line.n - N});
    if (rest.n == 0 || rest.at[0] != '=') {
        return false;
    }
    *value = trimmed({rest.at + 1, rest.n - 1});
    return true;
}

// The first "password =" line, else the first line that is no comment.
piece find(piece text)
{
    piece first = {};
    if (text.n >= 3 && memcmp(text.at, "\xEF\xBB\xBF", 3) == 0) {
        text = {text.at + 3, text.n - 3};
    }
    while (text.n != 0) {
        const size_t n = length_to(text, '\n');
        const piece line = trimmed({text.at, n});
        const size_t used = n < text.n ? n + 1 : n;
        text = {text.at + used, text.n - used};
        if (line.n == 0 || line.at[0] == ';' || line.at[0] == '#') {
            continue;
        }
        piece value;
        if (after_key(line, &value)) {
            return value;
        }
        first = first.n == 0 ? line : first;
    }
    return first;
}

// Both games must see the same bytes, so only UTF-8 counts.
bool usable(piece p)
{
    uint32_t more = 0;   // bytes the character still needs
    for (size_t i = 0; i < p.n; ++i) {
        const uint8_t c = static_cast<uint8_t>(p.at[i]);
        const bool inside = (c & 0xC0) == 0x80;
        if (c < 0x20 || c == 0x7F || c >= 0xF8 || inside != (more != 0)) {
            return false;
        }
        more = inside ? more - 1 : c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
    }
    return more == 0 && p.n < ILN_NAME_MAX;
}

void write_fresh()
{
    const HANDLE file = CreateFileW(g_path, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        WriteFile(file, FRESH, sizeof(FRESH) - 1, &written, nullptr);
        CloseHandle(file);
    }
}

}

void attach_password_file(const wchar_t* x64_dir)
{
    g_path[0] = L'\0';
    size_t n = x64_dir != nullptr ? wcslen(x64_dir) : 0;
    while (n != 0 && x64_dir[n - 1] != L'\\' && x64_dir[n - 1] != L'/') {
        --n;
    }
    if (n < 2 || n + sizeof(NAME) / sizeof(wchar_t) > sizeof(g_path) / sizeof(wchar_t)) {
        return;
    }
    memcpy(g_path, x64_dir, (n - 1) * sizeof(wchar_t));
    memcpy(g_path + n - 1, NAME, sizeof(NAME));
    write_fresh();
}

uint32_t read_password(char (&out)[ILN_NAME_MAX])
{
    out[0] = '\0';
    const HANDLE file = g_path[0] == L'\0' ? INVALID_HANDLE_VALUE
                                           : CreateFileW(g_path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                                         nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        if (g_path[0] != L'\0') {
            write_fresh();
        }
        return ILC_ONLINE_REASON_NO_PASSWORD;
    }
    char text[LONGEST_FILE];
    DWORD got = 0;
    const bool read = ReadFile(file, text, sizeof(text), &got, nullptr) != 0;
    CloseHandle(file);
    uint32_t reason = ILC_ONLINE_REASON_BAD_PASSWORD;
    if (read && length_to({text, got}, '\0') == got) {   // a zero byte: saved as UTF-16
        const piece p = find({text, got});
        if (p.n == 0) {
            reason = ILC_ONLINE_REASON_NO_PASSWORD;
        } else if (usable(p)) {
            memcpy(out, p.at, p.n);
            out[p.n] = '\0';
            reason = ILC_ONLINE_REASON_NONE;
        }
    }
    wipe(text, sizeof(text));
    return reason;
}

}
