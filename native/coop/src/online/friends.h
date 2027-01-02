// Host: which seat each friend has, and where they say their character stands.
#pragma once

#include <stdint.h>

#include "online/stream.h"
#include "online/walk.h"
#include "session/reader.h"

namespace ilc::online {

constexpr uint64_t STEER_STALE_MS = 500;   // a friend not heard for this long stands still
constexpr uint64_t SEAT_AGAIN_MS = 500;    // how often a free seat is looked for
constexpr uint64_t WISH_KEPT_MS = 400;     // a wish the menus could not take by then is refused

// Body, actor and navigation at once. `at`: four floats, aligned.
using place_fn = void (*)(uintptr_t actor, const float* at, int32_t home, int32_t always);

// False while the message cannot leave; it is told again then.
using tell_peer_fn = bool (*)(void* self, uint32_t peer, const record& r);

// Game thread.
void friends_clear();
void friend_in(uint32_t peer);             // a returning friend finds the same seat
void friend_away(uint32_t peer);           // the character goes to its gambits, the seat is kept
void friend_out(uint32_t peer);
void friend_may(uint32_t peer, bool talk);  // else chests only
// `late_ms`: how old the record was when it came. `rate`: game steps per frame.
void friend_steers(uint32_t peer, const steer_record& r, uint8_t visit, uint32_t late_ms, uint32_t rate, uint64_t now);
// Their own character, and with the second right also those nobody else plays.
uint8_t who_decides(uint32_t peer, uint16_t member);
void friend_dresses(uint32_t peer, const gear_record& r);
// The same rights.
void friend_buys(uint32_t peer, const licences_record& r);
void friend_sets_gambits(uint32_t peer, const sheet_record& r);
void friend_wishes(uint32_t peer, const wish_record& r, uint8_t visit, uint32_t late_ms, uint64_t now);
// The friend's place counts: a character that does not get there on foot is put there. `at_once`: this world stood while they walked on.
void friends_catch_up(session::game_reader& r, place_fn put, uint64_t now, bool at_once);
struct friend_counts {
    uint32_t put;           // characters that did not get there on foot
    uint32_t paid;          // orders whose time on the line was given back
    uint32_t paid_ms;       // all of them together
};
// Since the last call.
friend_counts friends_counts();
void friends_step(session::game_reader& r, uint64_t now, tell_peer_fn tell, void* self);

// The first guest seat nobody has a pad for, else one whose pad is off, else 0. Bit s = seat s.
uint8_t free_seat(uint32_t taken, uint32_t with_pad, uint32_t in_use);

// Any thread. Bit s: a friend in another game has the seat.
uint32_t friend_seats();
// Any thread. Bit s: that friend may talk to people and use doors, crystals and shops.
uint32_t talking_seats();
// Any thread: the friend in that seat is told that the last wish came to nothing.
void refuse_wish(uint32_t seat);
// Co-op thread: each wish once.
bool take_wish(uint32_t seat, wish_record* out);
// Bit s: that friend pressed in front of something. Not in take_wish.
uint32_t take_uses();

// Co-op thread: how the seat's character gets to where the friend's stands. False: it stands still.
bool friend_way(uint32_t seat, const float* here, uint64_t now, walk_order* out);

// Seats as bits; `uses` waits like a wish. Returns who was refused since the last call.
uint32_t test_friends(uint32_t seats, uint32_t talking, uint32_t uses);

}
