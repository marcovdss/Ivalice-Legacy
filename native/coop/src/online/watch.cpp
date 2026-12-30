#include "online/watch.h"

#include <math.h>
#include <string.h>

#include "hud/snapshot_facts.h"
#include "hud/target_info_facts.h"
#include "movement/movement_facts.h"
#include "online/scene.h"
#include "session/game_facts.h"
#include "targets/targets_facts.h"

namespace ilc::online {
namespace {

namespace gf = session::facts;
namespace sf = hud::snapfacts;
namespace tf = targets::facts;
using session::game_reader;

constexpr uint32_t REC_MIST = 0x06;          // s16
constexpr uint32_t REC_MP_MAX = 0x28;        // s16
constexpr uint32_t REC_MP = 0x4C;            // s16
constexpr uint32_t ACTOR_SPEED = 0x158;      // float: 0x23A070 pushes these three to the body
constexpr uint32_t ACTOR_HEADING = 0x15C;    // float
constexpr uint32_t ACTOR_FACING = 0x160;     // float
constexpr float MOVED = 0.02f;
constexpr float TURNED = 0.02f;
constexpr uint32_t RENEWED_MS = 500;         // a status with this much more time left was cast again

struct told_unit {
    bool taken;
    bool seen;
    bool party;
    uintptr_t actor;
    unit_record values;
    uint64_t values_at;
    move_entry place;
    uint64_t place_at;
};

struct watch {
    bool running;
    uint32_t location;
    uint8_t visit;
    party_record party;
    told_unit units[UNITS_MAX];
    uint32_t left_out;
    uint64_t scan_at;
    uint64_t party_at;
    uint64_t check_at;
};
watch g_watch;
uint8_t g_world = 0;

struct teller {
    tell_fn tell;
    void* self;
    uint64_t now;
    record move;             // fills up until it is told

    void flush()
    {
        if (move.move.count != 0) {
            tell(self, move);
            move.move.count = 0;
        }
    }

    void moved(const move_entry& place)
    {
        move.move.units[move.move.count++] = place;
        if (move.move.count == MOVE_UNITS) {
            flush();
        }
    }
};

bool read_place(game_reader& r, uintptr_t actor, move_entry* out)
{
    float turn[3];
    static_assert(ACTOR_FACING == ACTOR_SPEED + 8 && ACTOR_HEADING == ACTOR_SPEED + 4, "read together");
    if (!r.read(actor + tf::ACTOR_POSITION, out->at, sizeof(out->at)) || !r.read(actor + ACTOR_SPEED, turn, sizeof(turn))) {
        return false;
    }
    out->speed = turn[0];
    out->heading = turn[1];
    out->facing = turn[2];
    return isfinite(out->at[0]) && isfinite(out->at[1]) && isfinite(out->at[2]) && isfinite(turn[0]) && isfinite(turn[1]) && isfinite(turn[2]);
}

bool same_place(const move_entry& a, const move_entry& b)
{
    return fabsf(a.at[0] - b.at[0]) < MOVED && fabsf(a.at[1] - b.at[1]) < MOVED && fabsf(a.at[2] - b.at[2]) < MOVED &&
           fabsf(a.heading - b.heading) < TURNED && fabsf(a.facing - b.facing) < TURNED && a.speed == b.speed;
}

bool read_values(game_reader& r, uintptr_t battle, uint32_t scale, unit_record* out)
{
    int32_t left[STATUSES];
    if (!r.u32(battle + sf::REC_HP, &out->hp) || !r.u32(battle + sf::REC_HP_MAX, &out->hp_max) ||
        !r.u16(battle + REC_MP, reinterpret_cast<uint16_t*>(&out->mp)) || !r.u16(battle + REC_MP_MAX, reinterpret_cast<uint16_t*>(&out->mp_max)) ||
        !r.u16(battle + REC_MIST, reinterpret_cast<uint16_t*>(&out->mist)) || !r.u32(battle + sf::REC_STATUS_TIMED, &out->timed) ||
        !r.u8(battle + sf::REC_LEVEL, &out->level) || !r.u32(battle + sf::REC_STATUS_LASTING, &out->lasting) || !r.read(battle + sf::REC_DURATIONS, left, sizeof(left))) {
        return false;
    }
    for (uint32_t i = 0; i < STATUSES; ++i) {
        // 300 ticks a second, times the timing scale.
        const bool counts = (out->timed >> i & 1) != 0 && left[i] > 0;
        out->left_ms[i] = counts ? static_cast<uint32_t>(static_cast<uint64_t>(left[i]) * 10 / (3 * scale)) : 0;
    }
    return true;
}

bool news(const told_unit& u, const unit_record& now_values, uint64_t now)
{
    const unit_record& old = u.values;
    if (sum_of(old) != sum_of(now_values) || now - u.values_at >= WATCH_AGAIN_MS) {
        return true;
    }
    for (uint32_t i = 0; i < STATUSES; ++i) {
        if (now_values.left_ms[i] > old.left_ms[i] + RENEWED_MS) {
            return true;
        }
    }
    return false;
}

void tell_values(teller& t, told_unit& u, const unit_record& values)
{
    record r = {};
    r.kind = REC_UNIT;
    r.unit = u.values = values;
    u.values_at = t.now;
    t.tell(t.self, r);
}

void tell_place(teller& t, told_unit& u, const move_entry& place)
{
    if (same_place(place, u.place) && t.now - u.place_at < WATCH_AGAIN_MS) {
        return;
    }
    u.place = place;
    u.place_at = t.now;
    t.moved(place);
}

told_unit* told(uint32_t number)
{
    for (told_unit& u : g_watch.units) {
        if (u.taken && u.values.number == number) {
            return &u;
        }
    }
    return nullptr;
}

told_unit* free_place()
{
    for (told_unit& u : g_watch.units) {
        if (!u.taken) {
            return &u;
        }
    }
    return nullptr;
}

bool introduce(game_reader& r, teller& t, uint8_t slot, uintptr_t actor, uint32_t number, const move_entry& place)
{
    told_unit* const u = free_place();
    if (u == nullptr) {
        ++g_watch.left_out;
        return false;
    }
    record in = {};
    in.kind = REC_UNIT_IN;
    unit_in_record& who = in.unit_in;
    uintptr_t unit = 0;
    uintptr_t cls = 0;
    uint32_t copy = 0;
    who.number = number;
    who.member = slot < 4 ? g_watch.party.layout[slot] : NO_MEMBER;
    who.foe = NO_FOE;
    memcpy(who.at, place.at, sizeof(who.at));
    if (!r.ptr(actor + tf::ACTOR_UNIT, &unit) || unit == 0 || !r.u8(unit + tf::UNIT_TYPE, &who.type) || !r.u32(unit + tf::UNIT_INSTANCE, &copy)) {
        return false;
    }
    who.type &= 0x0F;
    who.copy = static_cast<uint16_t>(copy);
    if (slot > 3 && r.ptr(actor + hud::tifacts::ACTOR_CLASS, &cls) && cls != 0) {
        r.u16(cls + hud::tifacts::CLASS_BESTIARY, &who.foe);
    }
    *u = {};
    u->taken = true;
    u->party = slot < 4;
    u->actor = actor;
    u->values.number = number;
    t.tell(t.self, in);
    return true;
}

// A list that cannot be read changes nothing: nobody is gone.
void scan(game_reader& r, teller& t)
{
    uintptr_t manager = 0;
    uint32_t count = 0;
    uint32_t scale = 0;
    if (!r.ptr(r.global(tf::ACTOR_MANAGER_PTR), &manager) || manager == 0 || !r.u32(manager + tf::MANAGER_COUNT, &count) || count == 0 ||
        count > tf::MANAGER_COUNT_MAX || !r.u32(r.global(sf::TICK_SCALE), &scale)) {
        return;
    }
    scale = scale == 0 || scale > 4 ? 1 : scale;
    for (told_unit& u : g_watch.units) {
        u.seen = false;
    }
    g_watch.left_out = 0;
    for (uint32_t index = 0; index < count; ++index) {
        uintptr_t entry = 0;
        uintptr_t actor = 0;
        uintptr_t battle = 0;
        uint64_t flags = 0;
        uint32_t number = 0;
        uint8_t slot = 0xFF;
        if (!r.ptr(manager + tf::MANAGER_ENTRIES + 8ull * index, &entry) || entry == 0 || !r.ptr(entry + tf::ENTRY_ACTOR, &actor) || actor == 0 ||
            !r.u64(actor + tf::ACTOR_FLAGS, &flags) || (flags & tf::ACTOR_ACTIVE) == 0 || (flags & tf::ACTOR_HIDDEN) != 0 ||
            !r.ptr(actor + tf::ACTOR_BATTLE, &battle) || battle == 0 || !r.u32(actor + tf::ACTOR_HANDLE, &number) || number == 0 ||
            (number & gf::HANDLE_INDEX_MASK) != index || !r.u8(entry + gf::ENTRY_PARTY_SLOT, &slot)) {
            continue;
        }
        move_entry place = {};
        unit_record values = {};
        place.number = values.number = number;
        if (!read_place(r, actor, &place) || !read_values(r, battle, scale, &values)) {
            continue;
        }
        told_unit* u = told(number);
        const bool fresh = u == nullptr;
        if (fresh && (!introduce(r, t, slot, actor, number, place) || (u = told(number)) == nullptr)) {
            continue;
        }
        u->seen = true;
        if (fresh || news(*u, values, t.now)) {
            tell_values(t, *u, values);
        }
        tell_place(t, *u, place);
    }
    for (told_unit& u : g_watch.units) {
        if (u.taken && !u.seen) {
            record out = {};
            out.kind = REC_UNIT_OUT;
            out.unit_out.number = u.values.number;
            u = {};
            t.tell(t.self, out);
        }
    }
}

void party_places(game_reader& r, teller& t)
{
    for (told_unit& u : g_watch.units) {
        move_entry place = {};
        uint32_t number = 0;
        if (u.taken && u.party && r.u32(u.actor + tf::ACTOR_HANDLE, &number) && number == u.values.number && read_place(r, u.actor, &place)) {
            place.number = number;
            tell_place(t, u, place);
        }
    }
}

bool tell_party(game_reader& r, teller& t, bool always)
{
    uintptr_t battle = 0;
    uint32_t leader = 0;
    record p = {};
    p.kind = REC_PARTY;
    if (!r.ptr(r.global(gf::BATTLE_STATE_PTR), &battle) || battle == 0 ||
        !r.read(battle + gf::LAYOUT_TABLE + gf::LAYOUT_CURRENT * gf::LAYOUT_STRIDE, p.party.layout, sizeof(p.party.layout)) ||
        !r.u32(battle + gf::LEADER_MEMBER, &leader)) {
        return false;
    }
    p.party.leader = static_cast<uint16_t>(leader);
    if (always || memcmp(&p.party, &g_watch.party, sizeof(p.party)) != 0) {
        g_watch.party = p.party;
        t.tell(t.self, p);
    }
    return true;
}

void tell_check(teller& t)
{
    record c = {};
    c.kind = REC_CHECK;
    c.check.sum = sum_of(g_watch.party);
    for (const told_unit& u : g_watch.units) {
        if (u.taken) {
            ++c.check.units;
            c.check.sum += sum_of(u.values);
        }
    }
    t.tell(t.self, c);
}

}

void watch_restart()
{
    g_watch.running = false;
}

uint32_t watch_left_out()
{
    return g_watch.left_out;
}

void watch_new_world()
{
    ++g_world;
    watch_restart();
}

bool watch_area(uint32_t* location, uint32_t* world)
{
    *location = g_watch.location;
    *world = g_world;
    return g_watch.running;
}

void watch_step(game_reader& r, uint64_t now, tell_fn tell, void* self)
{
    uintptr_t place = 0;
    uint32_t location = 0;
    uint32_t shown = 0;
    if (!r.ptr(r.global(gf::LOCATION_PTR), &place) || place == 0 || !r.u32(place + gf::LOCATION_CURRENT, &location) ||
        !r.u32(place + gf::LOCATION_UI, &shown) || location != shown || location == gf::LOCATION_NONE) {
        return;
    }
    static teller t;
    t.tell = tell;
    t.self = self;
    t.now = now;
    const bool entered = !g_watch.running || location != g_watch.location;
    if (entered) {
        const uint8_t visit = static_cast<uint8_t>(g_watch.visit + 1);
        g_watch = {};
        g_watch.running = true;
        g_watch.location = location;
        g_watch.visit = visit;
        g_watch.check_at = now;
        record a = {};
        a.kind = REC_AREA;
        a.area.location = location;
        a.area.visit = visit;
        a.area.world = g_world;
        tell(self, a);
    }
    t.move.kind = REC_MOVE;
    t.move.move.visit = g_watch.visit;
    t.move.move.ms = static_cast<uint32_t>(now);
    t.move.move.count = 0;
    if (entered || now - g_watch.scan_at >= WATCH_SCAN_MS) {
        g_watch.scan_at = g_watch.party_at = now;
        // The layout names the members the scan introduces.
        if (tell_party(r, t, entered)) {
            scan(r, t);
        }
    } else if (now - g_watch.party_at >= WATCH_PARTY_MS) {
        g_watch.party_at = now;
        party_places(r, t);
    }
    t.flush();
    if (now - g_watch.check_at >= WATCH_CHECK_MS) {
        g_watch.check_at = now;
        tell_check(t);
    }
}

}
