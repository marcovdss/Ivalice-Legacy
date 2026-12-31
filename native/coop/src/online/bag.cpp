// See bag.h.
#include "online/bag.h"

#include <string.h>

#include "runtime/probe.h"
#include "session/game_facts.h"

namespace ilc::online {
namespace {

namespace gf = session::facts;

constexpr uint32_t BAG_AT = 0x4748;             // in the battle state
constexpr uint64_t PARTY_DATA_PTR = 0x2092758;  // VA
constexpr uint32_t GIL_AT = 8;
constexpr uint16_t OWNED_BITS = 0x3FF;          // NOTADDR: how many are worn stands above them
constexpr int32_t SET = 1;
constexpr int32_t OWNED = 1;

struct part {
    uint16_t first_id;
    uint16_t places;
    uint16_t at;         // in the block
    bool counted;        // a u16 each, else a bit
};
constexpr part PARTS[] = {
    {0x0000, 64, 0x000, true},    {0x1000, 420, 0x080, true},   {0x2000, 512, 0x3C8, true},   {0x3000, 81, 0x7C8, false},   // NOTADDR: content ids
    {0x4000, 24, 0x7D4, false},   {0x6000, 256, 0x7D8, false},  {0x8000, 512, 0x7F8, false},  {0xC000, 32, 0x838, false},   // NOTADDR: content ids
};

constexpr uint32_t places_of_all()
{
    uint32_t n = 0;
    for (const part& p : PARTS) {
        n += p.places;
    }
    return n;
}
static_assert(places_of_all() == BAG_PLACES);

const part& part_of(uint32_t* place)
{
    const part* p = PARTS;
    while (*place >= p->places) {
        *place -= p->places;
        ++p;
    }
    return *p;
}

uint16_t id_of(uint32_t place)
{
    const part& p = part_of(&place);
    return static_cast<uint16_t>(p.first_id + place);
}

struct followed_bag {
    uint32_t told;       // the host's last word that is in this game
    uint64_t next;
    bag_block after;     // as it was left
};
followed_bag g_bag;

}

uint32_t bag_place(uint16_t id)
{
    uint32_t before = 0;
    for (const part& p : PARTS) {
        if (id >= p.first_id && id - p.first_id < p.places) {
            return before + id - p.first_id;
        }
        before += p.places;
    }
    return BAG_PLACES;
}

bool bag_here(session::game_reader& r, bag_block* out)
{
    uintptr_t battle = 0;
    uintptr_t party = 0;
    return r.ptr(r.global(gf::BATTLE_STATE_PTR), &battle) && battle != 0 && r.ptr(r.global(PARTY_DATA_PTR), &party) && party != 0 &&
           r.read(battle + BAG_AT, out->bytes, sizeof(out->bytes)) && r.read(party + GIL_AT, &out->gil, sizeof(out->gil));
}

uint16_t bag_amount(const bag_block& b, uint32_t place)
{
    const part& p = part_of(&place);
    if (!p.counted) {
        return b.bytes[p.at + place / 8] >> (place % 8) & 1;
    }
    uint16_t v = 0;
    memcpy(&v, b.bytes + p.at + 2 * place, sizeof(v));
    return v & OWNED_BITS;
}

void bag_tell(const bag_block& here, bag_block* told, bool fresh, tell_bag_fn tell, void* self)
{
    if (!fresh && memcmp(&here, told, sizeof(here)) == 0) {
        return;
    }
    record out = {};
    out.kind = REC_BAG;
    out.bag.gil = here.gil;
    out.bag.fresh = fresh ? 1 : 0;
    for (uint32_t i = 0; i < BAG_PLACES; ++i) {
        const uint16_t amount = bag_amount(here, i);
        if (amount == (fresh ? 0 : bag_amount(*told, i))) {
            continue;
        }
        out.bag.changed[out.bag.count++] = {id_of(i), amount};
        if (out.bag.count == BAG_ENTRIES) {
            tell(self, out);
            out.bag.count = 0;
            out.bag.fresh = 0;
        }
    }
    if (out.bag.count != 0 || out.bag.fresh != 0 || here.gil != told->gil) {
        tell(self, out);
    }
    *told = here;
}

void bag_skip()
{
    g_bag.told = 0;
    g_bag.next = 0;
}

void bag_follow(session::game_reader& r, const scene& s, bag_add_fn add, uint64_t now)
{
    bag_block here;
    if (s.bag.told == 0 || now < g_bag.next || !bag_here(r, &here)) {
        return;
    }
    g_bag.next = now + BAG_LOOK_MS;
    if (g_bag.told == s.bag.told && memcmp(&here, &g_bag.after, sizeof(here)) == 0) {
        return;
    }
    for (uint32_t i = 0; i < BAG_PLACES; ++i) {
        if (bag_amount(here, i) != s.bag.amounts[i]) {
            add(id_of(i), s.bag.amounts[i], SET, OWNED, 0);
        }
    }
    uintptr_t party = 0;
    if (here.gil != s.bag.gil && r.ptr(r.global(PARTY_DATA_PTR), &party) && party != 0) {
        store_game(reinterpret_cast<void*>(party + GIL_AT), &s.bag.gil, sizeof(s.bag.gil));
    }
    g_bag.told = bag_here(r, &g_bag.after) ? s.bag.told : 0;
}

}
