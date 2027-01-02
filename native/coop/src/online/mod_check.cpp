#include "online/mod_check.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <string.h>

#include "ilc/bridge_abi.h"

namespace ilc::online {
namespace {

constexpr wchar_t NAME[] = L"" ILC_MODS_FILE;
constexpr char PAGE[] = "https://www.nexusmods.com/finalfantasy12/mods/";
constexpr uint32_t REPORT_BYTES = 48u << 10;

struct companion {
    bool here;
    bool owed;       // this game's list
    bool came;       // theirs
    bool compared;
    uint32_t peer;
    mod_list theirs;
};

wchar_t g_path[640];   // "" = unknown
companion g_with[ILC_ONLINE_FRIENDS];
bool g_begun = false;  // the file holds this session's first report
char g_settings[72] = {};   // with a name before it, all of it fits the sentence of the Mod Menu

companion* find(uint32_t peer)
{
    for (companion& c : g_with) {
        if (c.here && c.peer == peer) {
            return &c;
        }
    }
    return nullptr;
}

// One mod, as both games know it.
struct entry {
    const mod_label* mine;
    const mod_label* theirs;
    uint32_t my_files;
    uint32_t their_files;
    uint32_t only_mine;
    uint32_t only_theirs;
    uint32_t changed;
    uint32_t settings;
};

// A mod's files carry the manager's name for it, its settings only the name of the file.
uint32_t place(entry* all, uint32_t* count, const mod_label& label, const mod_label* entry::* side)
{
    uint32_t at = 0;
    while (at < *count && !(all[at].mine != nullptr && same_mod(*all[at].mine, label)) && !(all[at].theirs != nullptr && same_mod(*all[at].theirs, label))) {
        ++at;
    }
    *count += at == *count ? 1 : 0;
    if (all[at].*side == nullptr || (all[at].*side)->nexus == 0) {
        all[at].*side = &label;
    }
    return at;
}

enum verdict : uint32_t { SAME = 0, NOT_HERE, NOT_THERE, OTHER_VERSION, OTHER_FILES, OTHER_SETTINGS, VERDICTS };

verdict judge(const entry& e)
{
    if (e.only_mine + e.only_theirs + e.changed != 0) {
        const bool versions = e.mine != nullptr && e.theirs != nullptr && e.mine->version[0] != '\0' && e.theirs->version[0] != '\0' &&
                              strcmp(e.mine->version, e.theirs->version) != 0;
        return e.my_files == 0 ? NOT_HERE : e.their_files == 0 ? NOT_THERE : versions ? OTHER_VERSION : OTHER_FILES;
    }
    return e.settings != 0 ? OTHER_SETTINGS : SAME;
}

struct writer {
    char* out;
    uint32_t room;
    uint32_t used;

    writer& s(const char* text)
    {
        for (; *text != '\0' && used + 1 < room; ++text) {
            out[used++] = *text;
        }
        out[used] = '\0';
        return *this;
    }

    writer& u(uint32_t v)
    {
        char digits[11] = {};
        uint32_t at = sizeof(digits) - 1;
        do {
            digits[--at] = static_cast<char>('0' + v % 10);
            v /= 10;
        } while (v != 0);
        return s(digits + at);
    }
};

void write_entry(writer& w, const entry& e, verdict v, const char* name)
{
    const mod_label& l = e.mine != nullptr && (e.mine->nexus != 0 || e.theirs == nullptr) ? *e.mine : *e.theirs;
    w.s("  ").s(l.name);
    if (v == OTHER_VERSION) {
        w.s(": you have ").s(e.mine->version).s(", ").s(name).s(" has ").s(e.theirs->version);
    } else if ((v == NOT_HERE || v == NOT_THERE) && l.version[0] != '\0') {
        w.s(" ").s(l.version);
    }
    if (l.nexus != 0) {
        w.s("   ").s(PAGE).u(l.nexus);
    }
    w.s("\r\n");
}

bool write_file(const char* text, uint32_t n, bool more)
{
    const HANDLE file = CreateFileW(g_path, more ? FILE_APPEND_DATA : GENERIC_WRITE, FILE_SHARE_READ, nullptr, more ? OPEN_ALWAYS : CREATE_ALWAYS,
                                    FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return false;
    }
    DWORD written = 0;
    const bool done = WriteFile(file, text, n, &written, nullptr) && written == n;
    CloseHandle(file);
    return done;
}

const char* plain_name(const entry& e)
{
    constexpr char AUTHOR[] = "The Insurgent's ";
    const char* const name = (e.mine != nullptr ? e.mine : e.theirs)->name;
    return strncmp(name, AUTHOR, sizeof(AUTHOR) - 1) == 0 ? name + sizeof(AUTHOR) - 1 : name;
}

void name_settings(const entry* all, uint32_t count, uint32_t differ)
{
    constexpr uint32_t ROOM_TO_COUNT = 16;   // " and 99 more."
    g_settings[0] = '\0';
    writer w = {g_settings, sizeof(g_settings), 0};
    uint32_t named = 0;
    uint32_t others = 0;
    for (uint32_t n = 0; n < count; ++n) {
        const verdict v = judge(all[n]);
        if (v == SAME) {
            continue;
        }
        if (v != OTHER_SETTINGS) {
            g_settings[0] = '\0';
            return;
        }
        const char* const name = plain_name(all[n]);
        if (others != 0 || w.used + strlen(name) + 2 + ROOM_TO_COUNT > sizeof(g_settings)) {
            ++others;
            continue;
        }
        w.s(named++ != 0 ? ", " : "").s(name);
    }
    if (others != 0) {
        w.s(" and ").u(others).s(" more");
    }
    w.s(differ != 0 ? "." : "");
}

}

const char* mods_settings() { return g_settings; }

uint32_t describe_mods(const mod_list& mine, const mod_list& theirs, const char* name, char* out, uint32_t room)
{
    static entry all[2 * MOD_LABELS];
    static uint32_t my_place[MOD_LABELS];
    static uint32_t their_place[MOD_LABELS];
    uint32_t count = 0;
    memset(all, 0, sizeof(all));
    for (uint32_t i = 0; i < mine.labels; ++i) {
        my_place[i] = place(all, &count, mine.label[i], &entry::mine);
    }
    for (uint32_t i = 0; i < theirs.labels; ++i) {
        their_place[i] = place(all, &count, theirs.label[i], &entry::theirs);
    }
    uint32_t i = 0;
    uint32_t k = 0;
    while (i < mine.files || k < theirs.files) {
        const mod_file* const a = i < mine.files ? &mine.file[i] : nullptr;
        const mod_file* const b = k < theirs.files ? &theirs.file[k] : nullptr;
        if (b == nullptr || (a != nullptr && a->path < b->path)) {
            entry& e = all[my_place[a->label]];
            const uint32_t one = a->settings == 0 ? 1 : 0;
            e.my_files += one;
            e.only_mine += one;
            ++i;
        } else if (a == nullptr || b->path < a->path) {
            entry& e = all[their_place[b->label]];
            const uint32_t one = b->settings == 0 ? 1 : 0;
            e.their_files += one;
            e.only_theirs += one;
            ++k;
        } else {
            entry& here = all[my_place[a->label]];
            entry& there = all[their_place[b->label]];
            entry& e = here.mine->nexus != 0 || there.theirs->nexus == 0 ? here : there;
            const uint32_t one = a->settings == 0 ? 1 : 0;
            here.my_files += one;
            there.their_files += one;
            if (&here != &there) {
                here.their_files += one;
                there.my_files += one;
            }
            if (a->content != b->content) {
                ++(a->settings != 0 ? e.settings : e.changed);
            }
            ++i;
            ++k;
        }
    }

    uint32_t differ = 0;
    for (uint32_t n = 0; n < count; ++n) {
        differ += judge(all[n]) != SAME ? 1 : 0;
    }
    name_settings(all, count, differ);
    writer w = {out, room, 0};
    if (differ == 0) {
        w.s("Your mods and ").s(name).s("'s are the same.\r\n");
        return 0;
    }
    w.s("Your mods and ").s(name).s("'s do not match. Mods that only change looks, sound or menus are left out.\r\n");
    for (uint32_t v = SAME + 1; v < VERDICTS; ++v) {
        bool titled = false;
        for (uint32_t n = 0; n < count; ++n) {
            if (judge(all[n]) != static_cast<verdict>(v)) {
                continue;
            }
            if (!titled) {
                titled = true;
                w.s("\r\n");
                switch (v) {
                case NOT_HERE: w.s("You do not have:"); break;
                case NOT_THERE: w.s(name).s(" does not have:"); break;
                case OTHER_VERSION: w.s("Another version:"); break;
                case OTHER_FILES: w.s("Some files are not the same:"); break;
                default: w.s("Other settings:"); break;
                }
                w.s("\r\n");
            }
            write_entry(w, all[n], static_cast<verdict>(v), name);
        }
    }
    return differ;
}

void attach_mod_check(const wchar_t* x64_dir)
{
    g_path[0] = L'\0';
    size_t n = x64_dir != nullptr ? wcslen(x64_dir) : 0;
    while (n != 0 && x64_dir[n - 1] != L'\\' && x64_dir[n - 1] != L'/') {
        --n;
    }
    if (n >= 2 && n + sizeof(NAME) / sizeof(wchar_t) <= sizeof(g_path) / sizeof(wchar_t)) {
        memcpy(g_path, x64_dir, n * sizeof(wchar_t));
        memcpy(g_path + n, NAME, sizeof(NAME));
    }
}

void mods_with(uint32_t peer)
{
    companion* c = find(peer);
    for (companion& free : g_with) {
        c = c == nullptr && !free.here ? &free : c;
    }
    if (c != nullptr) {
        c->here = c->owed = true;
        c->came = c->compared = false;
        c->peer = peer;
    }
}

void mods_forget(uint32_t peer)
{
    companion* const c = find(peer);
    if (c != nullptr) {
        c->here = false;
    }
}

void mods_clear()
{
    for (companion& c : g_with) {
        c.here = false;
    }
    g_begun = false;
}

void mods_send(mods_send_fn send)
{
    static uint8_t bytes[MOD_LIST_MAX];
    const mod_list* const own = own_mods();
    for (companion& c : g_with) {
        if (own != nullptr && c.here && c.owed) {
            c.owed = !send(c.peer, bytes, pack_mods(*own, bytes));
        }
    }
}

bool mods_came(uint32_t peer, const uint8_t* bytes, uint32_t len)
{
    companion* const c = find(peer);
    if (c == nullptr) {
        return true;
    }
    if (c->came || !unpack_mods(bytes, len, &c->theirs)) {
        return false;
    }
    c->came = true;
    return true;
}

int32_t mods_compare(uint32_t peer, const char* name)
{
    static char report[REPORT_BYTES];
    companion* const c = find(peer);
    const mod_list* const own = own_mods();
    if (c == nullptr || !c->came || c->compared || own == nullptr) {
        return NOT_COMPARED;
    }
    c->compared = true;
    uint32_t used = 0;
    if (g_begun) {
        memcpy(report, "\r\n\r\n", 4);
        used = 4;
    }
    const uint32_t differ = describe_mods(*own, c->theirs, name, report + used, sizeof(report) - used);
    g_begun = write_file(report, static_cast<uint32_t>(strlen(report)), g_begun) || g_begun;
    return static_cast<int32_t>(differ);
}

}
