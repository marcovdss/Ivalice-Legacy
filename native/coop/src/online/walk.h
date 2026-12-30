// How a unit in a friend's game gets to where the host's unit is. Pure.
#pragma once

#include "online/stream.h"

namespace ilc::online {

struct walk_state {
    bool placed;            // it has stood where the host's unit stands
    bool coming;            // it still walks to the place of a unit that stands
    float pace;             // the last speed above 0
};

struct walk_order {
    bool jump;              // to `at`, too far to walk
    float at[3];
    float heading;          // atan2(x, z), 0 = +Z
    float facing;
    float speed;
};

walk_order walk(walk_state& w, const move_entry& host, const float* here);

}
