// What this game runs with: the files that decide how it plays, each with the mod it came from.
#pragma once

#include <stdint.h>

namespace ilc::online {

constexpr uint32_t MOD_LABELS = 96;
constexpr uint32_t MOD_FILES = 4096;

struct mod_label {
    uint32_t nexus;       // the mod's number on Nexus Mods, 0 unknown
    char name[44];
    char version[16];
};

struct mod_file {
    uint64_t path;        // of the lower-case path from the game folder
    uint64_t content;
    uint8_t label;
    uint8_t settings;     // 1 = a settings file, which a mod may write itself
    uint8_t reserved[6];
};
static_assert(sizeof(mod_label) == 64 && sizeof(mod_file) == 24);

struct mod_list {
    uint32_t labels;
    uint32_t files;
    mod_label label[MOD_LABELS];
    mod_file file[MOD_FILES];   // by path, each once
};
constexpr uint32_t MOD_LIST_MAX = sizeof(mod_list);

// Boot: x64_dir's parent is the game folder; nullptr: unknown.
void attach_mod_list(const wchar_t* x64_dir);
// Reads the files on a thread of its own.
void read_mods();
// nullptr while they are being read, and when they could not be.
const mod_list* own_mods();

// The same names from another computer and from this one, in printable ASCII.
void clean_label(mod_label* label);
// Bytes used, at most MOD_LIST_MAX.
uint32_t pack_mods(const mod_list& list, uint8_t* out);
bool unpack_mods(const uint8_t* bytes, uint32_t len, mod_list* out);

// A folder of the mod manager: "Name-366-1-1-0-1738516666" or "Name 528 1.0.1 2026-11-03T03-28Z code".
void name_mod(const char* folder, mod_label* out);
bool same_mod(const mod_label& a, const mod_label& b);

}
