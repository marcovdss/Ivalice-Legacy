#include "online/scene.h"

#include <string.h>

namespace ilc::online {
namespace {

scene_unit* find(scene& s, uint32_t number)
{
    for (scene_unit& u : s.units) {
        if (u.taken && u.who.number == number) {
            return &u;
        }
    }
    return nullptr;
}

bool unit_in(scene& s, const unit_in_record& r)
{
    scene_unit* u = find(s, r.number);
    for (uint32_t i = 0; u == nullptr && i < UNITS_MAX; ++i) {
        if (!s.units[i].taken) {
            u = &s.units[i];
            ++s.count;
        }
    }
    if (u == nullptr) {
        return false;
    }
    *u = {};
    u->taken = true;
    u->who = r;
    u->values.number = r.number;
    return true;
}

// Moves travel on their own, so they can name units of another visit, or units that are not here yet or any more.
void move(scene& s, const move_record& r)
{
    if (r.visit != s.area.visit) {
        return;
    }
    for (uint32_t i = 0; i < r.count; ++i) {
        if (scene_unit* u = find(s, r.units[i].number)) {
            u->move = r.units[i];
            u->move_ms = r.ms;
            u->moved = true;
        }
    }
}

bool act(scene& s, const act_record& r)
{
    scene_unit* const u = find(s, r.number);
    if (u == nullptr) {
        return false;
    }
    if (r.step == ACT_BEGINS) {
        u->act = r;
        u->acts = ++s.acts;
    } else if (u->acts != 0) {
        u->act.step = r.step;
        u->act.outcome = r.outcome;
        u->act.effect = r.effect;
    }
    return true;
}

bool hit(scene& s, const hit_record& r)
{
    if (find(s, r.target) == nullptr || (r.caster != 0 && find(s, r.caster) == nullptr)) {
        return false;
    }
    s.hits[s.hit_count++ % HITS_KEPT] = r;
    return true;
}

bool line(scene& s, const line_record& r)
{
    const uint32_t named[] = {r.who, r.a, r.b};
    for (const uint32_t number : named) {
        if (number != 0 && find(s, number) == nullptr) {
            return false;
        }
    }
    s.lines[s.line_count++ % LINES_KEPT] = r;
    return true;
}

void bag(scene& s, const bag_record& r)
{
    if (r.fresh != 0) {
        memset(s.bag.amounts, 0, sizeof(s.bag.amounts));
    }
    for (uint32_t i = 0; i < r.count; ++i) {
        s.bag.amounts[bag_place(r.changed[i].id)] = r.changed[i].amount;
    }
    s.bag.gil = r.gil;
    s.bag.told = ++s.bags_told;
}

void check(scene& s, const check_record& r)
{
    uint32_t sum = sum_of(s.party);
    for (const scene_unit& u : s.units) {
        sum += u.taken ? sum_of(u.values) : 0;
    }
    ++(r.units == s.count && r.sum == sum ? s.checks_ok : s.checks_bad);
}

}

void scene_clear(scene& s)
{
    // Whoever compares these numbers may outlive a lost connection.
    const uint32_t doors = s.doors.changes;
    const uint32_t films = s.films;
    memset(static_cast<void*>(&s), 0, sizeof(s));
    s.doors.changes = doors;
    s.films = films;
}

const scene_unit* scene_find(const scene& s, uint32_t number)
{
    return find(const_cast<scene&>(s), number);
}

bool scene_apply(scene& s, const record& r)
{
    scene_unit* u = nullptr;
    if (r.kind == REC_SEAT) {
        s.seat = r.seat;
        ++s.seats;
        return true;
    }
    if (r.kind == REC_REFUSED) {
        ++s.refused;
        return true;
    }
    if (r.kind == REC_STILL) {
        s.still = r.still.why;
        s.pace = r.still.pace;
        return true;
    }
    if (r.kind == REC_VOTE) {
        s.vote = r.vote;
        return true;
    }
    if (r.kind == REC_FILM) {
        s.film = r.film;
        ++s.films;
        return true;
    }
    if (r.kind == REC_LEAVE) {
        s.leave = r.leave;
        return true;
    }
    if (!s.entered && r.kind != REC_AREA) {
        return true;
    }
    switch (r.kind) {
    case REC_AREA:
        s.entered = true;
        s.area = r.area;
        memset(static_cast<void*>(s.units), 0, sizeof(s.units));
        memset(s.gear, 0, sizeof(s.gear));
        memset(static_cast<void*>(s.members), 0, sizeof(s.members));
        memset(static_cast<void*>(s.sheets), 0, sizeof(s.sheets));
        s.bag.told = 0;
        s.chests_told = false;
        s.doors.told = false;
        s.traps_told = false;
        s.traps_gone = 0;
        s.count = 0;
        return true;
    case REC_UNIT_IN:
        return unit_in(s, r.unit_in);
    case REC_UNIT_OUT:
        u = find(s, r.unit_out.number);
        if (u == nullptr) {
            return false;
        }
        *u = {};
        --s.count;
        return true;
    case REC_MOVE:
        move(s, r.move);
        return true;
    case REC_UNIT:
        u = find(s, r.unit.number);
        if (u == nullptr) {
            return false;
        }
        u->values = r.unit;
        u->told = ++s.told;
        return true;
    case REC_PARTY:
        s.party = r.party;
        s.party_told = true;
        return true;
    case REC_CHECK:
        check(s, r.check);
        return true;
    case REC_ACT:
        return act(s, r.act);
    case REC_HIT:
        return hit(s, r.hit);
    case REC_GEAR:
        s.gear[r.gear.member].told = ++s.gears;
        memcpy(s.gear[r.gear.member].worn, r.gear.worn, sizeof(r.gear.worn));
        return true;
    case REC_MEMBER:
        s.members[r.member.member] = {++s.members_told, r.member};
        return true;
    case REC_SHEET:
        s.sheets[r.sheet.member] = {++s.sheets_told, r.sheet.page, r.sheet.is};
        return true;
    case REC_LOOK:
        u = find(s, r.look.number);
        if (u == nullptr) {
            return false;
        }
        u->look = r.look;
        u->looks = true;
        return true;
    case REC_MUSIC:
        s.music = r.music.track;
        ++s.musics;
        return true;
    case REC_RULES:
        s.rules = r.rules;
        s.rules_told = true;
        return true;
    case REC_BAG:
        bag(s, r.bag);
        return true;
    case REC_LINE:
        return line(s, r.line);
    case REC_CHESTS:
        s.chests = r.chests.stand;
        s.chests_told = true;
        return true;
    case REC_MARKS:
        s.marks = r.marks;
        ++s.marks_told;
        return true;
    case REC_DOORS:
        doors_apply(s.doors, r.doors);
        return true;
    case REC_TRAPS:
        s.traps_gone |= s.traps_told ? s.traps & ~r.traps.stand : 0;
        s.traps = r.traps.stand;
        s.traps_told = true;
        return true;
    default:
        return false;
    }
}

}
