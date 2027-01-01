// How a unit in a friend's game gets to where the host's unit is. Pure.
#pragma once

#include "online/stream.h"

namespace ilc::online {

constexpr float START_AT = 0.5f;         // metres: a unit that stands is corrected from here

struct walk_state {
    bool placed;            // it has stood where the host's unit stands
    bool coming;            // it still walks to the place of a unit that stands
    float pace;             // the last speed above 0
};

struct walk_order {
    bool jump;              // to `at`, too far to walk
    bool own;               // a player walks it: only the jump counts
    float at[3];
    float heading;          // atan2(x, z), 0 = +Z
    float facing;
    float speed;
};

// Metres a unit has gone on since its place was read `age_ms` ago. `rate`: game steps per frame.
float gone_since(const move_entry& host, int64_t age_ms, uint32_t rate);

// `ahead`: how far the unit has gone on since. `rate` as above.
walk_order walk(walk_state& w, const move_entry& host, const float* here, float ahead, uint32_t rate);

// A friend's character in the host's game: the same way, but on foot whatever the friend says.
walk_order follow(walk_state& w, const move_entry& theirs, const float* here, float ahead, uint32_t rate);

constexpr uint32_t TRAIL = 32;
constexpr uint64_t TRAIL_MS = 100;

// Where a friend's own character was in the last three seconds. The host's game knows it a little later.
struct trail {
    float at[TRAIL][3];
    uint32_t count;
    uint32_t next;
    uint64_t taken_ms;
    uint64_t astray_ms;     // since when the host's place is none of these, 0 it is one
};

// True when the host's game keeps the character somewhere else: it has to go there. Starts again then.
bool astray(trail& t, const move_entry& host, const float* here, uint64_t now);

}
