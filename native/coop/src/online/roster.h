// The host's party in a friend's game: the same members in front and behind, changed by the game's own function.
#pragma once

#include <stdint.h>

#include "online/scene.h"
#include "session/reader.h"

namespace ilc::online {

constexpr uint64_t ROSTER_AGAIN_MS = 1000;
constexpr uint32_t ROSTER_TRIES = 5;          // for one party the host told

constexpr uintptr_t SET_PARTY = 0x3273D0;     // VA
constexpr int32_t NOBODY_THERE = 0xFF;
constexpr uint64_t PARTY_WISH_MS = 15000;     // the host may stand in a menu of their own

// void(int32_t[9], flags). Bit 0: the bodies change at once, as in the menus; else a task of the game loads them.
using set_party_fn = void (*)(const int32_t* members, uint32_t flags);

// What the player changed in a menu goes to the host as a wish first. `w` is one then, and the answer is true.
bool roster_step(session::game_reader& r, const scene& s, set_party_fn set, uint64_t now, wish_record* w);
void roster_clear();

// Host: a friend's party, taken over between two menus. Whatever the host changed in the meantime counts more.
void party_wished(session::game_reader& r, const wish_record& w, uint64_t now);
void party_wish_step(session::game_reader& r, set_party_fn set, uint64_t now);
// Between two frames of play, with no menu, area change or party change going on.
bool party_may_change(session::game_reader& r);
constexpr uint16_t REGULAR_MEMBERS = 6;       // NOTADDR: the others came with the story
// HP left and neither KO, Stone nor X-Zone, with a body or without.
bool member_stands(session::game_reader& r, uint16_t member);
bool party_loads(session::game_reader& r);   // bodies of the party are on their way
// Bit n for each member with a body in the host's game, 0 before it told any.
uint64_t roster_bodies(const scene& s);

}
