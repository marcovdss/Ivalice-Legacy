#include "online/stream.h"

#include <math.h>
#include <string.h>

#include "hud/battle_log_facts.h"
#include "ilc/bridge_abi.h"
#include "online/pace.h"
#include "skills/skills_facts.h"

namespace ilc::online {
namespace {

namespace lf = hud::battle_log::facts;

// One list of fields per record serves both directions.
struct packer {
    uint8_t* at;
    uint8_t* end;
    bool ok;

    template <typename T>
    void operator()(T& value)
    {
        if (!ok || static_cast<size_t>(end - at) < sizeof(T)) {
            ok = false;
            return;
        }
        memcpy(at, &value, sizeof(T));
        at += sizeof(T);
    }
};

struct unpacker {
    const uint8_t* at;
    const uint8_t* end;
    bool ok;

    template <typename T>
    void operator()(T& value)
    {
        if (!ok || static_cast<size_t>(end - at) < sizeof(T)) {
            ok = false;
            return;
        }
        memcpy(&value, at, sizeof(T));
        at += sizeof(T);
    }

    void operator()(float& value)
    {
        operator()<float>(value);
        ok = ok && isfinite(value);
    }
};

template <typename C>
void fields(C& c, area_record& r)
{
    c(r.location);
    c(r.visit);
    c(r.world);
}

template <typename C>
void fields(C& c, unit_in_record& r)
{
    c(r.number);
    c(r.member);
    c(r.foe);
    c(r.copy);
    c(r.type);
    c(r.slot);
    for (float& v : r.at) {
        c(v);
    }
}

template <typename C>
void fields(C& c, unit_out_record& r)
{
    c(r.number);
}

template <typename C>
void fields(C& c, move_record& r)
{
    c(r.visit);
    c(r.count);
    c(r.ms);
    c.ok = c.ok && r.count <= MOVE_UNITS;
    for (uint32_t i = 0; c.ok && i < r.count; ++i) {
        move_entry& u = r.units[i];
        c(u.number);
        for (float& v : u.at) {
            c(v);
        }
        c(u.heading);
        c(u.facing);
        c(u.speed);
    }
}

template <typename C>
void fields(C& c, unit_record& r)
{
    c(r.number);
    c(r.hp);
    c(r.hp_max);
    c(r.mp);
    c(r.mp_max);
    c(r.mist);
    c(r.level);
    c(r.cover);
    c(r.affinity);
    c(r.timed);
    c(r.lasting);
    for (uint32_t i = 0; c.ok && i < STATUSES; ++i) {
        if ((r.timed >> i & 1) != 0) {
            c(r.left_ms[i]);
        }
    }
}

template <typename C>
void fields(C& c, party_record& r)
{
    for (uint16_t& v : r.layout) {
        c(v);
    }
    c(r.leader);
    for (uint16_t& v : r.roster) {
        c(v);
    }
}

template <typename C>
void fields(C& c, gear_record& r)
{
    c(r.member);
    for (uint16_t& v : r.worn) {
        c(v);
    }
    c.ok = c.ok && r.member < GEAR_MEMBERS;
}

template <typename C>
void fields(C& c, member_record& r)
{
    c(r.member);
    c(r.mp);
    c(r.hp);
    for (float& v : r.stats) {
        c(v);
    }
    c(r.exp);
    c(r.lp);
    for (uint8_t& v : r.licences) {
        c(v);
    }
    for (uint8_t& v : r.jobs) {
        c(v);
    }
    c(r.bars);
    c(r.level);
    c.ok = c.ok && r.member < GEAR_MEMBERS && r.level >= 1 && r.level <= LEVEL_MOST;
}

template <typename C>
void fields(C& c, licences_record& r)
{
    c(r.member);
    for (uint8_t& v : r.bought) {
        c(v);
    }
    c.ok = c.ok && r.member < GEAR_MEMBERS;
}

template <typename C>
void fields(C& c, sheet_record& r)
{
    c(r.member);
    c(r.page);
    c(r.is);
    c.ok = c.ok && r.member < GEAR_MEMBERS && r.page < SHEETS_EACH && r.is.slots <= SHEET_ROWS;
}

template <typename C>
void fields(C& c, look_record& r)
{
    c(r.number);
    c(r.effect);
    for (uint16_t& v : r.size) {
        c(v);
    }
    c(r.tint);
    c(r.colour);
    c(r.name);
    c.ok = c.ok && r.name[LOOK_TEXT - 1] == 0 && r.effect <= LOOK_EFFECTS;
}

template <typename C>
void fields(C& c, music_record& r)
{
    c(r.track);
    c.ok = c.ok && r.track >= NO_MUSIC && r.track <= MUSIC_LAST;
}

template <typename C>
void fields(C& c, rules_record& r)
{
    for (uint32_t& v : r.value) {
        c(v);
    }
}

template <typename C>
void fields(C& c, bag_record& r)
{
    c(r.gil);
    c(r.fresh);
    c(r.count);
    c.ok = c.ok && r.fresh <= 1 && r.count <= BAG_ENTRIES;
    for (uint32_t i = 0; c.ok && i < r.count; ++i) {
        c(r.changed[i].id);
        c(r.changed[i].amount);
        c.ok = c.ok && bag_place(r.changed[i].id) < BAG_PLACES;
    }
}

template <typename C>
void fields(C& c, line_record& r)
{
    c(r.id);
    c(r.quiet);
    c(r.who);
    c(r.a);
    c(r.b);
    for (int32_t& v : r.values) {
        c(v);
    }
    c.ok = c.ok && line_travels(r.id);
}

template <typename C>
void fields(C& c, chests_record& r)
{
    c(r.stand);
}

template <typename C>
void fields(C& c, marks_record& r)
{
    c(r.foes);
    c(r.words);
    c(r.procs);
    c.ok = c.ok && r.foes <= MARKS_FOES && r.words <= MARKS_WORDS && r.procs <= MARKS_PROCS;
    for (uint32_t i = 0; c.ok && i < r.foes; ++i) {
        mark_foe& f = r.foe[i];
        c(f.number);
        c(f.flags);
        c(f.broken_s);
        c(f.dent);
        c(f.tired);
        c(f.spotter);
        c(f.crown);
        c(f.chain);
        c(f.chain_s);
        c.ok = c.ok && f.spotter <= ILC_ACTIVE_SEATS_MAX && f.chain <= ILC_HUD_CHAIN_ARK_BLAST;
    }
    for (uint32_t i = 0; c.ok && i < r.words; ++i) {
        c(r.word[i].member);
        c(r.word[i].kind);
        c(r.word[i].value);
        c.ok = c.ok && r.word[i].member < GEAR_MEMBERS;
    }
    for (uint32_t i = 0; c.ok && i < r.procs; ++i) {
        c(r.proc[i].number);
        c(r.proc[i].tag);
        c(r.proc[i].age);
    }
}

template <typename C>
void fields(C& c, doors_record& r)
{
    c(r.parts);
    c(r.objects);
    c(r.fresh);
    c(r.count);
    c.ok = c.ok && r.fresh <= 1 && r.count <= DOOR_ENTRIES && r.parts <= DOOR_PARTS && r.objects <= DOOR_OBJECTS;
    for (uint32_t i = 0; c.ok && i < r.count; ++i) {
        door_entry& e = r.changed[i];
        c(e.id);
        c(e.flags);
        const uint32_t words = door_words(e.id);
        c.ok = c.ok && words != NO_DOOR;
        for (uint32_t k = 0; c.ok && k < words; ++k) {
            c(e.v[k]);
        }
        c.ok = c.ok && door_fits(e);
    }
}

template <typename C>
void fields(C& c, traps_record& r)
{
    c(r.stand);
}

template <typename C>
void fields(C& c, film_record& r)
{
    c(r.number);
    c(r.how);
    c.ok = c.ok && r.how <= FILM_CUT;
}

template <typename C>
void fields(C& c, check_record& r)
{
    c(r.units);
    c(r.sum);
}

template <typename C>
void fields(C& c, act_record& r)
{
    c(r.number);
    c(r.target);
    c(r.action);
    c(r.step);
    c(r.outcome);
    c(r.effect);
    c.ok = c.ok && r.effect <= EFFECT_LAST && r.step >= ACT_BEGINS && r.step <= ACT_STOPS && r.action <= skills::facts::ACTION_LAST;
}

template <typename C>
void fields(C& c, hit_record& r)
{
    c(r.target);
    c(r.caster);
    c(r.action);
    c(r.result);
    c(r.count);
    c.ok = c.ok && r.count <= HIT_NUMBERS && (r.result == NO_RESULT || (r.caster != 0 && r.result <= HIT_RESULT)) &&
           (r.action <= skills::facts::ACTION_LAST || (r.caster == 0 && r.action == ACTION_FALL));
    for (uint32_t i = 0; c.ok && i < r.count; ++i) {
        c(r.numbers[i].amount);
        c(r.numbers[i].how);
        c.ok = c.ok && r.numbers[i].how <= NUMBER_ALL;
    }
}

template <typename C>
void fields(C& c, seat_record& r)
{
    c(r.seat);
    c(r.member);
    c(r.gambits);
    c.ok = c.ok && r.seat < ILC_ACTIVE_SEATS_MAX && r.gambits <= 1;
}

template <typename C>
void fields(C& c, steer_record& r)
{
    c(r.visit);
    c(r.ms);
    for (float& v : r.at) {
        c(v);
    }
    c(r.heading);
    c(r.facing);
    c(r.speed);
}

template <typename C>
void fields(C& c, wish_record& r)
{
    c(r.visit);
    c(r.kind);
    c(r.what);
    c(r.target);
    c(r.reserve);
    c.ok = c.ok && r.kind >= WISH_CHARACTER && r.kind <= WISH_PARTY;
}

template <typename C>
void fields(C& c, still_record& r)
{
    c(r.why);
    c(r.pace);
    c.ok = c.ok && r.why <= STILL_TITLE && r.pace < PACE_MODES;
}

template <typename C>
void fields(C& c, leave_record& r)
{
    c(r.here);
    c(r.of);
    c(r.seconds);
    c.ok = c.ok && r.here <= r.of && r.of <= PLAYERS_MOST && r.seconds <= LEAVE_SECONDS;
}

template <typename C>
void fields(C& c, vote_record& r)
{
    c(r.pace);
    c(r.yes);
    c(r.needed);
    c.ok = c.ok && r.pace < PACE_MODES && r.yes <= PLAYERS_MOST && r.needed <= PLAYERS_MOST;
}

template <typename C>
void body(C& c, record& r)
{
    switch (r.kind) {
    case REC_AREA:
        return fields(c, r.area);
    case REC_UNIT_IN:
        return fields(c, r.unit_in);
    case REC_UNIT_OUT:
        return fields(c, r.unit_out);
    case REC_MOVE:
        return fields(c, r.move);
    case REC_UNIT:
        return fields(c, r.unit);
    case REC_PARTY:
        return fields(c, r.party);
    case REC_CHECK:
        return fields(c, r.check);
    case REC_ACT:
        return fields(c, r.act);
    case REC_SEAT:
        return fields(c, r.seat);
    case REC_STEER:
        return fields(c, r.steer);
    case REC_WISH:
        return fields(c, r.wish);
    case REC_REFUSED:
        return;
    case REC_HIT:
        return fields(c, r.hit);
    case REC_STILL:
        return fields(c, r.still);
    case REC_LEAVE:
        return fields(c, r.leave);
    case REC_VOTE:
        return fields(c, r.vote);
    case REC_LICENCES:
        return fields(c, r.licences);
    case REC_SHEET:
        return fields(c, r.sheet);
    case REC_LOOK:
        return fields(c, r.look);
    case REC_MUSIC:
        return fields(c, r.music);
    case REC_RULES:
        return fields(c, r.rules);
    case REC_GEAR:
        return fields(c, r.gear);
    case REC_MEMBER:
        return fields(c, r.member);
    case REC_BAG:
        return fields(c, r.bag);
    case REC_LINE:
        return fields(c, r.line);
    case REC_CHESTS:
        return fields(c, r.chests);
    case REC_MARKS:
        return fields(c, r.marks);
    case REC_DOORS:
        return fields(c, r.doors);
    case REC_TRAPS:
        return fields(c, r.traps);
    case REC_FILM:
        return fields(c, r.film);
    default:
        c.ok = false;
    }
}

template <typename T>
uint32_t mix(uint32_t sum, T value)
{
    for (uint32_t i = 0; i < sizeof(T); ++i) {
        sum = (sum ^ static_cast<uint8_t>(value >> (8 * i))) * 16777619u;
    }
    return sum;
}

constexpr uint32_t SUM_START = 2166136261u;   // NOTADDR: FNV-1a

}

uint32_t write_record(const record& r, uint8_t* out, uint32_t cap)
{
    if (cap < RECORD_HEAD) {
        return 0;
    }
    packer p = {out + RECORD_HEAD, out + cap, true};
    body(p, const_cast<record&>(r));   // a packer only reads
    if (!p.ok) {
        return 0;
    }
    const uint16_t len = static_cast<uint16_t>(p.at - out - RECORD_HEAD);
    out[0] = r.kind;
    memcpy(out + 1, &len, sizeof(len));
    return RECORD_HEAD + len;
}

uint32_t read_record(const uint8_t* bytes, uint32_t len, record* out)
{
    uint16_t size = 0;
    if (len < RECORD_HEAD) {
        return 0;
    }
    memcpy(&size, bytes + 1, sizeof(size));
    if (size > len - RECORD_HEAD) {
        return 0;
    }
    memset(static_cast<void*>(out), 0, sizeof(*out));
    out->kind = static_cast<record_kind>(bytes[0]);
    unpacker u = {bytes + RECORD_HEAD, bytes + RECORD_HEAD + size, true};
    body(u, *out);
    return u.ok && u.at == u.end ? RECORD_HEAD + size : 0;
}

bool pack_party(const uint16_t* members, wish_record* out)
{
    uint64_t bits = 0;
    for (uint32_t i = 0; i < PARTY_LAYOUT; ++i) {
        if (members[i] >= PARTY_NOBODY && members[i] != NO_MEMBER) {
            return false;
        }
        bits |= uint64_t{members[i] == NO_MEMBER ? PARTY_NOBODY : members[i]} << (i * PARTY_BITS);
    }
    out->kind = WISH_PARTY;
    out->what = static_cast<uint16_t>(bits);
    out->target = static_cast<uint32_t>(bits >> 16);
    return true;
}

void unpack_party(const wish_record& w, uint16_t* members)
{
    const uint64_t bits = w.what | uint64_t{w.target} << 16;
    for (uint32_t i = 0; i < PARTY_LAYOUT; ++i) {
        const uint16_t m = static_cast<uint16_t>(bits >> (i * PARTY_BITS)) & PARTY_NOBODY;
        members[i] = m == PARTY_NOBODY ? NO_MEMBER : m;
    }
}

bool line_travels(uint32_t id)
{
    return id <= lf::MSG_TRAP_LAST || (id >= lf::MSG_OBTAIN_FIRST && id <= lf::MSG_OBTAIN_GIL) || (id >= lf::MSG_STOLE_FIRST && id <= lf::MSG_POACH_FAILED) ||
           (id >= lf::MSG_CALLS_HELP && id <= lf::MSG_FIELD_LAST) || (id >= lf::MSG_ADDED_FIRST && id <= lf::MSG_ADDED_LAST);
}

uint32_t sum_of(const unit_record& u)
{
    uint32_t sum = mix(mix(mix(SUM_START, u.number), u.hp), u.hp_max);
    sum = mix(mix(mix(sum, static_cast<uint16_t>(u.mp)), static_cast<uint16_t>(u.mp_max)), static_cast<uint16_t>(u.mist));
    return mix(mix(mix(mix(mix(sum, u.level), u.cover), u.affinity), u.timed), u.lasting);
}

uint32_t sum_of(const party_record& p)
{
    uint32_t sum = SUM_START;
    for (const uint16_t member : p.layout) {
        sum = mix(sum, member);
    }
    for (const uint16_t member : p.roster) {
        sum = mix(sum, member);
    }
    return mix(sum, p.leader);
}

}
