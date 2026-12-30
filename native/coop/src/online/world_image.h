// The host's world as one block: the save image the game would write now, put together by reading only. Game thread only.
#pragma once

#include <stdint.h>

#include "online/save_facts.h"
#include "session/reader.h"

namespace ilc::online {

// Travels before the packed image.
struct world_head {
    uint32_t bytes;       // of the image, IMAGE_BYTES
    uint32_t packed;      // bytes that follow
    uint32_t sum;         // of the image
    uint32_t location;
    uint32_t world;       // the number AREA gives, another after every loaded save
};
static_assert(sizeof(world_head) == 20);

constexpr uint32_t WORLD_MAX = sizeof(world_head) + save_facts::IMAGE_BYTES + 64;   // PACK_SLACK

enum world_result : uint32_t {
    WORLD_OK = 0,
    WORLD_NOT_NOW = 1,      // between areas, or the scripts use their second set
    WORLD_UNREADABLE = 2,
};

// The image alone. `out` holds IMAGE_BYTES. The second set of script variables stays zero.
world_result gather_world(session::game_reader& r, uint8_t* out);

// Host: gathers and packs the world of area `location`, WORLD_NOT_NOW in any other. The bytes stay valid until the next call of either.
world_result pack_world(session::game_reader& r, uint32_t location, uint32_t world, const uint8_t** out, uint32_t* bytes);

struct world_here {
    const uint8_t* image;   // null: nothing came yet
    uint32_t location;
    uint32_t world;
    uint32_t packed;
    uint32_t count;         // worlds that came, kept by forget_world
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
