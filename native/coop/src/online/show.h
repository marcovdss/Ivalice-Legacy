// A friend's game shows what the host's hits did: the word, the number, the flinch. A hit waits for the blow that belongs to it here.
#pragma once

#include <stdint.h>

#include "online/scene.h"
#include "session/reader.h"

namespace ilc::online {

constexpr uint64_t HIT_WAITS_MS = 300;       // for its blow, then it is shown anyway
constexpr uint64_t BLOW_WAITS_MS = 1000;     // for the host's word on it

// The game's own functions. Units are actors, except where a handle is named.
struct show_calls {
    int32_t (*effect_of)(uintptr_t caster);                                              // below 0 none
    int32_t (*effect)(uint32_t caster_handle, uint32_t count, const uint32_t* handles, uint32_t effect);
    void (*word)(uintptr_t unit, uint32_t word);
    void (*number)(uintptr_t unit, int32_t amount, uint32_t heals, uint32_t mp);
    void (*flinch)(uintptr_t caster, uintptr_t target, uint16_t action);
    void (*gear)(uintptr_t unit, uint32_t what, uint32_t bits);
    void (*strokes)(uint32_t caster_handle, uint32_t count);                             // "2 hits" and so on
    void (*fall)(uint32_t handle, int32_t exp, int32_t lp);
};
show_calls show_calls_at(uintptr_t image_base);

// Nothing of the host's world is on the screen: what it showed until now stays unshown.
void show_skip(const scene& s);
// A hit on this unit, by the host's number, is told but not on the screen yet.
bool show_waits_for(const scene& s, uint32_t target);
// A blow landed here.
void show_blow(uintptr_t caster, uintptr_t target, uint64_t now);
// After mirror_step.
void show_step(session::game_reader& r, const scene& s, const show_calls& calls, uint64_t now);

}
