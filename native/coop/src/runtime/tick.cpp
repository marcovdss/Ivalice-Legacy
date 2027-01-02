#include "runtime/tick.h"

#include <string.h>
#include <x86intrin.h>

#include "bridge/bridge_internal.h"
#include "control/control.h"
#include "growth/growth.h"
#include "ilc/bridge_abi.h"
#include "hud/native.h"
#include "hud/rings.h"
#include "hud/target_circle.h"
#include "hud/target_info_native.h"
#include "input/input_service.h"
#include "online/online.h"
#include "overlay/hide.h"
#include "overlay/overlay.h"
#include "party/party.h"
#include "runtime/game_thread.h"
#include "title/title_screen.h"
#include "wait/wait.h"

namespace ilc::tick {
namespace {

constexpr bool same_id(const char* a, const char* b)
{
    while (*a != '\0' && *a == *b) {
        ++a;
        ++b;
    }
    return *a == *b;
}

constexpr int32_t find_row(const char* id)
{
    for (uint32_t row = 0; row < patch::SITE_COUNT; ++row) {
        if (same_id(patch::SITES[row].id, id)) {
            return static_cast<int32_t>(row);
        }
    }
    return -1;
}

constexpr int32_t UT01 = find_row("UT-01");
static_assert(UT01 >= 0 && patch::SITES[UT01].policy == ILC_SITE_POLICY_PATCH &&
                  patch::SITES[UT01].subsystem == ILC_SITE_SUBSYS_CORE && patch::SITES[UT01].kind == ILC_SITE_KIND_CALL,
              "UT-01 is the CORE call site the tick runs on");

// Only the tick, the background rows, job growth, class skills, the save lock, the online rows, the title menu and the picture may be CORE, or a
// dry-armed boot would run another subsystem's handler.
constexpr bool core_allowed(const char* id)
{
    return same_id(id, "UT-01") || same_id(id, "FP-01") || same_id(id, "FP-03") || same_id(id, "FP-04") ||
           same_id(id, "FP-05") ||
           same_id(id, "IN-06") || same_id(id, "GA-01") || same_id(id, "GA-02") ||
           same_id(id, "SK-01") || same_id(id, "SK-02") ||
           same_id(id, "SV-01") || same_id(id, "SV-02") || same_id(id, "SV-03") || same_id(id, "SV-04") ||
           (id[0] == 'W' && id[1] == 'H' && id[2] == '-') || same_id(id, "WS-01") || same_id(id, "WK-01") ||
           same_id(id, "TM-01") || same_id(id, "MP-01") || same_id(id, "SP-01") || same_id(id, "SP-02") || same_id(id, "PW-01") ||
           same_id(id, "PW-02") ||
           same_id(id, "PW-03") ||
           same_id(id, "PW-04") ||
           same_id(id, "PW-05") ||
           same_id(id, "PW-06") ||
           same_id(id, "PW-07") ||
           same_id(id, "PW-08") ||
           same_id(id, "MT-01") || same_id(id, "MT-02") || same_id(id, "LK-01");
}
constexpr uint32_t core_patch_rows()
{
    uint32_t n = 0;
    for (uint32_t row = 0; row < patch::SITE_COUNT; ++row) {
        if (patch::SITES[row].policy == ILC_SITE_POLICY_PATCH && patch::SITES[row].subsystem == ILC_SITE_SUBSYS_CORE) {
            n += core_allowed(patch::SITES[row].id) ? 1u : 1000u;
        }
    }
    return n;
}
static_assert(core_patch_rows() == 48, "the CORE PATCH rows are UT-01, the background rows, GA-01/02, SK-01/02, SV-01..04, WH-01..17, WS-01, WK-01, TM-01, MP-01, SP-01/02, the PW rows, MT-01/02, LK-01");

counters g_counters;
volatile uint32_t g_in_tick = 0;
uint32_t g_pending_mask = 0;   // game thread only
bool g_mask_pending = false;   // game thread only
ilc_settings g_applied_copy;   // game thread only
bool g_input_pending = false;  // not yet handed to the input service
bool g_live_wanted = false;    // generation >= 1 applied; LIVE once its mask is in
bool g_live_done = false;      // never undone

void bump(volatile uint64_t& counter)
{
    __atomic_add_fetch(&counter, 1, __ATOMIC_RELAXED);
}

// TSC ticks: no import, so the host tests' emulator can run it.
void note_cost(uint64_t started)
{
    const uint64_t spent = __rdtsc() - started;
    if (spent > g_counters.max_ticks) {
        g_counters.max_ticks = spent;  // single writer: the game thread
    }
    __atomic_store_n(&g_counters.spent_ticks, g_counters.spent_ticks + spent, __ATOMIC_RELAXED);
}

// Only after the first applied record's mask reached the gates, never on the boot mask or native defaults.
void go_live_if_due()
{
    if (g_live_done || !g_live_wanted || g_mask_pending) {
        return;
    }
    if (patch::current_mode() != patch::MODE_LIVE) {
        if (!patch::try_set_mode(patch::MODE_LIVE)) {
            bump(g_counters.live_deferred);
            return;
        }
        bump(g_counters.live_switches);
        g_counters.live_at_ms = patch::now_ms();
    }
    g_live_done = true;
    g_live_wanted = false;
}

}

int32_t ut01(patch::ctx* c, uint32_t epoch)
{
    (void)c;  // each job re-samples the liveness record itself
    if (__atomic_exchange_n(&g_in_tick, 1u, __ATOMIC_ACQ_REL) != 0) {
        bump(g_counters.reentered);
        return patch::RUN_ORIGINAL;
    }
    const uint64_t started = __rdtsc();
    bump(g_counters.ticks);
    g_counters.last_tick_ms = patch::now_ms();

    // Taken before the safe point so a newer record applied this frame replaces it.
    uint32_t restored = 0;
    if (control::take_reapply(&restored)) {
        g_pending_mask = control::mask_for_safe_point(restored);
        g_mask_pending = true;
    }
    uint32_t mask = 0;
    const uint32_t safe_point = bridge_safe_point(&mask, &g_applied_copy);
    if (safe_point == ILC_SAFE_POINT_APPLIED) {
        bump(g_counters.settings_applied);
        g_pending_mask = control::mask_for_safe_point(mask);  // kill switch and ordered isolation release
        g_mask_pending = true;
        g_input_pending = true;
        if (g_applied_copy.header.generation >= 1) {
            g_live_wanted = true;  // generation 0 is never applied here and never goes LIVE
        }
    } else if (safe_point == ILC_SAFE_POINT_BUSY) {
        bump(g_counters.safe_point_busy);
    }
    // A busy lock is retried next frame.
    if (g_input_pending && input::try_configure_from_settings(g_applied_copy)) {
        g_input_pending = false;
    }
    if (g_mask_pending) {
        // A deferred mask passes the switch again: nothing arms while co-op is off.
        g_pending_mask = control::mask_for_safe_point_retry(g_pending_mask);
        if (patch::try_apply_subsystems(g_pending_mask)) {
            g_mask_pending = false;
            bump(g_counters.mask_applied);
        } else {
            bump(g_counters.mask_deferred);
        }
    }
    go_live_if_due();

    if (patch::current_mode() == patch::MODE_LIVE) {
        // Wait first, so this frame's stock UI tick and the next field tick see its pause. Runs regardless of subsystem bits.
        wait::step(epoch);
        party::tick_before();  // changes made earlier in this frame
        __atomic_add_fetch(&g_counters.jobs_drained, gtq::drain(), __ATOMIC_RELAXED);
    } else {
        wait::step_dry();
        __atomic_add_fetch(&g_counters.jobs_flushed, gtq::flush(gtq::REJECT_DISARMED), __ATOMIC_RELAXED);
    }
    // Given back the frame they stop being wanted.
    hud::native::tick(patch::current_mode() == patch::MODE_LIVE);
    // Released the frame they stop being wanted.
    hud::rings::tick(patch::current_mode() == patch::MODE_LIVE);
    hud::target_circle::tick(patch::current_mode() == patch::MODE_LIVE, epoch);
    // Only hands back what TI-01 held, so it runs in any mode.
    hud::target_info::giveback::tick(patch::now_ms(), epoch);
    // HD-01 is silent while Target Info has faded the log out.
    if (patch::current_mode() == patch::MODE_LIVE) {
        overlay::note_ui_tick();
        overlay::note_picker_tick();   // the stock leader picker fades the log the same way
        overlay::note_wipe_tick();     // a party wipe tears the HUD window and the log down
    }
    overlay::hide::tick(patch::current_mode() == patch::MODE_LIVE);
    // A gameplay rule: any mode, any co-op state.
    growth::tick(epoch);
    online::step(online::UI_TICK);
    title::screen::step(patch::now_ms());
    const int32_t decision = party::after_wanted() ? patch::CALL_AROUND : patch::RUN_ORIGINAL;
    note_cost(started);
    __atomic_store_n(&g_in_tick, 0u, __ATOMIC_RELEASE);
    // The stock tick runs from our frame so the leader watcher can look again after it.
    return decision;
}

int32_t ut01_stale(patch::ctx* c, uint32_t epoch)
{
    (void)c;
    // Stale liveness: give back the Wait pause, party list, target circles and native TARGET INFO, and keep the line up.
    if (__atomic_exchange_n(&g_in_tick, 1u, __ATOMIC_ACQ_REL) != 0) {
        bump(g_counters.reentered);
        return patch::RUN_ORIGINAL;
    }
    bump(g_counters.stale_ticks);
    if (wait::release_if_owned()) {
        bump(g_counters.stale_releases);
    }
    hud::native::tick(false);
    overlay::hide::stale();   // nothing of ours is fed without a beat
    hud::target_circle::stale_tick();
    hud::target_info::giveback::tick(patch::now_ms(), epoch);
    online::step(online::UI_TICK);
    title::screen::step(patch::now_ms());
    __atomic_store_n(&g_in_tick, 0u, __ATOMIC_RELEASE);
    return patch::RUN_ORIGINAL;
}

bool attach()
{
    if (!patch::set_handler(static_cast<uint32_t>(UT01), ut01) ||
        !patch::set_stale_handler(static_cast<uint32_t>(UT01), ut01_stale) ||
        !patch::set_site_armed(static_cast<uint32_t>(UT01), true)) {
        return false;
    }
    bridge_attach_tick();
    return true;
}

int32_t test_run_stale(uint32_t epoch)
{
    patch::ctx c = {};
    c.index = static_cast<uint64_t>(UT01);
    return ut01_stale(&c, epoch);
}

int32_t ut01_row()
{
    return UT01;
}

const counters* stats()
{
    return &g_counters;
}

void test_reset()
{
    memset(&g_counters, 0, sizeof(g_counters));
    g_in_tick = 0;
    g_pending_mask = 0;
    g_mask_pending = false;
    g_input_pending = false;
    g_live_wanted = false;
    g_live_done = false;
}

}
