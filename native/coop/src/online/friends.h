// Host: which seat each friend has, and where they say their character stands.
#pragma once

#include <stdint.h>

#include "online/stream.h"
#include "online/walk.h"

namespace ilc::online {

constexpr uint64_t STEER_STALE_MS = 500;   // a friend not heard for this long stands still
constexpr uint64_t SEAT_AGAIN_MS = 500;    // how often a free seat is looked for

// False while the message cannot leave; it is told again then.
using tell_peer_fn = bool (*)(void* self, uint32_t peer, const record& r);

// Game thread.
void friends_clear();
void friend_in(uint32_t peer);             // a returning friend finds the same seat
void friend_away(uint32_t peer);           // the character goes to its gambits, the seat is kept
void friend_out(uint32_t peer);
void friend_steers(uint32_t peer, const steer_record& r, uint8_t visit, uint64_t now);
void friends_step(uint64_t now, tell_peer_fn tell, void* self);

// The first guest seat nobody has a pad for, else one whose pad is off, else 0. Bit s = seat s.
uint8_t free_seat(uint32_t taken, uint32_t with_pad, uint32_t in_use);

// Co-op thread: how the seat's character gets to where the friend's stands. False: it stands still.
bool friend_way(uint32_t seat, const float* here, uint64_t now, walk_order* out);

}
