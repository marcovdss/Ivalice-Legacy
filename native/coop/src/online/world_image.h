// The host's world as one block: the save image the game would write now, put together by reading only. Game thread only.
#pragma once

#include <stdint.h>

#include "online/save_facts.h"
#include "session/reader.h"

namespace ilc::online {

enum world_kind : uint32_t {
    WORLD_WHOLE = 0,
    WORLD_EARLY = 1,      // as the host leaves for it: the next one of the same number is how the host found it
    WORLD_CHANGE = 2,     // what differs from the early one
};

// Travels before the packed image.
struct world_head {
    uint32_t bytes;       // of the image, IMAGE_BYTES
    uint32_t packed;      // bytes that follow
    uint32_t sum;         // of the image
    uint32_t location;
    uint32_t world;       // the number AREA gives
    uint32_t kind;        // world_kind
};
static_assert(sizeof(world_head) == 24);

constexpr uint32_t WORLD_MAX = sizeof(world_head) + save_facts::IMAGE_BYTES + 64;   // PACK_SLACK

enum world_result : uint32_t {
    WORLD_OK = 0,
    WORLD_NOT_NOW = 1,      // between areas, or the scripts use their second set
    WORLD_UNREADABLE = 2,
};

// The image alone. `out` holds IMAGE_BYTES. The second set of script variables stays zero. `leaves`: also while an area change begins.
world_result gather_world(session::game_reader& r, uint8_t* out, bool leaves = false);

// Host: gathers the world of area `location`, WORLD_NOT_NOW in any other. Then it can be packed.
world_result read_world(session::game_reader& r, uint32_t location, uint32_t world);
// The bytes stay valid until the next call of any of these. Empty when there is nothing to pack.
struct packed_world {
    const uint8_t* bytes;
    uint32_t len;
};
packed_world pack_whole();
// What differs from the early one. Empty when that was another world.
packed_world pack_change();

// Host, at the moment the game would save for the change of area: the image names the next area, and the units are still the old one's.
world_result read_early(session::game_reader& r, uint32_t location, uint32_t world);
packed_world pack_early();
int16_t early_story();
int16_t world_story();   // of the one read last

struct world_here {
    const uint8_t* image;   // null: nothing came yet
    uint32_t location;
    uint32_t world;
    uint32_t packed;
    uint32_t count;         // worlds that came, kept by forget_world
    bool early;             // the host is on the way there
    uint32_t entrance;
};

// Friend: false when the bytes are damaged or no world of this game; what was there before is gone then.
bool take_world(const uint8_t* bytes, uint32_t len);
world_here world_taken();
void forget_world();

// Runs of zeros are counted, everything else is copied. Returns 0 when `room` is too small.
uint32_t pack_zeros(const uint8_t* from, uint32_t n, uint8_t* out, uint32_t room);
// False unless the bytes fill `n` exactly.
bool unpack_zeros(const uint8_t* from, uint32_t len, uint8_t* out, uint32_t n);

}
