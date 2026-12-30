// Class skills on the Quickening rows (see skills.h).
#include "skills/skills.h"

#include "patch/call_island.h"
#include "runtime/log.h"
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

constexpr int32_t SK02 = find_row("SK-02");
static_assert(SK02 >= 0 && patch::SITES[SK02].policy == ILC_SITE_POLICY_PATCH &&
                  patch::SITES[SK02].subsystem == ILC_SITE_SUBSYS_CORE && patch::SITES[SK02].hook_len == 7 &&
                  (patch::SITES[SK02].flags & ILC_SITE_FLAG_OPTIONAL) != 0 &&
                  patch::SITES[SK02].rva == facts::STICK_LOCK - facts::IMAGE_VA &&
                  !patch::island::is_call_row(static_cast<uint32_t>(SK02)),
              "SK-02 is an optional CORE MinHook detour over two instructions");

volatile uintptr_t g_image_base = facts::IMAGE_VA;

// Beatless: a late co-op thread must not change what a class skill does.
bool attach_row(int32_t index, patch::handler_fn handler)
{
    const uint32_t row = static_cast<uint32_t>(index);
    const bool ok = patch::trampoline(row) != nullptr && patch::set_beatless(row, true) &&
                    patch::set_handler(row, handler) && patch::set_site_armed(row, true);
    if (!ok) {
        patch::set_site_armed(row, false);
    }
    return ok;
}

void reset_row(int32_t index)
{
    const uint32_t row = static_cast<uint32_t>(index);
    patch::set_site_armed(row, false);
    patch::set_handler(row, nullptr);
    patch::set_beatless(row, false);
}

}

bool holds_battle(uint64_t actor_flags, uint16_t action)
{
    return (actor_flags & facts::ACTOR_HOLDS_BATTLE) != 0 &&
           static_cast<uint16_t>(action - facts::SKIP_FIRST) <= facts::SKILL_SPAN;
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

int32_t sk02(ctx* c, uint32_t)
{
    const uint64_t flags = *reinterpret_cast<const volatile uint64_t*>(c->rdi + facts::ACTOR_FLAGS);
    if (holds_battle(flags, *reinterpret_cast<const volatile uint16_t*>(c->rdi + facts::ACTOR_ACTION))) {
        c->rax |= facts::ACTOR_HOLDS_BATTLE;
    }
    return patch::RUN_ORIGINAL;
}

bool attach(uintptr_t image_base)
{
    __atomic_store_n(&g_image_base, image_base, __ATOMIC_RELEASE);
    if (!attach_row(SK02, sk02)) {
        log::line l;
        l.s("class skills: SK-02 is not attached, so a character can walk during its class skill");
        log::post(log::WARNING, l);
    }
    return attach_row(SK01, sk01);
}

bool live()
{
    return patch::row_open(static_cast<uint32_t>(SK01));
}

int32_t test_row()
{
    return SK01;
}

int32_t test_lock_row()
{
    return SK02;
}

void test_reset()
{
    reset_row(SK01);
    reset_row(SK02);
}

}
