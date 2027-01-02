// Compares the mods of two games that play together and writes down what does not match.
#pragma once

#include <stdint.h>

#include "online/mod_list.h"

#define ILC_MODS_FILE "IvaliceLegacy-Mods.txt"

namespace ilc::online {

// Boot: x64_dir's parent is the game folder; nullptr: unknown.
void attach_mod_check(const wchar_t* x64_dir);

// Somebody is in: they get this game's list, and one of theirs is awaited.
void mods_with(uint32_t peer);
void mods_forget(uint32_t peer);
void mods_clear();

typedef bool (*mods_send_fn)(uint32_t peer, const uint8_t* bytes, uint32_t len);   // false = later
void mods_send(mods_send_fn send);
// False: damaged, or a second list.
bool mods_came(uint32_t peer, const uint8_t* bytes, uint32_t len);

constexpr int32_t NOT_COMPARED = -1;
// Once for every list that came: how many mods do not match. The players read which ones in ILC_MODS_FILE.
int32_t mods_compare(uint32_t peer, const char* name);

// The mods of the last comparison when they differ by their settings only, "A, B and 2 more.", else empty.
const char* mods_settings();

// How many mods do not match.
uint32_t describe_mods(const mod_list& mine, const mod_list& theirs, const char* name, char* out, uint32_t room);

}
