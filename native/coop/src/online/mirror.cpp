// See mirror.h.
#include "online/mirror.h"

#include <math.h>
#include <string.h>

#include "hud/snapshot_facts.h"
#include "online/member.h"
#include "online/own.h"
#include "online/pace.h"
#include "online/show.h"
#include "online/unit_facts.h"
#include "online/units_here.h"
#include "runtime/probe.h"

namespace ilc::online {
namespace {

namespace sf = hud::snapfacts;
using namespace unit_facts;
using session::game_reader;

constexpr uint32_t HERE_MAX = 128;
constexpr float OTHER_LETTER = 1.0e6f;       // in square metres: a foe with the same letter comes first

// Flags of 0x30E360.
constexpr uint32_t ANYWAY = 1u << 0;         // past the test the world hold answers
constexpr uint32_t NOT_COUNTED = 1u << 1;    // the statistics leave it out
constexpr uint32_t NO_NAME = 1u << 4;        // the status name does not pop up
constexpr int32_t TAKE_TIMED = 0;
constexpr int32_t TAKE_LASTING = 1;
constexpr int32_t GIVE_TIMED = 3;
constexpr int32_t GIVE_LASTING = 4;
constexpr int32_t USUAL_PERIOD = -1;
constexpr uint32_t KO = 1u << 0;
constexpr uint32_t FALLS_DOWN = 0x2008;      // NOTADDR: the end of this motion lets the body fade and frees its slot

struct local {
    unit_here here;
    unit_in_record who;
    bool taken;
};

constexpr uint64_t PUT_AGAIN_MS = 500;
constexpr uint64_t FOLLOWS_MS = 4000;    // the host has the character where this player is by then
constexpr uint64_t BLOCKED_MS = 1500;    // far longer than the walk takes

struct twin {
    uint32_t theirs;        // the host's number, 0 none
    uint32_t ours;
    uint32_t told;          // the last UNIT whose statuses went in
    uintptr_t actor;
    walk_state walk;
    walk_order way;
    bool goes;
    perform_state act;
    uint64_t held_at;       // since when its values wait for a blow, 0 = they do not
    uint64_t put_at;
    uint64_t coming_at;     // since when it walks to a unit that stands, 0 = it does not
};

twin g_twins[UNITS_MAX];    // the same places as scene::units
local g_here[HERE_MAX];
uint32_t g_here_count = 0;
bool g_walking = false;     // the last step went through
uintptr_t g_own = 0;
trail g_trail;
uint64_t g_follows_at = 0;   // from then on the host says where the own character is

// The host's clock against this one, by the record that came fastest.
struct {
    bool known;
    uint32_t apart;
    uint64_t moved_at;
} g_clock;
constexpr uint64_t CLOCK_MS = 250;           // one step back each: the two clocks drift, and a line gets slower

struct gatherer {
    game_reader& r;
    uint16_t layout[PARTY_LAYOUT];
};

void gather(void* self, const unit_here& u)
{
    gatherer& g = *static_cast<gatherer*>(self);
    move_entry place = {};
    if (g_here_count == HERE_MAX) {
        return;
    }
    local& l = g_here[g_here_count];
    l = {};
    l.here = u;
    if (who_is(g.r, u, g.layout, &l.who) && read_place(g.r, u.actor, &place)) {
        memcpy(l.who.at, place.at, sizeof(place.at));
        ++g_here_count;
    }
}

local* find_here(uint32_t number)
{
    for (uint32_t i = 0; i < g_here_count; ++i) {
        if (g_here[i].here.number == number) {
            return &g_here[i];
        }
    }
    return nullptr;
}

// Below zero: another kind of unit.
float distance(const scene_unit& theirs, const local& ours, bool by_slot)
{
    const unit_in_record& a = theirs.who;
    const unit_in_record& b = ours.who;
    if (a.member != b.member || a.foe != b.foe || a.type != b.type) {
        return -1;
    }
    const bool slots = a.slot != NO_SLOT && b.slot != NO_SLOT;
    if (a.member != NO_MEMBER || (slots && a.slot == b.slot)) {
        return 0;
    }
    if (slots && by_slot) {
        return -1;
    }
    const float* const at = theirs.moved ? theirs.move.at : a.at;
    float sum = a.copy == b.copy ? 0 : OTHER_LETTER;
    for (uint32_t k = 0; k < 3; ++k) {
        sum += (at[k] - b.at[k]) * (at[k] - b.at[k]);
    }
    return sum;
}

struct offer {
    local* mate;
    float apart;
};

offer closest(const scene_unit& theirs, bool by_slot)
{
    offer best = {};
    for (uint32_t k = 0; k < g_here_count; ++k) {
        const float apart = g_here[k].taken ? -1 : distance(theirs, g_here[k], by_slot);
        if (apart >= 0 && (best.mate == nullptr || apart < best.apart)) {
            best = {&g_here[k], apart};
        }
    }
    return best;
}

// The closest pair first, so one far foe does not take the partner of a near one.
void pair_up(const scene& s, bool by_slot)
{
    offer offers[UNITS_MAX] = {};
    for (uint32_t i = 0; i < UNITS_MAX; ++i) {
        if (s.units[i].taken && g_twins[i].theirs == 0) {
            offers[i] = closest(s.units[i], by_slot);
        }
    }
    for (;;) {
        uint32_t best = UNITS_MAX;
        for (uint32_t i = 0; i < UNITS_MAX; ++i) {
            if (offers[i].mate != nullptr && offers[i].mate->taken) {
                offers[i] = closest(s.units[i], by_slot);
            }
            if (offers[i].mate != nullptr && (best == UNITS_MAX || offers[i].apart < offers[best].apart)) {
                best = i;
            }
        }
        if (best == UNITS_MAX) {
            return;
        }
        local& mate = *offers[best].mate;
        mate.taken = true;
        g_twins[best] = {s.units[best].who.number, mate.here.number, 0, mate.here.actor, {}, {}, false, {}, 0, 0, 0};
        offers[best] = {};
    }
}

template <typename T>
void keep(uintptr_t at, T now, T want)
{
    if (now != want) {
        store_game(reinterpret_cast<void*>(at), &want, sizeof(want));
    }
}

void statuses(uintptr_t battle, const unit_record& now, const unit_record& want, uint32_t scale, bool first, status_fn status)
{
    void* const record = reinterpret_cast<void*>(battle);
    const uint32_t flags = ANYWAY | NOT_COUNTED | (first ? NO_NAME : 0);
    for (uint32_t i = 0; i < STATUSES; ++i) {
        const uint8_t id = static_cast<uint8_t>(i);
        const uint32_t bit = 1u << i;
        const int32_t ticks = static_cast<int32_t>(static_cast<uint64_t>(want.left_ms[i]) * 3 * scale / 10);
        if ((now.timed & ~want.timed & bit) != 0) {
            status(record, nullptr, id, 0, USUAL_PERIOD, flags, TAKE_TIMED);
        }
        if ((now.lasting & ~want.lasting & bit) != 0) {
            status(record, nullptr, id, 0, USUAL_PERIOD, flags, TAKE_LASTING);
        }
        if ((~now.lasting & want.lasting & bit) != 0) {
            status(record, nullptr, id, 0, USUAL_PERIOD, flags | NO_NAME, GIVE_LASTING);
        }
        if ((~now.timed & want.timed & bit) != 0) {
            status(record, nullptr, id, ticks, USUAL_PERIOD, flags, GIVE_TIMED);
        } else if ((want.timed & bit) != 0) {
            store_game(reinterpret_cast<void*>(battle + sf::REC_DURATIONS + 4 * i), &ticks, sizeof(ticks));
        }
    }
}

// A fall is told by the status, so the HP must be 0 before it; somebody who gets up has HP after it.
// The status alone leaves the body standing: the game starts the motion where it takes the HP.
void values(game_reader& r, twin& t, const scene_unit& u, uintptr_t battle, uint32_t scale, bool hit_waits, uint64_t time, const mirror_calls& calls)
{
    unit_record now = {};
    const unit_record& want = u.values;
    if (u.told == 0 || !read_values(r, battle, scale, &now)) {
        return;
    }
    if (t.told != 0 && want.hp < now.hp && hit_waits && (t.held_at == 0 || time - t.held_at < HIT_WAITS_MS)) {
        t.held_at = t.held_at != 0 ? t.held_at : time;
        return;   // the blow that does it is still on its way here
    }
    t.held_at = 0;
    if (member_record_at(r, u.who.member) == 0) {
        keep(battle + sf::REC_LEVEL, now.level, want.level);   // a member's comes with MEMBER
    }
    if (u.who.member == NO_MEMBER) {
        keep(battle + sf::REC_WEAKNESS, now.affinity, want.affinity);
    }
    keep(battle + sf::REC_HP_MAX, now.hp_max, want.hp_max);
    keep(battle + REC_MP_MAX, now.mp_max, want.mp_max);
    keep(battle + REC_MP, now.mp, want.mp);
    keep(battle + REC_MIST, now.mist, want.mist);
    const bool falls = (want.timed & KO) != 0;
    if (falls) {
        keep(battle + sf::REC_HP, now.hp, want.hp);
    }
    if (t.told != u.told) {
        uint32_t timed = 0;
        statuses(battle, now, want, scale, t.told == 0, calls.status);
        t.told = u.told;
        if (falls && (now.timed & KO) == 0 && r.u32(battle + sf::REC_STATUS_TIMED, &timed) && (timed & KO) != 0) {
            calls.motion(t.actor, FALLS_DOWN, 0);
        }
    }
    if (!falls && r.u32(battle + sf::REC_HP, &now.hp)) {
        keep(battle + sf::REC_HP, now.hp, want.hp);
    }
}

int64_t age_of(const scene_unit& u, uint32_t late_ms, uint64_t now)
{
    const uint32_t apart = static_cast<uint32_t>(now) - u.move_ms;
    if (!g_clock.known || static_cast<int32_t>(apart - g_clock.apart) < 0) {
        g_clock = {true, apart, now};
    }
    return int64_t{static_cast<int32_t>(apart - g_clock.apart)} + late_ms;
}

void count_way(const twin& t, const scene_unit& u, const float* here, mirror_counts* out)
{
    const float x = u.move.at[0] - here[0];
    const float z = u.move.at[2] - here[2];
    const uint32_t off = static_cast<uint32_t>(sqrtf(x * x + z * z) * 100);
    if (off > out->furthest) {
        out->furthest = off;
        out->furthest_who = u.who.number;
        out->furthest_what = u.move.speed > 0 ? 0xFFFF : u.act.action;
    }
    out->jumps += t.way.jump ? 1 : 0;
}

// Something stands in the way here, and not in the host's game.
void unblock(twin& t, uint64_t now)
{
    t.coming_at = !t.walk.coming ? 0 : t.coming_at != 0 ? t.coming_at : now;
    if (t.coming_at != 0 && now - t.coming_at >= BLOCKED_MS) {
        t.coming_at = 0;
        t.walk.coming = false;
        t.way.jump = true;
        t.way.speed = 0;
    }
}

// The units of a held world do not walk, so the way there ends here.
void settle(twin& t, const scene_unit& u, const float* here, const mirror_calls& calls, uint64_t now, mirror_counts* out)
{
    const float x = u.move.at[0] - here[0];
    const float z = u.move.at[2] - here[2];
    if (sqrtf(x * x + z * z) <= START_AT) {
        return;
    }
    ++out->astray;
    if (calls.held && calls.put != nullptr && (t.put_at == 0 || now - t.put_at >= PUT_AGAIN_MS)) {
        alignas(16) const float at[4] = {u.move.at[0], u.move.at[1], u.move.at[2], 1};
        calls.put(t.actor, at, 0, 1);
        t.put_at = now;
    }
}

// Before the stroke: the game reads the row as it loads the effect.
void look_as_told(game_reader& r, const scene_unit& u)
{
    const bool tells = u.acts != 0 && u.act.step != ACT_STOPS && u.act.effect != 0 && is_class_skill(u.act.action);
    const uint16_t now = tells ? skill_effect(r, u.act.action) : uint16_t{0};
    if (now != 0) {
        keep(action_row(r, u.act.action) + ROW_EFFECT, now, u.act.effect);
    }
}

// This player's own character: only put back when the host's game has it somewhere else for a while.
// Not while the host's world stands: there it cannot follow.
void own_way(twin& t, const scene_unit& u, const float* here, bool anew, bool stands, uint64_t now)
{
    g_trail = anew || stands ? trail{} : g_trail;
    g_follows_at = stands ? now + FOLLOWS_MS : g_follows_at;
    t.goes = u.moved && now >= g_follows_at && astray(g_trail, u.move, here, now);
    t.way = {true, true, {u.move.at[0], u.move.at[1], u.move.at[2]}, u.move.heading, u.move.facing, 0};
    t.walk = {};
}

}

void mirror_clear()
{
    memset(static_cast<void*>(g_twins), 0, sizeof(g_twins));
    g_walking = false;
    g_own = 0;
    g_trail = {};
    g_follows_at = 0;
    g_clock = {};
}

const scene_unit* mirror_of(const scene& s, uintptr_t actor)
{
    for (uint32_t i = 0; i < UNITS_MAX; ++i) {
        const twin& t = g_twins[i];
        if (t.theirs != 0 && t.actor == actor && s.units[i].taken && s.units[i].who.number == t.theirs) {
            return &s.units[i];
        }
    }
    return nullptr;
}

const walk_order* mirror_walk(uintptr_t actor)
{
    for (uint32_t i = 0; g_walking && i < UNITS_MAX; ++i) {
        if (g_twins[i].actor == actor && g_twins[i].goes) {
            return &g_twins[i].way;
        }
    }
    return nullptr;
}

uintptr_t mirror_actor(uint32_t theirs, uint32_t* ours)
{
    for (const twin& t : g_twins) {
        if (theirs != 0 && t.theirs == theirs) {
            *ours = t.ours;
            return t.actor;
        }
    }
    *ours = 0;
    return 0;
}

uint32_t mirror_number(uint32_t ours)
{
    for (const twin& t : g_twins) {
        if (ours != 0 && t.theirs != 0 && t.ours == ours) {
            return t.theirs;
        }
    }
    return 0;
}

uintptr_t mirror_own()
{
    return g_walking ? g_own : 0;
}

bool mirror_begin(game_reader& r, uint32_t source, uint32_t target, uint16_t action, const perform_calls& calls)
{
    for (twin& t : g_twins) {
        if (t.theirs != 0 && t.ours == source && t.actor == mirror_own()) {
            perform_first(r, t.act, t.actor, target, action, calls);
            return true;
        }
    }
    return false;
}

void mirror_refused()
{
    for (twin& t : g_twins) {
        t.act.refused = t.act.next.on || t.act.runs.on;
    }
}

bool mirror_step(game_reader& r, const scene& s, const mirror_calls& calls, uint64_t now, bool by_slot, mirror_counts* out)
{
    uint32_t location = 0;
    const uint32_t scale = time_scale(r);
    gatherer g = {r, {}};
    *out = {};
    g_walking = false;
    if (!s.entered || !area_here(r, &location) || location != s.area.location || scale == 0 || !layout_here(r, g.layout)) {
        return false;
    }
    g_here_count = 0;
    if (!each_unit(r, gather, &g)) {
        return false;
    }
    for (uint32_t i = 0; i < UNITS_MAX; ++i) {
        twin& t = g_twins[i];
        local* const l = t.theirs != 0 && s.units[i].taken && s.units[i].who.number == t.theirs ? find_here(t.ours) : nullptr;
        if (l == nullptr || l->here.actor != t.actor || l->who.member != s.units[i].who.member) {
            t = {};
        } else {
            l->taken = true;
        }
    }
    pair_up(s, by_slot);
    const uint16_t own = own_member(r, s);
    const uintptr_t last = g_own;
    const uint32_t rate = pace_rate(s.pace);
    if (g_clock.known && now - g_clock.moved_at >= CLOCK_MS) {
        ++g_clock.apart;
        g_clock.moved_at = now;
    }
    g_own = 0;
    for (uint32_t i = 0; i < UNITS_MAX; ++i) {
        const local* const l = g_twins[i].theirs != 0 ? find_here(g_twins[i].ours) : nullptr;
        if (l != nullptr) {
            ++out->matched;
            out->foes += s.units[i].who.member == NO_MEMBER ? 1 : 0;
            values(r, g_twins[i], s.units[i], l->here.battle, scale, show_waits_for(s, s.units[i].who.number), now, calls);
            g_twins[i].goes = s.units[i].moved;
            if (own != NO_MEMBER && s.units[i].who.member == own) {
                g_own = g_twins[i].actor;
                own_way(g_twins[i], s.units[i], l->who.at, g_own != last, calls.stands, now);
            } else if (s.units[i].moved) {
                const bool placed = g_twins[i].walk.placed;
                move_entry theirs = s.units[i].move;
                theirs.speed = calls.stands ? 0 : theirs.speed;
                g_twins[i].way = walk(g_twins[i].walk, theirs, l->who.at, gone_since(theirs, age_of(s.units[i], calls.late_ms, now), rate), rate);
                unblock(g_twins[i], now);
                if (calls.stands && s.units[i].values.hp != 0) {
                    settle(g_twins[i], s.units[i], l->who.at, calls, now, out);
                }
                if (placed && s.units[i].who.member == NO_MEMBER && s.units[i].values.hp != 0) {
                    count_way(g_twins[i], s.units[i], l->who.at, out);
                }
            }
        }
    }
    // After every value: an order is refused by the statuses.
    for (uint32_t i = 0; i < UNITS_MAX; ++i) {
        if (g_twins[i].theirs != 0) {
            uint32_t target = 0;
            const uintptr_t actor = mirror_actor(s.units[i].act.target, &target);
            look_as_told(r, s.units[i]);
            perform(r, g_twins[i].act, s.units[i], g_twins[i].actor, target, actor, calls.act, now);
        }
    }
    out->missing = s.count - out->matched;
    out->extra = g_here_count - out->matched;
    for (uint32_t i = 0; i < UNITS_MAX; ++i) {
        const bool here = g_twins[i].theirs != 0 && find_here(g_twins[i].ours) != nullptr;
        out->foes_missing += s.units[i].taken && s.units[i].who.member == NO_MEMBER && !here && (s.units[i].told == 0 || s.units[i].values.hp != 0) ? 1 : 0;
    }
    for (uint32_t k = 0; k < g_here_count; ++k) {
        out->foes_extra += g_here[k].who.member == NO_MEMBER ? 1 : 0;
    }
    out->foes_extra -= out->foes;
    g_walking = true;
    return true;
}

}
