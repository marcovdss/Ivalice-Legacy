// Class skills on the Quickening rows (see skills.h).
#include "skills/skills.h"

#include "patch/call_island.h"
#include "skills/skills_facts.h"

namespace ilc::skills {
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

constexpr int32_t find_row(const char* id)
{
    for (uint32_t r = 0; r < patch::SITE_COUNT; ++r) {
        if (same_id(patch::SITES[r].id, id)) {
            return static_cast<int32_t>(r);
        }
    }
    return -1;
}

constexpr int32_t SK01 = find_row("SK-01");
static_assert(SK01 >= 0 && patch::SITES[SK01].policy == ILC_SITE_POLICY_PATCH &&
                  patch::SITES[SK01].subsystem == ILC_SITE_SUBSYS_CORE && patch::SITES[SK01].hook_len == 5 &&
                  (patch::SITES[SK01].flags & ILC_SITE_FLAG_OPTIONAL) != 0 &&
                  patch::SITES[SK01].rva == facts::STEP_TEST - facts::IMAGE_VA &&
                  !patch::island::is_call_row(static_cast<uint32_t>(SK01)),
              "SK-01 is an optional CORE MinHook detour over one instruction");

volatile uintptr_t g_image_base = facts::IMAGE_VA;

}

int32_t sk01(ctx* c, uint32_t)
{
    const uint16_t index = static_cast<uint16_t>(static_cast<uint16_t>(c->r13) - facts::SKIP_FIRST);
    if (index > facts::SKIP_SPAN ||
        (*reinterpret_cast<const volatile uint32_t*>(c->r15 + facts::ROW_FLAGS) & facts::ROW_CINEMATIC) != 0) {
        return patch::RUN_ORIGINAL;
    }
    // The registers as the skipped instructions leave them.
    c->rax = facts::SKIP_FIRST;
    c->r13 = (c->r13 & ~uint64_t{0xFFFF}) | index;
    c->resume = g_image_base + (facts::STEP_HITS - facts::IMAGE_VA);
    return patch::RESUME;
}

bool attach(uintptr_t image_base)
{
    __atomic_store_n(&g_image_base, image_base, __ATOMIC_RELEASE);
    const uint32_t row = static_cast<uint32_t>(SK01);
    // Beatless: a late co-op thread must not turn a converted skill into one without hits.
    const bool ok = patch::trampoline(row) != nullptr && patch::set_beatless(row, true) &&
                    patch::set_handler(row, sk01) && patch::set_site_armed(row, true);
    if (!ok) {
        patch::set_site_armed(row, false);
    }
    return ok;
}

bool live()
{
    return patch::row_open(static_cast<uint32_t>(SK01));
}

int32_t test_row()
{
    return SK01;
}

void test_reset()
{
    patch::set_site_armed(static_cast<uint32_t>(SK01), false);
    patch::set_handler(static_cast<uint32_t>(SK01), nullptr);
    patch::set_beatless(static_cast<uint32_t>(SK01), false);
}

}
