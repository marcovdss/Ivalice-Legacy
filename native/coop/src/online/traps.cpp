// See traps.h.
#include "online/traps.h"

#include <string.h>

#include "online/save_facts.h"

namespace ilc::online {
namespace {

using session::game_reader;

constexpr uintptr_t IMAGE_VA = 0x120000;       // VA
constexpr uintptr_t ROLLED = 0x2EC3EA0;        // VA: the last areas, each s32 area, u32 stand, u32 unused
constexpr uint32_t ROLLED_AREAS = 3;
constexpr uint32_t ROLLED_BYTES = 12;
constexpr uint32_t ROLLED_COUNT = 0x28;        // s32, areas in use
constexpr uintptr_t TRAPS = 0x22BE948;         // VA: pointer to {s32 count, u32 where each trap stands from here}
constexpr uintptr_t SEEN = 0x22BE944;          // VA: 1 while Libra shows them
constexpr uint32_t TRAPS_MOST = 32;
constexpr uint32_t MODELS_MOST = 16;
constexpr float PLACE_UNIT = 10.0f;            // a trap begins with s16 x and z in tenths

constexpr uintptr_t DATA = 0x2641B0;           // VA: (s32 registry, u32 block)
constexpr uintptr_t PLACE = 0x2FB560;          // VA: (s32 trap, float x, float z)
constexpr uintptr_t FACE = 0x3EC700;           // VA: (trap, u32 face)
constexpr uintptr_t KEEP = 0x2FB3B0;           // VA: (rolled areas, area, stand)

constexpr uint32_t FACE_SHOWN = 1;
constexpr uint32_t FACE_HIDDEN = 2;
constexpr uint32_t FACE_WENT_OFF = 3;

bool area_of(game_reader& r, uint32_t* area)
{
    return r.u32(r.global(save_facts::WORKING) + save_facts::AT_LOCATION, area);
}

bool rolled_in(game_reader& r, uint32_t area, uint32_t* stand)
{
    uint32_t used = 0;
    if (!r.u32(r.global(ROLLED) + ROLLED_COUNT, &used)) {
        return false;
    }
    for (uint32_t i = 0; i < ROLLED_AREAS && i < used; ++i) {
        uint32_t row[ROLLED_BYTES / 4];
        if (r.read(r.global(ROLLED) + i * ROLLED_BYTES, row, sizeof(row)) && row[0] == area) {
            *stand = row[1];
            return true;
        }
    }
    return false;
}

bool place_of(game_reader& r, uintptr_t data, uint32_t trap, float* x, float* z)
{
    uint32_t where = 0;
    int16_t at[2];
    if (!r.u32(data + 4 + 4 * trap, &where) || !r.read(data + where, at, sizeof(at))) {
        return false;
    }
    *x = static_cast<float>(at[0]) / PLACE_UNIT;
    *z = static_cast<float>(at[1]) / PLACE_UNIT;
    return true;
}

}

trap_calls trap_calls_at(uintptr_t image_base)
{
    const uintptr_t slide = image_base - IMAGE_VA;
    return {reinterpret_cast<decltype(trap_calls::data)>(DATA + slide), reinterpret_cast<decltype(trap_calls::place)>(PLACE + slide),
            reinterpret_cast<decltype(trap_calls::face)>(FACE + slide), reinterpret_cast<decltype(trap_calls::keep)>(KEEP + slide)};
}

bool traps_here(game_reader& r, uint32_t* stand)
{
    uint32_t area = 0;
    return area_of(r, &area) && rolled_in(r, area, stand);
}

void traps_step(game_reader& r, const scene& s, const trap_calls& calls)
{
    uint32_t area = 0;
    uint32_t own = 0;
    if (!s.traps_told || !area_of(r, &area) || !rolled_in(r, area, &own) || own == s.traps) {
        return;
    }
    // The list of the area before this one can still be noted while the new area has not placed its traps.
    uintptr_t data = 0;
    uint32_t count = 0;
    if (!r.ptr(r.global(TRAPS), &data) || data == 0 || data != calls.data(0, 0) || !r.u32(data, &count) || count > INT32_MAX) {
        return;
    }
    uint32_t seen = 0;
    r.u32(r.global(SEEN), &seen);
    uint32_t stand = 0;
    for (uint32_t i = 0; i < count && i < TRAPS_MOST; ++i) {
        const uint32_t bit = 1u << i;
        const int32_t trap = static_cast<int32_t>(i);
        float x = 0;
        float z = 0;
        stand |= s.traps & bit;
        if (((own ^ s.traps) & bit) == 0 || i >= MODELS_MOST) {
            continue;
        }
        if ((s.traps & bit) == 0) {
            calls.face(trap, (s.traps_gone & bit) != 0 ? FACE_WENT_OFF : FACE_HIDDEN);
        } else if (place_of(r, data, i, &x, &z)) {
            calls.place(trap, x, z);
            calls.face(trap, seen != 0 ? FACE_SHOWN : FACE_HIDDEN);
        }
    }
    if (stand != own) {
        calls.keep(r.global(ROLLED), area, stand);
    }
}

}
