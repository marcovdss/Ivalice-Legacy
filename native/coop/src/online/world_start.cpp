// See world_start.h.
#include "online/world_start.h"

#include "patch/call_island.h"
#include "patch/patch_engine.h"

namespace ilc::online {
namespace {

constexpr uint32_t find_row(const char* id)
{
    for (uint32_t r = 0; r < patch::SITE_COUNT; ++r) {
        const char* a = patch::SITES[r].id;
        const char* b = id;
        while (*a != '\0' && *a == *b) {
            ++a;
            ++b;
        }
        if (*a == *b) {
            return r;
        }
    }
    return patch::SITE_COUNT;
}

constexpr uint32_t START = find_row("WS-01");
static_assert(START < patch::SITE_COUNT && patch::SITES[START].subsystem == ILC_SITE_SUBSYS_CORE && patch::island::is_call_row(START),
              "WS-01 is a CORE call row");

volatile uint32_t g_starts = 0;

int32_t on_start(patch::ctx*, uint32_t)
{
    __atomic_add_fetch(&g_starts, 1u, __ATOMIC_ACQ_REL);
    return patch::RUN_ORIGINAL;
}

}

void world_start_attach()
{
    patch::set_site_armed(START, false);
    patch::set_pinned(START, true);
    patch::set_handler(START, on_start);
}

void world_start_watch(bool on)
{
    patch::set_site_armed(START, on);
}

bool world_starts_seen()
{
    return patch::row_open(START);
}

void test_world_started()
{
    on_start(nullptr, 0);
}

uint32_t world_starts()
{
    return __atomic_load_n(&g_starts, __ATOMIC_ACQUIRE);
}

}
