// See show.h.
#include "online/show.h"

#include <string.h>

#include "hud/battle_log_facts.h"
#include "hud/snapshot_facts.h"
#include "menu/menu_facts.h"
#include "online/mirror.h"
#include "online/unit_facts.h"
#include "online/units_here.h"
#include "runtime/probe.h"
#include "session/game_facts.h"
#include "targets/targets_facts.h"

namespace ilc::online {
namespace {

namespace bf = hud::battle_log::facts;
namespace mf = menu::facts;
namespace tf = targets::facts;
using namespace unit_facts;
using session::game_reader;

constexpr uintptr_t EFFECT_OF = 0x30AD90;    // VA
constexpr uintptr_t EFFECT = 0x2EACD0;       // VA
constexpr uintptr_t WORD = 0x328480;         // VA
constexpr uintptr_t FLINCH = 0x312170;       // VA
constexpr uintptr_t GEAR = 0x329F70;         // VA
constexpr uintptr_t STROKES = 0x28E920;      // VA

// The switch of 0x307601.
enum outcome : uint8_t {
    LANDS = 0, NOTHING = 1, MISSES = 2, PARRIED = 3, MISSES_TOO = 4, PARRIED_TOO = 5, NO_USE = 6, BLOCKED = 7, BLOCKED_TOO = 9, MISSES_MAGICK = 10,
};
enum word : uint32_t { WORD_MISS = 0, WORD_NO_USE = 1, WORD_CRITICAL = 2, WORD_NOTHING = 4, WORD_BLOCK = 5 };
constexpr uint32_t EFFECT_DODGE = 0x80;
constexpr uint32_t EFFECT_PARRY = 0x81;
constexpr uint32_t EFFECT_BLOCK = 0x82;
constexpr uint32_t EFFECT_CRITICAL = 0x86;
constexpr uint16_t CRITICAL = 0x800;         // NOTADDR
constexpr uint32_t GEAR_SHIELD = 4;
constexpr uint32_t GEAR_BITS = 0x78;         // NOTADDR
constexpr uint32_t ROW_FLAGS = 0x0C;
constexpr uint32_t ROW_NO_GEAR = 13;         // bit of ROW_FLAGS
constexpr uint32_t ACTOR_STROKES = 0x6B8;    // u8: attacks of this action that landed. The game clears it as an action starts.
constexpr uint32_t BLOWS = 64;

struct waiting {
    hit_record hit;
    uint64_t since;
};

struct blow {
    uintptr_t caster;       // 0 free
    uintptr_t target;
    uint64_t at;
};

waiting g_waiting[HITS_KEPT];
uint32_t g_count = 0;
uint32_t g_heard = 0;       // scene::hit_count up to which hits were taken
blow g_blows[BLOWS];        // oldest first
uint32_t g_blow_count = 0;

template <typename T>
void put(uintptr_t at, T value)
{
    store_game(reinterpret_cast<void*>(at), &value, sizeof(value));
}

void forget_blow(uint32_t i)
{
    --g_blow_count;
    memmove(&g_blows[i], &g_blows[i + 1], (g_blow_count - i) * sizeof(blow));
}

bool landed(uintptr_t caster, uintptr_t target)
{
    for (uint32_t i = 0; i < g_blow_count; ++i) {
        if (g_blows[i].caster == caster && g_blows[i].target == target) {
            forget_blow(i);
            return true;
        }
    }
    return false;
}

uint32_t row_flags(game_reader& r, uint16_t action)
{
    uintptr_t table = 0;
    uint32_t count = 0;
    uint32_t rows = 0;
    uint16_t stride = 0;
    uint32_t flags = 0;
    if (r.ptr(r.global(mf::ACTION_TABLE_PTR), &table) && table != 0 && r.u32(table + mf::TABLE_COUNT, &count) && action < count &&
        r.u16(table + mf::TABLE_STRIDE, &stride) && r.u32(table + mf::TABLE_ROWS, &rows) && rows != 0) {
        r.u32(uintptr_t{rows} + uintptr_t{action} * stride + ROW_FLAGS, &flags);
    }
    return flags;
}

struct pair {
    uintptr_t caster;
    uintptr_t target;
    uint32_t caster_handle;
    uint32_t target_handle;
};

// The bit for another stroke makes the game go on with a combo by itself.
void to_the_action(game_reader& r, const pair& p, const hit_record& h)
{
    action_here now = {};
    uint32_t old = 0;
    if (!read_action(r, p.caster, &now) || now.action != h.action || now.phase < PHASE_STRIKE) {
        return;
    }
    const uintptr_t at = outcome_of(r, p.caster, p.target);
    if (at != 0 && r.u32(at, &old)) {
        put(at, (old & ~uint32_t{HIT_RESULT}) | h.result);
    }
}

void result(game_reader& r, const pair& p, const hit_record& h, const show_calls& calls)
{
    int32_t effect = -1;
    uint32_t second = 0;
    uint16_t weapon = 0;
    uintptr_t battle = 0;
    uint8_t strokes = 0;
    switch (h.result & 0xFF) {
    case LANDS:
        effect = calls.effect_of(p.caster);
        if (effect >= 0) {
            calls.effect(p.caster_handle, 1, &p.target_handle, static_cast<uint32_t>(effect));
            if (h.action == bf::ACTION_ATTACK && r.u8(p.caster + ACTOR_STROKES, &strokes)) {
                put(p.caster + ACTOR_STROKES, ++strokes);
                if (strokes > 1) {
                    calls.strokes(p.caster_handle, strokes);
                }
            }
        }
        calls.flinch(p.caster, p.target, h.action);
        break;
    case NOTHING:
        calls.word(p.target, WORD_NOTHING);
        break;
    case MISSES:
    case MISSES_TOO:
        calls.word(p.target, WORD_MISS);
        second = r.ptr(p.target + tf::ACTOR_BATTLE, &battle) && r.u16(battle + bf::REC_WEAPON, &weapon) && weapon == bf::EQUIP_FIRST ? EFFECT_BLOCK : EFFECT_DODGE;
        break;
    case PARRIED:
    case PARRIED_TOO:
        calls.word(p.target, WORD_MISS);
        second = EFFECT_PARRY;
        break;
    case NO_USE:
        calls.word(p.target, WORD_NO_USE);
        break;
    case BLOCKED:
    case BLOCKED_TOO:
        calls.gear(p.target, GEAR_SHIELD, GEAR_BITS | (~row_flags(r, h.action) >> ROW_NO_GEAR & 1));
        calls.word(p.target, WORD_BLOCK);
        second = EFFECT_BLOCK;
        break;
    case MISSES_MAGICK:
        calls.word(p.target, WORD_MISS);
        break;
    default:
        break;
    }
    if (second != 0) {
        calls.effect(p.caster_handle, 1, &p.target_handle, second);
    }
    if ((h.result & CRITICAL) != 0) {
        calls.word(p.target, WORD_CRITICAL);
        if (effect >= 0) {
            calls.effect(p.caster_handle, 1, &p.target_handle, EFFECT_CRITICAL);
        }
    }
}

void show(game_reader& r, const pair& p, const hit_record& h, const show_calls& calls)
{
    if (p.target == 0) {
        return;
    }
    if (h.action == ACTION_FALL && h.count == 2) {
        calls.fall(p.target_handle, h.numbers[0].amount, h.numbers[1].amount);
        return;
    }
    if (h.result != NO_RESULT && p.caster != 0) {
        to_the_action(r, p, h);
        result(r, p, h, calls);
    }
    for (uint32_t i = 0; i < h.count; ++i) {
        const hit_number& n = h.numbers[i];
        const uintptr_t over = (n.how & NUMBER_OVER_CASTER) != 0 ? p.caster : p.target;
        if (over != 0) {
            calls.number(over, n.amount, (n.how & NUMBER_HEALS) != 0 ? 1 : 0, (n.how & NUMBER_MP) != 0 ? 1 : 0);
        }
    }
}

pair pair_of(const hit_record& h)
{
    pair p = {};
    p.target = mirror_actor(h.target, &p.target_handle);
    p.caster = mirror_actor(h.caster, &p.caster_handle);
    return p;
}

// The EXP comes after the number that brought it.
bool waits_for_its_hit(const hit_record& h, uint32_t kept)
{
    for (uint32_t i = 0; i < kept && h.action == ACTION_FALL; ++i) {
        if (g_waiting[i].hit.target == h.target) {
            return true;
        }
    }
    return false;
}

void take(const scene& s, uint64_t now)
{
    if (s.hit_count - g_heard > HITS_KEPT) {
        g_heard = s.hit_count - HITS_KEPT;
    }
    for (; g_heard != s.hit_count && g_count < HITS_KEPT; ++g_heard) {
        g_waiting[g_count++] = {s.hits[g_heard % HITS_KEPT], now};
    }
}

}

show_calls show_calls_at(uintptr_t image_base)
{
    const uintptr_t slide = image_base - session::facts::IMAGE_VA;
    show_calls c = {};
    c.effect_of = reinterpret_cast<decltype(c.effect_of)>(EFFECT_OF + slide);
    c.effect = reinterpret_cast<decltype(c.effect)>(EFFECT + slide);
    c.word = reinterpret_cast<decltype(c.word)>(WORD + slide);
    c.number = reinterpret_cast<decltype(c.number)>(bf::FN_NUMBER + slide);
    c.flinch = reinterpret_cast<decltype(c.flinch)>(FLINCH + slide);
    c.gear = reinterpret_cast<decltype(c.gear)>(GEAR + slide);
    c.strokes = reinterpret_cast<decltype(c.strokes)>(STROKES + slide);
    c.fall = reinterpret_cast<decltype(c.fall)>(bf::FN_KILL_POPUP + slide);
    return c;
}

void show_skip(const scene& s)
{
    g_count = 0;
    g_heard = s.hit_count;
    g_blow_count = 0;
}

bool show_waits_for(const scene& s, uint32_t target)
{
    for (uint32_t i = 0; i < g_count; ++i) {
        if (g_waiting[i].hit.target == target && g_waiting[i].hit.result != NO_RESULT) {
            return true;
        }
    }
    for (uint32_t n = s.hit_count - g_heard > HITS_KEPT ? s.hit_count - HITS_KEPT : g_heard; n != s.hit_count; ++n) {
        if (s.hits[n % HITS_KEPT].target == target && s.hits[n % HITS_KEPT].result != NO_RESULT) {
            return true;
        }
    }
    return false;
}

void show_blow(uintptr_t caster, uintptr_t target, uint64_t now)
{
    if (g_blow_count == BLOWS) {
        forget_blow(0);
    }
    g_blows[g_blow_count++] = {caster, target, now};
}

void show_step(game_reader& r, const scene& s, const show_calls& calls, uint64_t now)
{
    take(s, now);
    uint32_t kept = 0;
    for (uint32_t i = 0; i < g_count; ++i) {
        const waiting w = g_waiting[i];
        const pair p = pair_of(w.hit);
        const bool with_a_blow = w.hit.result != NO_RESULT && p.caster != 0 && p.target != 0;
        if ((with_a_blow && !landed(p.caster, p.target) && now - w.since < HIT_WAITS_MS) || waits_for_its_hit(w.hit, kept)) {
            g_waiting[kept++] = w;
        } else {
            show(r, p, w.hit, calls);
        }
    }
    g_count = kept;
    while (g_blow_count != 0 && now - g_blows[0].at >= BLOW_WAITS_MS) {
        forget_blow(0);
    }
}

}
