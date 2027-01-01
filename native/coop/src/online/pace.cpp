// See pace.h.
#include "online/pace.h"

#include "runtime/probe.h"

namespace ilc::online {
namespace {

constexpr uint64_t SPEED_MODE = 0x1FD4A98;      // VA: u32
constexpr uint64_t SPEED_MODE_ON = 0x208E6B4;   // VA: u32, without it every frame keeps one step

bool g_held = false;

void set(session::game_reader& r, uint64_t where, uint32_t want)
{
    uint32_t now = 0;
    const uintptr_t at = r.global(where);
    if (r.u32(at, &now) && now != want) {
        store_game(reinterpret_cast<void*>(at), &want, sizeof(want));
    }
}

}

uint8_t pace_here(session::game_reader& r)
{
    uint32_t mode = 0;
    return r.u32(r.global(SPEED_MODE), &mode) && mode < PACE_MODES ? static_cast<uint8_t>(mode) : 0;
}

uint32_t pace_rate(uint8_t mode)
{
    return mode < PACE_MODES ? 1u << mode : 1u;
}

void pace_set(session::game_reader& r, uint8_t mode)
{
    const uint32_t want = mode < PACE_MODES ? mode : 0;
    set(r, SPEED_MODE, want);
    set(r, SPEED_MODE_ON, want != 0 ? 1 : 0);
}

void pace_follow(session::game_reader& r, uint8_t mode, bool held)
{
    if (!held && !g_held) {
        return;
    }
    g_held = held;
    pace_set(r, held ? mode : 0);
}

}
