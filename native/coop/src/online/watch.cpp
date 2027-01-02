#include "online/watch.h"

#include <math.h>
#include <string.h>

#include "online/bag.h"
#include "online/chests.h"
#include "online/doors.h"
#include "online/gear.h"
#include "online/hits.h"
#include "online/lines.h"
#include "online/looks.h"
#include "online/marks.h"
#include "online/member.h"
#include "online/music.h"
#include "online/rules.h"
#include "online/scene.h"
#include "online/sheets.h"
#include "online/traps.h"
#include "online/unit_facts.h"
#include "online/units_here.h"
#include "session/game_facts.h"
#include "skills/skills_facts.h"
#include "targets/targets_facts.h"

namespace ilc::online {
namespace {

namespace gf = session::facts;
namespace tf = targets::facts;
using namespace unit_facts;
using skills::facts::ACTION_LAST;
using session::game_reader;

constexpr float MOVED = 0.02f;
constexpr float TURNED = 0.02f;
constexpr uint32_t NO_LOCATION = 0xFFFFFFFFu; // NOTADDR
constexpr uint32_t RENEWED_MS = 500;         // a status with this much more time left was cast again

struct told_unit {
    bool taken;
    bool seen;
    bool party;
    uint16_t member;
    uintptr_t actor;
    unit_record values;
    uint64_t values_at;
    move_entry place;
    uint64_t place_at;
    action_here act;
    bool acting;             // friends were told that it began
    bool goes;
    look_record look;
};

struct watch {
    bool running;
    uint32_t location;
    uint8_t visit;
    party_record party;
    bool gear_told[GEAR_MEMBERS];
    uint16_t gear[GEAR_MEMBERS][GEAR_SLOTS];
    member_record members[GEAR_MEMBERS];   // level 0 = not told
    bool sheet_told[GEAR_MEMBERS];
    sheet_record sheets[GEAR_MEMBERS];
    music_told music;
    bool rules_told;
    rules_record rules;
    bool bag_told;
    bag_block bag;
    bool chests_told;
    uint32_t chests;
    bool doors_told;
    door_states doors;
    bool traps_told;
    uint32_t traps;
    told_unit units[UNITS_MAX];
    uint32_t left_out;
    uint64_t scan_at;
    uint64_t party_at;
    uint64_t check_at;
};
watch g_watch;
uint8_t g_world = 0;
uint32_t g_location = NO_LOCATION;
bool g_jumped = false;

struct teller {
    tell_fn tell;
    void* self;
    uint64_t now;
    game_reader* r;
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

bool same_place(const move_entry& a, const move_entry& b)
{
    return fabsf(a.at[0] - b.at[0]) < MOVED && fabsf(a.at[1] - b.at[1]) < MOVED && fabsf(a.at[2] - b.at[2]) < MOVED &&
           fabsf(a.heading - b.heading) < TURNED && fabsf(a.facing - b.facing) < TURNED && a.speed == b.speed;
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

bool introduce(game_reader& r, teller& t, const unit_here& here, const move_entry& place)
{
    told_unit* const u = free_place();
    if (u == nullptr) {
        ++g_watch.left_out;
        return false;
    }
    record in = {};
    in.kind = REC_UNIT_IN;
    if (!who_is(r, here, g_watch.party.layout, &in.unit_in)) {
        return false;
    }
    memcpy(in.unit_in.at, place.at, sizeof(place.at));
    *u = {};
    u->taken = true;
    u->party = here.slot < 4;
    u->member = in.unit_in.member;
    u->actor = here.actor;
    u->act.action = NO_ACTION;
    u->values.number = here.number;
    t.tell(t.self, in);
    return true;
}

void gone(teller& t, told_unit& u)
{
    record out = {};
    out.kind = REC_UNIT_OUT;
    out.unit_out.number = u.values.number;
    u = {};
    t.tell(t.self, out);
}

struct scanner {
    game_reader& r;
    teller& t;
    uint32_t scale;
};

void look_at(void* self, const unit_here& here)
{
    scanner& s = *static_cast<scanner*>(self);
    move_entry place = {};
    unit_record values = {};
    place.number = values.number = here.number;
    if (!read_place(s.r, here.actor, &place) || !read_values(s.r, here.battle, s.scale, &values)) {
        return;
    }
    values.cover = here.slot < 4 ? 0 : cover_of(s.r, here.actor);
    told_unit* u = told(here.number);
    // A party change puts another member into the same body.
    if (u != nullptr && here.slot < 4 && u->member != g_watch.party.layout[here.slot]) {
        gone(s.t, *u);
        u = nullptr;
    }
    const bool fresh = u == nullptr;
    if (fresh && (!introduce(s.r, s.t, here, place) || (u = told(here.number)) == nullptr)) {
        return;
    }
    u->seen = true;
    if (fresh || news(*u, values, s.t.now)) {
        tell_values(s.t, *u, values);
    }
    tell_place(s.t, *u, place);
}

void scan(game_reader& r, teller& t)
{
    for (told_unit& u : g_watch.units) {
        u.seen = false;
    }
    g_watch.left_out = 0;
    scanner s = {r, t, time_scale(r)};
    if (s.scale == 0 || !each_unit(r, look_at, &s)) {
        return;
    }
    for (told_unit& u : g_watch.units) {
        if (u.taken && !u.seen) {
            gone(t, u);
        }
    }
}

void places(game_reader& r, teller& t)
{
    for (told_unit& u : g_watch.units) {
        move_entry place = {};
        uint32_t number = 0;
        if (u.taken && r.u32(u.actor + tf::ACTOR_HANDLE, &number) && number == u.values.number && read_place(r, u.actor, &place)) {
            place.number = number;
            tell_place(t, u, place);
        }
    }
}

void tell_act(teller& t, const told_unit& u, act_step step, uint8_t outcome = 0)
{
    record a = {};
    a.kind = REC_ACT;
    a.act = {u.values.number, u.act.target, u.act.action, step, outcome, skill_effect(*t.r, u.act.action)};
    t.tell(t.self, a);
}

// The first target's. A reflected one is told by its hit.
uint8_t rolled(game_reader& r, uintptr_t actor)
{
    uint8_t outcome = 0;
    r.u8(actor + ACTOR_TARGET_FIRST + TARGET_RESULT, &outcome);
    return outcome == OUTCOME_REFLECTED ? 0 : outcome;
}

// Only what stands in the friends' tables.
void tell_hit(void* self, const hit_record& h)
{
    teller& t = *static_cast<teller*>(self);
    record out = {};
    out.kind = REC_HIT;
    out.hit = h;
    if (h.caster != 0 && told(h.caster) == nullptr) {
        out.hit.caster = 0;
        out.hit.result = NO_RESULT;
    }
    if (told(h.target) != nullptr && (out.hit.result != NO_RESULT || h.count != 0)) {
        t.tell(t.self, out);
    }
}

// 0 nobody, false when no friend knows the unit.
bool number_of(game_reader& r, uintptr_t battle, uint32_t* out)
{
    *out = 0;
    for (const told_unit& u : g_watch.units) {
        uintptr_t at = 0;
        if (battle != 0 && u.taken && r.ptr(u.actor + tf::ACTOR_BATTLE, &at) && at == battle) {
            *out = u.values.number;
            return true;
        }
    }
    return battle == 0;
}

void tell_line(void* self, const posted_line& l)
{
    teller& t = *static_cast<teller*>(self);
    record out = {};
    out.kind = REC_LINE;
    out.line.id = l.id;
    out.line.quiet = l.quiet;
    memcpy(out.line.values, l.values, sizeof(l.values));
    number_of(*t.r, l.who, &out.line.who);
    if (number_of(*t.r, l.a, &out.line.a) && number_of(*t.r, l.b, &out.line.b)) {
        t.tell(t.self, out);
    }
}

// Every frame: between two actions a unit has none for one tick, and a new one starts from a lower phase.
void actions(game_reader& r, teller& t, bool first)
{
    for (told_unit& u : g_watch.units) {
        action_here now = {};
        uint32_t number = 0;
        if (!u.taken || !r.u32(u.actor + tf::ACTOR_HANDLE, &number) || number != u.values.number || !read_action(r, u.actor, &now)) {
            continue;
        }
        const action_here before = u.act;
        const bool real = now.action <= ACTION_LAST;
        if (!real && u.acting) {
            tell_act(t, u, ACT_STOPS);
            u.acting = false;
        }
        u.act = now;
        if (real && (before.action != now.action || before.target != now.target || (now.phase < before.phase && now.phase < PHASE_STRIKE))) {
            // Somebody who comes in the middle of a stroke does not see it start.
            u.acting = !first || now.phase < PHASE_STRIKE;
            u.goes = !u.acting;
            if (u.acting) {
                tell_act(t, u, ACT_BEGINS);
            }
        }
        if (real && !u.goes && now.phase > PHASE_CHARGE) {
            u.goes = true;
            tell_act(t, u, ACT_GOES, rolled(r, u.actor));
        }
    }
}

bool tell_party(game_reader& r, teller& t, bool always)
{
    uintptr_t battle = 0;
    uint32_t leader = 0;
    record p = {};
    p.kind = REC_PARTY;
    if (!layout_here(r, p.party.layout) || !roster_here(r, p.party.roster) || !r.ptr(r.global(gf::BATTLE_STATE_PTR), &battle) || !r.u32(battle + gf::LEADER_MEMBER, &leader)) {
        return false;
    }
    p.party.leader = static_cast<uint16_t>(leader);
    if (always || memcmp(&p.party, &g_watch.party, sizeof(p.party)) != 0) {
        g_watch.party = p.party;
        t.tell(t.self, p);
    }
    return true;
}

void tell_gear(game_reader& r, teller& t)
{
    for (const uint16_t member : g_watch.party.roster) {
        record g = {};
        if (member >= GEAR_MEMBERS || !gear_here(r, member, g.gear.worn)) {
            continue;
        }
        if (!g_watch.gear_told[member] || memcmp(g_watch.gear[member], g.gear.worn, sizeof(g.gear.worn)) != 0) {
            g.kind = REC_GEAR;
            g.gear.member = member;
            g_watch.gear_told[member] = true;
            memcpy(g_watch.gear[member], g.gear.worn, sizeof(g.gear.worn));
            t.tell(t.self, g);
        }
    }
}

void tell_members(game_reader& r, teller& t)
{
    for (const uint16_t member : g_watch.party.roster) {
        record m = {};
        if (member < GEAR_MEMBERS && member_here(r, member, &m.member) && memcmp(&g_watch.members[member], &m.member, sizeof(m.member)) != 0) {
            m.kind = REC_MEMBER;
            g_watch.members[member] = m.member;
            t.tell(t.self, m);
        }
    }
}

void tell_sheets(game_reader& r, teller& t)
{
    for (const uint16_t member : g_watch.party.roster) {
        record g = {};
        if (member >= GEAR_MEMBERS || !sheet_here(r, member, &g.sheet)) {
            continue;
        }
        if (!g_watch.sheet_told[member] || g_watch.sheets[member].is.slots != g.sheet.is.slots || !same_sheet(g_watch.sheets[member], g.sheet)) {
            g.kind = REC_SHEET;
            g_watch.sheet_told[member] = true;
            g_watch.sheets[member] = g.sheet;
            t.tell(t.self, g);
        }
    }
}

// Only of what stands in the friends' tables.
void tell_looks(teller& t)
{
    static look_record here[LOOKS];
    const uint32_t count = looks_here(here);
    for (uint32_t i = 0; i < count; ++i) {
        told_unit* const u = told(here[i].number);
        here[i].name[LOOK_TEXT - 1] = 0;
        if (u != nullptr && !u->party && here[i].effect <= LOOK_EFFECTS && memcmp(&u->look, &here[i], sizeof(u->look)) != 0) {
            record l = {};
            l.kind = REC_LOOK;
            l.look = u->look = here[i];
            t.tell(t.self, l);
        }
    }
}

void tell_music(game_reader& r, teller& t)
{
    record m = {};
    m.kind = REC_MUSIC;
    if (music_tell(r, g_watch.music, &m.music.track)) {
        t.tell(t.self, m);
    }
}

void tell_rules(teller& t)
{
    record out = {};
    out.kind = REC_RULES;
    if (rules_here(&out.rules) && (!g_watch.rules_told || memcmp(&g_watch.rules, &out.rules, sizeof(out.rules)) != 0)) {
        g_watch.rules = out.rules;
        g_watch.rules_told = true;
        t.tell(t.self, out);
    }
}

void tell_bag(game_reader& r, teller& t)
{
    bag_block here;
    if (bag_here(r, &here)) {
        bag_tell(here, &g_watch.bag, !g_watch.bag_told, t.tell, t.self);
        g_watch.bag_told = true;
    }
}

void tell_chests(game_reader& r, teller& t)
{
    record c = {};
    c.kind = REC_CHESTS;
    c.chests.stand = chests_here(r);
    if (!g_watch.chests_told || g_watch.chests != c.chests.stand) {
        g_watch.chests_told = true;
        g_watch.chests = c.chests.stand;
        t.tell(t.self, c);
    }
}

void tell_marks(teller& t)
{
    record m = {};
    m.kind = REC_MARKS;
    if (marks_tell(t.now, &m.marks)) {
        t.tell(t.self, m);
    }
}

void tell_doors(game_reader& r, teller& t)
{
    static door_states here;
    if (doors_here(r, &here)) {
        doors_tell(here, &g_watch.doors, !g_watch.doors_told, t.tell, t.self);
        g_watch.doors_told = true;
    }
}

void tell_traps(game_reader& r, teller& t)
{
    record c = {};
    c.kind = REC_TRAPS;
    if (traps_here(r, &c.traps.stand) && (!g_watch.traps_told || g_watch.traps != c.traps.stand)) {
        g_watch.traps_told = true;
        g_watch.traps = c.traps.stand;
        t.tell(t.self, c);
    }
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

void watch_gear_again(uint16_t member)
{
    if (member < GEAR_MEMBERS) {
        g_watch.gear_told[member] = false;
    }
}

void watch_member_again(uint16_t member)
{
    if (member < GEAR_MEMBERS) {
        g_watch.members[member].level = 0;
    }
}

void watch_sheet_again(uint16_t member)
{
    if (member < GEAR_MEMBERS) {
        g_watch.sheet_told[member] = false;
    }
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

bool watch_jumps(game_reader& r)
{
    const bool loads = area_loads(r);
    g_jumped = g_jumped || loads;
    return loads;
}

uint8_t watch_next_world() { return static_cast<uint8_t>(g_world + 1); }

bool watch_area(uint32_t* location, uint32_t* world)
{
    *location = g_watch.location;
    *world = g_world;
    return g_watch.running;
}

void watch_step(game_reader& r, uint64_t now, tell_fn tell, void* self)
{
    uint32_t location = 0;
    if (!area_here(r, &location)) {
        return;
    }
    if (g_jumped || (g_location != NO_LOCATION && location != g_location)) {
        watch_new_world();
    }
    g_jumped = false;
    g_location = location;
    static teller t;
    t.tell = tell;
    t.self = self;
    t.now = now;
    t.r = &r;
    const bool entered = !g_watch.running;
    if (entered) {
        const uint8_t visit = static_cast<uint8_t>(g_watch.visit + 1);
        g_watch = {};
        g_watch.running = true;
        g_watch.location = location;
        g_watch.visit = visit;
        g_watch.check_at = now;
        marks_again();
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
        tell_chests(r, t);
        tell_doors(r, t);
        tell_traps(r, t);
        tell_music(r, t);
        tell_rules(t);
        // The layout names the members the scan introduces.
        if (tell_party(r, t, entered)) {
            tell_gear(r, t);
            tell_members(r, t);
            tell_sheets(r, t);
            tell_bag(r, t);
            scan(r, t);
            tell_looks(t);
        }
    } else if (now - g_watch.party_at >= WATCH_PLACES_MS) {
        g_watch.party_at = now;
        places(r, t);
    }
    t.flush();
    actions(r, t, entered);
    hits_take(tell_hit, &t);
    lines_take(tell_line, &t);
    tell_marks(t);
    if (now - g_watch.check_at >= WATCH_CHECK_MS) {
        g_watch.check_at = now;
        tell_check(t);
    }
}

uint8_t watch_visit()
{
    return g_watch.visit;
}

}
