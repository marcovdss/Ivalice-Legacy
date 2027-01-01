#pragma once
// The reliable layer: segments, confirmations, resending and order, inside sealed packets. Times are in microseconds.

#include <stdint.h>

#include "iln.h"
#include "wire.h"

namespace iln {

constexpr uint32_t WINDOW = 256;          // segments per stream, and the reach of a confirmation
constexpr uint32_t SEGMENT = 1100;
constexpr uint32_t CONTROL = ILN_STREAMS;
constexpr uint32_t STREAMS = ILN_STREAMS + 1;
constexpr uint32_t RECORDS = 512;
constexpr uint32_t REFS = 24;
constexpr uint32_t WAITING_MAX = 4u << 20;
constexpr uint32_t LOOSE_MAX = 64;
constexpr uint32_t PACKET_MESSAGES = 64;

struct Node {
    Node* next;
    uint64_t arrival;      // order between the two queues of a lane
    iln_event event;
    uint8_t* bytes() { return reinterpret_cast<uint8_t*>(this + 1); }
};

Node* node_new(uint32_t kind, uint32_t len);

struct Block {
    Block* next;
    uint32_t size;
    uint32_t first;
    uint32_t last;
    uint8_t* bytes() { return reinterpret_cast<uint8_t*>(this + 1); }
};

struct Slot {
    Block* block;
    uint32_t at;
    uint16_t len;
    uint8_t state;
};

struct TxStream {
    Block* head;
    Block* tail;
    Block* cursor;
    uint32_t cursor_at;
    uint32_t base;       // oldest segment not confirmed
    uint32_t next;       // next segment never sent
    uint32_t end;        // next segment to be queued
    uint32_t lost;
    uint32_t order;      // last unreliable order number
    int64_t stuck;       // how long the oldest segment has waited while the peer was heard
    Slot ring[WINDOW];
};

struct Segment {
    uint32_t len;
    uint8_t* bytes() { return reinterpret_cast<uint8_t*>(this + 1); }
};

struct RxStream {
    uint32_t next;
    uint32_t order;
    Node* message;
    uint32_t filled;
    Segment* early[WINDOW];
};

struct Loose {
    Loose* next;
    uint32_t order;
    uint16_t len;
    uint8_t stream;
    uint8_t* bytes() { return reinterpret_cast<uint8_t*>(this + 1); }
};

struct Record {
    uint64_t number;
    int64_t sent;
    uint8_t state;
    uint8_t refs;
    uint8_t stream[REFS];
    uint32_t segment[REFS];
};

struct Channel {
    TxStream tx[STREAMS];
    RxStream rx[STREAMS];
    Record records[RECORDS];
    uint64_t number;       // next packet number, 1 is the first
    uint64_t oldest;       // oldest number that may be unresolved
    uint64_t confirmed;    // newest number the peer confirmed
    uint64_t recovery;
    uint32_t in_flight;
    uint32_t window;
    uint32_t threshold;
    uint32_t growth;
    uint32_t backoff;
    int64_t round_trip;
    int64_t variation;
    uint32_t loss;         // 16.16 fraction
    uint64_t seen_top;
    uint64_t seen[4];      // bit n = number seen_top - n
    uint32_t unconfirmed;  // packets received since the last confirmation
    int64_t seen_at;       // when seen_top came in
    int64_t ack_since;     // 0 = nothing to confirm
    bool user_open;
    uint32_t queued;
    Loose* loose_head;
    Loose* loose_tail;
    uint32_t loose;
    uint32_t turn;
    Node* ready_head;
    Node* ready_tail;
    uint32_t partial;      // bytes held for messages that are not complete
    int64_t ticked;
};

void channel_start(Channel& c);
void channel_free(Channel& c);

bool channel_send(Channel& c, uint32_t stream, const void* bytes, uint32_t len);
bool channel_send_loose(Channel& c, uint32_t stream, const void* bytes, uint32_t len);

// False for a number seen before or too old to tell.
bool channel_fresh(const Channel& c, uint64_t number);
void channel_seen(Channel& c, uint64_t number, int64_t now);
// False when the bytes break the layout or the limits: that peer cannot be trusted further.
bool channel_read(Channel& c, const uint8_t* body, uint32_t len, bool allow_user, bool allow_control, int64_t now);

// Confirms with the next build instead of waiting for company.
void channel_confirm_now(Channel& c);

// Takes only the confirmations out of a packet that has to come again. False like channel_read.
bool channel_read_acks(Channel& c, const uint8_t* body, uint32_t len, int64_t now);
bool channel_holds_reliable(const uint8_t* body, uint32_t len);

// heard: the peer is talking, so a segment without a confirmation is the peer's doing.
void channel_tick(Channel& c, bool heard, int64_t now);
int64_t channel_stuck(const Channel& c);
// Fills one packet body and returns its length, 0 when nothing is due.
uint32_t channel_build(Channel& c, uint8_t* body, bool ping, int64_t now, uint64_t& number);
bool channel_loose_waiting(const Channel& c);
// Something on the bulk stream was never sent, and the line has room for it.
bool channel_bulk_waiting(const Channel& c);

}  // namespace iln
