#include "lanes.h"

#include <stdlib.h>
#include <string.h>

namespace iln {

namespace {

Node* pop(Lane& lane, Queue& queue)
{
    Node* node = queue.head;
    queue.head = node->next;
    if (!queue.head)
        queue.tail = nullptr;
    --queue.count;
    lane.bytes -= node->event.len + static_cast<uint32_t>(sizeof(Node));
    return node;
}

bool empty(const Lane& lane)
{
    return !lane.kept.head && !lane.loose.head;
}

}  // namespace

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
    lane.taken = !empty(lane);
}

void lane_add(Lanes& lanes, Node* node)
{
    Lane& lane = lane_of(lanes, node->event.peer);
    const bool loose = node->event.kind == ILN_EV_MESSAGE && !node->event.reliable;
    Queue& queue = loose ? lane.loose : lane.kept;
    if (loose && queue.count >= LOOSE_UNREAD) {
        free(pop(lane, queue));
        ++lane.skipped;
    }
    node->next = nullptr;
    node->arrival = ++lanes.arrivals;
    if (queue.tail)
        queue.tail->next = node;
    else
        queue.head = node;
    queue.tail = node;
    ++queue.count;
    lane.bytes += node->event.len + static_cast<uint32_t>(sizeof(Node));
}

Node* lane_take(Lanes& lanes)
{
    for (uint32_t i = 0; i < LANES; ++i) {
        Lane& lane = lanes.lane[(lanes.turn + i) % LANES];
        if (empty(lane))
            continue;
        lanes.turn = (lanes.turn + i + 1) % LANES;
        const Node* kept = lane.kept.head;
        const Node* loose = lane.loose.head;
        Node* node = pop(lane, !loose || (kept && kept->arrival < loose->arrival) ? lane.kept : lane.loose);
        if (!lane.loose.head)
            lane.skipped = 0;
        if (empty(lane) && !lane.open)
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
