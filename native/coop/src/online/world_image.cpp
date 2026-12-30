// See world_image.h.
#include "online/world_image.h"

#include <string.h>

#include "online/units_here.h"

namespace ilc::online {
namespace {

namespace sf = save_facts;

constexpr uint32_t RUN_MIN = 8;         // a shorter run of zeros costs more than it saves
constexpr uint32_t COUNT_MAX = 0xFFFF;
constexpr uint32_t TOKEN = 4;           // u16 bytes copied, u16 zeros after them

alignas(16) uint8_t g_image[sf::IMAGE_BYTES];
alignas(16) uint8_t g_packed[WORLD_MAX];
world_here g_here;

template <typename T>
T get(const uint8_t* from)
{
    T v;
    memcpy(&v, from, sizeof(v));
    return v;
}

template <typename T>
void put(uint8_t* to, T v)
{
    memcpy(to, &v, sizeof(v));
}

uint32_t sum_of(const uint8_t* bytes, uint32_t n)
{
    uint64_t h = 14695981039346656037u;   // NOTADDR: FNV-1a over 8 bytes at a time
    for (uint32_t i = 0; i < n; i += 8) {
        h = (h ^ get<uint64_t>(bytes + i)) * 1099511628211u;   // NOTADDR
        h ^= h >> 29;
    }
    return static_cast<uint32_t>(h ^ (h >> 32));
}
static_assert(sf::IMAGE_BYTES % 8 == 0);

uint32_t zeros_at(const uint8_t* from, uint32_t n)
{
    uint32_t k = 0;
    while (k + 8 <= n && get<uint64_t>(from + k) == 0) {
        k += 8;
    }
    while (k < n && from[k] == 0) {
        ++k;
    }
    return k;
}

// The game expands the copy at AT_PARTY_COPY when the world starts, so both have to be this game's party.
bool is_a_world(const uint8_t* image, uint32_t location)
{
    const uint32_t first = get<uint32_t>(image + sf::AT_CHECK);
    const uint32_t second = get<uint32_t>(image + sf::AT_CHECK + 4);
    for (uint32_t m = 0; m < sf::MEMBERS; ++m) {
        // 0x234ED0 uses it as an index without a limit.
        if (get<uint32_t>(image + sf::AT_PARTY + sf::SHEET_IN_USE + 4 * m) >= sf::SHEETS_A_MEMBER) {
            return false;
        }
    }
    const bool known = (first == 0 && second == 0) || (first == sf::CHECK_FIRST && second == sf::CHECK_SECOND);
    return known && (image[sf::AT_TRIAL] & 1) == 0 && get<uint32_t>(image + sf::AT_PARTY_COPY) == sf::PARTY_MAGIC &&
           get<uint32_t>(image + sf::AT_PARTY) == sf::PARTY_MAGIC &&
           (get<uint32_t>(image + sf::AT_PARTY + sf::PARTY_FLAGS) & sf::PARTY_SECOND_SET) == 0 &&
           get<uint32_t>(image + sf::AT_LOCATION) == location && location != 0xFFFFFFFFu;   // NOTADDR
}

bool variables(session::game_reader& r, uintptr_t pointer, uint8_t* out)
{
    uintptr_t block = 0;
    return r.ptr(r.global(pointer), &block) && (block == 0 || r.read(block, out, sf::VARIABLES_BYTES));
}

}

uint32_t pack_zeros(const uint8_t* from, uint32_t n, uint8_t* out, uint32_t room)
{
    uint32_t used = 0;
    for (uint32_t i = 0; i < n;) {
        const uint32_t start = i;
        uint32_t zeros = 0;
        while (i < n && i - start < COUNT_MAX) {
            zeros = from[i] == 0 ? zeros_at(from + i, n - i < COUNT_MAX ? n - i : COUNT_MAX) : 0;
            if (zeros >= RUN_MIN || i + zeros == n) {
                break;
            }
            const uint32_t left = COUNT_MAX - (i - start);
            i += zeros == 0 ? 1 : zeros < left ? zeros : left;
            zeros = 0;
        }
        const uint32_t copied = i - start;
        if (room - used < TOKEN + copied) {
            return 0;
        }
        put(out + used, static_cast<uint16_t>(copied));
        put(out + used + 2, static_cast<uint16_t>(zeros));
        memcpy(out + used + TOKEN, from + start, copied);
        used += TOKEN + copied;
        i += zeros;
    }
    return used;
}

bool unpack_zeros(const uint8_t* from, uint32_t len, uint8_t* out, uint32_t n)
{
    uint32_t at = 0;
    uint32_t filled = 0;
    while (at < len) {
        if (len - at < TOKEN) {
            return false;
        }
        const uint32_t copied = get<uint16_t>(from + at);
        const uint32_t zeros = get<uint16_t>(from + at + 2);
        at += TOKEN;
        if (copied + zeros == 0 || len - at < copied || n - filled < copied + zeros) {
            return false;
        }
        memcpy(out + filled, from + at, copied);
        memset(out + filled + copied, 0, zeros);
        at += copied;
        filled += copied + zeros;
    }
    return filled == n;
}

world_result gather_world(session::game_reader& r, uint8_t* out)
{
    memset(out, 0, sf::IMAGE_BYTES);
    uint8_t* const party = out + sf::AT_PARTY;
    uint8_t* const timers = out + sf::AT_TIMERS;
    uintptr_t block = 0;
    int8_t kind = 0;
    if (area_loads(r)) {
        return WORLD_NOT_NOW;
    }
    if (!r.ptr(r.global(sf::PARTY), &block) || block == 0 || !r.read(r.global(sf::WORKING), out, sf::IMAGE_HEAD) ||
        !r.read(block, party, sf::PARTY_BYTES) || !r.read(r.global(sf::FLAGS), out + sf::AT_FLAGS, sf::FLAGS_BYTES) ||
        !variables(r, sf::VARIABLES, out + sf::AT_VARIABLES) || !variables(r, sf::MORE_VARIABLES, out + sf::AT_MORE_VARIABLES) ||
        !r.read(r.global(sf::SCRIPT_FIRST), out + sf::AT_SCRIPT, 2) || !r.read(r.global(sf::SCRIPT_SECOND), out + sf::AT_SCRIPT + 2, 2) ||
        !r.read(r.global(sf::TIMER_KIND), &kind, 1) || !r.read(r.global(sf::TIMER_AREA), timers + 4, 4)) {
        return WORLD_UNREADABLE;
    }
    for (uint32_t m = 0; m < sf::MEMBERS; ++m) {
        const int32_t sheet = get<int32_t>(party + sf::SHEET_IN_USE + 4 * m);
        if (sheet < 0 || sheet >= static_cast<int32_t>(sf::SHEETS_A_MEMBER)) {
            return WORLD_NOT_NOW;
        }
        memcpy(party + sf::MEMBER_BYTES * m + sf::MEMBER_SHEET,
               party + sf::SHEETS + sf::SHEET_BYTES * (sf::SHEETS_A_MEMBER * m + static_cast<uint32_t>(sheet)), sf::SHEET_BYTES);
    }
    memcpy(out + sf::AT_PARTY_COPY, party, sf::PARTY_COPY_BYTES);
    put(timers, static_cast<int32_t>(kind));
    memcpy(timers + 0x08, party + sf::PARTY_TIMERS + 0x10, 0x10);
    memcpy(timers + 0x18, party + sf::PARTY_TIMERS, 0x10);
    memcpy(timers + 0x28, party + sf::PARTY_TIMER_FLAGS, 4);
    return is_a_world(out, get<uint32_t>(out + sf::AT_LOCATION)) ? WORLD_OK : WORLD_NOT_NOW;
}

world_result pack_world(session::game_reader& r, uint32_t location, uint32_t world, const uint8_t** out, uint32_t* bytes)
{
    forget_world();   // the buffer is shared
    const world_result result = gather_world(r, g_image);
    if (result != WORLD_OK) {
        return result;
    }
    if (get<uint32_t>(g_image + sf::AT_LOCATION) != location) {
        return WORLD_NOT_NOW;
    }
    world_head head = {};
    head.bytes = sf::IMAGE_BYTES;
    head.packed = pack_zeros(g_image, sf::IMAGE_BYTES, g_packed + sizeof(head), sizeof(g_packed) - sizeof(head));
    head.sum = sum_of(g_image, sf::IMAGE_BYTES);
    head.location = location;
    head.world = world;
    if (head.packed == 0) {
        return WORLD_UNREADABLE;
    }
    memcpy(g_packed, &head, sizeof(head));
    *out = g_packed;
    *bytes = static_cast<uint32_t>(sizeof(head)) + head.packed;
    return WORLD_OK;
}

bool take_world(const uint8_t* bytes, uint32_t len)
{
    forget_world();
    world_head head;
    if (len < sizeof(head)) {
        return false;
    }
    memcpy(&head, bytes, sizeof(head));
    if (head.bytes != sf::IMAGE_BYTES || head.packed != len - sizeof(head) ||
        !unpack_zeros(bytes + sizeof(head), head.packed, g_image, sf::IMAGE_BYTES) ||
        sum_of(g_image, sf::IMAGE_BYTES) != head.sum || !is_a_world(g_image, head.location)) {
        return false;
    }
    g_here = {g_image, head.location, head.world, head.packed, g_here.count + 1};
    return true;
}

world_here world_taken()
{
    return g_here;
}

void forget_world()
{
    g_here = {nullptr, 0, 0, 0, g_here.count};
}

}
