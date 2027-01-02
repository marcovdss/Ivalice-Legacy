#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <string.h>

#include "boot/boot.h"
#include "boot/settings_file.h"
#include "boot/together_detect.h"
#include "bridge/bridge_internal.h"
#include "ilc/bridge_abi.h"
#include "ilc/bridge_defaults.h"
#include "input/input_service.h"
#include "movement/movement.h"
#include "online/online.h"
#include "online/area_start.h"
#include "online/join_prompt.h"
#include "online/mod_check.h"
#include "online/password_file.h"
#include "online/save_lock.h"
#include "online/world_hold.h"
#include "online/puppets.h"
#include "online/vote.h"
#include "online/world_runs.h"
#include "online/page_world.h"
#include "online/talk_world.h"
#include "online/world_start.h"
#include "patch/patch_engine.h"
#include "runtime/diag.h"
#include "runtime/game_thread.h"
#include "runtime/log.h"
#include "runtime/options.h"
#include "runtime/probe.h"
#include "runtime/tick.h"
#include "camera/camera.h"
#include "control/control.h"
#include "firewall/firewall.h"
#include "focus/focus.h"
#include "hud/battle_hud.h"
#include "hud/battle_log.h"
#include "hud/canvas.h"
#include "hud/driver.h"
#include "hud/menus_draw.h"
#include "hud/native.h"
#include "hud/party_rows.h"
#include "hud/rings.h"
#include "hud/snapshot.h"
#include "hud/target_circle.h"
#include "hud/target_info.h"
#include "hud/world_marks.h"
#include "frontend/frontend.h"
#include "interaction/interaction.h"
#include "interaction/prompt.h"
#include "interaction/treasure_log.h"
#include "isolation/isolation.h"
#include "overlay/feed.h"
#include "overlay/diorama.h"
#include "overlay/map_build.h"
#include "overlay/backdrop.h"
#include "overlay/backdrop_pack.h"
#include "overlay/backdrop_scene.h"
#include "overlay/look.h"
#include "overlay/menu_aa.h"
#include "growth/growth.h"
#include "overlay/diorama_input.h"
#include "overlay/diorama_stage.h"
#include "overlay/hide.h"
#include "overlay/never_draw.h"
#include "overlay/icons.h"
#include "overlay/overlay.h"
#include "overlay/theme.h"
#include "overlay/states.h"
#include "menu/cost.h"
#include "towns/towns.h"
#include "party/party.h"
#include "session/session.h"
#include "skills/skills.h"
#include "skills/use_skill.h"
#include "submit/submit.h"
#include "title/title_link.h"
#include "title/title_screen.h"
#include "wait/wait.h"

namespace ilc::boot {
namespace {

constexpr DWORD INIT_THREAD_STACK = 256 * 1024;
constexpr uint32_t PATCH_BUSY_ATTEMPTS = 4;   // each probes 8 times
constexpr uint32_t PATCH_BUSY_WAIT_MS = 100;
constexpr uint32_t STEP_BEFORE_ARM = 0x80;
constexpr uint32_t EVENT_CAP = 32;
constexpr uint32_t DETAIL_INPUT_TIMEOUT = 0x100;
constexpr uint32_t SETTINGS_EVERY = 5;        // co-op beats between settings and live park checks
constexpr uint64_t REAP_AFTER_MS = 100;       // game thread silent this long: reap its queue
constexpr wchar_t GUARD_PREFIX[] = L"Local\\IvaliceLegacyCoop_";

// Written by the FF12Hinit, init, watcher and cleanup threads; read by bridge calls.
SRWLOCK g_status_lock = SRWLOCK_INIT;
status g_status = {ILC_STATE_INERT, ILC_REASON_NONE, 0, 0};

// Arming and cleanup exclude each other, so a late install can never re-arm a module that is shutting down.
SRWLOCK g_arm_lock = SRWLOCK_INIT;
volatile uint32_t g_stopping = 0;

volatile uint32_t g_init_once = 0;
volatile uint32_t g_cleanup_once = 0;
volatile uint32_t g_settled = 0;
volatile uint32_t g_input_started = 0;
HANDLE g_guard = nullptr;     // held for the life of the process
HANDLE g_thread = nullptr;
HANDLE g_stop = nullptr;
HANDLE g_settled_event = nullptr;
host g_host;
const host* volatile g_test_host = nullptr;
host g_test_host_copy;
step_hook_fn volatile g_step_hook = nullptr;

volatile uint32_t g_event_count = 0;
uint32_t g_events[EVENT_CAP];
volatile uint32_t g_init_tid = 0;
volatile uint32_t g_input_start_tid = 0;

void record(uint32_t ev)
{
    const uint32_t i = __atomic_fetch_add(&g_event_count, 1u, __ATOMIC_ACQ_REL);
    if (i < EVENT_CAP) {
        __atomic_store_n(&g_events[i], ev, __ATOMIC_RELEASE);
    }
}

void set_status(uint32_t state, uint32_t reason, uint32_t detail)
{
    AcquireSRWLockExclusive(&g_status_lock);
    g_status.state = state;
    g_status.reason = reason;
    g_status.detail = detail;
    ReleaseSRWLockExclusive(&g_status_lock);
}

void set_flags(uint32_t set, uint32_t clear = 0)
{
    AcquireSRWLockExclusive(&g_status_lock);
    g_status.flags = (g_status.flags & ~clear) | set;
    ReleaseSRWLockExclusive(&g_status_lock);
}

bool stopping()
{
    return __atomic_load_n(&g_stopping, __ATOMIC_ACQUIRE) != 0;
}

uint32_t flags_now()
{
    AcquireSRWLockShared(&g_status_lock);
    const uint32_t f = g_status.flags;
    ReleaseSRWLockShared(&g_status_lock);
    return f;
}

// After cleanup began, INERT / SHUT_DOWN or BOOT_ABORTED must not be overwritten.
void step(uint32_t s)
{
    if (stopping()) {
        return;
    }
    if (s >= ILC_BOOT_STEP_CHECKS && s <= ILC_BOOT_STEP_ARM) {
        set_status(ILC_STATE_STARTING, ILC_REASON_BOOTING, s);
    }
    step_hook_fn hook = g_step_hook;
    if (hook != nullptr) {
        hook(s);
    }
}

void init_steps();

#define ILC_NAME_CASE(prefix, name, value, doc) \
    case value:                                 \
        return #name;
const char* state_name(uint32_t v)
{
    switch (v) {
        ILC_STATES(ILC_NAME_CASE)
    default:
        return "?";
    }
}
const char* reason_name(uint32_t v)
{
    switch (v) {
        ILC_REASONS(ILC_NAME_CASE)
    default:
        return "?";
    }
}
const char* switch_name(uint32_t v)
{
    switch (v) {
        ILC_COOP_SWITCHES(ILC_NAME_CASE)
    default:
        return "?";
    }
}
#undef ILC_NAME_CASE

void subsystem_names(log::line& l, uint32_t mask)
{
#define ILC_SUBSYS_NAME(prefix, name, value, doc) \
    if ((mask & (value)) != 0) {                  \
        l.s(" ").s(#name);                        \
    }
    ILC_SUBSYSTEMS(ILC_SUBSYS_NAME)
#undef ILC_SUBSYS_NAME
}

void log_status(const char* what)
{
    AcquireSRWLockShared(&g_status_lock);
    const status s = g_status;
    ReleaseSRWLockShared(&g_status_lock);
    log::line l;
    l.s(what).s(": state ").s(state_name(s.state)).s(", reason ").s(reason_name(s.reason)).s(" (").u(s.reason)
        .s("), detail ").x(s.detail).s(", flags ").x(s.flags);
    const bool trouble = s.state == ILC_STATE_FAULT || s.state == ILC_STATE_BLOCKED ||
                         (s.state == ILC_STATE_INERT && s.reason != ILC_REASON_NONE && s.reason != ILC_REASON_SHUT_DOWN);
    log::post(trouble ? log::ERR : log::INFO, l);
}

void log_attach()
{
    const uint32_t faulted = patch::faulted_mask();
    if ((faulted & options::ALL_SUBSYSTEMS) != 0) {
        log::line l;
        l.s("could not attach (stays stock):");
        subsystem_names(l, faulted);
        log::post(log::ERR, l);
    }
    if ((flags_now() & ILC_BOOTF_INTERACTIONS_FAILED) != 0) {
        log::post(log::ERR, "guest interactions could not attach (game code differs at their rows): guests cannot "
                            "use doors, chests, crystals, NPCs or loot; everything else runs");
    }
    if (focus::own_pad() >= 0) {
        log::line l;
        l.s("this copy reads controller ").u(static_cast<uint32_t>(focus::own_pad()) + 1).s(" only, in front or not");
        log::post(log::INFO, l);
    }
}

void log_applied(const ilc_settings& s)
{
    const uint32_t mask = options::effective_subsystems(s);
    log::line l;
    l.s("settings ").u(s.header.generation).s(" applied: subsystems ").x(mask);
    if (mask != options::ALL_SUBSYSTEMS) {
        l.s(" (off:");
        subsystem_names(l, options::ALL_SUBSYSTEMS & ~mask);
        l.s(")");
    }
    l.s(", camera ").u(s.shared_camera).s(", interactions ").u(s.guest_interactions).s(", towns ").u(s.town_view)
        .s(", wait ").u(s.wait_pause).s(", guest pause ").u(s.guest_pause).s(", hud ").x(s.hud_enabled ? s.hud_elements : 0)
        .s(", job growth ").u(s.job_growth);
    log::post(log::INFO, l, log::VERBOSE);
}

struct log_watch {
    uint32_t faulted;
    uint32_t coop_switch;
    uint32_t hud_report;
    uint32_t reason;
    uint64_t toggles;
    bool seen;
    bool live_logged;   // the first DRY_ARMED -> LIVE is a normal line; later changes are verbose
    bool prompt_logged; // IX-21, logged once
    uint64_t zero_output;
    uint64_t zero_warned_ms;  // 0 = none yet
    uint64_t dump_ms;         // 0 = none yet
    uint64_t declined_matrix;
    uint64_t matrix_warned_ms;
};

// Co-op thread only.
bool g_developer = false;
constexpr uint64_t HUD_LOG_MS = 30000;

int64_t milli(float f)
{
    return static_cast<int64_t>(f * 1000.0f);
}

void hud_lines(log_watch& w, uint64_t now)
{
    const hud::counters* cv = hud::stats();
    const uint64_t zero = __atomic_load_n(&cv->zero_output, __ATOMIC_RELAXED);
    if (zero > w.zero_output && (w.zero_warned_ms == 0 || now - w.zero_warned_ms >= HUD_LOG_MS)) {
        log::line l;
        l.s("HUD warning: ").u(zero - w.zero_output)
            .s(" frames drew sprites or bars but the game's draws added nothing to the render ring (the co-op HUD may be "
               "invisible)");
        log::post(log::WARNING, l);
        w.zero_output = zero;
        w.zero_warned_ms = now != 0 ? now : 1;
    }
    const uint64_t no_matrix = __atomic_load_n(&cv->declined_matrix, __ATOMIC_RELAXED);
    if (no_matrix > w.declined_matrix && (w.matrix_warned_ms == 0 || now - w.matrix_warned_ms >= HUD_LOG_MS)) {
        const hud::budget_view bv = hud::budget();
        log::line l;
        l.s("HUD warning: ").u(no_matrix - w.declined_matrix)
            .s(" frames not drawn: no usable draw matrix (depth ").u(bv.depth).s(", matrix x1000 [")
            .i(milli(bv.matrix[0])).s(" ").i(milli(bv.matrix[1])).s(" / ").i(milli(bv.matrix[4])).s(" ")
            .i(milli(bv.matrix[5])).s(" / t ").i(milli(bv.matrix[12])).s(" ").i(milli(bv.matrix[13]))
            .s("], and no usable child space)");
        log::post(log::WARNING, l);
        w.declined_matrix = no_matrix;
        w.matrix_warned_ms = now != 0 ? now : 1;
    }
    if (!g_developer || (w.dump_ms != 0 && now - w.dump_ms < HUD_LOG_MS)) {
        return;
    }
    w.dump_ms = now != 0 ? now : 1;
    static ilc_counters c;
    diag::fill(&c);
    const hud::budget_view bv = hud::budget();
    log::line z;
    z.s(hud::driver::layer_enabled() ? "HUD layer: ON (experiment: Developer options + HUD test draw)"
                                     : "HUD layer: off (the overlay draws the HUD; this native replay layer is unused)")
        .s("; refused frames ").u(hud::driver::stats()->layer_off);
    log::post(log::INFO, z);
    log::line a;
    a.s("HUD frame hook: last ").u(c.frame_hook_us_last).s(" us, avg ").u(c.frame_hook_us_avg).s(" us, max ")
        .u(c.frame_hook_us_max).s(" us, calls ").u(c.frame_hook_calls).s("; drawn ").u(c.canvas_drawn)
        .s(", declined off/frame/context/budget ").u(c.canvas_declined_off).s("/").u(c.canvas_declined_frame).s("/")
        .u(c.canvas_declined_context).s("/").u(c.canvas_declined_budget).s(", faults ").u(c.canvas_faults);
    log::post(log::INFO, a);
    log::line t;
    t.s("HUD last frame: ").u(c.canvas_text_last).s(" texts, ").u(c.canvas_chars_last).s(" chars, ring ")
        .u(c.canvas_ring_ours_last).s(" bytes, zero-output frames ").u(c.canvas_zero_output).s("; composed ")
        .u(c.driver_composed).s(", torn ").u(c.driver_torn).s(", dropped ").u(c.driver_dropped_frames)
        .s(", menus without view ").u(c.driver_menus_no_view).s(", presenter age ").u(c.presenter_age_ms).s(" ms");
    log::post(log::INFO, t);
    log::line g;
    g.s("HUD draw space: depth ").u(bv.depth)
        .s(bv.source == hud::MATRIX_CHILD_SPACE ? " (root child space)" : bv.source == hud::MATRIX_NONE ? " (none usable)" : " (context)")
        .s(", matrix x1000 [").i(milli(bv.matrix[0])).s(" ").i(milli(bv.matrix[1]))
        .s(" / ").i(milli(bv.matrix[4])).s(" ").i(milli(bv.matrix[5])).s(" / t ").i(milli(bv.matrix[12])).s(" ")
        .i(milli(bv.matrix[13])).s("]; atlas lookups ").u(c.canvas_atlas_lookups).s("; probe queries ")
        .u(c.probe_queries).s(", hot hits ").u(c.probe_hot_hits).s(", misses ").u(c.probe_hot_misses)
        .s(", refused ").u(c.probe_hot_failed).s("; child-space frames ").u(c.canvas_child_space)
        .s(", no-matrix frames ").u(c.canvas_declined_matrix);
    log::post(log::INFO, g);
    // Probe hot spots are module offsets (image base 0x180000000 in the .map).
    {
        const interaction::prompt::status_view ps = interaction::prompt::status();
        const interaction::prompt::counters* pc = interaction::prompt::stats();
        log::line p;
        p.s("guest prompt: IX-21 ").s(ps.attached != 0 ? "armed" : "not armed").s(", gate ")
            .s(ps.gate_open != 0 ? "open" : "closed").s(", labels ").s(ps.label_pins != 0 ? "on" : "off")
            .s(", first pin mismatch ").x(ps.first_mismatch).s("; published ").u(pc->published).s(", wrapped ")
            .u(pc->passes_wrapped).s(", markers ").u(pc->objects).s(", labels ").u(pc->labels).s(", no anchor ")
            .u(pc->no_anchor).s(", no texture ").u(pc->no_texture).s(", pool full ").u(pc->pool_full)
            .s("; guest finds ").u(interaction::stats()->private_finds).s(", menu opens ")
            .u(interaction::stats()->menu_opens);
        log::post(log::INFO, p);
    }
    {
        const hud::battle_log::counters* bc = hud::battle_log::stats();
        const hud::battle_log::ring_view rv = hud::battle_log::ring_stats();
        const interaction::treasure_log::counters* tc = interaction::treasure_log::stats();
        const auto u = [](const volatile uint64_t& c) { return __atomic_load_n(&c, __ATOMIC_RELAXED); };
        log::line b;
        b.s("battle log: pushed ").u(u(bc->pushed)).s(", drained ").u(u(bc->drained)).s(", lines ").u(u(bc->lines))
            .s(", held beats ").u(u(bc->held)).s(", discarded ").u(u(bc->discarded)).s(", aged ").u(u(bc->aged))
            .s(", lost ").u(rv.lost).s("; treasure: TL-01 notices ").u(u(tc->log_notices)).s(", TL-02 opens ")
            .u(u(tc->no_pause_opens)).s(", stock in flight ").u(u(tc->stock_in_flight)).s(", stock other ")
            .u(u(tc->stock_other));
        log::post(log::INFO, b);
        log::line h;
        h.s("battle log feed: hits ").u(u(bc->hits)).s(", numbers ").u(u(bc->numbers)).s(" (").u(u(bc->parked))
            .s(" parked, ").u(u(bc->strays)).s(" stray), foreign ").u(u(bc->foreign)).s(", waits ").u(u(bc->waited))
            .s(", kills ").u(u(bc->kills)).s(", unresolved ").u(u(bc->unresolved))
            .s(", capped ").u(u(bc->capped)).s(", skipped ").u(u(bc->skipped)).s(", chain off ")
            .u(u(bc->chain_off)).s(", torn ").u(rv.torn).s(", unreadable ").u(rv.unreadable);
        log::post(log::INFO, h);
    }
    {
        const overlay::backdrop::counters* kc = overlay::backdrop::stats();
        const overlay::backdrop::status_view ks = overlay::backdrop::status();
        const auto u = [](const volatile uint64_t& c) { return __atomic_load_n(&c, __ATOMIC_RELAXED); };
        log::line k;
        k.s("menu backdrop: ").s(ks.choice == ILC_MENU_BACKDROP_SCENE ? "scene" : ks.choice != 0 ? "test card" : "black")
            .s(", pins ").u(ks.pins).s(", state ").u(ks.state)
            .s(ks.ready != 0 ? (ks.kind == 2 ? " (scene ready)" : " (card ready)") : "").s("; acquired ")
            .u(u(kc->acquired)).s(", released ")
            .u(u(kc->released)).s(" (forced ").u(u(kc->forced)).s("), rendered ").u(u(kc->rendered)).s(", refused ")
            .u(u(kc->render_failed)).s(" (why ").u(ks.why).s("), waited resource ").u(u(kc->wait_resource))
            .s(" / overlay ").u(u(kc->wait_overlay)).s(", creates ").u(u(kc->creates)).s(" (failed ")
            .u(u(kc->create_failed)).s(", code ").u(ks.create_code).s("), copies ").u(u(kc->composited))
            .s(", pool refusals ").u(u(kc->acquire_failed)).s("; pool texture ").u(ks.pool_w).s(" x ").u(ks.pool_h)
            .s(", buffers ").u(ks.pool_buffers).s(", flags ").x(ks.pool_flags).s(", bound ").u(ks.pool_created)
            .s(", resource ").u(ks.pool_resource).s("; drawn ").u(ks.width).s(" x ").u(ks.height).s(" format ")
            .u(ks.format).s(" (gpu ").i(ks.gpu).s(", scene ").i(ks.scene).s(")");
        log::post(log::INFO, k);
        const overlay::backdrop::pack::counters* pc = overlay::backdrop::pack::stats();
        const overlay::backdrop::pack::status_view ps = overlay::backdrop::pack::status();
        const overlay::backdrop::scene::status_view ss = overlay::backdrop::scene::status();
        log::line q;
        q.s("menu backdrop scene: pack ").s(ps.map).s(" state ").u(ps.state).s(" (why ").u(ps.why).s(" detail ")
            .u(ps.detail).s("), wanted ").u(u(pc->wanted)).s(", dropped ").u(u(pc->dropped)).s(", read ")
            .u(u(pc->started)).s(", loaded ").u(u(pc->loaded)).s(", refused ").u(u(pc->refused)).s(", discarded ")
            .u(u(pc->discarded)).s(", freed ").u(u(pc->freed)).s("; last read ").u(ps.ms).s(" ms ").u(ps.size)
            .s(" bytes; gpu phase ").u(ss.phase).s(", textures ").u(ss.textures).s("/").u(ss.texture_count)
            .s(", upload ").u(ss.upload_frames).s(" frames ").u(ss.upload_ms).s(" ms, failed object ")
            .u(ss.failed_object).s(" hr ").x(static_cast<uint32_t>(ss.failed_hr)).s("; scenes ").u(ss.scenes)
            .s(" (").u(ss.draws).s(" draw calls), waits ").u(u(kc->scene_waits)).s(", area drops ")
            .u(u(kc->area_drops));
        log::post(log::INFO, q);
        log::line im;
        im.s("menu backdrop image: option ").s(overlay::backdrop::focus() != 0 ? "soft" : "sharp").s("; last draw ")
            .u(ss.scale).s("x ").u(ss.ss_w).s(" x ").u(ss.ss_h).s(", anisotropy ").u(ss.anisotropy).s(", fallbacks ")
            .u(ss.fallbacks).s(", uploaded ").u(ss.bytes).s(" bytes");
        log::post(log::INFO, im);
        log::line co;
        co.s("menu backdrop compose: ").s(ss.soft != 0 ? "soft" : "normal").s(" blur (sigma ").u(ss.sigma_x100).s("/100 px, ")
            .u(ss.taps).s(" taps), ").s(ss.graded != 0 ? "graded" : "plain").s(", ovals ").u(ss.ovals)
            .s(" (generation ").u(ks.oval_drawn).s(" of ").u(ks.oval_gen).s(", composed again ").u(u(kc->composes))
            .s("), last ").u(ss.compose_us).s(" us, blur target ").u(ss.blur_held);
        log::post(log::INFO, co);
        log::line ca;
        ca.s("menu backdrop cache: image ");
        if (ss.cache_zone != overlay::backdrop::scene::NO_ZONE) {
            ca.s(overlay::map_build::zone_key(ss.cache_zone)).s(" ").u(ss.cache_w).s(" x ").u(ss.cache_h).s(" format ")
                .u(ss.cache_format).s(", oval flat ").u(ss.cache_flat_x1000).s("/1000 (").u(ss.cache_bytes).s(" bytes)");
        } else {
            ca.s("none");
        }
        ca.s("; made ").u(ss.bakes).s(", copies ").u(ss.copies).s(", drops ").u(ss.drops).s("; opens ready ")
            .u(u(kc->opens_ready)).s(" late ").u(u(kc->opens_late)).s(", fades ").u(u(kc->fades)).s("; prebuilds ")
            .u(u(kc->prebuilds)).s(" (refused ").u(u(kc->prebuild_refused)).s("); last draw ").u(ss.bake_us)
            .s(" us, gpu ").u(ss.bake_gpu_us).s(" us (timer ").u(ss.timer).s(")");
        log::post(log::INFO, ca);
        const overlay::menu_aa::counters* ac = overlay::menu_aa::stats();
        log::line aa;
        aa.s("menu anti-aliasing: ").s(overlay::menu_aa::choice() != 0 ? "game" : "off").s(", pins ")
            .u(overlay::menu_aa::status().pins).s("; enqueued ").u(u(ac->enqueued)).s(", refused pins ")
            .u(u(ac->refused_pins)).s(" gates ").u(u(ac->refused_gates)).s(", opens ").u(u(ac->opens));
        log::post(log::INFO, aa);
        const overlay::look::counters* lc = overlay::look::stats();
        log::line lk;
        lk.s("picture: ").s(overlay::look::choice() == ILC_PICTURE_IVALICE ? "ivalice" : "original").s(", recorded ").u(u(lc->recorded))
            .s(", drawn ").u(u(lc->drawn)).s(", missed ").u(u(lc->missed)).s(" (last ").u(lc->last).s("); scene ").u(lc->w).s(" x ")
            .u(lc->h).s(" format ").u(lc->format).s(" samples ").u(lc->samples);
        log::post(log::INFO, lk);
    }
    probe_site sites[5];
    const uint32_t n = probe_sites(sites, 5);
    if (n != 0) {
        log::line s;
        s.s("probe sites (queries/misses):");
        for (uint32_t k = 0; k < n; ++k) {
            s.s(" +").x(sites[k].rva).s(" ").u(sites[k].queries).s("/").u(sites[k].misses);
        }
        log::post(log::INFO, s);
    }
}

void log_beat(log_watch& w)
{
    const uint32_t faulted = patch::faulted_mask();
    const uint32_t sw = control::current_state();
    const uint32_t report = hud::battle_hud::report();
    const uint64_t toggles = control::stats()->toggles;
    const uint32_t reason = current().reason;
    if (w.seen) {
        if (reason != w.reason) {
            log::line l;
            l.s("reason ").s(reason_name(reason)).s(", subsystems ").x(patch::subsystems_mask() & ~faulted);
            const bool first_live = reason == ILC_REASON_LIVE && !w.live_logged;
            w.live_logged = w.live_logged || first_live;
            log::post(log::INFO, l, !first_live);
        }
        const uint32_t added = faulted & ~w.faulted;
        if (added != 0) {
            log::line l;
            l.s("subsystem fault latched (now stock):");
            subsystem_names(l, added);
            if ((added & 0x40000000u) != 0) {
                l.s(" CORE");
            }
            log::post(log::ERR, l);
        }
        if (sw != w.coop_switch) {
            log::line l;
            l.s("co-op switch ").s(switch_name(sw));
            log::post(log::INFO, l, log::VERBOSE);
        }
        // Switching co-op off clears RENDER on purpose.
        if (report != w.hud_report && patch::current_mode() == patch::MODE_LIVE && sw == ILC_COOP_SWITCH_ON) {
            log::line l;
            l.s("battle HUD report ").x(report);
            if ((report & ILC_HUD_REPORT_FRAME_HOOK_OFF) != 0) {
                l.s(": the HUD frame hook's call is not ours (another mod)");
            } else if ((report & ILC_HUD_REPORT_RENDER_OFF) != 0) {
                l.s((patch::subsystems_mask() & ILC_SUBSYS_RENDER) == 0 ? ": not drawn (RENDER disarmed or co-op off)"
                                                                         : ": not drawn (RENDER faulted or not attached)");
            }
            if ((report & ILC_HUD_REPORT_VISION_NO_COMBAT_LOG) != 0) {
                l.s("; Insurgent's Vision No Combat Log holds the frame hook's call");
            }
            log::post(report != 0 ? log::WARNING : log::INFO, l);
        }
        if (toggles != w.toggles) {
            log::line l;
            l.s("seat toggles: ").u(toggles);
            log::post(log::INFO, l, log::VERBOSE);
        }
    }
    w.faulted = faulted;
    w.coop_switch = sw;
    w.hud_report = report;
    w.reason = reason;
    w.toggles = toggles;
    w.seen = true;
    if (!w.prompt_logged && patch::current_mode() == patch::MODE_LIVE && sw == ILC_COOP_SWITCH_ON) {
        w.prompt_logged = true;
        const interaction::prompt::status_view ps = interaction::prompt::status();
        log::line l;
        l.s("guest prompt: IX-21 ").s(ps.attached != 0 ? "armed" : "NOT armed (marker pins differ)").s(", gate ")
            .s(ps.gate_open != 0 ? "open" : "closed").s(", labels ")
            .s(ps.label_pins != 0 ? "on" : "off (another mod changed code the label relies on)")
            .s(", first pin mismatch ").x(ps.first_mismatch).s(" bytes ").x(ps.first_bytes);
        log::post(ps.attached != 0 && ps.gate_open != 0 ? log::INFO : log::WARNING, l);
    }
    hud_lines(w, patch::now_ms());
    log::drain();
}

bool resolve_host()
{
    const host* override_host = g_test_host;
    if (override_host != nullptr) {
        g_host = *override_host;
        g_host.x64_dir[sizeof(g_host.x64_dir) / sizeof(wchar_t) - 1] = L'\0';
        g_host.guard_name[sizeof(g_host.guard_name) / sizeof(wchar_t) - 1] = L'\0';
        return true;
    }
    memset(&g_host, 0, sizeof(g_host));
    g_host.image_base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    g_host.pid = GetCurrentProcessId();
    const DWORD cap = sizeof(g_host.x64_dir) / sizeof(wchar_t);
    const DWORD n = GetModuleFileNameW(nullptr, g_host.x64_dir, cap);
    if (n == 0 || n >= cap) {
        g_host.x64_dir[0] = L'\0';  // unknown folder: file checks become uncertain (blocked), never skipped
        return true;
    }
    for (DWORD i = n; i > 0; --i) {
        if (g_host.x64_dir[i - 1] == L'\\' || g_host.x64_dir[i - 1] == L'/') {
            g_host.x64_dir[i - 1] = L'\0';
            return true;
        }
    }
    g_host.x64_dir[0] = L'\0';
    return true;
}

// 0 = the pinned build; otherwise the UNSUPPORTED_BUILD detail.
uint32_t probe_image(uintptr_t base)
{
    if (base != IMAGE_BASE) {
        return 1;
    }
    IMAGE_DOS_HEADER dos;
    if (!copy_from_caller(&dos, reinterpret_cast<const void*>(base), sizeof(dos)) || dos.e_magic != IMAGE_DOS_SIGNATURE ||
        dos.e_lfanew <= 0 || dos.e_lfanew > 0x1000) {
        return 2;
    }
    IMAGE_NT_HEADERS64 nt;
    if (!copy_from_caller(&nt, reinterpret_cast<const void*>(base + static_cast<uintptr_t>(dos.e_lfanew)), sizeof(nt)) ||
        nt.Signature != IMAGE_NT_SIGNATURE) {
        return 2;
    }
    if (nt.FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64 || nt.OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) {
        return 3;
    }
    if (nt.FileHeader.TimeDateStamp != IMAGE_TIMESTAMP) {
        return 4;
    }
    if (nt.OptionalHeader.SizeOfImage != IMAGE_SIZE) {
        return 5;
    }
    return 0;
}

uint32_t take_guard(uint32_t* detail)
{
    wchar_t name[96];
    if (g_host.guard_name[0] != L'\0') {
        memcpy(name, g_host.guard_name, sizeof(name));
    } else {
        const uint32_t prefix = sizeof(GUARD_PREFIX) / sizeof(wchar_t) - 1;
        memcpy(name, GUARD_PREFIX, prefix * sizeof(wchar_t));
        char digits[12];
        uint32_t count = 0;
        uint32_t v = g_host.pid;
        do {
            digits[count++] = static_cast<char>('0' + v % 10);
            v /= 10;
        } while (v != 0);
        for (uint32_t i = 0; i < count; ++i) {
            name[prefix + i] = static_cast<wchar_t>(digits[count - 1 - i]);
        }
        name[prefix + count] = L'\0';
    }
    SetLastError(ERROR_SUCCESS);
    HANDLE guard = CreateMutexW(nullptr, FALSE, name);
    if (guard == nullptr) {
        *detail = GetLastError();
        return ILC_REASON_INSTANCE_GUARD_FAILED;
    }
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        CloseHandle(guard);
        return ILC_REASON_DUPLICATE_INSTANCE;
    }
    g_guard = guard;
    return ILC_REASON_NONE;
}

void stop_input()
{
    if (__atomic_exchange_n(&g_input_started, 0u, __ATOMIC_ACQ_REL) != 0) {
        input::stop_live(INPUT_STOP_MS);
        set_flags(0, ILC_BOOTF_INPUT_RUNNING);
        record(EV_INPUT_STOPPED);
    }
}

uint32_t patch_reason(int32_t result)
{
    switch (result) {
    case patch::SITE_UNREADABLE:
    case patch::SITE_MISMATCH:
    case patch::SITE_INTERIOR:
    case patch::SITE_OVERLAP:
    case patch::SITE_CHANGED:
        return ILC_REASON_PATCH_CONFLICT;
    case patch::QUIESCE_BUSY:
        return ILC_REASON_PATCH_BUSY;
    default:
        return ILC_REASON_PATCH_FAILED;
    }
}

// False with the status set, or on a stop request.
bool start_input()
{
    step(ILC_BOOT_STEP_INPUT);
    if (stopping()) {
        return false;
    }
    // Native defaults until Lua pushes.
    static ilc_settings applied;
    bridge_copy_applied(&applied);
    input::configure_from_settings(applied);
    __atomic_store_n(&g_input_start_tid, GetCurrentThreadId(), __ATOMIC_RELEASE);
    record(EV_INPUT_START_CALL);
    if (!input::start_live()) {
        input::snapshot s;
        input::snapshot_read(&s);
        set_status(ILC_STATE_FAULT, ILC_REASON_INPUT_FAILED, s.issues);
        return false;
    }
    __atomic_store_n(&g_input_started, 1u, __ATOMIC_RELEASE);
    if (stopping()) {
        stop_input();  // cleanup began while the service was starting
        return false;
    }
    const ULONGLONG deadline = GetTickCount64() + INPUT_START_TIMEOUT_MS;
    for (;;) {
        static input::snapshot s;  // 8 KiB off the stack
        if (input::snapshot_read(&s)) {
            if (s.state == input::RUN_RUNNING) {
                break;
            }
            if (s.state == input::RUN_FAILED) {
                stop_input();
                set_status(ILC_STATE_FAULT, ILC_REASON_INPUT_FAILED, s.issues);
                return false;
            }
        }
        if (stopping()) {
            stop_input();
            return false;
        }
        if (GetTickCount64() >= deadline) {
            stop_input();
            set_status(ILC_STATE_FAULT, ILC_REASON_INPUT_FAILED, DETAIL_INPUT_TIMEOUT);
            return false;
        }
        Sleep(5);
    }
    set_flags(ILC_BOOTF_INPUT_RUNNING);
    record(EV_INPUT_STARTED);
    return true;
}

bool run_steps()
{
    if (!start_input()) {
        return false;
    }

    step(ILC_BOOT_STEP_RECHECK);
    if (stopping()) {
        return false;
    }
    const uint32_t markers = detect_together(g_host.x64_dir[0] != L'\0' ? g_host.x64_dir : nullptr, g_host.pid);
    if ((markers & TOGETHER_BLOCKING) != 0) {
        stop_input();
        set_status(ILC_STATE_BLOCKED, ILC_REASON_TOGETHER_PRESENT, markers);
        return false;
    }

    step(ILC_BOOT_STEP_PATCH);
    // Only an applied settings record opens the arm bits.
    patch::set_mode(patch::MODE_DRY);
    patch::apply_subsystems(0);
    patch::report r;
    int32_t result = patch::OK;
    uint32_t attempts = 0;
    for (uint32_t attempt = 0; attempt < PATCH_BUSY_ATTEMPTS; ++attempt) {
        if (stopping()) {
            return false;
        }
        memset(&r, 0, sizeof(r));
        ++attempts;
        result = patch::install(g_host.image_base, &r);
        if (result != patch::QUIESCE_BUSY) {
            break;
        }
        Sleep(PATCH_BUSY_WAIT_MS);
    }
    diag::note_install(r, attempts);
    if (result != patch::OK) {
        stop_input();
        const uint32_t site = r.site >= 0 ? static_cast<uint32_t>(r.site) + 1 : 0;
        set_status(ILC_STATE_FAULT, patch_reason(result), (static_cast<uint32_t>(result) & 0xFFFFu) | (site << 16));
        return false;
    }
    set_flags(ILC_BOOTF_HOOKS_INSTALLED);
    record(EV_HOOKS_INSTALLED);

    step(ILC_BOOT_STEP_ARM);
    step(STEP_BEFORE_ARM);
    AcquireSRWLockExclusive(&g_arm_lock);
    if (stopping()) {
        ReleaseSRWLockExclusive(&g_arm_lock);
        return false;
    }
    if (!tick::attach()) {
        ReleaseSRWLockExclusive(&g_arm_lock);
        stop_input();
        set_status(ILC_STATE_FAULT, ILC_REASON_PATCH_FAILED, 0);
        return false;
    }
    // A subsystem that cannot attach is latched faulted: its detours stay stock and its jobs are refused.
    if (!movement::attach()) {
        patch::fault_subsystem(ILC_SUBSYS_MOVEMENT);
    }
    if (!isolation::attach()) {
        patch::fault_subsystem(ILC_SUBSYS_INPUT_ISOLATION);
    }
    if (!camera::attach()) {
        patch::fault_subsystem(ILC_SUBSYS_CAMERA);
    }
    if (!towns::attach()) {
        patch::fault_subsystem(ILC_SUBSYS_PARTY);
    }
    if (!party::attach()) {
        patch::fault_subsystem(ILC_SUBSYS_PARTY);
    }
    // All rows or none.
    if (!interaction::attach()) {
        set_flags(ILC_BOOTF_INTERACTIONS_FAILED);
    }
    if (!firewall::attach()) {
        patch::fault_subsystem(ILC_SUBSYS_FIREWALL_MENUS);
    }
    // Its rows stay stock if it cannot attach; no fault bit.
    focus::attach();
    focus::read_own_pad(g_host.x64_dir[0] != 0 ? g_host.x64_dir : nullptr);
    // RENDER is latched faulted unless the frame hook's draw functions hold the pinned bytes.
    if (!hud::attach(g_host.image_base)) {
        patch::fault_subsystem(ILC_SUBSYS_RENDER);
    }
    // Player themes are scanned later on the co-op thread.
    overlay::theme::attach(g_host.x64_dir[0] != 0 ? g_host.x64_dir : nullptr);
    online::attach_password_file(g_host.x64_dir[0] != 0 ? g_host.x64_dir : nullptr);
    online::attach_mod_list(g_host.x64_dir[0] != 0 ? g_host.x64_dir : nullptr);
    online::attach_mod_check(g_host.x64_dir[0] != 0 ? g_host.x64_dir : nullptr);
    overlay::backdrop::attach_files(g_host.x64_dir[0] != 0 ? g_host.x64_dir : nullptr);
    overlay::icons::attach(g_host.x64_dir[0] != 0 ? g_host.x64_dir : nullptr, g_host.image_base);
    overlay::attach(g_host.image_base);
    overlay::hide::attach(g_host.image_base);
    overlay::diorama::attach(g_host.image_base);
    overlay::never_draw::attach(g_host.image_base);   // DN-01
    overlay::diorama_stage::attach(g_host.image_base);   // LM-12, RI-01..RI-03
    overlay::diorama_input::attach(g_host.image_base);   // IN-G, HN-1
    hud::native::attach();
    hud::party_rows::attach(g_host.image_base);
    hud::target_info::attach(g_host.image_base);
    // Without LG-01, lines come from HP and status diffs alone.
    hud::battle_log::attach(g_host.image_base);
    hud::world_marks::attach(g_host.image_base);
    hud::rings::attach(g_host.image_base);
    hud::target_circle::attach(g_host.image_base);
    hud::battle_hud::attach(g_host.image_base);
    submit::attach(g_host.image_base);
    wait::attach(g_host.image_base);
    // Not hooked (bytes or a GA-V pin differ): members grow natively; nothing else is refused.
    growth::attach(g_host.image_base);
    // Not hooked (bytes or SK-V1 differ): STATUS does not report SKILLS and Lua converts no row.
    skills::attach(g_host.image_base);
    skills::attach_use();
    online::save_lock_attach(g_host.image_base);
    online::world_hold_attach(g_host.image_base);
    online::world_start_attach(g_host.image_base);
    online::world_runs_attach(g_host.image_base);
    online::page_world_attach(g_host.image_base);
    online::talk_world_attach(g_host.image_base);
    online::area_start_attach(g_host.image_base);
    online::puppets_attach(g_host.image_base);
    online::vote_attach(g_host.image_base);
    online::field_map_off();
    title::screen::attach(g_host.image_base, g_host.x64_dir[0] != 0 ? g_host.x64_dir : nullptr);
    gtq::seal();
    // FIRST_EPOCH until a world exists, a new one at every boundary.
    static ilc_settings applied_now;
    bridge_copy_applied(&applied_now);
    options::configure_from_settings(applied_now);   // first: the subsystems below read the player options
    log::set_verbose(applied_now.log_level != 0);
    g_developer = applied_now.developer != 0;
    session::configure_from_settings(applied_now);
    isolation::configure_from_settings(applied_now);
    control::configure_from_settings(applied_now);
    firewall::configure_from_settings(applied_now);
    submit::configure_from_settings(applied_now);
    menu::configure_from_settings(applied_now);
    focus::configure_from_settings(applied_now);
    hud::configure_from_settings(applied_now);
    hud::party_rows::configure_from_settings(applied_now);
    hud::menus_draw::configure_from_settings(applied_now);
    hud::world_marks::configure_from_settings(applied_now);
    hud::rings::configure_from_settings(applied_now);
    hud::battle_hud::configure_from_settings(applied_now);  // after the elements' own: it sets their switches
    overlay::configure_from_settings(applied_now);
    growth::configure_from_settings(applied_now);
    title::link::configure_from_settings(applied_now);
    session::start(g_host.image_base, patch::now_ms());
    movement::start(g_host.image_base, patch::now_ms());
    camera::start(g_host.image_base);
    towns::start(g_host.image_base, patch::now_ms());
    party::start(g_host.image_base, patch::now_ms());
    interaction::start(g_host.image_base, patch::now_ms());
    firewall::start(g_host.image_base, patch::now_ms());
    submit::start(g_host.image_base, patch::now_ms());
    frontend::start(g_host.image_base, patch::now_ms());
    hud::snapshot::start(g_host.image_base, patch::now_ms());
    hud::menus_draw::start(g_host.image_base, patch::now_ms());
    overlay::feed::start(g_host.image_base);
    overlay::states::start(g_host.image_base);
    patch::heartbeat(session::epoch());
    patch::set_armed(true);
    AcquireSRWLockExclusive(&g_status_lock);
    g_status.flags |= ILC_BOOTF_ARMED;
    g_status.state = (g_status.flags & ILC_BOOTF_INIT_DONE) != 0 ? ILC_STATE_READY : ILC_STATE_ARMED;
    g_status.reason = ILC_REASON_DRY_ARMED;
    g_status.detail = 0;
    ReleaseSRWLockExclusive(&g_status_lock);
    ReleaseSRWLockExclusive(&g_arm_lock);
    record(EV_ARMED);
    return true;
}

// A high-resolution timer keeps menu and character change beats at 20 ms, not the scheduler's ~31. False once stop is set.
bool wait_beat(HANDLE timer)
{
    if (timer != nullptr && (frontend::menus_open() || party::change_open())) {
        LARGE_INTEGER due;
        due.QuadPart = -static_cast<LONGLONG>(HEARTBEAT_MS) * 10000;
        if (SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE)) {
            HANDLE handles[2] = {g_stop, timer};
            const DWORD r = WaitForMultipleObjects(2, handles, FALSE, HEARTBEAT_MS * 4);
            if (r != WAIT_FAILED) {
                return r != WAIT_OBJECT_0;
            }
        }
    }
    return WaitForSingleObject(g_stop, HEARTBEAT_MS) == WAIT_TIMEOUT;
}

DWORD WINAPI init_main(void*)
{
    __atomic_store_n(&g_init_tid, GetCurrentThreadId(), __ATOMIC_RELEASE);
    diag::note_coop_thread(GetCurrentThreadId());
    record(EV_INIT_THREAD);
    const bool armed = run_steps();
    log_status(armed ? "hooks installed" : "start-up stopped");
    if (armed) {
        log_attach();
    }
    log::drain();
    __atomic_store_n(&g_settled, 1u, __ATOMIC_RELEASE);
    SetEvent(g_settled_event);
    if (armed) {
        log_watch watch = {};
        // Every detour falls back to stock if this loop stops beating for more than 2 s.
        uint32_t beat = 0;
        diag::loop_begin();
        HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
        while (wait_beat(timer)) {
            // Sleeps on the stop event so shutdown still ends it; nothing heartbeats meanwhile.
            uint32_t stall_request = 0;
            const uint32_t stall_ms = diag::take_stall(&stall_request);
            if (stall_ms != 0) {
                const ULONGLONG from = GetTickCount64();
                const bool stop_seen = WaitForSingleObject(g_stop, stall_ms) == WAIT_OBJECT_0;
                const uint64_t slept = GetTickCount64() - from;
                const uint32_t slept_ms = slept > 0xFFFFFFFFull ? 0xFFFFFFFFu : static_cast<uint32_t>(slept);
                diag::note_stall_done(slept_ms);
                bridge_note_command_result(stall_request, ILC_CMD_STALL_COOP_THREAD, slept_ms);
                if (stop_seen) {
                    break;
                }
            }
            const uint64_t beat_started = diag::beat_begin();
            if (++beat % SETTINGS_EVERY == 0) {
                static ilc_settings applied;
                static uint32_t applied_generation = 0;
                bridge_copy_applied(&applied);
                if (applied.header.generation != applied_generation) {
                    applied_generation = applied.header.generation;
                    options::configure_from_settings(applied);
                    log::set_verbose(applied.log_level != 0);
                    g_developer = applied.developer != 0;
                    log_applied(applied);
                    session::configure_from_settings(applied);
                    isolation::configure_from_settings(applied);
                    control::configure_from_settings(applied);
                    firewall::configure_from_settings(applied);
                    submit::configure_from_settings(applied);
                    menu::configure_from_settings(applied);
                    focus::configure_from_settings(applied);
                    hud::configure_from_settings(applied);
                    hud::party_rows::configure_from_settings(applied);
                    hud::menus_draw::configure_from_settings(applied);
                    hud::world_marks::configure_from_settings(applied);
                    hud::rings::configure_from_settings(applied);
                    hud::battle_hud::configure_from_settings(applied);
                    overlay::configure_from_settings(applied);
                    growth::configure_from_settings(applied);
                }
            }
            const uint64_t now = patch::now_ms();
            // Before the session step, so kill switch and seat toggles apply this beat.
            control::step(now);
            session::step(now);
            // Before any subsystem publishes for the new epoch.
            patch::heartbeat(session::epoch());
            // Before interaction (CONFIRM in an open menu is not an interaction) and the firewall report.
            frontend::step(now);
            hud::step(now);
            hud::native::step(now);
            hud::snapshot::step(now);  // after the menus
            hud::party_rows::step(now);  // after the snapshot
            hud::target_info::step(now);
            hud::menus_draw::step(now);
            hud::battle_log::step(now);  // after the snapshot and the menus' names
            overlay::states::step(now);
            overlay::feed::step(now);    // after the log and party rows
            overlay::hide::sample(now);  // first beat, then every 5 s
            overlay::hide::watch(now);   // UI tick stopped with pieces hidden: give them back
            overlay::diorama::step(now);
            overlay::diorama_stage::step(now);
            overlay::diorama_input::step(now);
            hud::battle_hud::step(now);  // before world_marks
            hud::world_marks::step(now);
            hud::rings::step(now);
            hud::target_circle::step(now);
            overlay::step(now);
            title::link::step();
            title::screen::log_step();
            interaction::step(now);
            isolation::publish(now);  // after the heartbeat
            firewall::step(now);      // after isolation and interaction
            movement::step(now);
            camera::step(now);
            towns::step(now);
            party::step(now);     // retires a steering remap once movement caught up
            submit::step(now);
            skills::use_step();
            growth::step(now);
            // Jobs the game thread cannot reach get a terminal result instead of staying PENDING.
            const uint64_t last_tick = tick::stats()->last_tick_ms;
            if (now > last_tick + REAP_AFTER_MS) {
                gtq::reap();
            }
            online::log_changes();
            online::tell_questions(now);
            online::ask_on_screen(now);
            online::leave_from_wait(now);
            online::vote_looks_for_pad();
            log_beat(watch);
            diag::beat_end(beat_started);
        }
        if (timer != nullptr) {
            CloseHandle(timer);
        }
        frontend::stop();
        hud::stop();
        hud::snapshot::stop();
        hud::party_rows::stop();
        hud::target_info::stop();
        hud::menus_draw::stop();
        hud::battle_log::stop();
        hud::world_marks::stop();
        hud::rings::stop();
        hud::target_circle::stop();
        hud::battle_hud::stop();
        hud::native::stop();
        overlay::feed::stop();
        overlay::diorama::stop();
        overlay::diorama_stage::stop();
        overlay::states::stop();
        overlay::stop();
        submit::stop();
        firewall::stop();
        interaction::stop();
        camera::stop();
        movement::stop();
        towns::stop();
        party::stop();
        isolation::withdraw();
        session::stop();
        // Cleanup disarmed first, so anything still queued gets DISARMED here.
        gtq::reap();
    }
    record(EV_THREAD_EXIT);
    return 0;
}

}

void on_init()
{
    if (__atomic_exchange_n(&g_init_once, 1u, __ATOMIC_ACQ_REL) != 0) {
        return;  // a second FF12Hinit in this copy changes nothing
    }
    init_steps();
    // FF12Hinit runs on the game's main thread; the init thread logs the rest.
    log_status("start-up");
    log::drain();
}

namespace {

void init_steps()
{
    set_flags(ILC_BOOTF_INIT_CALLED);
    diag::calibrate_once();
    diag::note_init_thread(GetCurrentThreadId());
    resolve_host();
    set_status(ILC_STATE_STARTING, ILC_REASON_BOOTING, ILC_BOOT_STEP_CHECKS);

    const uint32_t build = probe_image(g_host.image_base);
    if (build != 0) {
        set_status(ILC_STATE_INERT, ILC_REASON_UNSUPPORTED_BUILD, build);
        return;
    }
    uint32_t detail = 0;
    const uint32_t guard = take_guard(&detail);
    if (guard != ILC_REASON_NONE) {
        set_status(ILC_STATE_INERT, guard, detail);
        return;
    }
    set_flags(ILC_BOOTF_GUARD_HELD);
    const uint32_t markers = detect_together(g_host.x64_dir[0] != L'\0' ? g_host.x64_dir : nullptr, g_host.pid);
    if ((markers & TOGETHER_RESIDUE) != 0) {
        set_flags(ILC_BOOTF_TOGETHER_RESIDUE);
    }
    if ((markers & TOGETHER_BLOCKING) != 0) {
        set_status(ILC_STATE_BLOCKED, ILC_REASON_TOGETHER_PRESENT, markers);
        return;
    }
    // Read-only: the Lua store owns the settings file.
    constexpr bool default_on = default_settings().module_enabled_at_start != 0;
    const settings_switch sw =
        read_module_switch(g_host.x64_dir[0] != L'\0' ? g_host.x64_dir : nullptr, default_on);
    if (sw.defaulted) {
        set_flags(ILC_BOOTF_SETTINGS_DEFAULTED);
    }
    switch (sw.outcome) {
    case SETTINGS_ON:
        break;
    case SETTINGS_OFF:
        set_status(ILC_STATE_DISABLED, ILC_REASON_MODULE_OFF, 0);
        return;
    case SETTINGS_UNREADABLE:
        set_status(ILC_STATE_DISABLED, ILC_REASON_SETTINGS_UNREADABLE, sw.detail);
        return;
    default:
        set_status(ILC_STATE_DISABLED, ILC_REASON_SETTINGS_INVALID, sw.detail);
        return;
    }
    g_stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    g_settled_event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (g_stop == nullptr || g_settled_event == nullptr) {
        set_status(ILC_STATE_FAULT, ILC_REASON_THREAD_FAILED, GetLastError());
        return;
    }
    set_status(ILC_STATE_STARTING, ILC_REASON_BOOTING, ILC_BOOT_STEP_INPUT);
    g_thread = CreateThread(nullptr, INIT_THREAD_STACK, init_main, nullptr, 0, nullptr);
    if (g_thread == nullptr) {
        set_status(ILC_STATE_FAULT, ILC_REASON_THREAD_FAILED, GetLastError());
        return;
    }
    set_flags(ILC_BOOTF_THREAD_STARTED);
}

}

void on_init_done()
{
    record(EV_INIT_DONE);
    diag::note_init_done_thread(GetCurrentThreadId());
    AcquireSRWLockExclusive(&g_status_lock);
    g_status.flags |= ILC_BOOTF_INIT_DONE;
    if (g_status.state == ILC_STATE_ARMED) {
        g_status.state = ILC_STATE_READY;
    }
    ReleaseSRWLockExclusive(&g_status_lock);
}

void on_cleanup()
{
    if (__atomic_exchange_n(&g_cleanup_once, 1u, __ATOMIC_ACQ_REL) != 0) {
        return;
    }
    record(EV_CLEANUP_BEGIN);
    if (g_thread == nullptr) {
        set_flags(ILC_BOOTF_CLEANUP_DONE);  // nothing was started
        record(EV_CLEANUP_END);
        return;
    }
    // From here every detour runs stock and the init thread can no longer arm.
    AcquireSRWLockExclusive(&g_arm_lock);
    __atomic_store_n(&g_stopping, 1u, __ATOMIC_RELEASE);
    const bool was_armed = (flags_now() & ILC_BOOTF_ARMED) != 0;
    patch::set_armed(false);
    set_flags(0, ILC_BOOTF_ARMED);
    ReleaseSRWLockExclusive(&g_arm_lock);
    record(EV_DISARMED);
    online::shut_down();
    gtq::reap();
    SetEvent(g_stop);
    if (WaitForSingleObject(g_thread, CLEANUP_JOIN_MS) == WAIT_OBJECT_0) {
        CloseHandle(g_thread);
        g_thread = nullptr;
        record(EV_THREAD_JOINED);
    } else {
        record(EV_JOIN_TIMEOUT);  // the thread sees the stop flag at its next step
    }
    // After the init thread, so the service cannot be restarted.
    stop_input();
    hud::native::restore_at_exit();
    overlay::hide::restore_at_exit();
    overlay::diorama::restore_at_exit();
    overlay::diorama_stage::restore_at_exit();
    // The hooks stay installed; disarmed, they run stock until the process ends.
    set_status(ILC_STATE_INERT, was_armed ? ILC_REASON_SHUT_DOWN : ILC_REASON_BOOT_ABORTED, 0);
    set_flags(ILC_BOOTF_CLEANUP_DONE);
    record(EV_CLEANUP_END);
}

status current()
{
    AcquireSRWLockShared(&g_status_lock);
    status s = g_status;
    ReleaseSRWLockShared(&g_status_lock);
    // DRY_ARMED while nothing beyond CORE can act; otherwise LIVE.
    if (s.reason == ILC_REASON_DRY_ARMED && patch::current_mode() == patch::MODE_LIVE &&
        (patch::subsystems_mask() & ~patch::faulted_mask()) != 0) {
        s.reason = ILC_REASON_LIVE;
    }
    return s;
}

void test_set_host(const host* h)
{
    if (h == nullptr) {
        g_test_host = nullptr;
        return;
    }
    g_test_host_copy = *h;
    g_test_host = &g_test_host_copy;
}

void test_set_step_hook(step_hook_fn hook)
{
    g_step_hook = hook;
}

uint32_t test_events(uint32_t* out, uint32_t max)
{
    uint32_t n = __atomic_load_n(&g_event_count, __ATOMIC_ACQUIRE);
    n = n < EVENT_CAP ? n : EVENT_CAP;
    n = n < max ? n : max;
    for (uint32_t i = 0; i < n; ++i) {
        out[i] = __atomic_load_n(&g_events[i], __ATOMIC_ACQUIRE);
    }
    return n;
}

uint32_t test_init_thread_id()
{
    return __atomic_load_n(&g_init_tid, __ATOMIC_ACQUIRE);
}

uint32_t test_input_start_thread_id()
{
    return __atomic_load_n(&g_input_start_tid, __ATOMIC_ACQUIRE);
}

bool test_wait_settled(uint32_t timeout_ms)
{
    if (g_settled_event == nullptr) {
        return false;
    }
    return WaitForSingleObject(g_settled_event, timeout_ms) == WAIT_OBJECT_0;
}

}
