// See hits.h.
#include "online/hits.h"

#include <string.h>
#include <windows.h>

#include "hud/battle_log.h"

namespace ilc::online {
namespace {

namespace bl = hud::battle_log;

constexpr uint32_t KEPT = 128;

SRWLOCK g_lock = SRWLOCK_INIT;   // a Lua thread shows numbers too
hit_record g_hits[KEPT];
uint32_t g_count = 0;
hit_record g_open;
uint32_t g_open_serial = 0;      // 0 none
hit_record g_fall;               // told after the hit that did it, target 0 = none

void add(const hit_record& h)
{
    if (g_count < KEPT && (h.count != 0 || h.result != NO_RESULT)) {
        g_hits[g_count++] = h;
    }
}

void close_open()
{
    if (g_open_serial != 0) {
        add(g_open);
        g_open_serial = 0;
    }
    if (g_fall.target != 0) {
        add(g_fall);
        g_fall.target = 0;
    }
}

hit_record anew(uint32_t target, uint32_t caster, uint16_t action)
{
    hit_record h = {};
    h.target = target;
    h.caster = caster;
    h.action = action;
    h.result = NO_RESULT;
    return h;
}

void number(const bl::hook_payload& p)
{
    const bool inside = p.serial != 0 && p.serial == g_open_serial && (p.actor == g_open.target || p.actor == g_open.caster) && g_open.count < HIT_NUMBERS;
    hit_record alone = anew(p.actor, 0, 0);
    hit_record& h = inside ? g_open : alone;
    const bool over_caster = inside && p.actor != g_open.target;
    h.numbers[h.count++] = {p.value, static_cast<uint8_t>((p.value2 != 0 ? NUMBER_HEALS : 0) | (p.kind != 0 ? NUMBER_MP : 0) | (over_caster ? NUMBER_OVER_CASTER : 0))};
    if (!inside) {
        add(alone);
    }
}

void note(uint32_t msg, const bl::hook_payload& p, uint32_t slot)
{
    AcquireSRWLockExclusive(&g_lock);
    switch (msg) {
    case bl::EV_HIT_BEGIN:
        close_open();
        g_open = anew(p.target, p.actor, p.action);
        g_open_serial = p.serial;
        break;
    case bl::EV_HIT_OUTCOME:
        if (p.serial != 0 && p.serial == g_open_serial) {
            g_open.result = static_cast<uint16_t>(slot & HIT_RESULT);
        } else {
            hit_record h = anew(p.target, p.actor, p.action);
            h.result = static_cast<uint16_t>(slot & HIT_RESULT);
            add(h);
        }
        break;
    case bl::EV_HIT_NUMBER:
        number(p);
        break;
    case bl::EV_KILL: {
        hit_record h = anew(p.actor, 0, ACTION_FALL);
        h.count = 2;
        h.numbers[0].amount = p.value;
        h.numbers[1].amount = p.value2;
        if (g_open_serial != 0 && g_fall.target == 0) {
            g_fall = h;
        } else {
            add(h);
        }
        break;
    }
    case bl::EV_HIT_END:
        close_open();
        break;
    default:
        break;
    }
    ReleaseSRWLockExclusive(&g_lock);
}

}

void hits_listen(bool on)
{
    bl::set_hook_listener(on ? note : nullptr);
    if (!on) {
        AcquireSRWLockExclusive(&g_lock);
        g_count = 0;
        g_open_serial = 0;
        g_fall.target = 0;
        ReleaseSRWLockExclusive(&g_lock);
    }
}

void hits_take(hit_fn each, void* self)
{
    static hit_record taken[KEPT];
    AcquireSRWLockExclusive(&g_lock);
    const uint32_t n = g_count;
    memcpy(taken, g_hits, n * sizeof(hit_record));
    g_count = 0;
    ReleaseSRWLockExclusive(&g_lock);
    for (uint32_t i = 0; i < n; ++i) {
        each(self, taken[i]);
    }
}

}
