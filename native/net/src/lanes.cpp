#include "lanes.h"

#include <stdlib.h>
#include <string.h>

namespace iln {

Lane& lane_of(Lanes& lanes, uint32_t peer)
{
    for (uint32_t i = 1; i < LANES; ++i)
        if (lanes.lane[i].taken && lanes.lane[i].peer == peer)
            return lanes.lane[i];
    return lanes.lane[0];
}

bool lane_open(Lanes& lanes, uint32_t peer)
{
    for (uint32_t i = 1; i < LANES; ++i) {
        if (lanes.lane[i].taken)
            continue;
        lanes.lane[i] = {};
        lanes.lane[i].taken = lanes.lane[i].open = true;
        lanes.lane[i].peer = peer;
        return true;
    }
    return false;
}

void lane_shut(Lanes& lanes, uint32_t peer)
{
    Lane& lane = lane_of(lanes, peer);
    if (&lane == &lanes.lane[0])
        return;
    lane.open = false;
    lane.taken = lane.head != nullptr;
}

void lane_add(Lanes& lanes, Node* node)
{
    Lane& lane = lane_of(lanes, node->event.peer);
    node->next = nullptr;
    if (lane.tail)
        lane.tail->next = node;
    else
        lane.head = node;
    lane.tail = node;
    ++lane.count;
    lane.loose += node->event.kind == ILN_EV_MESSAGE && !node->event.reliable;
    lane.bytes += node->event.len + static_cast<uint32_t>(sizeof(Node));
}

Node* lane_take(Lanes& lanes)
{
    for (uint32_t i = 0; i < LANES; ++i) {
        Lane& lane = lanes.lane[(lanes.turn + i) % LANES];
        Node* node = lane.head;
        if (!node)
            continue;
        lanes.turn = (lanes.turn + i + 1) % LANES;
        lane.head = node->next;
        if (!lane.head)
            lane.tail = nullptr;
        --lane.count;
        lane.loose -= node->event.kind == ILN_EV_MESSAGE && !node->event.reliable;
        lane.bytes -= node->event.len + static_cast<uint32_t>(sizeof(Node));
        if (!lane.head && !lane.open)
            lane.taken = false;
        node->next = lanes.given;
        lanes.given = node;
        return node;
    }
    return nullptr;
}

void lanes_free_given(Lanes& lanes)
{
    while (Node* node = lanes.given) {
        lanes.given = node->next;
        free(node);
    }
}

void lanes_clear(Lanes& lanes)
{
    while (lane_take(lanes))
        lanes_free_given(lanes);
    memset(&lanes, 0, sizeof lanes);
}

}  // namespace iln
