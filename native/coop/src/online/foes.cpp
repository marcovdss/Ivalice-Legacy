// See foes.h.
#include "online/foes.h"

#include <string.h>

#include "hud/snapshot_facts.h"
#include "online/foe_facts.h"
#include "online/units_here.h"
#include "runtime/probe.h"
#include "targets/targets_facts.h"

namespace ilc::online {
namespace {

namespace ff = foe_facts;
namespace sf = hud::snapfacts;
namespace tf = targets::facts;
using session::game_reader;

constexpr uint64_t LOOK_MS = 250;
constexpr uint64_t GONE_MS = 1000;           // the host's game may hide a foe for a moment
constexpr uint64_t AGAIN_MS = 10000;         // a model loads within this time
constexpr uint32_t AT_ONCE = 4;              // each one loads a model
constexpr uint64_t LATER_MS = 60000;         // after TRIES or LEAVES in a row
constexpr uint8_t TRIES = 5;
constexpr uint8_t LEAVES = 3;
constexpr uint32_t KO = 1;

struct slot_state {
    uint64_t gone_at;       // since when the host has nothing here, 0 = it has
    uint64_t again_at;
    uint64_t left_at;
    uint8_t tries;
    uint8_t left;
};

struct leaver {
    uintptr_t actor;
    uint8_t slot;
};

struct {
    uint32_t location;
    uint8_t visit;
    uint8_t world;
    uint64_t look_at;
    slot_state slots[ff::SLOTS];
    leaver leaves[ff::ACTORS_MOST];
    uint32_t leaving;
    foe_calls calls;
} g;

template <typename T>
void put(uintptr_t at, const T& value)
{
    store_game(reinterpret_cast<void*>(at), &value, sizeof(value));
}

bool stands(const scene_unit& u)
{
    return u.told != 0 && u.values.hp != 0 && (u.values.timed & KO) == 0;
}

// The game's own way in after the script has decided for `group`, with the host's place instead of a random one.
bool enter(game_reader& r, uintptr_t actor, uint64_t flags, uint32_t group, uintptr_t slot, const float* at, const foe_calls& c)
{
    uintptr_t thread = 0;
    uintptr_t back = 0;
    uintptr_t script = 0;
    uint8_t registry = 0;
    if (!r.ptr(actor + ff::ACTOR_THREAD, &thread) || thread == 0 || !r.ptr(thread + ff::THREAD_ACTOR, &back) || back != actor ||
        !r.u8(thread + ff::THREAD_REGISTRY, &registry) || registry >= ff::REGISTRIES_MOST ||
        !r.ptr(r.global(ff::REGISTRIES) + registry * ff::REGISTRY_BYTES, &script) || script == 0) {
        return false;
    }
    c.reset_slot(slot);
    store_game(reinterpret_cast<void*>(slot + ff::SLOT_PLACE), at, 3 * sizeof(float));
    store_game(reinterpret_cast<void*>(slot + ff::SLOT_PLACE_NOW), at, 3 * sizeof(float));
    put(actor + tf::ACTOR_FLAGS, flags | ff::ACTOR_PLACED);
    c.use_group(thread, static_cast<int32_t>(group), -1);
    for (const uint32_t kind : ff::KINDS) {
        c.bind_group(r.global(ff::REGISTRIES) + registry * ff::REGISTRY_BYTES, thread, kind, group);
    }
    for (int32_t level = 2; level >= 0; --level) {
        c.cancel(thread, level, ff::THIS_LEVEL);
    }
    c.start(thread);
    return true;
}

// The same test as the game's own removal by distance: in the fight and not fallen. Whoever falls leaves by its fall.
bool can_leave(game_reader& r, uintptr_t actor, uintptr_t battle)
{
    uint64_t flags = 0;
    uint32_t timed = 0;
    uint32_t lasting = 0;
    uint8_t foe = 0;
    return r.u64(actor + tf::ACTOR_FLAGS, &flags) && (flags & ff::ACTOR_FIGHTS) != 0 && r.u8(battle + ff::REC_IS_FOE, &foe) && foe != 0 &&
           r.u32(battle + sf::REC_STATUS_TIMED, &timed) && r.u32(battle + sf::REC_STATUS_LASTING, &lasting) && ((timed | lasting) & ff::STATUS_DOWN) == 0;
}

// The foe has shown itself in the host's game. Here nothing it would wait for happens.
void uncover(game_reader& r, uintptr_t actor, const unit_record& theirs)
{
    uintptr_t slot = 0;
    uintptr_t thread = 0;
    const uint32_t over = cover_of(r, actor) & ~theirs.cover;
    if (over == 0 || !r.ptr(actor + tf::ACTOR_BATTLE_EXT, &slot) || !r.ptr(actor + ff::ACTOR_THREAD, &thread) || thread == 0) {
        return;
    }
    if ((over & ff::CALLED) != 0) {
        uint32_t flags = 0;
        if (r.u32(slot, &flags)) {
            put(slot, flags & ~ff::CALLED);
        }
        g.calls.show(thread, g.calls.hidden(actor) == 0 ? 1 : 0);
    }
    if ((over & ff::DISGUISED) != 0) {
        g.calls.unmask(thread);
    }
    if ((over & ff::BURIED) != 0) {
        g.calls.rise(actor);
    }
}

void look_at_foe(game_reader& r, uintptr_t actor, uintptr_t battle, const scene_unit* const (&theirs)[ff::SLOTS], uint64_t now)
{
    const uint8_t n = slot_of(r, actor);
    if (n >= ff::SLOTS) {
        return;
    }
    slot_state& s = g.slots[n];
    s.tries = 0;
    if (theirs[n] != nullptr) {
        s.gone_at = 0;
        if (stands(*theirs[n]) && can_leave(r, actor, battle)) {
            uncover(r, actor, theirs[n]->values);
        }
    } else if (s.gone_at == 0) {
        s.gone_at = now;
    } else if (s.left >= LEAVES && now - s.left_at >= LATER_MS) {
        s.left = 0;
    } else if (now - s.gone_at >= GONE_MS && s.left < LEAVES && can_leave(r, actor, battle)) {
        g.leaves[g.leaving++] = {actor, n};
    }
}

// True when a foe was let in.
bool look_at_empty(game_reader& r, uintptr_t actor, uint64_t flags, uintptr_t list, uintptr_t slots, const scene_unit* const (&theirs)[ff::SLOTS],
                   const foe_calls& calls, uint64_t now)
{
    uint8_t count = 0;
    if (!r.u8(list, &count)) {
        return false;
    }
    for (uint32_t group = 0; group < count && group < ff::SLOTS; ++group) {
        uint8_t n = NO_SLOT;
        if (!r.u8(list + 1 + group, &n) || n >= ff::SLOTS || theirs[n] == nullptr || !stands(*theirs[n])) {
            continue;
        }
        slot_state& s = g.slots[n];
        const scene_unit& u = *theirs[n];
        if (now < s.again_at || !enter(r, actor, flags, group, slots + n * ff::SLOT_BYTES, u.moved ? u.move.at : u.who.at, calls)) {
            return false;
        }
        s.gone_at = 0;
        s.tries = s.tries < TRIES ? s.tries + 1 : TRIES;
        s.again_at = now + (s.tries < TRIES ? AGAIN_MS : LATER_MS);
        return true;
    }
    return false;
}

}

foe_calls foe_calls_at(uintptr_t image_base)
{
    const uintptr_t slide = image_base - session::facts::IMAGE_VA;
    return {reinterpret_cast<decltype(foe_calls::use_group)>(ff::USE_GROUP + slide), reinterpret_cast<decltype(foe_calls::bind_group)>(ff::BIND_GROUP + slide),
            reinterpret_cast<decltype(foe_calls::cancel)>(ff::CANCEL + slide), reinterpret_cast<decltype(foe_calls::start)>(ff::START + slide),
            reinterpret_cast<decltype(foe_calls::reset_slot)>(ff::RESET_SLOT + slide), reinterpret_cast<decltype(foe_calls::removed)>(ff::REMOVED + slide),
            reinterpret_cast<decltype(foe_calls::despawn)>(ff::DESPAWN + slide), reinterpret_cast<decltype(foe_calls::rise)>(ff::RISE + slide),
            reinterpret_cast<decltype(foe_calls::unmask)>(ff::UNMASK + slide), reinterpret_cast<decltype(foe_calls::hidden)>(ff::HIDDEN + slide),
            reinterpret_cast<decltype(foe_calls::show)>(ff::SHOW + slide)};
}

void foes_clear()
{
    memset(static_cast<void*>(&g), 0, sizeof(g));
}

void foes_step(game_reader& r, const scene& s, const foe_calls& calls, uint64_t now)
{
    if (s.area.location != g.location || s.area.visit != g.visit || s.area.world != g.world) {
        foes_clear();
        g.location = s.area.location;
        g.visit = s.area.visit;
        g.world = s.area.world;
    }
    if (now < g.look_at) {
        return;
    }
    g.look_at = now + LOOK_MS;
    g.leaving = 0;
    g.calls = calls;
    const scene_unit* theirs[ff::SLOTS] = {};
    for (const scene_unit& u : s.units) {
        if (u.taken && u.who.member == NO_MEMBER && u.who.slot < ff::SLOTS) {
            theirs[u.who.slot] = &u;
        }
    }
    uintptr_t first = 0;
    uintptr_t slots = 0;
    uint32_t count = 0;
    if (!r.ptr(r.global(ff::ACTORS_PTR), &first) || first == 0 || !r.ptr(r.global(ff::SLOTS_PTR), &slots) || slots == 0 ||
        !r.u32(r.global(ff::ACTORS_COUNT), &count) || count > ff::ACTORS_MOST) {
        return;
    }
    uint32_t came = 0;
    for (uint32_t i = 0; i < count; ++i) {
        const uintptr_t actor = first + i * ff::ACTOR_BYTES;
        uint64_t flags = 0;
        uintptr_t list = 0;
        uintptr_t battle = 0;
        if (!r.u64(actor + tf::ACTOR_FLAGS, &flags) || (flags & tf::ACTOR_ACTIVE) == 0 || !r.ptr(actor + ff::ACTOR_SLOTS, &list) || list == 0 ||
            !r.ptr(actor + tf::ACTOR_BATTLE, &battle)) {
            continue;
        }
        if (battle != 0) {
            look_at_foe(r, actor, battle, theirs, now);
        } else if (came < AT_ONCE && look_at_empty(r, actor, flags, list, slots, theirs, calls, now)) {
            ++came;
        }
    }
}

void foe_updated(uintptr_t thread)
{
    if (g.leaving == 0) {
        return;
    }
    game_reader r(0);
    uintptr_t actor = 0;
    uintptr_t battle = 0;
    uintptr_t slot = 0;
    uint32_t flags = 0;
    if (!r.ptr(thread + ff::THREAD_ACTOR, &actor) || actor == 0) {
        return;
    }
    for (uint32_t i = 0; i < g.leaving; ++i) {
        const leaver l = g.leaves[i];
        if (l.actor != actor) {
            continue;
        }
        g.leaves[i] = g.leaves[--g.leaving];
        if (slot_of(r, actor) == l.slot && r.ptr(actor + tf::ACTOR_BATTLE, &battle) && battle != 0 && can_leave(r, actor, battle) &&
            r.ptr(actor + tf::ACTOR_BATTLE_EXT, &slot) && slot != 0 && r.u32(slot, &flags)) {
            put(slot, flags | ff::SLOT_LEFT);
            ++g.slots[l.slot].left;
            g.slots[l.slot].left_at = g.look_at;
            g.slots[l.slot].gone_at = 0;
            g.calls.removed(actor, 1);
            g.calls.despawn(actor, 0);
        }
        return;
    }
}

}
