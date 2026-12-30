// See puppets.h.
#include "online/puppets.h"

#include <string.h>

#include "online/mirror.h"
#include "online/unit_facts.h"
#include "online/walk.h"
#include "patch/patch_engine.h"
#include "session/game_facts.h"
#include "targets/targets_facts.h"

namespace ilc::online {
namespace {

using namespace unit_facts;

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

constexpr uint32_t PUSH = find_row("WK-01");
static_assert(PUSH < patch::SITE_COUNT && patch::SITES[PUSH].subsystem == ILC_SITE_SUBSYS_CORE &&
              (patch::SITES[PUSH].flags & ILC_SITE_FLAG_OPTIONAL) != 0, "WK-01 is an optional CORE row");

// The game's own way to put a unit somewhere: body, actor and navigation. `home` also moves the spot a foe returns to.
using put_fn = void (*)(uintptr_t actor, const float* at, int32_t home, int32_t always);

uintptr_t g_base = session::facts::IMAGE_VA;

template <typename T>
volatile T& field(uintptr_t actor, uint32_t offset)
{
    return *reinterpret_cast<volatile T*>(actor + offset);
}

// The unit's tick has chosen its direction and speed; the body takes them after this.
int32_t on_push(patch::ctx* c, uint32_t)
{
    const uintptr_t actor = c->rcx;
    const walk_order* const way = actor != 0 ? mirror_walk(actor) : nullptr;
    if (way == nullptr) {
        return patch::RUN_ORIGINAL;
    }
    if (way->jump) {
        alignas(16) float at[4];
        memcpy(at, reinterpret_cast<const void*>(actor + targets::facts::ACTOR_POSITION), sizeof(at));
        memcpy(at, way->at, sizeof(way->at));
        reinterpret_cast<put_fn>(g_base + (PUT_THERE - session::facts::IMAGE_VA))(actor, at, 0, 1);
    }
    if (way->own) {
        return patch::RUN_ORIGINAL;
    }
    field<float>(actor, ACTOR_HEADING) = way->heading;
    field<float>(actor, ACTOR_FACING) = way->facing;
    field<float>(actor, ACTOR_SPEED) = way->speed;
    field<uint64_t>(actor, targets::facts::ACTOR_FLAGS) = field<uint64_t>(actor, targets::facts::ACTOR_FLAGS) & ~ACTOR_KEEPS_SPEED;
    return patch::RUN_ORIGINAL;
}

}

void puppets_attach(uintptr_t image_base)
{
    g_base = image_base;
    patch::set_site_armed(PUSH, false);
    patch::set_pinned(PUSH, true);
    patch::set_handler(PUSH, on_push);
}

void puppets_walk(bool on)
{
    patch::set_site_armed(PUSH, on);
}

}
