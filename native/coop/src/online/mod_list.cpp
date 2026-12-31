#include "online/mod_list.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <string.h>

#include "online/text.h"

namespace ilc::online {
namespace {

constexpr uint32_t PATH_CHARS = 640;
constexpr uint32_t DEPTH_MAX = 12;
constexpr uint32_t STACK_BYTES = 256u << 10;
constexpr uint32_t PIECE_BYTES = 256u << 10;
constexpr uint32_t OWNERS_MAX = 8192;
constexpr LONGLONG OWNERS_FILE_MAX = 16 << 20;
constexpr wchar_t OWNERS_FILE[] = L"vortex.deployment.json";
constexpr char SCRIPTS[] = "x64/scripts/";
constexpr char SETTINGS[] = "x64/scripts/config/";
constexpr char OWN_SETTINGS[] = "x64/scripts/config/ivalicelegacy/";
constexpr char OWN_SKILLS[] = "x64/scripts/config/ivalicelegacy/class_skills.json";

constexpr const wchar_t* FOLDERS[] = {L"mods\\deploy\\ff12data\\ps2data", L"x64\\scripts"};
constexpr const char* LANGUAGES[] = {"de", "es", "fr", "it", "jp", "kr", "cn", "ch"};
constexpr const char* LOOKS_FOLDERS[] = {"effect_finish", "obj_finish", "sound", "movie"};
constexpr const char* PLAY_ENDINGS[] = {".lua", ".json", ".ini"};
// Mods that change only what their player sees. Their settings begin with the same name.
constexpr const char* LOOKS_SCRIPTS[] = {
    "accurateevadechance", "accuratemenustats", "accurateoverheadhpbars", "duplicateaugmentdetector", "dynamicdescription", "dynamicequipmentdescription",
    "dynamicpreviewicons", "foedexextendeduserinterface", "huntersinsight", "orderkeeper", "theinsurgentscuratedshades",
    "theinsurgentsdescriptiveinventory", "theinsurgentsvision"};

enum read_state : uint32_t { NOT_READ = 0, IS_READING = 1, IS_READ = 2, CANNOT_READ = 3 };

struct owner {
    uint64_t path;
    uint32_t label;
};

wchar_t g_game[PATH_CHARS];   // with the last separator; "" = unknown
volatile uint32_t g_state = NOT_READ;
mod_list g_own;

// The thread's own.
mod_label g_labels[MOD_LABELS];   // every mod the manager lists
uint32_t g_label_count;
owner* g_owners;
uint32_t g_owner_count;
uint8_t* g_piece;

char lower(char c)
{
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c;
}

bool digit(char c)
{
    return c >= '0' && c <= '9';
}

bool plain(char c)
{
    return digit(c) || (lower(c) >= 'a' && lower(c) <= 'z');
}

bool begins(const char* text, const char* with)
{
    return strncmp(text, with, strlen(with)) == 0;
}

template <size_t N>
bool one_of(const char* text, size_t n, const char* const (&all)[N])
{
    for (const char* const each : all) {
        if (strlen(each) == n && memcmp(each, text, n) == 0) {
            return true;
        }
    }
    return false;
}

uint64_t mix(uint64_t h, uint64_t v)
{
    h = (h ^ v) * 1099511628211u;   // NOTADDR: FNV-1a over 8 bytes at a time
    return h ^ h >> 29;
}

uint64_t hash(uint64_t h, const uint8_t* bytes, uint32_t n)
{
    for (uint32_t i = 0; i < n; i += 8) {
        uint64_t v = 0;
        memcpy(&v, bytes + i, n - i < 8 ? n - i : 8);
        h = mix(h, v);
    }
    return h;
}

uint64_t hash_path(const char* path)
{
    return hash(14695981039346656037u, reinterpret_cast<const uint8_t*>(path), static_cast<uint32_t>(strlen(path)));   // NOTADDR
}

HANDLE open(const wchar_t* path)
{
    return CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
}

bool hash_file(const wchar_t* path, uint64_t* out)
{
    const HANDLE file = open(path);
    if (file == INVALID_HANDLE_VALUE) {
        return false;
    }
    uint64_t h = 14695981039346656037u;   // NOTADDR
    uint64_t size = 0;
    DWORD got = 0;
    bool read = false;
    while ((read = ReadFile(file, g_piece, PIECE_BYTES, &got, nullptr) != 0) && got != 0) {
        h = hash(h, g_piece, got);
        size += got;
    }
    CloseHandle(file);
    *out = mix(h, size);
    return read;
}

// The quoted text that starts at *at, up to its closing quote. False at the end of the file.
bool quoted(const char** at, const char* end, char (&out)[PATH_CHARS])
{
    uint32_t n = 0;
    const char* p = *at;
    for (; p < end && *p != '"'; ++p) {
        char c = *p;
        if (c == '\\' && p + 1 < end) {
            c = *++p == '\\' ? '\\' : '?';
        }
        if (n + 1 < PATH_CHARS) {
            out[n++] = c;
        }
    }
    out[n] = '\0';
    *at = p + 1;
    return p < end;
}

const char* after(const char* at, const char* end, const char* key)
{
    const size_t n = strlen(key);
    for (; at + n <= end; ++at) {
        if (*at == *key && memcmp(at, key, n) == 0) {
            return at + n;
        }
    }
    return nullptr;
}

uint32_t label_for(const mod_label& l)
{
    for (uint32_t i = 0; i < g_label_count; ++i) {
        if (memcmp(&g_labels[i], &l, sizeof(l)) == 0) {
            return i;
        }
    }
    if (g_label_count < MOD_LABELS) {
        g_labels[g_label_count] = l;
        return g_label_count++;
    }
    return MOD_LABELS - 1;
}

// Who owns which file, as the mod manager wrote it down.
void read_owners(const char* at, const char* end)
{
    static char path[PATH_CHARS];
    static char folder[PATH_CHARS];
    while (g_owner_count < OWNERS_MAX && (at = after(at, end, "\"relPath\": \"")) != nullptr && quoted(&at, end, path)) {
        at = after(at, end, "\"source\": \"");
        if (at == nullptr || !quoted(&at, end, folder)) {
            return;
        }
        for (char* c = path; *c != '\0'; ++c) {
            *c = *c == '\\' ? '/' : lower(*c);
        }
        mod_label l;
        name_mod(folder, &l);
        g_owners[g_owner_count++] = {hash_path(path), label_for(l)};
    }
}

void* take(size_t n)
{
    return VirtualAlloc(nullptr, n, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
}

void give(void* p)
{
    if (p != nullptr) {
        VirtualFree(p, 0, MEM_RELEASE);
    }
}

void find_owners(wchar_t (&path)[PATH_CHARS], size_t n)
{
    if (n + sizeof(OWNERS_FILE) / sizeof(wchar_t) > PATH_CHARS) {
        return;
    }
    memcpy(path + n, OWNERS_FILE, sizeof(OWNERS_FILE));
    const HANDLE file = open(path);
    if (file == INVALID_HANDLE_VALUE) {
        return;
    }
    LARGE_INTEGER size = {};
    if (GetFileSizeEx(file, &size) && size.QuadPart > 0 && size.QuadPart <= OWNERS_FILE_MAX) {
        char* const text = static_cast<char*>(take(static_cast<size_t>(size.QuadPart)));
        DWORD got = 0;
        if (text != nullptr && ReadFile(file, text, static_cast<DWORD>(size.QuadPart), &got, nullptr)) {
            read_owners(text, text + got);
        }
        give(text);
    }
    CloseHandle(file);
}

// "x64/scripts/config/QuickCastingConfig.lua" is Quick Casting's.
void name_file(const char* path, bool settings, mod_label* out)
{
    *out = {};
    if (!begins(path, SCRIPTS)) {
        *out = {0, "Game data files", ""};
        return;
    }
    const char* const from = path + (settings ? sizeof(SETTINGS) : sizeof(SCRIPTS)) - 1;
    uint32_t n = 0;
    for (const char* c = from; *c != '\0' && *c != '/' && *c != '.' && n + 2 < sizeof(out->name); ++c) {
        if (n != 0 && *c >= 'A' && *c <= 'Z' && lower(c[-1]) == c[-1]) {
            out->name[n++] = ' ';
        }
        out->name[n++] = *c;
    }
    constexpr char TAIL[] = " Config";
    constexpr uint32_t TAIL_N = sizeof(TAIL) - 1;
    if (settings && n > TAIL_N && memcmp(out->name + n - TAIL_N, TAIL, TAIL_N) == 0) {
        memset(out->name + n - TAIL_N, 0, TAIL_N);
    }
    if (begins(out->name, "Ivalice Legacy")) {
        *out = {0, "Ivalice Legacy", ""};
    }
    clean_label(out);
}

// Lower-case path. Looks, sound, other languages and what a player sets for their own screen may differ.
bool counts(const char* path)
{
    const char* const name = strrchr(path, '/') + 1;
    const char* const dot = strrchr(name, '.');
    if (begins(name, "__folder_managed") || dot == nullptr || one_of(name, static_cast<size_t>(dot - name), LANGUAGES)) {
        return false;
    }
    if (!begins(path, SCRIPTS)) {
        return true;
    }
    const char* const mod = path + (begins(path, SETTINGS) ? sizeof(SETTINGS) : sizeof(SCRIPTS)) - 1;
    for (const char* const looks : LOOKS_SCRIPTS) {
        if (begins(mod, looks)) {
            return false;
        }
    }
    return one_of(dot, strlen(dot), PLAY_ENDINGS) && (!begins(path, OWN_SETTINGS) || strcmp(path, OWN_SKILLS) == 0);
}

void add(const wchar_t* path, const wchar_t* from_game)
{
    static char exact[PATH_CHARS];
    static char small[PATH_CHARS];
    uint32_t n = 0;
    for (; from_game[n] != L'\0' && n + 1 < PATH_CHARS; ++n) {
        const wchar_t c = from_game[n];
        exact[n] = c == L'\\' ? '/' : c < 0x80 ? static_cast<char>(c) : '?';
        small[n] = lower(exact[n]);
    }
    exact[n] = small[n] = '\0';
    mod_file f = {};
    if (g_own.files == MOD_FILES || !counts(small) || !hash_file(path, &f.content)) {
        return;
    }
    f.path = hash_path(small);
    f.settings = begins(small, SETTINGS) ? 1 : 0;
    uint32_t label = MOD_LABELS;
    for (uint32_t i = 0; i < g_owner_count && f.settings == 0 && label == MOD_LABELS; ++i) {
        label = g_owners[i].path == f.path ? g_owners[i].label : MOD_LABELS;
    }
    if (label == MOD_LABELS) {
        mod_label l;
        name_file(exact, f.settings != 0, &l);
        label = label_for(l);
    }
    f.label = static_cast<uint8_t>(label);
    uint32_t at = g_own.files;
    while (at != 0 && g_own.file[at - 1].path > f.path) {
        --at;
    }
    if (at == 0 || g_own.file[at - 1].path != f.path) {
        memmove(&g_own.file[at + 1], &g_own.file[at], (g_own.files - at) * sizeof(f));
        g_own.file[at] = f;
        ++g_own.files;
    }
}

void walk(wchar_t (&path)[PATH_CHARS], size_t n, uint32_t depth)
{
    if (depth == DEPTH_MAX || n + 3 > PATH_CHARS) {
        return;
    }
    memcpy(path + n, L"\\*", 3 * sizeof(wchar_t));
    WIN32_FIND_DATAW found;
    const HANDLE search = FindFirstFileExW(path, FindExInfoBasic, &found, FindExSearchNameMatch, nullptr, 0);
    if (search == INVALID_HANDLE_VALUE) {
        return;
    }
    do {
        const size_t len = wcslen(found.cFileName);
        if (found.cFileName[0] == L'.' || n + 1 + len + 1 > PATH_CHARS) {
            continue;
        }
        memcpy(path + n + 1, found.cFileName, (len + 1) * sizeof(wchar_t));
        if ((found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0) {
            add(path, path + wcslen(g_game));
            continue;
        }
        char name[16] = {};
        for (size_t i = 0; i < len && len < sizeof(name); ++i) {
            name[i] = found.cFileName[i] < 0x80 ? lower(static_cast<char>(found.cFileName[i])) : '?';
        }
        if (!one_of(name, strlen(name), LANGUAGES) && !one_of(name, strlen(name), LOOKS_FOLDERS)) {
            walk(path, n + 1 + len, depth + 1);
        }
    } while (FindNextFileW(search, &found));
    FindClose(search);
}

// Only the mods with a file in the list are named in it.
void keep_used_labels()
{
    static uint8_t place[MOD_LABELS];
    memset(place, 0xFF, sizeof(place));
    for (uint32_t i = 0; i < g_own.files; ++i) {
        uint8_t& at = place[g_own.file[i].label];
        if (at == 0xFF) {
            at = static_cast<uint8_t>(g_own.labels);
            g_own.label[g_own.labels++] = g_labels[g_own.file[i].label];
        }
        g_own.file[i].label = at;
    }
}

bool read_all()
{
    static wchar_t path[PATH_CHARS];
    const size_t n = wcslen(g_game);
    g_own.labels = g_own.files = 0;
    g_label_count = g_owner_count = 0;
    g_piece = static_cast<uint8_t*>(take(PIECE_BYTES));
    g_owners = static_cast<owner*>(take(OWNERS_MAX * sizeof(owner)));
    if (g_piece != nullptr && g_owners != nullptr) {
        memcpy(path, g_game, (n + 1) * sizeof(wchar_t));
        find_owners(path, n);
        for (const wchar_t* const folder : FOLDERS) {
            const size_t len = wcslen(folder);
            if (n + len + 1 <= PATH_CHARS) {
                memcpy(path + n, folder, (len + 1) * sizeof(wchar_t));
                walk(path, n + len, 0);
            }
        }
        keep_used_labels();
    }
    give(g_piece);
    give(g_owners);
    return g_own.files != 0;
}

DWORD WINAPI reader(void*)
{
    const bool read = read_all();
    __atomic_store_n(&g_state, read ? IS_READ : CANNOT_READ, __ATOMIC_RELEASE);
    return 0;
}

// The pieces of "-366-1-1-0-1738516666", each beginning with a digit. 0 = the text is something else.
uint32_t numbers(const char* tail)
{
    uint32_t n = 0;
    while (*tail == '-' && digit(tail[1])) {
        for (++tail; plain(*tail); ++tail) {
        }
        ++n;
    }
    return *tail == '\0' ? n : 0;
}

uint32_t number(const char* text)
{
    uint32_t v = 0;
    for (; digit(*text) && v < 100000000; ++text) {
        v = v * 10 + static_cast<uint32_t>(*text - '0');
    }
    return v;
}

template <size_t N>
void copy(char (&out)[N], const char* from, size_t n)
{
    n = n < N - 1 ? n : N - 1;
    memcpy(out, from, n);
    memset(out + n, 0, N - n);
}

// Where the last word before text[n] begins.
size_t word_before(const char* text, size_t n)
{
    while (n != 0 && text[n - 1] != ' ') {
        --n;
    }
    return n;
}

}

void clean_label(mod_label* label)
{
    clean_line(label->name);
    clean_line(label->version);
    if (label->name[0] == '\0') {
        memcpy(label->name, "Unnamed mod", sizeof("Unnamed mod"));
    }
}

void name_mod(const char* folder, mod_label* out)
{
    *out = {};
    const size_t n = strlen(folder);
    size_t name = n;
    for (const char* at = strchr(folder, '-'); at != nullptr; at = strchr(at + 1, '-')) {
        if (numbers(at) >= 3) {
            const char* const version = strchr(at + 1, '-') + 1;
            name = static_cast<size_t>(at - folder);
            out->nexus = number(at + 1);
            copy(out->version, version, static_cast<size_t>(strrchr(folder, '-') - version));
            break;
        }
    }
    if (name == n) {
        const size_t code = word_before(folder, n);
        const size_t date = code != 0 ? word_before(folder, code - 1) : 0;
        const size_t version = date != 0 ? word_before(folder, date - 1) : 0;
        const size_t id = version != 0 ? word_before(folder, version - 1) : 0;
        if (id != 0 && digit(folder[date]) && strchr(folder + date, 'T') != nullptr && digit(folder[version]) && digit(folder[id])) {
            name = id - 1;
            out->nexus = number(folder + id);
            copy(out->version, folder + version, date - 1 - version);
        }
    }
    copy(out->name, folder, name);
    for (char& c : out->version) {
        c = c == '-' ? '.' : c;
    }
    if (begins(out->name, "IvaliceLegacy") || begins(out->name, "Ivalice Legacy")) {
        *out = {0, "Ivalice Legacy", ""};
    }
    clean_label(out);
}

// "The Insurgent's Forge" and "TheInsurgentsForge" are one mod.
bool same_mod(const mod_label& a, const mod_label& b)
{
    if (a.nexus != 0 && b.nexus != 0) {
        return a.nexus == b.nexus;
    }
    const char* x = a.name;
    const char* y = b.name;
    while (true) {
        while (*x != '\0' && !plain(*x)) {
            ++x;
        }
        while (*y != '\0' && !plain(*y)) {
            ++y;
        }
        if (*x == '\0' || lower(*x) != lower(*y)) {
            return *x == *y;
        }
        ++x;
        ++y;
    }
}

void attach_mod_list(const wchar_t* x64_dir)
{
    g_game[0] = L'\0';
    size_t n = x64_dir != nullptr ? wcslen(x64_dir) : 0;
    while (n != 0 && x64_dir[n - 1] != L'\\' && x64_dir[n - 1] != L'/') {
        --n;
    }
    if (n >= 2 && n < PATH_CHARS) {
        memcpy(g_game, x64_dir, n * sizeof(wchar_t));
        g_game[n] = L'\0';
    }
}

void read_mods()
{
    if (g_game[0] == L'\0' || __atomic_load_n(&g_state, __ATOMIC_ACQUIRE) == IS_READING) {
        return;
    }
    __atomic_store_n(&g_state, IS_READING, __ATOMIC_RELEASE);
    const HANDLE thread = CreateThread(nullptr, STACK_BYTES, reader, nullptr, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
    if (thread == nullptr) {
        __atomic_store_n(&g_state, CANNOT_READ, __ATOMIC_RELEASE);
        return;
    }
    SetThreadPriority(thread, THREAD_PRIORITY_BELOW_NORMAL);
    CloseHandle(thread);
}

const mod_list* own_mods()
{
    return __atomic_load_n(&g_state, __ATOMIC_ACQUIRE) == IS_READ ? &g_own : nullptr;
}

uint32_t pack_mods(const mod_list& list, uint8_t* out)
{
    const uint32_t labels = list.labels * sizeof(mod_label);
    const uint32_t files = list.files * sizeof(mod_file);
    memcpy(out, &list, 8);
    memcpy(out + 8, list.label, labels);
    memcpy(out + 8 + labels, list.file, files);
    return 8 + labels + files;
}

bool unpack_mods(const uint8_t* bytes, uint32_t len, mod_list* out)
{
    if (len < 8) {
        return false;
    }
    memcpy(out, bytes, 8);
    if (out->labels == 0 || out->labels > MOD_LABELS || out->files == 0 || out->files > MOD_FILES ||
        len != 8 + out->labels * sizeof(mod_label) + out->files * sizeof(mod_file)) {
        return false;
    }
    memcpy(out->label, bytes + 8, out->labels * sizeof(mod_label));
    memcpy(out->file, bytes + 8 + out->labels * sizeof(mod_label), out->files * sizeof(mod_file));
    for (uint32_t i = 0; i < out->labels; ++i) {
        clean_label(&out->label[i]);
    }
    for (uint32_t i = 0; i < out->files; ++i) {
        const mod_file& f = out->file[i];
        if (f.label >= out->labels || f.settings > 1 || (i != 0 && out->file[i - 1].path >= f.path)) {
            return false;
        }
    }
    return true;
}

}
