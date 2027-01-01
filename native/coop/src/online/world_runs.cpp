// See world_runs.h.
#include "online/world_runs.h"

#include "patch/call_island.h"
#include "patch/patch_engine.h"
#include "session/game_facts.h"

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

uintptr_t g_base = session::facts::IMAGE_VA;
volatile uint32_t g_waits = 0;

// Not 0: the game is paused, and its eight timers stay as they are.
int32_t paused(ctx* c, uint32_t)
{
    if (__atomic_load_n(&g_waits, __ATOMIC_ACQUIRE) == 0) {
        return patch::RUN_ORIGINAL;
    }
    c->rax = 1;
    c->resume = g_base + (AFTER_ASKED - session::facts::IMAGE_VA);
    return patch::RESUME;
}

}

void world_runs_attach(uintptr_t image_base)
{
    g_base = image_base;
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
        patch::set_site_armed(CLOCK, on);
    }
}

}
