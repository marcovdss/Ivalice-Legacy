// See roster.h.
#include "online/roster.h"

#include <string.h>

#include "online/units_here.h"
#include "party/party_facts.h"
#include "towns/towns_facts.h"

namespace ilc::online {
namespace {

namespace pf = party::facts;

constexpr uint32_t IN_FRONT = pf::SLOTS;

struct members {
    uint16_t at[PARTY_LAYOUT];
};

members g_wanted;
uint32_t g_tries = 0;
uint64_t g_next = 0;

// The game closes the gaps itself, in front and behind apart.
members closed(const uint16_t* from)
{
    members out;
    uint32_t front = 0;
    uint32_t behind = IN_FRONT;
    memset(&out, 0xFF, sizeof(out));
    for (uint32_t i = 0; i < PARTY_LAYOUT; ++i) {
        if (from[i] != NO_MEMBER) {
            out.at[i < IN_FRONT ? front++ : behind++] = from[i];
        }
    }
    return out;
}

}

bool party_loads(session::game_reader& r)
{
    uintptr_t task = 0;
    return !r.ptr(r.global(towns::facts::PARTY_TASK_PTR), &task) || task != 0;
}

bool party_may_change(session::game_reader& r)
{
    uintptr_t block = 0;
    uint32_t mode = 0;
    uint32_t locks = 0;
    uint32_t menu = 0;
    uint32_t area = 0;
    return !party_loads(r) && r.ptr(r.global(pf::PARTY_BLOCK_PTR), &block) && block != 0 && r.u32(block + pf::MODE_BITS, &mode) &&
           (mode & pf::MODE_BLOCKING) == 0 && r.u32(r.global(pf::LOCK_MASK), &locks) && (locks & (pf::LOCK_TRANSITION | pf::LOCK_ROSTER_EDIT)) == 0 &&
           r.u32(r.global(pf::FRONTEND_OPEN), &menu) && menu == 0 && r.u32(r.global(pf::PENDING_AREA), &area) && static_cast<int32_t>(area) == -1;
}

void roster_clear()
{
    g_wanted = {};
    g_tries = 0;
    g_next = 0;
}

uint64_t roster_bodies(const scene& s)
{
    uint64_t out = 0;
    for (uint32_t i = 0; s.party_told && i < IN_FRONT; ++i) {
        out |= s.party.layout[i] < 64 ? 1ull << s.party.layout[i] : 0;
    }
    return out;
}

void roster_step(session::game_reader& r, const scene& s, set_party_fn set, uint64_t now)
{
    uint16_t raw[PARTY_LAYOUT];
    if (!s.party_told || s.still != 0 || !roster_here(r, raw)) {
        return;
    }
    const members wanted = closed(s.party.roster);
    const members here = closed(raw);
    if (memcmp(&wanted, &g_wanted, sizeof(wanted)) != 0) {
        g_wanted = wanted;
        g_tries = 0;
        g_next = now;
    }
    if (memcmp(&wanted, &here, sizeof(wanted)) == 0 || g_tries >= ROSTER_TRIES || now < g_next || !party_may_change(r)) {
        return;
    }
    ++g_tries;
    g_next = now + ROSTER_AGAIN_MS;
    int32_t list[PARTY_LAYOUT];
    for (uint32_t i = 0; i < PARTY_LAYOUT; ++i) {
        list[i] = wanted.at[i] == NO_MEMBER ? NOBODY_THERE : wanted.at[i];
    }
    set(list, 0);
    if (!party_loads(r)) {
        set(list, 1);   // no room for the task: it only wrote the names
    }
}

}
