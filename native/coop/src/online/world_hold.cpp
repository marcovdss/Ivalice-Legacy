// See world_hold.h.
#include "online/world_hold.h"

#include "online/foe_facts.h"
#include "online/hold_facts.h"
#include "patch/call_island.h"
#include "patch/patch_engine.h"

namespace ilc::online {
namespace {

using patch::ctx;
namespace hf = hold_facts;

constexpr bool same_id(const char* a, const char* b)
{
    while (*a != '\0' && *a == *b) {
        ++a;
        ++b;
    }
    return *a == *b;
}

constexpr uint32_t find_row(const char* id)
{
    uint32_t r = 0;
    while (r < patch::SITE_COUNT && !same_id(patch::SITES[r].id, id)) {
        ++r;
    }
    return r;
}

volatile uintptr_t g_base = hf::IMAGE_VA;
volatile uint32_t g_held = 0;
order_taker g_taker = nullptr;
contact_fn g_heard = nullptr;
press_taker g_pressed = nullptr;
foe_watcher g_foes = nullptr;
chest_taker g_chests = nullptr;
volatile uint32_t g_scene_runs = 0;
volatile uint32_t g_exits = 0;
volatile uint32_t g_game_overs = 0;

uintptr_t at(uintptr_t va)
{
    return __atomic_load_n(&g_base, __ATOMIC_ACQUIRE) + (va - hf::IMAGE_VA);
}

bool held()
{
    return __atomic_load_n(&g_held, __ATOMIC_ACQUIRE) != 0;
}

// Held: the function returns `Value` at once.
template <uint32_t Value>
int32_t answer(ctx* c, uint32_t)
{
    if (!held()) {
        return patch::RUN_ORIGINAL;
    }
    c->rax = Value;
    c->resume = at(hf::RETURN);
    return patch::RESUME;
}

// Held: the call at `Call` does not happen and gives 0.
template <uintptr_t Call>
int32_t leave_out(ctx* c, uint32_t)
{
    if (!held()) {
        return patch::RUN_ORIGINAL;
    }
    c->rax = 0;
    c->resume = at(Call + hf::CALL_BYTES);
    return patch::RESUME;
}

// rdi and rdx = the target, rbx = the caster. The hit itself is the host's.
int32_t no_hit(ctx* c, uint32_t epoch)
{
    const contact_fn heard = g_heard;
    if (held() && heard != nullptr) {
        heard(static_cast<uintptr_t>(c->rbx), static_cast<uintptr_t>(c->rdx));
    }
    return leave_out<hf::HIT_TEST_CALL>(c, epoch);
}

// The motion reads the outcomes, so none of an earlier action may stay behind.
int32_t no_roll(ctx* c, uint32_t epoch)
{
    if (held() && c->r8 != 0) {
        const int32_t count = *reinterpret_cast<const volatile int32_t*>(c->r8 + hf::TARGET_COUNT);
        for (int32_t i = 0; i < count && i < static_cast<int32_t>(hf::TARGETS_MAX); ++i) {
            *reinterpret_cast<volatile uint32_t*>(c->r8 + hf::TARGET_OUTCOME + static_cast<uint32_t>(i) * hf::TARGET_BYTES) = hf::OUTCOME_HIT;
        }
    }
    return answer<0>(c, epoch);
}

// A menu's order goes to the host. Below 0 the menus take it for refused.
int32_t no_order(ctx* c, uint32_t)
{
    if (!held()) {
        return patch::RUN_ORIGINAL;
    }
    const order_taker take = g_taker;
    const bool taken = take != nullptr && take(static_cast<uint32_t>(c->rcx), static_cast<uint32_t>(c->rdx), static_cast<uint8_t>(c->r8), static_cast<uint16_t>(c->r9));
    c->rax = taken ? 0 : hf::NOT_TAKEN;
    c->resume = at(hf::RETURN);
    return patch::RESUME;
}

// What the player would talk to or open. The host's game does it.
int32_t no_press(ctx* c, uint32_t epoch)
{
    if (held()) {
        const int32_t found = *reinterpret_cast<const volatile int32_t*>(at(hf::FOUND_REGISTRY));
        const uint32_t ready = *reinterpret_cast<const volatile uint32_t*>(at(hf::PRESSED));
        const press_taker take = g_pressed;
        if (found >= 0 && (ready & hf::PRESSED_ALL) == hf::PRESSED_ALL) {
            *reinterpret_cast<volatile uint8_t*>(at(hf::PRESSED)) = 0;
            if (take != nullptr) {
                take();
            }
        }
    }
    return answer<0>(c, epoch);
}

// rcx = the unit's script.
int32_t no_far_away(ctx* c, uint32_t epoch)
{
    const foe_watcher watch = g_foes;
    if (held() && watch != nullptr) {
        watch(static_cast<uintptr_t>(c->rcx));
    }
    return leave_out<hf::FAR_AWAY_CALL>(c, epoch);
}

// The old entry function must end as in the original, or it starts again after the script that called.
int32_t no_entry(ctx* c, uint32_t)
{
    namespace ff = foe_facts;
    const uintptr_t thread = static_cast<uintptr_t>(c->rcx);
    if (!held() || __atomic_load_n(&g_scene_runs, __ATOMIC_ACQUIRE) != 0 || thread == 0) {
        return patch::RUN_ORIGINAL;
    }
    const uintptr_t actor = *reinterpret_cast<const volatile uintptr_t*>(thread + ff::THREAD_ACTOR);
    if (actor == 0 || *reinterpret_cast<const volatile uintptr_t*>(actor + ff::ACTOR_SLOTS) == 0) {
        return patch::RUN_ORIGINAL;
    }
    const auto cancel = reinterpret_cast<void (*)(uintptr_t, int32_t, int32_t)>(at(ff::CANCEL));
    cancel(thread, 1, ff::THIS_LEVEL);
    cancel(thread, 0, ff::THIS_LEVEL);
    c->resume = at(hf::RETURN);
    return patch::RESUME;
}

int32_t no_chest_roll(ctx* c, uint32_t)
{
    const chest_taker take = g_chests;
    const chest_answer told = held() && take != nullptr ? take(static_cast<uintptr_t>(c->rcx), static_cast<uintptr_t>(c->rbp)) : CHEST_OWN_ROLL;
    if (told == CHEST_OWN_ROLL) {
        return patch::RUN_ORIGINAL;
    }
    c->rax = told;
    c->resume = at(hf::CHEST_CALL + hf::CALL_BYTES);
    return patch::RESUME;
}

int32_t no_leader_event(ctx* c, uint32_t epoch)
{
    if (held()) {
        const bool filled = *reinterpret_cast<const volatile uintptr_t*>(c->rsp) == at(hf::EVENT_FILLED);
        const uintptr_t back = filled ? *reinterpret_cast<const volatile uintptr_t*>(c->rsp + hf::EVENT_FRAME) : 0;
        for (const uintptr_t from : hf::LEADER_EVENTS) {
            if (back == at(from)) {
                return answer<0>(c, epoch);
            }
        }
    }
    return patch::RUN_ORIGINAL;
}

int32_t no_area_change(ctx* c, uint32_t epoch)
{
    const uint32_t location = static_cast<uint32_t>(c->rcx);
    const bool goes = location == 0 || location == hf::TITLE || exits_are_free();
    return goes ? static_cast<int32_t>(patch::RUN_ORIGINAL) : answer<1>(c, epoch);
}

// Nothing is set yet at this point: no flag, no pause, no menu request.
template <bool AnyScreen>
int32_t no_game_over(ctx* c, uint32_t epoch)
{
    if (!held() || (!AnyScreen && static_cast<uint32_t>(c->rcx) != hf::GAME_OVER)) {
        return patch::RUN_ORIGINAL;
    }
    __atomic_add_fetch(&g_game_overs, 1u, __ATOMIC_RELAXED);
    return answer<0>(c, epoch);
}

struct hold_row {
    uint32_t row;
    uintptr_t va;
    bool call;
    patch::handler_fn handler;
};
constexpr hold_row ROWS[] = {
    {find_row("WH-01"), hf::DECIDE, false, answer<0>},
    {find_row("WH-02"), hf::NO_EFFECT, false, answer<1>},
    {find_row("WH-03"), hf::PAY, false, answer<0>},
    {find_row("WH-04"), hf::EXIT_TEST, false, answer<0>},
    {find_row("WH-05"), hf::ROLL, false, no_roll},
    {find_row("WH-06"), hf::HIT_TEST_CALL, true, no_hit},
    {find_row("WH-07"), hf::ITEM_CALL, true, leave_out<hf::ITEM_CALL>},
    {find_row("WH-08"), hf::ADMIT_ORDER_CALL, true, leave_out<hf::ADMIT_ORDER_CALL>},
    {find_row("WH-09"), hf::ADMIT_TICK_CALL, true, leave_out<hf::ADMIT_TICK_CALL>},
    {find_row("WH-10"), hf::REWARD_CALL, true, leave_out<hf::REWARD_CALL>},
    {find_row("WH-11"), hf::FAR_AWAY_CALL, true, no_far_away},
    {find_row("WH-12"), hf::ORDER, false, no_order},
    {find_row("WH-13"), hf::PRESS, false, no_press},
    {find_row("WH-14"), hf::EVENT, false, no_leader_event},
    {find_row("WH-15"), hf::AREA_CHANGE, false, no_area_change},
};

// Not in ROWS: without these a friend still gets in, with foes, chests or a Game Over of their own.
constexpr hold_row ENTRY = {find_row("WH-16"), hf::ENTER, false, no_entry};
constexpr hold_row CHEST = {find_row("WH-17"), hf::CHEST_CALL, true, no_chest_roll};
constexpr hold_row SCREEN = {find_row("WH-18"), hf::SYSTEM_SCREEN, false, no_game_over<false>};
constexpr hold_row BEHIND_MENU = {find_row("WH-19"), hf::GAME_OVER_BEHIND_MENU, false, no_game_over<true>};
constexpr const hold_row* ALONE[] = {&ENTRY, &CHEST, &SCREEN, &BEHIND_MENU};

constexpr bool fits(const hold_row& r)
{
    return !(r.row >= patch::SITE_COUNT || patch::SITES[r.row].policy != ILC_SITE_POLICY_PATCH ||
            patch::SITES[r.row].subsystem != ILC_SITE_SUBSYS_CORE || (patch::SITES[r.row].flags & ILC_SITE_FLAG_OPTIONAL) == 0 ||
            patch::SITES[r.row].rva != r.va - hf::IMAGE_VA || patch::island::is_call_row(r.row) != r.call);
}

constexpr bool all_fit()
{
    for (const hold_row& r : ROWS) {
        if (!fits(r)) {
            return false;
        }
    }
    for (const hold_row* r : ALONE) {
        if (!fits(*r)) {
            return false;
        }
    }
    return true;
}
static_assert(all_fit(), "WH-01 to WH-05, WH-12 to WH-16, WH-18 and WH-19 are optional CORE MinHook rows, the others optional CORE call rows");

void prepare(const hold_row& r)
{
    patch::set_site_armed(r.row, false);
    patch::set_pinned(r.row, true);
    patch::set_handler(r.row, r.handler);
}

bool all_open()
{
    for (const hold_row& r : ROWS) {
        if (!patch::row_open(r.row)) {
            return false;
        }
    }
    return true;
}

}

void world_hold_orders(order_taker take) { g_taker = take; }

void world_hold_contacts(contact_fn heard) { g_heard = heard; }

void world_hold_presses(press_taker take) { g_pressed = take; }

void world_hold_foes(foe_watcher watch) { g_foes = watch; }

void world_hold_chests(chest_taker take) { g_chests = take; }

void world_hold_attach(uintptr_t image_base)
{
    __atomic_store_n(&g_base, image_base, __ATOMIC_RELEASE);
    for (const hold_row& r : ROWS) {
        prepare(r);
    }
    for (const hold_row* r : ALONE) {
        prepare(*r);
    }
}

bool hold_world()
{
    if (*reinterpret_cast<const volatile uint8_t*>(at(hf::RETURN)) != hf::RETURN_BYTE) {
        return false;
    }
    __atomic_store_n(&g_held, 1u, __ATOMIC_RELEASE);
    for (const hold_row& r : ROWS) {
        patch::set_site_armed(r.row, true);
    }
    for (const hold_row* r : ALONE) {
        patch::set_site_armed(r->row, true);
    }
    if (!all_open()) {
        release_world();
        return false;
    }
    return true;
}

void release_world()
{
    for (const hold_row& r : ROWS) {
        patch::set_site_armed(r.row, false);
    }
    for (const hold_row* r : ALONE) {
        patch::set_site_armed(r->row, false);
    }
    exits_free(false);
    __atomic_store_n(&g_held, 0u, __ATOMIC_RELEASE);
}

bool world_held()
{
    return held() && all_open();
}

bool foes_held()
{
    return held() && patch::row_open(ENTRY.row);
}

void foes_free(bool scene)
{
    __atomic_store_n(&g_scene_runs, scene ? 1u : 0u, __ATOMIC_RELEASE);
}

void exits_free(bool on)
{
    __atomic_store_n(&g_exits, on ? 1u : 0u, __ATOMIC_RELEASE);
}

uint32_t game_overs_held() { return __atomic_load_n(&g_game_overs, __ATOMIC_RELAXED); }

bool exits_are_free() { return __atomic_load_n(&g_exits, __ATOMIC_ACQUIRE) != 0; }

}
