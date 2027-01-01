// See world_start.h.
#include "online/world_start.h"

#include "online/save_facts.h"
#include "online/visit.h"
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

volatile uintptr_t g_base = save_facts::IMAGE_VA;
volatile uint32_t g_starts = 0;

int32_t on_start(patch::ctx*, uint32_t)
{
    // The area that ends is another host's, and its explored squares would go into the world that starts.
    if (visit_away()) {
        const uintptr_t slide = __atomic_load_n(&g_base, __ATOMIC_ACQUIRE) - save_facts::IMAGE_VA;
        __atomic_and_fetch(reinterpret_cast<uint32_t*>(save_facts::MAP_IN_USE + slide), ~1u, __ATOMIC_RELAXED);
    }
    __atomic_add_fetch(&g_starts, 1u, __ATOMIC_ACQ_REL);
    return patch::RUN_ORIGINAL;
}

}

void world_start_attach(uintptr_t image_base)
{
    __atomic_store_n(&g_base, image_base, __ATOMIC_RELEASE);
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
