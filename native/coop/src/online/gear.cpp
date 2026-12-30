// See gear.h.
#include "online/gear.h"

#include <string.h>

#include "online/friends.h"
#include "online/roster.h"
#include "online/units_here.h"
#include "online/visit.h"
#include "online/watch.h"
#include "runtime/log.h"
#include "session/game_facts.h"

namespace ilc::online {
namespace {

namespace gf = session::facts;

constexpr uint32_t REC_WORN = 0x50;            // u16[5] in a member's record
constexpr uint32_t REC_SLOTS = 5;
constexpr uint32_t SECOND = 5;                 // Second Accessory's own number for its slot
constexpr uint32_t PARTY_LIST = 0x5A7E;        // u16[9] party ids in the battle state
constexpr uint32_t MODELS_LATER = 1;
constexpr uint32_t REC_KIND = 0x05;            // u8, 0 = a member of the party
constexpr uint16_t NOTHING = 0xFFFF;
constexpr uint16_t BARE_HANDS = 0x1000;        // NOTADDR: a content id
constexpr uint32_t OWNED = 1;                  // which count `add` changes
constexpr uint32_t AFTER_GEAR = 0x97;          // NOTADDR: the parts of a record the menus count again

constexpr uintptr_t PUT_ON = 0x31A410;         // VA
constexpr uintptr_t PUT_ON_LISTED = 0x31A510;  // VA: Second Accessory teaches this one its slot
constexpr uintptr_t BACK_IN_BAG = 0x30F9A0;    // VA
constexpr uintptr_t OUT_OF_BAG = 0x30C410;     // VA
constexpr uintptr_t IN_BAG = 0x309EC0;         // VA
constexpr uintptr_t ADD = 0x3008A0;            // VA
constexpr uintptr_t COUNT_AGAIN = 0x30FED0;    // VA
constexpr uintptr_t BODY_OF = 0x31B860;        // VA
constexpr uintptr_t CHANGED = 0x324470;        // VA
constexpr uintptr_t BODIES = 0x324380;         // VA

struct waiting {
    bool open;
    uint8_t seat;
    uint16_t worn[GEAR_SLOTS];
};

struct member_here {
    bool known;
    uint32_t told;          // the last word of the host that was done
    uint16_t worn[GEAR_SLOTS];
};

waiting g_wishes[GEAR_MEMBERS];
bool g_any_wish = false;
member_here g_here[GEAR_MEMBERS];
uint64_t g_next = 0;
uint32_t g_bodies = 0;      // tries left

uintptr_t record_of(session::game_reader& r, uint16_t member)
{
    uintptr_t battle = 0;
    uint8_t kind = 0;
    if (member >= GEAR_MEMBERS || !r.ptr(r.global(gf::BATTLE_STATE_PTR), &battle) || battle == 0) {
        return 0;
    }
    const uintptr_t at = battle + gf::MEMBER_RECORDS + uintptr_t{member} * gf::MEMBER_RECORD_SIZE;
    return r.u8(at + REC_KIND, &kind) && kind == 0 ? at : 0;
}

uintptr_t place_of(uintptr_t record, uint16_t member, uint32_t slot)
{
    const uintptr_t second = visit_second_gear();
    return slot < REC_SLOTS ? record + REC_WORN + 2 * slot : second != 0 ? second + 4 * uintptr_t{member} : 0;
}

void put_on(session::game_reader& r, const gear_calls& c, uint16_t member, uint32_t slot, uint16_t item)
{
    if (slot < REC_SLOTS) {
        c.put_on(static_cast<uint8_t>(member), static_cast<int32_t>(slot), item);
        return;
    }
    uintptr_t battle = 0;
    uint16_t list[PARTY_LAYOUT];
    if (!r.ptr(r.global(gf::BATTLE_STATE_PTR), &battle) || !r.read(battle + PARTY_LIST, list, sizeof(list))) {
        return;
    }
    for (uint32_t i = 0; i < PARTY_LAYOUT; ++i) {
        if (list[i] == member) {
            c.put_on_listed(static_cast<int32_t>(i), static_cast<int32_t>(slot), item, MODELS_LATER);
            return;
        }
    }
}

void show_bodies(session::game_reader& r, const gear_calls& c)
{
    if (g_bodies == 0 || !party_may_change(r)) {
        return;
    }
    c.bodies();
    g_bodies = party_loads(r) ? 0 : g_bodies - 1;   // no room for the task: again
}

void note(const char* what, uint16_t member, const uint16_t* worn)
{
    log::line l;
    l.s(what).u(member).s(":");
    for (uint32_t i = 0; i < GEAR_SLOTS; ++i) {
        l.s(" ").x(worn[i]);
    }
    log::post(log::INFO, l);
}

// The host's game allowed it already, so nothing is asked: this bag and these licences may be older.
void wear(const gear_calls& c, uintptr_t record, uint16_t member, const uint16_t* here, const uint16_t* wanted)
{
    for (uint32_t i = 0; i < GEAR_SLOTS; ++i) {
        const uint16_t item = wanted[i];
        const uintptr_t at = place_of(record, member, i);
        if (item == here[i] || item == NO_GEAR_SLOT || here[i] == NO_GEAR_SLOT || at == 0) {
            continue;
        }
        c.back_in_bag(here[i]);
        if (item != NOTHING && item != BARE_HANDS && c.in_bag(item) < 1) {
            c.add(item, 1, 0, OWNED, 0);
        }
        c.out_of_bag(item);
        *reinterpret_cast<volatile uint16_t*>(at) = item;
    }
    c.count_again(record, AFTER_GEAR);
    const uintptr_t actor = c.body_of(record);
    if (actor != 0) {
        c.changed(actor);
        g_bodies = BODIES_TRIES;
    }
}

void grant(session::game_reader& r, const gear_calls& c, uint16_t member, const waiting& w)
{
    uint16_t before[GEAR_SLOTS];
    uint16_t here[GEAR_SLOTS];
    if (!gear_here(r, member, before)) {
        return;
    }
    for (uint32_t i = 0; i < GEAR_SLOTS; ++i) {
        // A weapon can empty the other hand, so each slot is read when its turn comes.
        if (gear_here(r, member, here) && here[i] != w.worn[i] && here[i] != NO_GEAR_SLOT && w.worn[i] != NO_GEAR_SLOT) {
            put_on(r, c, member, i, w.worn[i]);
        }
    }
    if (!gear_here(r, member, here)) {
        return;
    }
    if (!same_gear(here, before)) {
        g_bodies = BODIES_TRIES;
    }
    if (!same_gear(here, w.worn)) {
        refuse_wish(w.seat);
    }
    note(same_gear(here, w.worn) ? "online: a friend changed the gear of member " : "online: refused a friend's gear for member ", member, w.worn);
    watch_gear_again(member);
}

}

gear_calls gear_calls_at(uintptr_t image)
{
    const uintptr_t slide = image - gf::IMAGE_VA;
    return {reinterpret_cast<decltype(gear_calls::put_on)>(PUT_ON + slide),
            reinterpret_cast<decltype(gear_calls::put_on_listed)>(PUT_ON_LISTED + slide),
            reinterpret_cast<decltype(gear_calls::back_in_bag)>(BACK_IN_BAG + slide),
            reinterpret_cast<decltype(gear_calls::out_of_bag)>(OUT_OF_BAG + slide),
            reinterpret_cast<decltype(gear_calls::in_bag)>(IN_BAG + slide),
            reinterpret_cast<decltype(gear_calls::add)>(ADD + slide),
            reinterpret_cast<decltype(gear_calls::count_again)>(COUNT_AGAIN + slide),
            reinterpret_cast<decltype(gear_calls::body_of)>(BODY_OF + slide),
            reinterpret_cast<decltype(gear_calls::changed)>(CHANGED + slide),
            reinterpret_cast<decltype(gear_calls::bodies)>(BODIES + slide)};
}

bool gear_here(session::game_reader& r, uint16_t member, uint16_t* worn)
{
    const uintptr_t record = record_of(r, member);
    if (record == 0 || !r.read(record + REC_WORN, worn, sizeof(uint16_t) * REC_SLOTS)) {
        return false;
    }
    const uintptr_t second = place_of(record, member, SECOND);
    if (second == 0 || !r.u16(second, &worn[SECOND])) {
        worn[SECOND] = NO_GEAR_SLOT;
    }
    return true;
}

bool same_gear(const uint16_t* a, const uint16_t* b)
{
    for (uint32_t i = 0; i < GEAR_SLOTS; ++i) {
        if (a[i] != b[i] && a[i] != NO_GEAR_SLOT && b[i] != NO_GEAR_SLOT) {
            return false;
        }
    }
    return true;
}

void gear_clear()
{
    memset(static_cast<void*>(g_wishes), 0, sizeof(g_wishes));
    g_any_wish = false;
    g_bodies = 0;
    gear_skip();
}

void gear_skip()
{
    memset(static_cast<void*>(g_here), 0, sizeof(g_here));
    g_next = 0;
}

void gear_wished(uint8_t seat, const gear_record& wish)
{
    waiting& w = g_wishes[wish.member];
    w.open = true;
    w.seat = seat;
    memcpy(w.worn, wish.worn, sizeof(w.worn));
    g_any_wish = true;
}

void gear_grant(session::game_reader& r, const gear_calls& c)
{
    if (g_any_wish && party_may_change(r)) {
        g_any_wish = false;
        for (uint16_t m = 0; m < GEAR_MEMBERS; ++m) {
            if (g_wishes[m].open) {
                g_wishes[m].open = false;
                grant(r, c, m, g_wishes[m]);
            }
        }
    }
    show_bodies(r, c);
}

void gear_follow(session::game_reader& r, const scene& s, const gear_calls& c, uint64_t now, tell_gear_fn tell, void* self)
{
    uint16_t roster[PARTY_LAYOUT];
    if (now < g_next || s.still != 0 || !roster_here(r, roster)) {
        return;
    }
    g_next = now + GEAR_LOOK_MS;
    for (const uint16_t member : roster) {
        uint16_t worn[GEAR_SLOTS];
        if (member >= GEAR_MEMBERS || !gear_here(r, member, worn)) {
            continue;
        }
        member_here& h = g_here[member];
        const scene_gear& host = s.gear[member];
        if (h.known && h.worn[SECOND] == NO_GEAR_SLOT && worn[SECOND] != NO_GEAR_SLOT) {
            h.told = 0;   // still this player's own accessory
        }
        if (h.known && !same_gear(h.worn, worn)) {
            record out = {};
            out.kind = REC_GEAR;
            out.gear.member = member;
            memcpy(out.gear.worn, worn, sizeof(worn));
            out.gear.worn[SECOND] = h.told != 0 ? worn[SECOND] : NO_GEAR_SLOT;
            tell(self, out);
            h.told = host.told;   // the host answers every wish, so an older word no longer counts
        }
        h.known = true;
        memcpy(h.worn, worn, sizeof(worn));
        if (host.told == h.told) {
            continue;
        }
        if (!same_gear(host.worn, worn)) {
            if (!party_may_change(r)) {
                continue;
            }
            wear(c, record_of(r, member), member, worn, host.worn);
            gear_here(r, member, h.worn);
            note("online: the host's gear for member ", member, host.worn);
        }
        h.told = host.told;
    }
    show_bodies(r, c);
}

}
