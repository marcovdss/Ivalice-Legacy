// When an area change reached each of its steps, in milliseconds of the system's uptime: two games on one computer share that clock.
#pragma once

#include <stdint.h>

namespace ilc::online {

enum moment : uint32_t {
    HOST_LEAVES = 0,
    HOST_STANDS = 1,
    WORLD_SENT = 2,
    WORLD_CAME = 3,
    FRIEND_STARTS = 4,
    FRIEND_STANDS = 5,
};

// Game thread. `bytes` is left out of the log when it is 0.
void note_moment(moment what, uint32_t location, uint32_t world, uint32_t bytes, uint64_t now);
// Co-op thread: writes what was noted since.
void log_moments();

}
