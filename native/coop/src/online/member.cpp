// See member.h.
#include "online/member.h"

#include <string.h>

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

template <typename T>
void put(uintptr_t at, const T& value)
{
    store_game(reinterpret_cast<void*>(at), &value, sizeof(value));
}

bool same(const member_record& a, const member_record& b)
{
    return memcmp(&a, &b, sizeof(a)) == 0;
}

// A licence bought here is the host's to give.
bool licences_differ(const member_record& a, const member_record& b)
{
    return a.lp != b.lp || memcmp(a.licences, b.licences, sizeof(a.licences)) != 0;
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

void member_follow(session::game_reader& r, const scene& s, const member_calls& c)
{
    g_look = static_cast<uint16_t>((g_look + 1) % GEAR_MEMBERS);
    for (uint16_t m = 0; m < GEAR_MEMBERS && s.still == STILL_NO; ++m) {
        const scene_member& host = s.members[m];
        member_record here;
        const bool known = host.told == g_done[m];
        if (host.told == 0 || (known && m != g_look) || !member_here(r, m, &here) || (known && !licences_differ(here, host.is))) {
            continue;
        }
        g_done[m] = host.told;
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
