// See roster.h.
#include "online/roster.h"

#include <string.h>

#include "online/units_here.h"
#include "party/party_facts.h"
#include "session/world.h"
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
bool g_agreed = false;       // this game had the host's party
bool g_menu = false;         // and a menu has been open since
members g_asked;
uint64_t g_asked_until = 0;

struct {
    members party;
    members before;          // the host's own when the wish came
    uint64_t until;          // 0 none
} g_wished;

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

bool same(const members& a, const members& b)
{
    return memcmp(&a, &b, sizeof(a)) == 0;
}

// The same people in other places.
bool same_people(const members& a, const members& b)
{
    uint64_t in_a = 0;
    uint64_t in_b = 0;
    uint32_t n = 0;
    for (uint32_t i = 0; i < PARTY_LAYOUT; ++i) {
        in_a |= a.at[i] < 64 ? 1ull << a.at[i] : 0;
        in_b |= b.at[i] < 64 ? 1ull << b.at[i] : 0;
        n += a.at[i] != NO_MEMBER ? 1 : 0;
    }
    return in_a == in_b && n == static_cast<uint32_t>(__builtin_popcountll(in_a));
}

bool menu_open(session::game_reader& r)
{
    uint32_t menu = 0;
    return r.u32(r.global(pf::FRONTEND_OPEN), &menu) && menu != 0;
}

void put_party(session::game_reader& r, const members& wanted, set_party_fn set)
{
    int32_t list[PARTY_LAYOUT];
    for (uint32_t i = 0; i < PARTY_LAYOUT; ++i) {
        list[i] = wanted.at[i] == NO_MEMBER ? NOBODY_THERE : wanted.at[i];
    }
    set(list, 0);
    if (!party_loads(r)) {
        set(list, 1);   // no room for the task: it only wrote the names
    }
}

// Somebody in front stands, and who came with the story stays where they are.
bool may_play(session::game_reader& r, const members& to, const members& from)
{
    bool stands = false;
    for (uint32_t i = 0; i < PARTY_LAYOUT; ++i) {
        const bool front = i < IN_FRONT;
        const uint16_t m = to.at[i];
        if (m == NO_MEMBER) {
            continue;
        }
        stands = stands || (front && member_stands(r, m));
        for (uint32_t k = 0; m >= REGULAR_MEMBERS && k < PARTY_LAYOUT; ++k) {
            if (from.at[k] == m && (k < IN_FRONT) != front) {
                return false;
            }
        }
    }
    return stands;
}

}

bool member_stands(session::game_reader& r, uint16_t member)
{
    uintptr_t block = 0;
    uint32_t hp = 0;
    uint32_t status = 0;
    if (member >= 64 || !r.ptr(r.global(pf::PARTY_BLOCK_PTR), &block) || block == 0) {
        return false;
    }
    const uintptr_t at = block + pf::MEMBER_RECORDS + uintptr_t{pf::MEMBER_RECORD_SIZE} * member;
    return r.u32(at + pf::BATTLE_HP, &hp) && hp > 0 && session::battle_status(r, at, &status) && (status & pf::STATUS_CANNOT_LEAD) == 0;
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
    g_agreed = false;
    g_menu = false;
    g_asked_until = 0;
    g_wished.until = 0;
}

void party_wished(session::game_reader& r, const wish_record& w, uint64_t now)
{
    uint16_t raw[PARTY_LAYOUT];
    uint16_t wanted[PARTY_LAYOUT];
    unpack_party(w, wanted);
    if (roster_here(r, raw)) {
        g_wished = {closed(wanted), closed(raw), now + PARTY_WISH_MS};
    }
}

void party_wish_step(session::game_reader& r, set_party_fn set, uint64_t now)
{
    uint16_t raw[PARTY_LAYOUT];
    if (g_wished.until == 0 || !roster_here(r, raw)) {
        return;
    }
    const members here = closed(raw);
    if (now >= g_wished.until || !same(here, g_wished.before) || same(here, g_wished.party) || !same_people(here, g_wished.party) ||
        !may_play(r, g_wished.party, here)) {
        g_wished.until = 0;
    } else if (party_may_change(r)) {
        g_wished.until = 0;
        put_party(r, g_wished.party, set);
    }
}

uint64_t roster_bodies(const scene& s)
{
    uint64_t out = 0;
    for (uint32_t i = 0; s.party_told && i < IN_FRONT; ++i) {
        out |= s.party.layout[i] < 64 ? 1ull << s.party.layout[i] : 0;
    }
    return out;
}

bool roster_step(session::game_reader& r, const scene& s, set_party_fn set, uint64_t now, wish_record* w)
{
    uint16_t raw[PARTY_LAYOUT];
    if (!s.party_told || s.still == STILL_LOADING || s.still == STILL_SCENE || s.still == STILL_TITLE || !roster_here(r, raw)) {
        return false;
    }
    g_menu = g_menu || menu_open(r);
    const members wanted = closed(s.party.roster);
    const members here = closed(raw);
    if (!same(wanted, g_wanted)) {
        g_wanted = wanted;
        g_tries = 0;
        g_next = now;
        g_agreed = false;
        g_asked_until = 0;
    }
    if (same(wanted, here)) {
        g_agreed = true;
        g_tries = 0;
        g_menu = menu_open(r);
        g_asked_until = 0;
        return false;
    }
    if (g_agreed && g_menu && !menu_open(r) && !party_loads(r) && same_people(wanted, here) && pack_party(here.at, w)) {
        g_agreed = false;
        g_asked = here;
        g_asked_until = now + PARTY_WISH_MS + ROSTER_AGAIN_MS;
        return true;
    }
    if ((g_agreed && menu_open(r)) || (now < g_asked_until && same(here, g_asked)) || g_tries >= ROSTER_TRIES || now < g_next || !party_may_change(r)) {
        return false;
    }
    ++g_tries;
    g_next = now + ROSTER_AGAIN_MS;
    put_party(r, wanted, set);
    return false;
}

}
