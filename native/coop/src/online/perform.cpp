// See perform.h.
#include "online/perform.h"

#include "online/unit_facts.h"
#include "online/units_here.h"
#include "runtime/probe.h"
#include "skills/skills_facts.h"
#include "targets/targets_facts.h"

namespace ilc::online {
namespace {

using namespace unit_facts;
using skills::facts::ACTION_LAST;
using skills::facts::ACTOR_ORDER_WAITS;

constexpr uint8_t TRIES = 60;   // frames: the target can still be on its way, or a status that forbids orders still wears off
constexpr uint32_t DOWN = 0x80000003;   // NOTADDR: KO, Stone, X-Zone
constexpr int32_t NEARLY = 16;   // the last part of a charge waits for the host

template <typename T>
void put(uintptr_t at, T value)
{
    store_game(reinterpret_cast<void*>(at), &value, sizeof(value));
}

void no_order(uintptr_t actor, uint64_t flags)
{
    put(actor + targets::facts::ACTOR_FLAGS, flags & ~ACTOR_ORDER_WAITS);
}

// Both clocks run at this game's own speed, the pause has a random length. The host's stroke decides when they are over.
void keep_pace(session::game_reader& r, uintptr_t actor, uint8_t phase, bool goes)
{
    int32_t clock[2] = {};   // charged, charge
    static_assert(ACTOR_CHARGE == ACTOR_CHARGED + 4, "read together");
    if (phase == PHASE_PAUSE && goes) {
        put(actor + ACTOR_PAUSE, 0);
    } else if (phase == PHASE_CHARGE && r.read(actor + ACTOR_CHARGED, clock, sizeof(clock))) {
        const int32_t most = clock[1] - clock[1] / NEARLY;
        if (goes && clock[0] < clock[1]) {
            put(actor + ACTOR_CHARGED, clock[1]);
        } else if (!goes && clock[0] > most) {
            put(actor + ACTOR_CHARGED, most);
        }
    }
}

// A dodge or a block starts before the blow lands.
void roll(session::game_reader& r, uintptr_t actor, uintptr_t target, uint8_t outcome)
{
    if (const uintptr_t at = target != 0 ? outcome_of(r, actor, target) : 0) {
        put(at, outcome);
    }
}

}

void perform(session::game_reader& r, perform_state& p, const scene_unit& u, uintptr_t actor, uint32_t target, uintptr_t target_actor,
             const perform_calls& calls)
{
    action_here now = {};
    uint64_t flags = 0;
    if (u.acts == 0 || !read_action(r, actor, &now) || !r.u64(actor + targets::facts::ACTOR_FLAGS, &flags)) {
        return;
    }
    const bool real = now.action <= ACTION_LAST;
    const bool unseen = real && now.phase < PHASE_STRIKE;
    const bool waits = (flags & ACTOR_ORDER_WAITS) != 0;
    if (u.act.step == ACT_STOPS) {
        if (!p.stopped || p.acts != u.acts) {
            p = {u.acts, 0, true, true};
            if (waits) {
                no_order(actor, flags);
            }
            if (unseen && ((u.values.timed | u.values.lasting) & DOWN) == 0) {   // the wait would end the motion of a fall
                calls.start(actor, calls.wait_command, WAIT_ACTION, 0, 1);
            }
        }
        return;
    }
    if (p.acts != u.acts) {
        p.stopped = false;
        p.rolled = false;
        const bool at_it = unseen && now.action == u.act.action && now.target == target;
        if (target != 0 && !at_it) {
            calls.order(actor, target, 0, u.act.action, 0);
            if (!r.u64(actor + targets::facts::ACTOR_FLAGS, &flags) || (flags & ACTOR_ORDER_WAITS) == 0) {
                flags = 0;
            } else if (unseen) {
                // The brain takes the order at once instead of after the action that runs.
                uint16_t kind = 0;
                r.u16(actor + ACTOR_ORDER + ORDER_KIND, &kind);
                put(actor + ACTOR_ORDER + ORDER_KIND, static_cast<uint16_t>(kind & ~ORDER_TO_THE_END));
            }
        }
        if (at_it || (target != 0 && flags != 0) || ++p.tries >= TRIES) {
            p.acts = u.acts;
            p.tries = 0;
        }
        return;
    }
    if (!waits && real && now.action == u.act.action) {
        keep_pace(r, actor, now.phase, u.act.step == ACT_GOES);
        if (!p.rolled && u.act.step == ACT_GOES && !unseen) {
            p.rolled = true;
            roll(r, actor, target_actor, u.act.outcome);
        }
    }
}

}
