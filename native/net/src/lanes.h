#pragma once
// Events waiting for the caller, one lane per peer, handed out in turn. Lane 0 belongs to the module itself and to the host.

#include <stdint.h>

#include "channel.h"

namespace iln {

constexpr uint32_t LANES = 32;

struct Lane {
    bool taken;
    bool open;             // more may come for this peer
    uint32_t peer;
    Node* head;
    Node* tail;
    uint32_t count;
    uint32_t loose;        // unreliable messages among them
    uint32_t bytes;
};

struct Lanes {
    Lane lane[LANES];
    uint32_t turn;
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
