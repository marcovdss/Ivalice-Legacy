// Gives the units of a friend's game what the host told about theirs. Game thread only.
#pragma once

#include <stdint.h>

#include "online/perform.h"
#include "online/scene.h"
#include "online/walk.h"
#include "session/reader.h"

namespace ilc::online {

constexpr uintptr_t STATUS_CHANGE = 0x30E360;   // VA
constexpr uintptr_t PLAY_MOTION = 0x3299B0;     // VA

// The game's own status change. `op`: 0 and 1 take a timed or a lasting status away, 3 and 4 give one.
using status_fn = void (*)(void* record, void* source, uint8_t id, int32_t ticks, int32_t period, uint32_t flags, int32_t op);

using motion_fn = void (*)(uintptr_t actor, uint32_t motion, uint32_t from);

// Body, actor and navigation at once, also while no unit moves. `at`: four floats, aligned.
using put_fn = void (*)(uintptr_t actor, const float* at, int32_t home, int32_t always);

// The game's own functions the mirror uses.
struct mirror_calls {
    status_fn status;
    motion_fn motion;
    perform_calls act;
    uint32_t late_ms;       // how long the host's word takes to get here
    put_fn put = nullptr;
    bool stands = false;    // the host's world does
    bool held = false;      // and this one too: nobody walks
};

struct mirror_counts {
    uint32_t matched;
    uint32_t missing;       // told by the host, not found here
    uint32_t extra;         // here, never told by the host
    uint32_t foes;          // of `matched`, without the party
    uint32_t foes_missing;  // without the fallen
    uint32_t foes_extra;
    uint32_t furthest;      // centimetres between a foe here and the host's, before this step moves it
    uint32_t furthest_who;  // the host's number
    uint32_t furthest_what; // its action, 0xFFFF while it walks
    uint32_t jumps;         // foes put there because they were too far away to walk
    uint32_t astray;        // units not yet where they stand in a host's world that stands still
};

void mirror_clear();
// `by_slot`: this game lets in the host's foes only, so another slot is another foe.
// Does nothing while the two games stand in different places. Only for a game whose own decisions are held.
bool mirror_step(session::game_reader& r, const scene& s, const mirror_calls& calls, uint64_t now, bool by_slot, mirror_counts* out);
// The actor this player walks themselves, as of the last step. 0 none.
uintptr_t mirror_own();
// Their order starts here at once. Handles of this game. False: not their character.
bool mirror_begin(session::game_reader& r, uint32_t source, uint32_t target, uint16_t action, const perform_calls& calls);
void mirror_refused();
// The host's number of one of this game's units, 0 none.
uint32_t mirror_number(uint32_t ours);
// This game's actor and handle of one of the host's units. 0 not here.
uintptr_t mirror_actor(uint32_t theirs, uint32_t* ours);
// The host's unit that stands behind one of this game's actors, or null.
const scene_unit* mirror_of(const scene& s, uintptr_t actor);
// Its way to where that unit is, as of the last step. Null when the step did not find it.
const walk_order* mirror_walk(uintptr_t actor);

}
