#include "gate.h"

#include <string.h>

namespace iln {
namespace {

constexpr int64_t TRY_TIME = 60000000;
constexpr uint32_t TRIES = 3;

uint32_t held_by(const Door& door, uint64_t host)
{
    uint32_t count = 0;
    for (const Door::Head& head : door.head)
        count += head.from.host == host;
    return count;
}

// One of two places at random, the one whose host holds more: a crowd pushes out itself.
uint32_t crowded(Door& door)
{
    door.dice = door.dice * 1664525 + 1013904223;
    const uint32_t a = (door.dice >> 24) % DOOR_SLOTS, b = (door.dice >> 12) % DOOR_SLOTS;
    return held_by(door, door.head[a].from.host) >= held_by(door, door.head[b].from.host) ? a : b;
}

}  // namespace

void door_add(Door& door, const uint8_t* bytes, uint32_t len, const Address& from)
{
    if (!len || len > HANDSHAKE_MAX)
        return;
    uint32_t place = DOOR_SLOTS;
    for (uint32_t i = 0; i < DOOR_SLOTS; ++i) {
        if (door.head[i].len && same(door.head[i].from, from)) {
            place = i;
            break;
        }
        if (!door.head[i].len && place == DOOR_SLOTS)
            place = i;
    }
    if (place == DOOR_SLOTS)
        place = crowded(door);
    door.waiting += !door.head[place].len;
    door.head[place] = {from, len};
    memcpy(door.bytes[place], bytes, len);
}

bool door_take(Door& door, Visit& out)
{
    if (!door.waiting)
        return false;
    uint32_t place = DOOR_SLOTS;
    for (uint32_t i = 0; i < DOOR_SLOTS; ++i) {
        const uint32_t at = (door.turn + i) % DOOR_SLOTS;
        if (!door.head[at].len)
            continue;
        if (door.head[at].from.host != door.last) {
            place = at;
            break;
        }
        if (place == DOOR_SLOTS)
            place = at;
    }
    door.turn = place + 1;
    door.last = door.head[place].from.host;
    --door.waiting;
    out.len = door.head[place].len;
    out.from = door.head[place].from;
    memcpy(out.bytes, door.bytes[place], out.len);
    door.head[place] = {};
    return true;
}

bool proof_used(const UsedProofs& used, const uint8_t* nonce)
{
    for (const auto& known : used.nonce)
        if (!memcmp(known, nonce, NONCE))
            return true;
    return false;
}

void proof_use(UsedProofs& used, const uint8_t* nonce)
{
    memcpy(used.nonce[used.next++ % USED_PROOFS], nonce, NONCE);
}

bool proof_failed(FailedProofs& failed, uint64_t host, int64_t now)
{
    FailedProofs::Entry* entry = nullptr;
    FailedProofs::Entry* oldest = &failed.entry[0];
    for (FailedProofs::Entry& other : failed.entry) {
        if (other.host == host)
            entry = &other;
        if (other.since < oldest->since)
            oldest = &other;
    }
    if (!entry || now - entry->since > TRY_TIME) {
        entry = entry ? entry : oldest;
        *entry = {host, now, 0};
    }
    if (entry->count >= TRIES)
        return false;
    ++entry->count;
    return true;
}

}  // namespace iln
