// See chests.h.
#include "online/chests.h"

#include "online/save_facts.h"

namespace ilc::online {
namespace {

using session::game_reader;

constexpr uintptr_t IMAGE_VA = 0x120000;       // VA
constexpr uintptr_t ROLLED = 0x2EC3E60;        // VA: the last areas, each s32 area, u32 stands, u32 rolled
constexpr uint32_t ROLLED_AREAS = 3;
constexpr uint32_t ROLLED_BYTES = 12;
constexpr uintptr_t SHOW = 0x2EBB80;           // VA: (thread, u8 on) of a model
constexpr uintptr_t NO_SIGN = 0x25D5E0;        // VA: (thread, s32 kind) nobody can press here any more
constexpr int32_t SIGN_PRESS = 2;
constexpr uint32_t NUMBERS = 32;
constexpr uint32_t CHESTS_MOST = 32;

struct chest {
    uintptr_t thread;
    uint8_t number;
};

struct {
    uint32_t visit;
    uint32_t count;
    chest here[CHESTS_MOST];
} g;

bool stands(const scene& s, uint8_t number)
{
    return !s.chests_told || (s.chests >> number & 1) != 0;
}

}

chest_calls chest_calls_at(uintptr_t image_base)
{
    const uintptr_t slide = image_base - IMAGE_VA;
    return {reinterpret_cast<decltype(chest_calls::show)>(SHOW + slide), reinterpret_cast<decltype(chest_calls::no_sign)>(NO_SIGN + slide)};
}

uint32_t chests_here(game_reader& r)
{
    uint32_t area = 0;
    if (!r.u32(r.global(save_facts::WORKING) + save_facts::AT_LOCATION, &area)) {
        return 0;
    }
    for (uint32_t i = 0; i < ROLLED_AREAS; ++i) {
        uint32_t row[ROLLED_BYTES / 4];
        // An entry that is used again keeps the bits of its last area, so only those rolled here count.
        if (r.read(r.global(ROLLED) + i * ROLLED_BYTES, row, sizeof(row)) && row[0] == area && row[2] != 0) {
            return row[1] & row[2];
        }
    }
    return 0;
}

bool chest_comes(const scene& s, uint32_t visit, uintptr_t row, uintptr_t thread)
{
    if (g.visit != visit) {
        g.visit = visit;
        g.count = 0;
    }
    const uint8_t number = *reinterpret_cast<const volatile uint8_t*>(row) % NUMBERS;
    if (!stands(s, number)) {
        return false;
    }
    if (g.count < CHESTS_MOST) {
        g.here[g.count++] = {thread, number};
    }
    return true;
}

void chests_step(const scene& s, uint32_t visit, const chest_calls& calls)
{
    for (uint32_t i = g.visit == visit ? g.count : 0; i-- > 0;) {
        const chest c = g.here[i];
        if (!stands(s, c.number)) {
            g.here[i] = g.here[--g.count];
            calls.show(c.thread, 0);
            calls.no_sign(c.thread, SIGN_PRESS);
        }
    }
}

}
