// See world_runs.h.
#include "online/world_runs.h"

#include "patch/call_island.h"
#include "patch/patch_engine.h"
#include "session/reader.h"
#include "wait/wait_facts.h"

namespace ilc::online {
namespace {

using patch::ctx;

constexpr bool same_id(const char* a, const char* b)
{
    while (*a != '\0' && *a == *b) {
        ++a;
        ++b;
    }
    return *a == *b;
}

constexpr uint32_t find_row(const char* id)
{
    uint32_t r = 0;
    while (r < patch::SITE_COUNT && !same_id(patch::SITES[r].id, id)) {
        ++r;
    }
    return r;
}

constexpr uint32_t CLOCK = find_row("PW-01");
static_assert(CLOCK < patch::SITE_COUNT && patch::SITES[CLOCK].subsystem == ILC_SITE_SUBSYS_CORE && patch::island::is_call_row(CLOCK), "PW-01 is an optional CORE call row");

constexpr uintptr_t AFTER_ASKED = 0x3EB9A9;      // VA
constexpr uintptr_t TIMERS = 0x3EB9F7;           // VA: behind every question
constexpr uint32_t SET_LOADS = 0x13;             // u8 of a script set
constexpr uint32_t SET_STATE = 0x17;             // u8; both low bits = ready
constexpr uint8_t SET_SKIPS = 0x80;              // of its flags

uintptr_t g_base = session::facts::IMAGE_VA;
volatile uint32_t g_waits = 0;
volatile uint32_t g_runs_under = 0;   // pause reasons, 0 = as the game decides

// Everything the game asks for but the talk itself.
bool may_run(uint32_t under)
{
    session::game_reader r(g_base);
    uint32_t held = 0;
    uint8_t mode = 0;
    uint8_t flags = 0;
    uint8_t loads = 0;
    const uintptr_t sets = r.global(session::facts::SCRIPT_SETS);
    if (!r.u32(r.global(wait::facts::REASONS_HELD), &held) || (held & ~under) != 0 || !r.u8(r.global(wait::facts::GAME_MODE), &mode) ||
        mode != wait::facts::GAME_MODE_PLAY || !r.u8(sets + session::facts::SET_FLAGS, &flags) || (flags & (SET_SKIPS | 1)) != 1 ||
        !r.u8(sets + SET_LOADS, &loads) || loads != 0) {
        return false;
    }
    for (uint32_t i = 0; i < session::facts::SCRIPT_SET_COUNT; ++i) {
        const uintptr_t set = sets + i * session::facts::SCRIPT_SET_SIZE;
        uint8_t ready = 0;
        if (!r.u8(set + session::facts::SET_FLAGS, &flags) || !r.u8(set + SET_STATE, &ready) || ((flags & 1) != 0 && (ready & 3) != 3)) {
            return false;
        }
    }
    return true;
}

// rax not 0: the game is paused, and its eight timers stay as they are.
int32_t paused(ctx* c, uint32_t)
{
    if (__atomic_load_n(&g_waits, __ATOMIC_ACQUIRE) == 0) {
        const uint32_t under = __atomic_load_n(&g_runs_under, __ATOMIC_ACQUIRE);
        if (under == 0 || !may_run(under)) {
            return patch::RUN_ORIGINAL;
        }
        c->resume = g_base + (TIMERS - session::facts::IMAGE_VA);
        return patch::RESUME;
    }
    c->rax = 1;
    c->resume = g_base + (AFTER_ASKED - session::facts::IMAGE_VA);
    return patch::RESUME;
}

void arm() { patch::set_site_armed(CLOCK, g_waits != 0 || g_runs_under != 0); }

}

void world_runs_attach(uintptr_t image_base)
{
    g_base = image_base;
    g_waits = 0;
    g_runs_under = 0;
    patch::set_handler(CLOCK, paused);
    patch::set_stale_handler(CLOCK, paused);
    patch::set_site_armed(CLOCK, false);
}

uintptr_t test_clock_asked()
{
    ctx c = {};
    return paused(&c, 0) == patch::RESUME ? static_cast<uintptr_t>(c.resume) : 0;
}

bool clock_waiting() { return __atomic_load_n(&g_waits, __ATOMIC_ACQUIRE) != 0; }

void clock_waits(bool on)
{
    if (on != clock_waiting()) {
        __atomic_store_n(&g_waits, on ? 1u : 0u, __ATOMIC_RELEASE);
        arm();
    }
}

void clock_runs(bool on, uint32_t reasons)
{
    __atomic_store_n(&g_runs_under, on ? reasons : 0u, __ATOMIC_RELEASE);
    arm();
}

bool clock_row_open() { return patch::row_open(CLOCK); }

}
