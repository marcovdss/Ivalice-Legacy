#pragma once
// Events waiting for the caller, one lane per peer, handed out in turn. Lane 0 belongs to the module itself and to the host.

#include <stdint.h>

#include "channel.h"

namespace iln {

constexpr uint32_t LANES = 32;
constexpr uint32_t LOOSE_UNREAD = 512;   // unread unreliable messages of a peer; a newer one replaces the oldest

struct Queue {
    Node* head;
    Node* tail;
    uint32_t count;
};

struct Lane {
    bool taken;
    bool open;             // more may come for this peer
    uint32_t peer;
    Queue kept;            // everything but unreliable messages
    Queue loose;
    uint32_t skipped;      // unreliable messages replaced since the caller last caught up
    uint32_t bytes;
};

struct Lanes {
    Lane lane[LANES];
    uint32_t turn;
    uint64_t arrivals;
    Node* given;           // handed to the caller, freed by the next poll
};

Lane& lane_of(Lanes& lanes, uint32_t peer);
// False when every lane is in use.
bool lane_open(Lanes& lanes, uint32_t peer);
// After the last event of a peer.
void lane_shut(Lanes& lanes, uint32_t peer);
void lane_add(Lanes& lanes, Node* node);
Node* lane_take(Lanes& lanes);
void lanes_free_given(Lanes& lanes);
void lanes_clear(Lanes& lanes);

}  // namespace iln
