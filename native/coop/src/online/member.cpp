// See member.h.
#include "online/member.h"

#include <string.h>

#include "menu/menu_facts.h"
#include "online/friends.h"
#include "online/watch.h"
#include "runtime/log.h"
#include "runtime/probe.h"
#include "session/game_facts.h"

namespace ilc::online {
namespace {

namespace gf = session::facts;

constexpr uint32_t REC_KIND = 0x05;        // u8, 0 = a member of the party
constexpr uint32_t REC_BASE_HP = 0x08;     // s32
constexpr uint32_t REC_BASE_MP = 0x0C;     // s16
constexpr uint32_t REC_BASE_STATS = 0x10;  // float[4]
constexpr uint32_t REC_BARS = 0x20;        // u8
constexpr uint32_t REC_EXP = 0x18C;        // s32, LP, the licences, the level and three bytes for the jobs follow

constexpr uintptr_t LEVEL_UP = 0x30C650;      // VA
constexpr uintptr_t COUNT_AGAIN = 0x30FED0;   // VA
constexpr uintptr_t LICENCE_STATE = 0x323D10;   // VA
constexpr uintptr_t BUY_LICENCE = 0x3235C0;     // VA
constexpr uintptr_t RESOURCES = 0x1F83530;      // VA: what the offsets in a table count from
constexpr uint32_t TABLE_COUNT = 4;             // u32
constexpr uint32_t TABLE_STRIDE = 8;            // u16
constexpr uint32_t TABLE_ROWS = 0x0C;           // u32
constexpr uint32_t NODE_COST = 4;               // u8
constexpr uint32_t REC_LP = 0x190;              // s32
constexpr uint8_t CAN_BUY = 0;
constexpr uint8_t OWNED = 1;

#pragma pack(push, 1)
struct tail {
    int32_t exp;
    int32_t lp;
    uint8_t licences[LICENCE_BYTES];
    uint8_t level;
    uint8_t jobs[MEMBER_JOBS];
};
#pragma pack(pop)
static_assert(sizeof(tail) == 0x3A);
constexpr uint8_t JOBS = 12;       // NOTADDR
constexpr uint8_t NO_JOB = 0xFF;   // NOTADDR

uint32_t g_done[GEAR_MEMBERS];   // the host's last word that is in this game
uint16_t g_look = 0;             // whose licences are compared again
uint8_t g_asked[GEAR_MEMBERS][LICENCE_BYTES];   // since the host's last word

struct waiting {
    bool open;
    uint8_t seat;
    uint8_t bought[LICENCE_BYTES];
};
waiting g_wishes[GEAR_MEMBERS];
bool g_any_wish = false;

template <typename T>
void put(uintptr_t at, const T& value)
{
    store_game(reinterpret_cast<void*>(at), &value, sizeof(value));
}

bool same(const member_record& a, const member_record& b)
{
    return memcmp(&a, &b, sizeof(a)) == 0;
}

bool licences_differ(const member_record& a, const member_record& b)
{
    return a.lp != b.lp || memcmp(a.licences, b.licences, sizeof(a.licences)) != 0;
}

// True when this game has one the host does not.
bool bought_here(const member_record& here, const member_record& host, licences_record* out)
{
    bool any = false;
    *out = {};
    out->member = here.member;
    for (uint32_t i = 0; i < LICENCE_BYTES; ++i) {
        out->bought[i] = static_cast<uint8_t>(here.licences[i] & ~host.licences[i]);
        any = any || out->bought[i] != 0;
    }
    return any;
}

bool licence_cost(session::game_reader& r, uint32_t licence, uint8_t* cost)
{
    uintptr_t table = 0;
    uintptr_t base = 0;
    uint32_t count = 0;
    uint32_t rows = 0;
    uint16_t stride = 0;
    return r.ptr(r.global(menu::facts::LICENCE_TABLE_PTR), &table) && table != 0 && r.u32(table + TABLE_COUNT, &count) && licence < count &&
           r.u16(table + TABLE_STRIDE, &stride) && r.u32(table + TABLE_ROWS, &rows) && r.ptr(r.global(RESOURCES), &base) &&
           r.u8(base + rows + uintptr_t{stride} * licence + NODE_COST, cost);
}

// The board was this friend's to read; whether it can be paid is asked here.
bool buy(session::game_reader& r, const licence_calls& c, uint16_t member, uintptr_t at, uint16_t licence)
{
    const uint8_t state = c.state(at, licence, 0);
    uint32_t lp = 0;
    uint8_t cost = 0;
    if (state == OWNED) {
        return true;
    }
    if (state != CAN_BUY || !licence_cost(r, licence, &cost) || !r.u32(at + REC_LP, &lp) || static_cast<int32_t>(lp) < cost) {
        return false;
    }
    c.buy(static_cast<uint8_t>(member), licence, 1);
    log::line l;
    l.s("online: a friend bought licence ").u(licence).s(" for member ").u(member);
    log::post(log::INFO, l);
    return true;
}

// EXP and LP change nothing else.
bool counts_the_same(member_record a, const member_record& b)
{
    a.exp = b.exp;
    a.lp = b.lp;
    return same(a, b);
}

// The game reads tables by the job number without a check: an unknown one leaves the job that is here.
void take_over(uintptr_t at, const member_record& here, const member_record& m)
{
    tail t = {m.exp, m.lp, {}, m.level, {}};
    memcpy(t.licences, m.licences, sizeof(t.licences));
    for (uint32_t i = 0; i < MEMBER_JOBS; ++i) {
        t.jobs[i] = m.jobs[i] < JOBS || m.jobs[i] == NO_JOB ? m.jobs[i] : here.jobs[i];
    }
    put(at + REC_BASE_HP, m.hp);
    put(at + REC_BASE_MP, m.mp);
    put(at + REC_BASE_STATS, m.stats);
    put(at + REC_BARS, m.bars);
    put(at + REC_EXP, t);
}

}

member_calls member_calls_at(uintptr_t image)
{
    const uintptr_t slide = image - gf::IMAGE_VA;
    return {reinterpret_cast<decltype(member_calls::level_up)>(LEVEL_UP + slide),
            reinterpret_cast<decltype(member_calls::count_again)>(COUNT_AGAIN + slide)};
}

licence_calls licence_calls_at(uintptr_t image)
{
    const uintptr_t slide = image - gf::IMAGE_VA;
    return {reinterpret_cast<decltype(licence_calls::state)>(LICENCE_STATE + slide), reinterpret_cast<decltype(licence_calls::buy)>(BUY_LICENCE + slide)};
}

void licences_clear()
{
    memset(static_cast<void*>(g_wishes), 0, sizeof(g_wishes));
    g_any_wish = false;
}

void licences_wished(uint8_t seat, const licences_record& wish)
{
    waiting& w = g_wishes[wish.member];
    w.open = true;
    w.seat = seat;
    for (uint32_t i = 0; i < LICENCE_BYTES; ++i) {
        w.bought[i] |= wish.bought[i];
    }
    g_any_wish = true;
}

void licences_grant(session::game_reader& r, const licence_calls& c)
{
    for (uint16_t m = 0; g_any_wish && m < GEAR_MEMBERS; ++m) {
        if (!g_wishes[m].open) {
            continue;
        }
        const waiting w = g_wishes[m];
        g_wishes[m] = {};
        const uintptr_t at = menu::facts::licence_member(m) ? member_record_at(r, m) : 0;
        bool all = at != 0;
        for (uint16_t i = 0; at != 0 && i < 8 * LICENCE_BYTES; ++i) {
            if ((w.bought[i / 8] >> (i % 8) & 1) != 0) {
                all = buy(r, c, m, at, i) && all;
            }
        }
        if (!all) {
            refuse_wish(w.seat);
        }
        watch_member_again(m);
    }
    g_any_wish = false;
}

uintptr_t member_record_at(session::game_reader& r, uint16_t member)
{
    uintptr_t battle = 0;
    uint8_t kind = 0;
    if (member >= GEAR_MEMBERS || !r.ptr(r.global(gf::BATTLE_STATE_PTR), &battle) || battle == 0) {
        return 0;
    }
    const uintptr_t at = battle + gf::MEMBER_RECORDS + uintptr_t{member} * gf::MEMBER_RECORD_SIZE;
    return r.u8(at + REC_KIND, &kind) && kind == 0 ? at : 0;
}

bool member_here(session::game_reader& r, uint16_t member, member_record* out)
{
    const uintptr_t at = member_record_at(r, member);
    tail t;
    memset(static_cast<void*>(out), 0, sizeof(*out));
    if (at == 0 || !r.read(at + REC_BASE_HP, &out->hp, sizeof(out->hp)) || !r.read(at + REC_BASE_MP, &out->mp, sizeof(out->mp)) ||
        !r.read(at + REC_BASE_STATS, out->stats, sizeof(out->stats)) || !r.u8(at + REC_BARS, &out->bars) || !r.read(at + REC_EXP, &t, sizeof(t))) {
        return false;
    }
    out->member = member;
    out->exp = t.exp;
    out->lp = t.lp;
    out->level = t.level;
    memcpy(out->licences, t.licences, sizeof(t.licences));
    memcpy(out->jobs, t.jobs, sizeof(t.jobs));
    return true;
}

void member_skip()
{
    memset(g_done, 0, sizeof(g_done));
}

void member_follow(session::game_reader& r, const scene& s, const member_calls& c, tell_member_fn tell, void* self)
{
    g_look = static_cast<uint16_t>((g_look + 1) % GEAR_MEMBERS);
    for (uint16_t m = 0; m < GEAR_MEMBERS && s.still == STILL_NO; ++m) {
        const scene_member& host = s.members[m];
        member_record here;
        const bool known = host.told == g_done[m];
        if (host.told == 0 || (known && m != g_look && !menu::facts::licence_member(m)) || !member_here(r, m, &here) || (known && !licences_differ(here, host.is))) {
            continue;
        }
        licences_record bought;
        if (known && bought_here(here, host.is, &bought)) {
            if (memcmp(g_asked[m], bought.bought, sizeof(bought.bought)) != 0) {
                memcpy(g_asked[m], bought.bought, sizeof(bought.bought));
                record out = {};
                out.kind = REC_LICENCES;
                out.licences = bought;
                tell(self, out);
            }
            continue;
        }
        g_done[m] = host.told;
        memset(g_asked[m], 0, sizeof(g_asked[m]));
        if (same(here, host.is)) {
            continue;
        }
        const uintptr_t at = member_record_at(r, m);
        if (host.is.level > here.level) {
            c.level_up(at, host.is.level, 0);
        }
        take_over(at, here, host.is);
        if (!counts_the_same(here, host.is)) {
            c.count_again(at, 0);
        }
    }
}

}
