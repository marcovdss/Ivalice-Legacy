#pragma once
// The two ways a packet travels. A link only moves datagrams, everything above it is the same for both.

#include <stdint.h>

#include "iln.h"

namespace iln {

struct Address {
    uint64_t host;   // IPv4 in host order, or the Steam user
    uint32_t port;   // 0 on Steam
};

inline bool same(const Address& a, const Address& b)
{
    return a.host == b.host && a.port == b.port;
}

enum class LinkState : uint8_t { OPENING, READY, FAILED };

// Parses "a.b.c.d" or "a.b.c.d:port".
bool parse_address(const char* text, Address& out);

namespace udp {
iln_reason host(bool local);
iln_reason join(bool local, const Address* target);
void close();
bool send(const Address& to, const uint8_t* bytes, uint32_t len);
// Length of the packet, 0 when none waits, -1 for one that is not usable.
int32_t receive(uint8_t* bytes, uint32_t cap, Address& from);
// Where a friend's greeting goes: the typed address, or this PC and every broadcast address.
uint32_t targets(Address* out, uint32_t max);
}  // namespace udp

namespace steam {
constexpr uint32_t LABEL = 33;   // the tag as hexadecimal text
iln_reason host(const char* label);
iln_reason join(const char* label);
void close();
void poll(int64_t now);
LinkState state();
bool send(const Address& to, const uint8_t* bytes, uint32_t len, bool last_words);
int32_t receive(uint8_t* bytes, uint32_t cap, Address& from);
uint32_t targets(Address* out, uint32_t max);
// A user whose session Steam gave up.
bool failed_user(uint64_t& user);
void drop(uint64_t user);
}  // namespace steam

}  // namespace iln
