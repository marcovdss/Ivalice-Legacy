// Overlay (see overlay.h).
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include "overlay/overlay.h"

#include "control/control.h"
#include "firewall/firewall.h"
#include "frontend/frontend.h"
#include "frontend/presenter.h"
#include "hud/canvas.h"
#include "hud/hud_facts.h"
#include "hud/menus_draw.h"
#include "hud/snapshot.h"
#include "hud/snapshot_facts.h"
#include "hud/target_info_native.h"
#include "isolation/isolation.h"
#include "online/join_prompt.h"
#include "session/game_facts.h"
#include "hud/battle_log.h"
#include "hud/party_rows.h"
#include "hud/target_info.h"
#include "overlay/backdrop.h"
#include "overlay/batch.h"
#include "overlay/diorama.h"
#include "overlay/diorama_scene.h"
#include "overlay/diorama_stage.h"
#include "overlay/feed.h"
#include "overlay/gpu.h"
#include "overlay/hide.h"
#include "overlay/never_draw.h"
#include "overlay/hud_scene.h"
#include "overlay/join_scene.h"
#include "overlay/icons.h"
#include "overlay/look.h"
#include "overlay/menu_aa.h"
#include "overlay/scene.h"
#include "overlay/states.h"
#include "overlay/font.h"
#include "overlay/theme.h"
#include "runtime/guard.h"
#include "runtime/log.h"
#include "runtime/probe.h"
#include "title/title_screen.h"

namespace ilc::overlay {
namespace {

namespace md = hud::menus_draw;
namespace hf = hud::facts;
namespace sf = hud::snapfacts;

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

constexpr int32_t ROW_OV = find_row("OV-01");
static_assert(ROW_OV >= 0 && patch::SITES[ROW_OV].policy == ILC_SITE_POLICY_PATCH &&
                  patch::SITES[ROW_OV].kind == ILC_SITE_KIND_CALL &&
                  patch::SITES[ROW_OV].subsystem == ILC_SUBSYS_RENDER &&
                  (patch::SITES[ROW_OV].flags & ILC_SITE_FLAG_OPTIONAL) != 0,
              "the overlay frame hook is an optional RENDER call row");
constexpr const char* OV_GATES[] = {"OV-V1", "OV-V2", "OV-V3"};
constexpr bool gates_of_ov()
{
    uint32_t n = 0;
    for (const char* id : OV_GATES) {
        const int32_t row = find_row(id);
        if (row < 0 || patch::SITES[row].policy != ILC_SITE_POLICY_GATE ||
            patch::SITES[row].gate != static_cast<uint32_t>(ROW_OV)) {
            return false;
        }
        ++n;
    }
    return n == 3;
}
static_assert(gates_of_ov(), "OV-V1..OV-V3 gate OV-01: the wrapper, its Present call and the renderer's fields");

// A UI window's flags (+0x40, u32): the draw at 0x245e88 runs only while (flags & 0x405) == 5 (bit 0 drawn, bit 2
// updated once, bit 10 being destroyed).
constexpr uint32_t WINDOW_FLAGS = 0x40;
constexpr uint32_t WINDOW_DRAW_MASK = 0x405;
constexpr uint32_t WINDOW_DRAWN = 0x005;
constexpr uint32_t WINDOW_ALPHA = 0xA0;        // u8: the window's own alpha (0x80 = 1.0)
constexpr uint32_t WINDOW_SHOWN = 0x001;
constexpr uint32_t WINDOW_DYING = 0x400;
constexpr uint32_t PANEL_CURSOR = 0xB48;       // s8: the party panel's cursor row (0x29C092)
constexpr uint64_t PARTY_HUD = 0x22C8060;      // VA: the party-HUD array (0x35D320)
constexpr uint32_t PARTY_HUD_HANDLE = 0x24;    // u32: the row's member handle (0x29C0A2)
constexpr uint32_t PARTY_HUD_STRIDE = 0xC0;
constexpr int32_t PANEL_ROWS = 4;              // the panel walks rows 0..3 (0x29C111)

uintptr_t g_base = 0x120000;   // NOTADDR: the pinned image base until attach
volatile uint32_t g_picker_handle = 0;     // game thread -> render thread: the member under the picker's cursor
volatile uint32_t g_picker_member = sf::MEMBER_NONE;   // its party id, read through its battle record
volatile uint64_t g_picker_ms = 0;         // its last picker beat
volatile uint64_t g_wipe_ms = 0;           // the last party-wipe beat
volatile uint64_t g_picker_shown_ms = 0;   // render thread -> game thread: our list showed that row
volatile uint32_t g_attached = 0;
volatile uint32_t g_dead = 0;
volatile uint64_t g_frame_ms = 0;   // module clock of the last frame-hook call (hide::watch: the game still presents)
volatile uint64_t g_present_ms = 0; // module clock of the last frame that presented (overlay_live)
volatile int32_t g_force_live = -1; // host tests
live_streak g_streak = {};          // co-op thread (live_track)
volatile uint32_t g_test_card = 0;
volatile uint32_t g_developer = 0;
volatile uint32_t g_inject = 0;
counters g_counters = {};
int64_t g_qpc_hz = 0;

void bump(volatile uint64_t& c) { __atomic_add_fetch(&c, 1, __ATOMIC_RELAXED); }
void store(volatile uint64_t& c, uint64_t v) { __atomic_store_n(&c, v, __ATOMIC_RELAXED); }
uint64_t load(const volatile uint64_t& c) { return __atomic_load_n(&c, __ATOMIC_RELAXED); }
void event(uint32_t bit) { __atomic_or_fetch(&g_counters.events, static_cast<uint64_t>(bit), __ATOMIC_RELAXED); }

uint64_t game(uint64_t va) { return g_base + (va - hf::PINNED_BASE); }

uint64_t qpc()
{
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return static_cast<uint64_t>(t.QuadPart);
}

uint64_t to_us(uint64_t ticks)
{
    return g_qpc_hz > 0 ? ticks * 1000000ull / static_cast<uint64_t>(g_qpc_hz) : 0;
}

bool fresh(uint64_t stamp, uint64_t now, uint64_t limit)
{
    return stamp != 0 && (now >= stamp ? now - stamp <= limit : stamp - now <= limit);
}

// ---- render-thread state (one render thread presents; the handler is not re-entered) ---------------------------------
batch g_batch;
md::menu_view g_view;
hud::hud_snapshot g_snap;
// The HUD elements' inputs, copied once per frame (hud_presentable).
hud::party_rows::rows_record g_rows;
feed::record g_feed;
hud::target_info::view g_ti;
hud::battle_log::view g_log;
states::record g_states;
online::prompt_view g_asks;
online::vote_view g_votes;
// The carousel's restarts: when each seat's cursor arrived on its row, when Target Info's target changed.
struct focus_key {
    uint8_t kind, page, group, cursor;
    uint16_t first;
    uint16_t reserved;
};
focus_key g_focus_key[md::SEATS] = {};
uint64_t g_focus_ms[md::SEATS] = {};
uint32_t g_ti_handle = 0;
uint64_t g_ti_since = 0;

void track_focus(uint64_t now)
{
    for (uint32_t s = 0; s < md::SEATS; ++s) {
        const md::seat_view& sv = g_view.seats[s];
        const focus_key k = {sv.kind, sv.page, sv.group, sv.cursor, sv.first, 0};
        const focus_key& o = g_focus_key[s];
        if (k.kind != o.kind || k.page != o.page || k.group != o.group || k.cursor != o.cursor || k.first != o.first ||
            g_focus_ms[s] == 0) {
            g_focus_key[s] = k;
            g_focus_ms[s] = now != 0 ? now : 1;
        }
    }
}
uint64_t g_last_call = 0;      // qpc of the previous handler call
uint32_t g_last_dropped = 0;

struct job {
    uint64_t renderer;
    uint64_t now;
    uint32_t test_card;
    uint32_t menus;            // the seats' menus are presentable this frame
    uint32_t p1;               // Player 1's window is ours (P1 not on the game's own frontends)
    uint32_t hud;              // the HUD elements' inputs this frame (hud_have bits)
    uint8_t boss_gauge;
    uint8_t party_on;          // the party list element is switched on
    uint8_t asks;              // a friend wants to join: g_asks
    uint8_t votes;             // g_votes
    uint8_t reserved;
    uint32_t picker_handle;    // the member under the stock leader picker's cursor (0 none)
    uint32_t picker_member;    // its party id (MEMBER_NONE unknown)
    float alpha;
    int32_t result;            // gpu::result
    uint32_t finished;
    scene::menus_out menus_out;
    hud_scene::output hud_out;
    gpu::frame_info info;
};

enum hud_have : uint32_t {
    HAVE_SNAP = 0x01, HAVE_ROWS = 0x02, HAVE_FEED = 0x04, HAVE_TI = 0x08, HAVE_LOG = 0x10, HAVE_STATES = 0x20,
    HAVE_MENUS = 0x40,
};

void run_job(void* arg)
{
    job& j = *static_cast<job*>(arg);
    // A theme the co-op thread read is applied at the frame boundary; the small-size tracking follows the back buffer's
    // scale.
    theme::take_pending();
    {
        const gpu::status_view gs = gpu::status();
        const space sp = make_space(gs.last_w, gs.last_h);
        font::set_pixel_scale(sp.scale > 0.0f ? sp.scale : 1.0f);
    }
    // The status icon set this frame draws with: frame() binds its texture; SPRITE quads only once it is held.
    const uint32_t icon_id = icons::active();
    gpu::want_icons(icon_id);
    g_batch.clear();
    g_batch.alpha = j.alpha;
    // The seat windows claim the batch first (a full batch then leaves out the card, never a window, P1's least of
    // all); the card is composed after them and moved underneath.
    if (j.menus != 0) {
        track_focus(j.now);
        j.menus_out = scene::seat_windows(g_batch, g_view, g_snap, j.now, j.p1 != 0, g_focus_ms);
    }
    if (j.hud != 0) {
        hud_scene::input in = {};
        in.snap = (j.hud & HAVE_SNAP) != 0 ? &g_snap : nullptr;
        in.rows = (j.hud & HAVE_ROWS) != 0 ? &g_rows : nullptr;
        in.feed = (j.hud & HAVE_FEED) != 0 ? &g_feed : nullptr;
        in.menus = (j.hud & HAVE_MENUS) != 0 ? &g_view : nullptr;
        in.ti = (j.hud & HAVE_TI) != 0 ? &g_ti : nullptr;
        in.log = (j.hud & HAVE_LOG) != 0 ? &g_log : nullptr;
        in.states = (j.hud & HAVE_STATES) != 0 ? &g_states : nullptr;
        in.now = j.now;
        in.boss_gauge = j.boss_gauge;
        in.party_on = j.party_on;
        in.picker_handle = j.picker_handle;
        in.picker_member = j.picker_member;
        in.theme_icons = icons::choice() == ILC_STATUS_ICONS_OURS ? 1 : 0;
        in.icon_set = gpu::icons_ready(icon_id) ? icons::get(icon_id) : nullptr;
        if ((j.hud & HAVE_TI) != 0 && g_ti.handle != g_ti_handle) {
            g_ti_handle = g_ti.handle;
            g_ti_since = j.now;
        }
        in.ti_since = g_ti_since;
        g_batch.alpha = j.alpha;
        j.hud_out = hud_scene::compose(g_batch, in);
        if (j.asks != 0) {
            join_question(g_batch, g_asks, j.boss_gauge != 0);
        } else if (j.votes != 0) {
            speed_question(g_batch, g_votes, j.boss_gauge != 0);
        }
    }
    const uint32_t card_from = g_batch.count();
    if (j.test_card != 0) {
        scene::card_info ci = {};
        const gpu::status_view gs = gpu::status();
        ci.bb_w = gs.last_w;
        ci.bb_h = gs.last_h;
        ci.format = gs.last_format;
        ci.frame_us = static_cast<uint32_t>(load(g_counters.frame_us));
        ci.draw_us = static_cast<uint32_t>(load(g_counters.cost_us_last));
        ci.frames = load(g_counters.drawn);
        ci.hud_alpha_pct = static_cast<uint32_t>(j.alpha * 100.0f + 0.5f);
        ci.menus_live = frontend::presenter::live(j.now) ? 1 : 0;
        if (j.menus != 0) {
            for (uint32_t s = 0; s < 4; ++s) {
                ci.seat_colour[s] = g_view.seats[s].kind != md::WK_NONE ? from_ps2(g_view.seats[s].colour) : 0u;
            }
        }
        g_batch.alpha = j.alpha;
        scene::test_card(g_batch, ci);
        g_batch.to_front(card_from);
    }
    if (__atomic_load_n(&g_inject, __ATOMIC_RELAXED) != 0) {
        gpu::test_set_fault(__atomic_load_n(&g_inject, __ATOMIC_RELAXED));
    }
    j.result = gpu::frame(j.renderer, g_batch, &j.info);
    j.finished = 1;
}

void run_restore(void*)
{
    gpu::restore_after_fault();
}

void run_backdrop(void* arg)
{
    backdrop::render(*static_cast<const uint64_t*>(arg));
}

void run_backdrop_restore(void*)
{
    backdrop::restore_after_fault();
}

// Backdrop card or scene, before the frame's own draw (render thread, inside the guard). A fault keeps it black.
void backdrop_frame(uint64_t renderer)
{
    if (!backdrop::render_due()) {
        return;
    }
    if (guard::call(run_backdrop, &renderer) == guard::FAULTED) {
        guard::call(run_restore, nullptr);
        guard::call(run_backdrop_restore, nullptr);
        backdrop::note_fault();
        bump(g_counters.faults);
        event(EV_FAULT);
    }
}

// ---- the main menu diorama (render thread) ----
diorama::menu_state g_dio_state;
diorama::labels_record g_dio_labels;
diorama::party_record g_dio_party;
diorama::footer_record g_dio_footer;

struct dio_job {
    uint64_t renderer;
    uint64_t now;
    int32_t result;
    uint32_t finished;
    uint32_t footer;
    uint32_t reserved;
    diorama_scene::output out;
    gpu::frame_info info;
};

void run_dio_job(void* arg)
{
    dio_job& j = *static_cast<dio_job*>(arg);
    theme::take_pending();
    const gpu::status_view gs = gpu::status();
    const space sp = make_space(gs.last_w, gs.last_h);
    font::set_pixel_scale(sp.scale > 0.0f ? sp.scale : 1.0f);
    const uint32_t icon_id = icons::active();
    gpu::want_icons(icon_id);
    g_batch.clear();
    g_batch.alpha = 1.0f;
    diorama_scene::input in = {};
    in.edge = margins_of(sp);
    in.state = &g_dio_state;
    in.labels = &g_dio_labels;
    in.party = &g_dio_party;
    in.footer = j.footer != 0 ? &g_dio_footer : nullptr;
    in.now = j.now;
    in.icon_set = gpu::icons_ready(icon_id) ? icons::get(icon_id) : nullptr;
    in.theme_icons = icons::choice() == ILC_STATUS_ICONS_OURS ? 1 : 0;
    diorama_scene::compose(g_batch, in, &j.out);
    j.result = gpu::frame(j.renderer, g_batch, &j.info);
    j.finished = 1;
}

void note_result(int32_t r, const gpu::frame_info& info);

// True when the frame was the diorama's (drawn or refused); the caller returns RUN_ORIGINAL.
bool diorama_frame(patch::ctx* c, uint64_t now)
{
    if (!diorama::begin(now, &g_dio_state, &g_dio_labels, &g_dio_party)) {
        return false;
    }
    frontend::presenter::break_run();
    dio_job j = {};
    j.renderer = c->rcx;
    j.now = now;
    j.footer = diorama::read_footer(now, &g_dio_footer) ? 1u : 0u;
    const int32_t r = guard::call(run_dio_job, &j);
    if (r == guard::FAULTED) {
        guard::call(run_restore, nullptr);
        bump(g_counters.faults);
        event(EV_FAULT);
        __atomic_store_n(&g_dead, 1u, __ATOMIC_RELEASE);
        patch::fault_subsystem(ILC_SUBSYS_RENDER);
        frontend::presenter::note_drawn(0);
        return true;
    }
    if (r != guard::RETURNED || j.finished == 0) {
        bump(g_counters.busy);
        return true;
    }
    note_result(j.result, j.info);
    if (j.result == gpu::DRAWN || j.result == gpu::READY) {
        diorama::note_drawn(now);
    }
    return true;
}

// ---- the title screen (render thread) ----
struct title_job {
    uint64_t renderer;
    title::screen::look look;
    bool empty;
    bool ready;
    int32_t result;
    uint32_t finished;
    gpu::frame_info info;
};

void run_title_job(void* arg)
{
    title_job& j = *static_cast<title_job*>(arg);
    theme::take_pending();
    const gpu::status_view gs = gpu::status();
    const space sp = make_space(gs.last_w, gs.last_h);
    font::set_pixel_scale(sp.scale > 0.0f ? sp.scale : 1.0f);
    const title::art::sheet& s = *title::art::ready();
    const gpu::picture p = {s.w, s.h, title::art::LEVELS, s.level};
    gpu::want_picture(&p);
    g_batch.clear();
    if (!j.empty) {
        title::screen::compose(g_batch, j.look, s, margins_of(sp));
    }
    j.result = gpu::frame(j.renderer, g_batch, &j.info);
    j.ready = gpu::picture_ready();
    j.finished = 1;
}

// True when the frame was the title's (drawn or refused).
bool title_frame(patch::ctx* c, uint64_t now)
{
    title_job j = {};
    if (!title::screen::begin(now, &j.look, &j.empty)) {
        return false;
    }
    frontend::presenter::break_run();
    j.renderer = c->rcx;
    const int32_t r = guard::call(run_title_job, &j);
    if (r == guard::FAULTED) {
        guard::call(run_restore, nullptr);
        bump(g_counters.faults);
        event(EV_FAULT);
        __atomic_store_n(&g_dead, 1u, __ATOMIC_RELEASE);
        patch::fault_subsystem(ILC_SUBSYS_RENDER);
        return true;
    }
    if (r != guard::RETURNED || j.finished == 0) {
        bump(g_counters.busy);
        return true;
    }
    note_result(j.result, j.info);
    title::screen::drawn((j.result == gpu::DRAWN || j.result == gpu::READY) && j.ready, now);
    return true;
}

// The guests' menus may be presented this frame: co-op on, FIREWALL_MENUS live, a fresh view and snapshot of this
// epoch (copied into g_view / g_snap; a torn copy is tried once more, never waited for).
bool menus_presentable(uint32_t epoch, uint64_t now)
{
    if (!patch::subsystem_live(ILC_SUBSYS_FIREWALL_MENUS) || control::current_state() != control::STATE_ON) {
        return false;
    }
    bool got = false;
    for (uint32_t k = 0; k < 2 && !got; ++k) {
        got = md::read(g_view);
    }
    if (!got || g_view.head.epoch != epoch || epoch == 0 || !fresh(g_view.built_ms, now, md::VIEW_STALE_MS)) {
        bump(g_counters.no_view);
        return false;
    }
    got = false;
    for (uint32_t k = 0; k < 2 && !got; ++k) {
        got = hud::snapshot::read(g_snap);
    }
    if (!got || g_snap.head.epoch != epoch || !fresh(g_snap.sampled_ms, now, hud::SNAPSHOT_STALE_MS) ||
        (g_snap.head.flags & hud::SNAP_WORLD) == 0 || g_snap.layout >= hud::LAYOUT_COUNT) {
        bump(g_counters.no_snapshot);
        return false;
    }
    return true;
}

bool fresh_pair(uint32_t got_epoch, uint32_t epoch, uint64_t built, uint64_t now, uint64_t limit)
{
    return got_epoch == epoch && epoch != 0 && fresh(built, now, limit);
}

// The HUD elements' inputs this frame: co-op on, RENDER live, a fresh HUD snapshot of this epoch (read here unless the
// menus already did), then whatever else is fresh. Each element draws only from what it has (hud_scene.h).
uint32_t hud_presentable(uint32_t epoch, uint64_t now, bool snap_read, bool view_read, uint8_t* boss_gauge)
{
    *boss_gauge = 0;
    if (control::current_state() != control::STATE_ON || !patch::subsystem_live(ILC_SUBSYS_RENDER) || epoch == 0) {
        return 0;
    }
    if (!snap_read) {
        bool got = false;
        for (uint32_t k = 0; k < 2 && !got; ++k) {
            got = hud::snapshot::read(g_snap);
        }
        if (!got || g_snap.head.epoch != epoch || !fresh(g_snap.sampled_ms, now, hud::SNAPSHOT_STALE_MS) ||
            (g_snap.head.flags & hud::SNAP_WORLD) == 0) {
            return 0;
        }
    }
    *boss_gauge = (g_snap.head.flags & hud::SNAP_BOSS_GAUGE) != 0 ? 1 : 0;
    uint32_t have = HAVE_SNAP;
    if (view_read) {
        have |= HAVE_MENUS;
    }
    if (hud::party_rows::read(&g_rows) &&
        fresh_pair(g_rows.head.epoch, epoch, g_rows.sampled_ms, now, hud::party_rows::RECORD_STALE_MS)) {
        have |= HAVE_ROWS;
    }
    if (feed::read(g_feed) && fresh_pair(g_feed.head.epoch, epoch, g_feed.built_ms, now, feed::STALE_MS)) {
        have |= HAVE_FEED;
    }
    if (hud::target_info::enabled() && hud::target_info::latest(g_ti) &&
        fresh_pair(g_ti.head.epoch, epoch, g_ti.built_ms, now, hud::target_info::LIVE_MS)) {
        have |= HAVE_TI;
    }
    if (hud::battle_log::current().enabled != 0 && hud::battle_log::latest(g_log) &&
        fresh_pair(g_log.head.epoch, epoch, g_log.built_ms, now, hud::battle_log::LIVE_MS)) {
        if (g_log.fade_s == 0) {
            g_log.fade_s = static_cast<uint8_t>(hud_scene::LOG_LIFE_MS / 1000);   // the overlay's faster fade
        }
        have |= HAVE_LOG;
    }
    if (states::read(g_states) && fresh_pair(g_states.head.epoch, epoch, g_states.built_ms, now, states::STALE_MS)) {
        have |= HAVE_STATES;
    }
    if (!hud::party_rows::enabled()) {
        have &= ~(HAVE_ROWS | HAVE_FEED);   // the party list off: no rows (and party_on 0: nothing drawn)
    }
    return have;
}

void note_result(int32_t r, const gpu::frame_info& info)
{
    store(g_counters.last_result, static_cast<uint64_t>(static_cast<uint32_t>(r)));
    switch (r) {
    case gpu::DRAWN:
        if (load(g_counters.drawn) == 0) {
            store(g_counters.bb_w, info.w);
            store(g_counters.bb_h, info.h);
            store(g_counters.bb_format, info.format);
            event(EV_FIRST_FRAME);
        }
        bump(g_counters.drawn);
        store(g_counters.quads_last, info.quads);
        return;
    case gpu::READY: bump(g_counters.ready); return;
    case gpu::NO_RENDERER: event(EV_NO_RENDERER); break;
    case gpu::MISMATCH: event(EV_MISMATCH); break;
    case gpu::CREATE_FAILED: event(EV_CREATE_FAILED); break;
    case gpu::DEVICE_REMOVED: event(EV_DEVICE_REMOVED); break;
    case gpu::BAD_BACK_BUFFER:
        store(g_counters.bb_w, info.w);
        store(g_counters.bb_h, info.h);
        store(g_counters.bb_format, info.format);
        event(EV_BAD_BACK_BUFFER);
        break;
    default: event(EV_GPU_OTHER); break;
    }
    bump(g_counters.failures);
}

void note_cost(uint64_t started)
{
    const uint64_t us = to_us(qpc() - started);
    store(g_counters.cost_us_last, us);
    if (us > load(g_counters.cost_us_max)) {
        store(g_counters.cost_us_max, us);   // one writer: the render thread
    }
    __atomic_add_fetch(&g_counters.cost_us_total, us, __ATOMIC_RELAXED);
}

void note_interval(uint64_t now_ticks)
{
    if (g_last_call != 0 && now_ticks > g_last_call) {
        const uint64_t dt = to_us(now_ticks - g_last_call);
        if (dt < 1000000) {
            const uint64_t prev = load(g_counters.frame_us);
            store(g_counters.frame_us, prev == 0 ? dt : prev + (static_cast<int64_t>(dt - prev) / 8));
        }
    }
    g_last_call = now_ticks;
}

// ---- co-op thread: what gets logged ---------------------------------------------------------------------------------------
uint64_t g_logged = 0;        // event bits already written
uint64_t g_report_ms = 0;
uint32_t g_hook_logged = 0;   // the not-hooked lines

const char* format_name(uint64_t f)
{
    switch (f) {
    case 28: return "R8G8B8A8_UNORM";
    case 29: return "R8G8B8A8_UNORM_SRGB";
    case 87: return "B8G8R8A8_UNORM";
    case 91: return "B8G8R8A8_UNORM_SRGB";
    case 24: return "R10G10B10A2_UNORM";
    case 10: return "R16G16B16A16_FLOAT";
    default: return "other";
    }
}

void log_events()
{
    const uint64_t ev = load(g_counters.events);
    const uint64_t added = ev & ~g_logged;
    if (added == 0) {
        return;
    }
    g_logged |= added;
    const gpu::status_view gs = gpu::status();
    if ((added & EV_FIRST_FRAME) != 0) {
        log::line l;
        l.s("overlay: first frame drawn, back buffer ").u(load(g_counters.bb_w)).s("x").u(load(g_counters.bb_h)).s(" ")
            .s(format_name(load(g_counters.bb_format))).s(" (format ").u(load(g_counters.bb_format)).s(")");
        log::post(log::INFO, l);
    }
    if ((added & EV_CREATE_FAILED) != 0) {
        log::line l;
        l.s("overlay: could not create its ").s(gpu::object_name(gs.failed_object)).s(" (hr ")
            .x(static_cast<uint32_t>(gs.failed_hr)).s("): nothing is drawn on this device and the guests' menus stay idle");
        log::post(log::ERR, l);
    }
    if ((added & EV_MISMATCH) != 0) {
        log::post(log::WARNING, "overlay: the swap chain's device is not the renderer's: nothing is drawn");
    }
    if ((added & EV_BAD_BACK_BUFFER) != 0) {
        log::line l;
        l.s("overlay: back buffer ").u(load(g_counters.bb_w)).s("x").u(load(g_counters.bb_h)).s(" format ")
            .u(load(g_counters.bb_format)).s(" is smaller than 640x360 or not drawable: nothing is drawn");
        log::post(log::WARNING, l);
    }
    if ((added & EV_NO_RENDERER) != 0) {
        log::post(log::WARNING, "overlay: the renderer's device, context or swap chain field is empty: nothing drawn");
    }
    if ((added & EV_DEVICE_REMOVED) != 0) {
        log::post(log::WARNING, "overlay: the D3D11 device was removed: nothing is drawn");
    }
    if ((added & EV_GPU_OTHER) != 0) {
        log::line l;
        l.s("overlay: a frame was not drawn (").s(gpu::result_name(static_cast<int32_t>(load(g_counters.last_result))))
            .s(")");
        log::post(log::WARNING, l);
    }
    if ((added & EV_FAULT) != 0) {
        const guard::fault_view f = guard::last_fault();
        log::line l;
        l.s("overlay: fault while drawing (code ").x(f.code).s(" at ").x(f.rip)
            .s("): pipeline state put back, RENDER latched off, the guests' menus stay idle");
        log::post(log::ERR, l);
    }
}

void report(uint64_t now)
{
    // One topic per line, each well under log::LINE_MAX (200 bytes with the 22-byte prefix): longer lines are cut.
    const uint64_t calls = load(g_counters.drawn);
    const uint64_t avg = calls != 0 ? load(g_counters.cost_us_total) / calls : 0;
    const gpu::status_view gs = gpu::status();
    const status_view st = status();
    log::line a;
    a.s("overlay: ").s(st.row_hooked != 0 ? "hooked" : "not hooked").s(", device ")
        .s(gs.failed_object != 0 ? "failed" : (gs.ready != 0 ? "ready" : "none yet")).s(", back buffer ")
        .u(gs.last_w).s("x").u(gs.last_h).s(" fmt ").u(gs.last_format).s("; test card ")
        .s(st.test_card != 0 ? "on" : "off");
    log::post(log::INFO, a);
    log::line a2;
    a2.s("overlay frames: drawn ").u(calls).s(", empty ").u(load(g_counters.ready)).s(", HUD hidden ")
        .u(load(g_counters.hidden)).s(", idle ").u(load(g_counters.idle)).s(", busy ").u(load(g_counters.busy))
        .s(", refused ").u(load(g_counters.failures)).s(", faults ").u(load(g_counters.faults));
    log::post(log::INFO, a2);
    log::line b;
    b.s("overlay cost: last ").u(load(g_counters.cost_us_last)).s(" us, avg ").u(avg).s(" us, max ")
        .u(load(g_counters.cost_us_max)).s(" us; frame ").u(load(g_counters.frame_us)).s(" us; quads ")
        .u(load(g_counters.quads_last));
    log::post(log::INFO, b);
    const uint64_t hud = load(g_counters.hud_ms);
    const uint64_t present = presented_ms();
    log::line c;
    c.s("overlay live: ").s(live(now) ? "yes" : "no").s(", field ").s(field_open_now() ? "open" : "closed")
        .s(", heartbeat age ").u(hud != 0 && now >= hud ? now - hud : 0).s(" ms, presented age ")
        .u(present != 0 && now >= present ? now - present : 0).s(" ms; beats HD-01 ").u(load(g_counters.heartbeats))
        .s(", UI tick ").u(load(g_counters.tick_heartbeats)).s(", picker beats ").u(load(g_counters.picker_beats))
        .s(", wipe beats ").u(load(g_counters.wipe_beats));
    log::post(log::INFO, c);
    log::line c2;
    c2.s("overlay menus: stamps ").u(load(g_counters.stamps)).s(", windows ").u(load(g_counters.windows))
        .s(", left out ").u(load(g_counters.dropped_frames)).s("; no view ").u(load(g_counters.no_view))
        .s(", no snapshot ").u(load(g_counters.no_snapshot));
    log::post(log::INFO, c2);
    log::line d;
    d.s("overlay HUD quads: party ").u(load(g_counters.hud_quads_party)).s(", target ")
        .u(load(g_counters.hud_quads_target)).s(", log ").u(load(g_counters.hud_quads_log)).s("; refused ")
        .u(load(g_counters.hud_refused)).s("; given back to the game (party 1, target 4, log 8) ")
        .x(hide::status().unserved & ~(1u << hide::ELEM_HELP));
    log::post(log::INFO, d);
    const hide::status_view hs = hide::status();
    log::line e;
    e.s("overlay vanilla pieces: hidden ").x(hs.held).s(", wanted ").x(hs.wanted)
        .s(" (party 1, help 2|4, target 8, log B 0x10, log A 0x20, chain 0x40, minimap 0x80), over heads ")
        .s(hs.overhead != 0 ? "hidden" : "drawn").s("; pins ")
        .s(hs.pins == 1 ? "ok" : (hs.pins == 2 ? "OFF" : "unknown")).s(", log box pin ")
        .s(hs.own == 1 ? "ok" : (hs.own == 2 ? "OFF" : "unknown"));
    log::post(log::INFO, e);
    if (hide::forced() && !never_draw::ready()) {
        log::post(log::INFO, "overlay vanilla pieces: cannot be hidden, the never-draw switch (DN-01) is not armed");
    }
    const diorama::status_view ds = diorama::status();
    const diorama::counters* dc = diorama::stats();
    log::line e2;
    e2.s("overlay main menu: ").s(diorama::enabled() ? "diorama" : "vanilla").s(", open ").u(ds.open).s(", drawing ")
        .u(ds.drawing).s(", never drawn ").x(ds.held).s(" (list 1, panel 2, layer 4; ").u(ds.entries)
        .s(" entries), why ").x(ds.why).s("; frames ").u(load(dc->frames)).s(", silent ")
        .u(load(dc->silent_restores));
    log::post(log::INFO, e2);
    const never_draw::counters* nc = never_draw::stats();
    log::line e3;
    e3.s("overlay never-draw (DN-01): ").s(never_draw::ready() ? "armed" : "NOT armed").s(", skipped own ")
        .u(load(nc->skipped_own)).s(", subtree ").u(load(nc->skipped_subtree)).s(", stale ").u(load(nc->stale))
        .s(", publishes ").u(load(nc->publishes));
    log::post(log::INFO, e3);
    const diorama_stage::status_view ss = diorama_stage::status();
    const diorama_stage::counters* sc = diorama_stage::stats();
    log::line e4;
    e4.s("overlay main menu stage: ").s(ss.armed != 0 ? "armed" : "NOT armed").s(", stale ").u(load(sc->stale))
        .s(", copies ").u(ss.copies).s(", bands held ").u(ss.bands).s(" (").u(load(sc->band_publishes))
        .s(" sets), live ").u(ss.live).s(", why ").x(ss.why);
    log::post(log::INFO, e4);
    log::line e5;
    e5.s("overlay main menu stage frames: cleared ").u(load(sc->cleared)).s(", drawn ").u(load(sc->drawn))
        .s(", passes ").u(load(sc->chr_passes)).s(", created ").u(load(sc->created)).s(", failed ")
        .u(load(sc->create_failed)).s(", released ").u(load(sc->released)).s(", moved ").u(load(sc->moved))
        .s(", gallery ").u(load(sc->gallery));
    log::post(log::INFO, e5);
    log::line e6;
    e6.s("overlay main menu stage readiness: motion waits ").u(load(sc->motion_waits))
        .s(", made without the base bank ").u(load(sc->motion_gave_up)).s(", weapons attached late ")
        .u(load(sc->weapon_late)).s(", party slot unreadable ").u(load(sc->party_unread));
    log::post(log::INFO, e6);
    const frontend::presenter::run_view r = frontend::presenter::run();
    log::line f;
    frontend::p1_diag pd;
    frontend::read_p1_diag(&pd);
    const firewall::counters* fwc = firewall::stats();
    f.s("overlay P1: menu ").s(frontend::p1_native() ? "vanilla" : "overlay").s(", run ").u(r.frames).s(", missed ")
        .u(r.missed).s("; prompt ").s(firewall::p1_prompt_ready() ? "ready" : "not ready").s(", why ")
        .x(firewall::p1_prompt_why()).s(" (1 off, 2 driver, 4 vanilla, 8 menu, 0x10 none, 0x20 foe)");
    log::post(log::INFO, f);
    log::line f2;
    f2.s("overlay P1 arm: why ").x(pd.why).s(", streak ").u(pd.streak_ms).s(" ms, hold ").u(pd.hold_ms)
        .s(" ms, quick ").u(pd.quick);
    log::post(log::INFO, f2);
    log::post(log::INFO, "overlay P1 arm why: 1 native, 2 hold, 4 latch, 8 undrawn, 0x10 streak, 0x20 presenter, "
                         "0x40 layer, 0x80 live, 0x100 refused, 0x200 off");
    log::line f3;
    f3.s("overlay P1 block: vanilla battle menu ").s(pd.blocked != 0 ? "blocked" : "allowed").s(", field ")
        .s(pd.field_open != 0 ? "open" : "closed").s(", unowned ").u(pd.unowned_ms).s(" ms, refused ids 1/4 ")
        .u(load(fwc->refused_battle));
    log::post(log::INFO, f3);
    log::line f4;
    f4.s("overlay P1 press latch: ").s(pd.latch_pending != 0 ? "pending" : "none").s(", age ").u(pd.latch_age_ms)
        .s(" ms, latched ").u(pd.latch.latched).s(", fired ").u(pd.latch.fired).s(", expired ").u(pd.latch.expired);
    log::post(log::INFO, f4);
    // Cumulative totals: consecutive reports give the deltas. The isolation counters show whether P1's pad is
    // neutral-blocked.
    const firewall::counters* fw = firewall::stats();
    const isolation::counters* iso = isolation::stats();
    log::line g;
    g.s("input path: fw masked ").u(load(fw->masked)).s(", pulsed ").u(load(fw->pulsed))
        .s(", D-pad kept left ").u(load(fw->left_masked)).s(" right ").u(load(fw->right_masked))
        .s("; gates refused FG-01/03/05 ").u(load(fw->refused[0])).s("/").u(load(fw->refused[2])).s("/")
        .u(load(fw->refused[4])).s("; iso masked ").u(load(iso->masked))
        .s(", passed ").u(load(iso->passed)).s(", subst ").u(load(iso->substituted))
        .s(", host ").u(load(iso->host_changes));
    log::post(log::INFO, g);
}

}  // namespace

// ---- boot -------------------------------------------------------------------------------------------------------------
bool test_attach(uintptr_t image_base)
{
    g_base = image_base;
    backdrop::attach(image_base);
    menu_aa::attach(image_base);
    look::attach(image_base);
    LARGE_INTEGER hz;
    g_qpc_hz = QueryPerformanceFrequency(&hz) ? hz.QuadPart : 0;
    // The theme's default atlas: made by theme::attach at the boot (host tests: by prepare_atlas, without a themes folder).
    const bool ok = gpu::prepare_atlas() && guard::attach();
    __atomic_store_n(&g_attached, ok ? 1u : 0u, __ATOMIC_RELEASE);
    return ok;
}

bool attach(uintptr_t image_base)
{
    const uint32_t row = static_cast<uint32_t>(ROW_OV);
    bool ok = test_attach(image_base) && patch::set_handler(row, frame_hook) && patch::set_site_armed(row, true);
    if (!ok) {
        patch::set_site_armed(row, false);
        __atomic_store_n(&g_attached, 0u, __ATOMIC_RELEASE);
    }
    return ok;
}

void configure_from_settings(const ilc_settings& s)
{
    theme::configure_from_settings(s);   // read on the co-op thread, applied at a frame boundary
    diorama::configure_from_settings(s);
    backdrop::configure_from_settings(s);
    menu_aa::configure_from_settings(s);
    look::configure_from_settings(s);
    hide::set_forced(s.vanilla_hud == ILC_VANILLA_HUD_FORCED_OFF);
    icons::configure_from_settings(s);   // the set is loaded in step()
    // Generation 0 is the native defaults record: the test card stays off until the player's settings say otherwise.
    const bool dev = s.header.generation != 0 && s.developer != 0;
    __atomic_store_n(&g_developer, dev ? 1u : 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&g_test_card, dev && s.hud_test_draw != 0 ? 1u : 0u, __ATOMIC_RELEASE);
}

// ---- overlay_live (any thread) ---------------------------------------------------------------------------------------------
bool field_open_now()
{
    namespace tf = hud::target_info::giveback::facts;
    namespace gf = session::facts;
    uint32_t command_actor = 0, command_flag = 0;
    uint64_t pause_a = 1, pause_b = 1;
    return load_game(&command_flag, reinterpret_cast<const void*>(game(gf::COMMAND_FLAG)), sizeof(command_flag)) &&
           load_game(&command_actor, reinterpret_cast<const void*>(game(gf::COMMAND_ACTOR)), sizeof(command_actor)) &&
           hide::field_ui(command_flag, command_actor) &&
           load_game(&pause_a, reinterpret_cast<const void*>(game(tf::PAUSE_PRIMARY)), sizeof(pause_a)) && pause_a == 0 &&
           load_game(&pause_b, reinterpret_cast<const void*>(game(tf::PAUSE_SECONDARY)), sizeof(pause_b)) && pause_b == 0;
}

bool live(uint64_t now_ms)
{
    const int32_t forced = __atomic_load_n(&g_force_live, __ATOMIC_ACQUIRE);
    if (forced >= 0) {
        return forced != 0;
    }
    return __atomic_load_n(&g_attached, __ATOMIC_ACQUIRE) != 0 && __atomic_load_n(&g_dead, __ATOMIC_ACQUIRE) == 0 &&
           control::current_state() == control::STATE_ON && patch::subsystem_live(ILC_SUBSYS_RENDER) &&
           fresh(__atomic_load_n(&g_present_ms, __ATOMIC_ACQUIRE), now_ms, LIVE_MS) &&
           fresh(__atomic_load_n(&g_counters.hud_ms, __ATOMIC_ACQUIRE), now_ms, LIVE_MS) && hud_open_now(now_ms);
}

bool usable()
{
    return __atomic_load_n(&g_attached, __ATOMIC_ACQUIRE) != 0 && __atomic_load_n(&g_dead, __ATOMIC_ACQUIRE) == 0 &&
           patch::subsystem_live(ILC_SUBSYS_RENDER);
}

live_streak live_track(uint64_t now_ms)
{
    if (live(now_ms)) {
        if (g_streak.since == 0 || g_streak.last == 0 || now_ms < g_streak.last || now_ms - g_streak.last > LIVE_MS) {
            g_streak.since = now_ms != 0 ? now_ms : 1;
        }
        g_streak.last = now_ms != 0 ? now_ms : 1;
    } else if (g_streak.last == 0 || now_ms < g_streak.last || now_ms - g_streak.last > LIVE_MS) {
        g_streak.since = 0;   // not live for longer than the hysteresis: the streak ends
    }
    return g_streak;
}

void live_restart()
{
    g_streak = live_streak{};
}

uint64_t presented_ms()
{
    return __atomic_load_n(&g_present_ms, __ATOMIC_ACQUIRE);
}

// ---- the HUD heartbeat (game thread, HD-01) -------------------------------------------------------------------------------
void note_hud(uint64_t manager, uint64_t context)
{
    if (__atomic_load_n(&g_attached, __ATOMIC_ACQUIRE) == 0 || manager == 0 || context == 0 || !field_open_now()) {
        return;   // a menu or the pause screen is up while the HUD fades out
    }
    uint32_t ready = 0;
    uint32_t flags = 0;
    if (!load_game(&ready, reinterpret_cast<const void*>(game(hf::UI_READY)), sizeof(ready)) || ready == 0 ||
        !load_game(&flags, reinterpret_cast<const void*>(game(sf::RENDER_FLAGS)), sizeof(flags)) ||
        (flags & sf::RENDER_UI) == 0) {
        return;
    }
    // The HUD root's context (a window's context stays set while its children draw): its alpha is the HUD's fade.
    uint64_t window = manager;
    uint64_t root_context = context;
    for (uint32_t depth = 0; depth < hf::ANCESTORS_MAX; ++depth) {
        uint64_t parent = 0;
        uint64_t parent_context = 0;
        if (!load_game(&parent, reinterpret_cast<const void*>(window + hf::WINDOW_PARENT), sizeof(parent)) ||
            parent == 0) {
            break;
        }
        if (!load_game(&parent_context, reinterpret_cast<const void*>(parent + hf::WINDOW_CONTEXT),
                       sizeof(parent_context)) ||
            parent_context == 0) {
            break;
        }
        window = parent;
        root_context = parent_context;
    }
    int16_t alpha = 0;
    if (!load_game(&alpha, reinterpret_cast<const void*>(root_context + hf::CONTEXT_ALPHA), sizeof(alpha)) ||
        alpha <= 0) {
        return;
    }
    store(g_counters.hud_alpha, static_cast<uint64_t>(alpha));
    __atomic_store_n(&g_counters.hud_ms, patch::now_ms(), __ATOMIC_RELEASE);
    bump(g_counters.heartbeats);
}

bool log_replaces_native(uint64_t now_ms)
{
    return hud::battle_log::current().enabled != 0 && !hide::unserved(hide::ELEM_LOG) && live(now_ms);
}

// ---- the heartbeat's second source (game thread, UI tick; see overlay.h) ------------------------------------------------------
void note_ui_tick()
{
    namespace tf = hud::target_info::giveback::facts;
    namespace gf = session::facts;
    if (__atomic_load_n(&g_attached, __ATOMIC_ACQUIRE) == 0) {
        return;
    }
    const auto u32_at = [](uint64_t va, uint32_t* out) {
        return load_game(out, reinterpret_cast<const void*>(game(va)), sizeof(*out));
    };
    const auto u64_at = [](uint64_t address, uint64_t* out) {
        return load_game(out, reinterpret_cast<const void*>(address), sizeof(*out));
    };
    uint32_t ready = 0, flags = 0, command_actor = 0, command_flag = 0;
    uint64_t pause_a = 1, pause_b = 1, manager = 0;
    if (!u32_at(hf::UI_READY, &ready) || ready == 0 || !u32_at(sf::RENDER_FLAGS, &flags) ||
        (flags & sf::RENDER_UI) == 0 || !u64_at(game(tf::PAUSE_PRIMARY), &pause_a) || pause_a != 0 ||
        !u64_at(game(tf::PAUSE_SECONDARY), &pause_b) || pause_b != 0 || !u32_at(gf::COMMAND_ACTOR, &command_actor) ||
        !u32_at(gf::COMMAND_FLAG, &command_flag)) {
        return;
    }
    if (!hide::field_ui(command_flag, command_actor)) {
        return;   // the main menu, the map, a shop, dialogue: not the HUD
    }
    uint64_t hud_handler = 0;
    uint32_t hud_flags = 0;
    uint8_t hud_alpha = 0;
    if (!u64_at(game(tf::UI_MANAGER_PTR), &manager) || manager == 0 ||
        !u64_at(manager + tf::UI_HUD, &hud_handler) || hud_handler != game(tf::HUD_HANDLER) ||
        !load_game(&hud_flags, reinterpret_cast<const void*>(manager + tf::UI_HUD + WINDOW_FLAGS), sizeof(hud_flags)) ||
        (hud_flags & WINDOW_DRAW_MASK) != WINDOW_DRAWN ||
        !load_game(&hud_alpha, reinterpret_cast<const void*>(manager + tf::UI_HUD + WINDOW_ALPHA), sizeof(hud_alpha)) ||
        hud_alpha == 0) {
        return;
    }
    // The HUD window's own alpha (the HUD's fade as this tick sees it), not HD-01's last reading.
    store(g_counters.hud_alpha, hud_alpha);
    __atomic_store_n(&g_counters.hud_ms, patch::now_ms(), __ATOMIC_RELEASE);
    bump(g_counters.tick_heartbeats);
}

// ---- the stock leader picker (game thread, UI tick; see overlay.h) --------------------------------------------------------
bool picker_gate(const picker_in& in)
{
    return in.command_flag == 1 &&
           (in.command_actor & session::facts::FRONTEND_ID_MASK) == session::facts::FRONTEND_LEADER &&
           in.pause_a == 0 && in.pause_b == 0 && (in.render_flags & sf::RENDER_UI) != 0 && in.panel != 0 &&
           in.panel_handler == in.expected && (in.panel_flags & WINDOW_SHOWN) != 0 &&
           (in.panel_flags & WINDOW_DYING) == 0 && in.panel_alpha != 0;
}

// The party id behind an actor handle, through the actor's battle record; no position check, so a KO body resolves.
static uint32_t member_of_handle(uint32_t handle)
{
    namespace gf = session::facts;
    const auto ptr_at = [](uint64_t address, uint64_t* out) {
        return load_game(out, reinterpret_cast<const void*>(address), sizeof(*out));
    };
    const uint32_t index = handle & gf::HANDLE_INDEX_MASK;
    uint64_t manager = 0;
    uint64_t entry = 0;
    uint64_t actor = 0;
    uint64_t record = 0;
    uint64_t state = 0;
    uint32_t count = 0;
    uint32_t held = 0;
    if (!ptr_at(game(gf::ACTOR_MANAGER_PTR), &manager) || manager == 0 ||
        !load_game(&count, reinterpret_cast<const void*>(manager + gf::ACTOR_COUNT), sizeof(count)) ||
        count > gf::ACTOR_COUNT_MAX || index >= count ||
        !ptr_at(manager + gf::ACTOR_ENTRIES + uint64_t{index} * 8, &entry) || entry == 0 ||
        !ptr_at(entry + gf::ENTRY_ACTOR, &actor) || actor == 0 ||
        !load_game(&held, reinterpret_cast<const void*>(actor + gf::ACTOR_HANDLE), sizeof(held)) || held != handle ||
        !ptr_at(actor + gf::ACTOR_BATTLE, &record) || !ptr_at(game(sf::BATTLE_STATE_PTR), &state) || state == 0 ||
        record < state + sf::MEMBER_RECORDS) {
        return sf::MEMBER_NONE;
    }
    const uint64_t offset = record - (state + sf::MEMBER_RECORDS);
    if (offset % sf::MEMBER_RECORD_SIZE != 0 || offset / sf::MEMBER_RECORD_SIZE >= sf::MEMBER_IDS) {
        return sf::MEMBER_NONE;
    }
    return static_cast<uint32_t>(offset / sf::MEMBER_RECORD_SIZE);
}

void note_picker_tick()
{
    namespace tf = hud::target_info::giveback::facts;
    namespace gf = session::facts;
    if (__atomic_load_n(&g_attached, __ATOMIC_ACQUIRE) == 0) {
        return;
    }
    const auto u32_at = [](uint64_t va, uint32_t* out) {
        return load_game(out, reinterpret_cast<const void*>(game(va)), sizeof(*out));
    };
    const auto u64_at = [](uint64_t address, uint64_t* out) {
        return load_game(out, reinterpret_cast<const void*>(address), sizeof(*out));
    };
    picker_in in = {};
    in.pause_a = in.pause_b = 1;
    in.expected = game(hide::facts::PARTY_HANDLER);
    uint64_t manager = 0;
    if (!u32_at(gf::COMMAND_FLAG, &in.command_flag) || !u32_at(gf::COMMAND_ACTOR, &in.command_actor) ||
        in.command_flag != 1 ||
        (in.command_actor & gf::FRONTEND_ID_MASK) != gf::FRONTEND_LEADER || !u64_at(game(tf::PAUSE_PRIMARY), &in.pause_a) ||
        !u64_at(game(tf::PAUSE_SECONDARY), &in.pause_b) || !u32_at(sf::RENDER_FLAGS, &in.render_flags) ||
        !u64_at(game(hide::facts::UI_MANAGER_PTR), &manager) || manager == 0 ||
        !u64_at(manager + hide::facts::UI_PARTY_PANEL, &in.panel) || in.panel == 0 ||
        !u64_at(in.panel, &in.panel_handler) ||
        !load_game(&in.panel_flags, reinterpret_cast<const void*>(in.panel + WINDOW_FLAGS), sizeof(in.panel_flags)) ||
        !load_game(&in.panel_alpha, reinterpret_cast<const void*>(in.panel + WINDOW_ALPHA), sizeof(in.panel_alpha)) ||
        !picker_gate(in)) {
        if (__atomic_load_n(&g_picker_ms, __ATOMIC_RELAXED) != 0) {
            __atomic_store_n(&g_picker_ms, uint64_t{0}, __ATOMIC_RELEASE);   // the band leaves with the picker
            __atomic_store_n(&g_picker_handle, 0u, __ATOMIC_RELAXED);
            __atomic_store_n(&g_picker_member, uint32_t{sf::MEMBER_NONE}, __ATOMIC_RELAXED);
        }
        return;
    }
    const uint64_t now = patch::now_ms();
    store(g_counters.hud_alpha, in.panel_alpha);
    __atomic_store_n(&g_counters.hud_ms, now, __ATOMIC_RELEASE);
    bump(g_counters.picker_beats);
    int8_t row = -1;
    uint32_t handle = 0;
    if (!load_game(&row, reinterpret_cast<const void*>(in.panel + PANEL_CURSOR), sizeof(row)) || row < 0 ||
        row >= PANEL_ROWS ||
        !u32_at(PARTY_HUD + PARTY_HUD_HANDLE + static_cast<uint32_t>(row) * PARTY_HUD_STRIDE, &handle)) {
        handle = 0;
    }
    __atomic_store_n(&g_picker_member, handle != 0 ? member_of_handle(handle) : uint32_t{sf::MEMBER_NONE},
                     __ATOMIC_RELAXED);
    __atomic_store_n(&g_picker_handle, handle, __ATOMIC_RELAXED);
    __atomic_store_n(&g_picker_ms, now != 0 ? now : uint64_t{1}, __ATOMIC_RELEASE);
}

uint32_t picker_handle(uint64_t now_ms)
{
    return fresh(__atomic_load_n(&g_picker_ms, __ATOMIC_ACQUIRE), now_ms, LIVE_MS)
               ? __atomic_load_n(&g_picker_handle, __ATOMIC_RELAXED)
               : 0u;
}

void note_picker_shown(uint64_t now_ms)
{
    __atomic_store_n(&g_picker_shown_ms, now_ms != 0 ? now_ms : uint64_t{1}, __ATOMIC_RELEASE);
}

bool picker_shown(uint64_t now_ms)
{
    return fresh(__atomic_load_n(&g_picker_shown_ms, __ATOMIC_ACQUIRE), now_ms, LIVE_MS);
}

// ---- the party-wipe prompt (game thread, UI tick; see overlay.h) ------------------------------------------------------------
bool wipe_gate(const wipe_in& in)
{
    return in.command_flag == 1 && (in.command_actor & session::facts::FRONTEND_ID_MASK) == FRONTEND_WIPE &&
           in.pause_a == 0 && in.pause_b == 0 && (in.render_flags & sf::RENDER_UI) != 0 && in.panel != 0 &&
           in.panel_handler == in.expected && (in.panel_flags & WINDOW_SHOWN) != 0 &&
           (in.panel_flags & WINDOW_DYING) == 0 && in.panel_alpha != 0 && in.regulars != 0 && in.down == in.regulars;
}

namespace {

// Player characters in the current party's four slots and how many have fallen (KO or Stone), from their battle records. False on a
// failed read.
bool party_down_count(uint8_t* regulars, uint8_t* down)
{
    namespace gf = session::facts;
    *regulars = 0;
    *down = 0;
    uint64_t state = 0;
    if (!load_game(&state, reinterpret_cast<const void*>(game(sf::BATTLE_STATE_PTR)), sizeof(state)) || state == 0) {
        return false;
    }
    const uint64_t layout = state + gf::LAYOUT_TABLE + gf::LAYOUT_CURRENT * gf::LAYOUT_STRIDE;
    for (uint32_t k = 0; k < 4; ++k) {
        uint16_t m = gf::MEMBER_NONE;
        if (!load_game(&m, reinterpret_cast<const void*>(layout + k * sizeof(m)), sizeof(m))) {
            return false;   // u16 reads: the layout is only 2-aligned
        }
        if (m == gf::MEMBER_NONE || !gf::is_playable(m)) {
            continue;
        }
        const uint64_t record = state + gf::MEMBER_RECORDS + uint64_t{m} * gf::MEMBER_RECORD_SIZE;
        uint32_t hp = 0;
        uint32_t lasting = 0;
        uint32_t timed = 0;
        if (!load_game(&hp, reinterpret_cast<const void*>(record + gf::BATTLE_HP), sizeof(hp)) ||
            !load_game(&lasting, reinterpret_cast<const void*>(record + gf::BATTLE_STATUS_LASTING), sizeof(lasting)) ||
            !load_game(&timed, reinterpret_cast<const void*>(record + gf::BATTLE_STATUS_TIMED), sizeof(timed))) {
            return false;
        }
        ++*regulars;
        if (hp == 0 || ((lasting | timed) & (gf::ST_KO | gf::ST_STONE)) != 0) {
            ++*down;
        }
    }
    return true;
}

bool wipe_prompt_up()
{
    namespace tf = hud::target_info::giveback::facts;
    namespace gf = session::facts;
    uint32_t command_actor = 0, command_flag = 0;
    uint64_t pause_a = 1, pause_b = 1;
    return load_game(&command_flag, reinterpret_cast<const void*>(game(gf::COMMAND_FLAG)), sizeof(command_flag)) &&
           command_flag == 1 &&
           load_game(&command_actor, reinterpret_cast<const void*>(game(gf::COMMAND_ACTOR)), sizeof(command_actor)) &&
           (command_actor & gf::FRONTEND_ID_MASK) == FRONTEND_WIPE &&
           load_game(&pause_a, reinterpret_cast<const void*>(game(tf::PAUSE_PRIMARY)), sizeof(pause_a)) && pause_a == 0 &&
           load_game(&pause_b, reinterpret_cast<const void*>(game(tf::PAUSE_SECONDARY)), sizeof(pause_b)) && pause_b == 0;
}

}  // namespace

void note_wipe_tick()
{
    namespace tf = hud::target_info::giveback::facts;
    namespace gf = session::facts;
    if (__atomic_load_n(&g_attached, __ATOMIC_ACQUIRE) == 0) {
        return;
    }
    const auto u32_at = [](uint64_t va, uint32_t* out) {
        return load_game(out, reinterpret_cast<const void*>(game(va)), sizeof(*out));
    };
    const auto u64_at = [](uint64_t address, uint64_t* out) {
        return load_game(out, reinterpret_cast<const void*>(address), sizeof(*out));
    };
    wipe_in in = {};
    in.pause_a = in.pause_b = 1;
    in.expected = game(hide::facts::PARTY_HANDLER);
    uint64_t manager = 0;
    if (!u32_at(gf::COMMAND_FLAG, &in.command_flag) || in.command_flag != 1 ||
        !u32_at(gf::COMMAND_ACTOR, &in.command_actor) ||
        (in.command_actor & gf::FRONTEND_ID_MASK) != FRONTEND_WIPE || !u64_at(game(tf::PAUSE_PRIMARY), &in.pause_a) ||
        !u64_at(game(tf::PAUSE_SECONDARY), &in.pause_b) || !u32_at(sf::RENDER_FLAGS, &in.render_flags) ||
        !u64_at(game(hide::facts::UI_MANAGER_PTR), &manager) || manager == 0 ||
        !u64_at(manager + hide::facts::UI_PARTY_PANEL, &in.panel) || in.panel == 0 ||
        !u64_at(in.panel, &in.panel_handler) ||
        !load_game(&in.panel_flags, reinterpret_cast<const void*>(in.panel + WINDOW_FLAGS), sizeof(in.panel_flags)) ||
        !load_game(&in.panel_alpha, reinterpret_cast<const void*>(in.panel + WINDOW_ALPHA), sizeof(in.panel_alpha)) ||
        !party_down_count(&in.regulars, &in.down) || !wipe_gate(in)) {
        if (__atomic_load_n(&g_wipe_ms, __ATOMIC_RELAXED) != 0) {
            __atomic_store_n(&g_wipe_ms, uint64_t{0}, __ATOMIC_RELEASE);
        }
        return;
    }
    const uint64_t now = patch::now_ms();
    store(g_counters.hud_alpha, in.panel_alpha);
    __atomic_store_n(&g_counters.hud_ms, now, __ATOMIC_RELEASE);
    __atomic_store_n(&g_wipe_ms, now != 0 ? now : uint64_t{1}, __ATOMIC_RELEASE);
    bump(g_counters.wipe_beats);
}

bool wipe_open(uint64_t now_ms)
{
    return fresh(__atomic_load_n(&g_wipe_ms, __ATOMIC_ACQUIRE), now_ms, LIVE_MS) && wipe_prompt_up();
}

bool hud_open_now(uint64_t now_ms)
{
    return field_open_now() || wipe_open(now_ms);
}

bool hud_beating(uint64_t now_ms)
{
    return fresh(__atomic_load_n(&g_counters.hud_ms, __ATOMIC_ACQUIRE), now_ms, HUD_FRESH_MS) && hud_open_now(now_ms);
}

// ---- the frame hook (render thread) ----------------------------------------------------------------------------------------
int32_t frame_hook(patch::ctx* c, uint32_t epoch)
{
    const uint64_t started = qpc();
    note_interval(started);
    bump(g_counters.reached);
    {
        const uint64_t ms = patch::now_ms();
        __atomic_store_n(&g_frame_ms, ms != 0 ? ms : uint64_t{1}, __ATOMIC_RELEASE);
    }
    const uint32_t row = static_cast<uint32_t>(ROW_OV);
    // Every way out that presents nothing breaks the presenter's run (P1's arming needs an unbroken run).
    if (__atomic_load_n(&g_attached, __ATOMIC_ACQUIRE) == 0 || __atomic_load_n(&g_dead, __ATOMIC_ACQUIRE) != 0 ||
        !guard::ready() || c == nullptr) {
        bump(g_counters.declined);
        patch::note_declined(row);
        frontend::presenter::break_run();
        return patch::RUN_ORIGINAL;
    }
    const uint64_t now = patch::now_ms();
    backdrop_frame(c->rcx);
    if (title_frame(c, now)) {
        return patch::RUN_ORIGINAL;
    }
    if (diorama_frame(c, now)) {
        return patch::RUN_ORIGINAL;   // the main menu is the diorama's this frame
    }
    const uint64_t hud = __atomic_load_n(&g_counters.hud_ms, __ATOMIC_ACQUIRE);
    if (!fresh(hud, now, HUD_FRESH_MS) || !hud_open_now(now)) {
        // The game hides its HUD, or a menu or the pause screen is up while it still fades (read here so the overlay
        // leaves on that very frame).
        bump(g_counters.hidden);
        frontend::presenter::break_run();
        return patch::RUN_ORIGINAL;
    }
    float alpha = static_cast<float>(load(g_counters.hud_alpha)) / 128.0f;
    alpha = alpha > 1.0f ? 1.0f : alpha;
    job j = {};
    j.renderer = c->rcx;
    j.now = now;
    j.alpha = alpha;
    j.test_card = __atomic_load_n(&g_test_card, __ATOMIC_ACQUIRE);
    j.menus = menus_presentable(epoch, now) ? 1u : 0u;
    j.p1 = frontend::p1_native() ? 0u : 1u;   // read once: the co-op thread may flip it between frames
    j.hud = hud_presentable(epoch, now, j.menus != 0, j.menus != 0, &j.boss_gauge);
    // Off, the list draws nothing, so the vanilla panel is never hidden.
    j.party_on = hud::party_rows::enabled() && !hide::esper_out() ? 1 : 0;
    j.asks = online::prompt_shown(&g_asks, now) ? 1 : 0;
    j.votes = online::vote_shown(&g_votes) ? 1 : 0;
    j.picker_handle = picker_handle(now);
    j.picker_member = j.picker_handle != 0 ? __atomic_load_n(&g_picker_member, __ATOMIC_RELAXED)
                                           : uint32_t{sf::MEMBER_NONE};
    if (j.test_card == 0 && j.menus == 0 && j.hud == 0) {
        bump(g_counters.idle);
        frontend::presenter::break_run();
        return patch::RUN_ORIGINAL;
    }
    const int32_t r = guard::call(run_job, &j);
    if (r == guard::FAULTED) {
        guard::call(run_restore, nullptr);   // the game's pipeline state back, if the fault left ours bound
        bump(g_counters.faults);
        event(EV_FAULT);
        __atomic_store_n(&g_dead, 1u, __ATOMIC_RELEASE);
        patch::fault_subsystem(ILC_SUBSYS_RENDER);
        frontend::presenter::note_drawn(0);  // every seat's menu idles (P1's back to vanilla) from the next co-op beat
        return patch::RUN_ORIGINAL;
    }
    if (r != guard::RETURNED || j.finished == 0) {
        bump(g_counters.busy);
        frontend::presenter::break_run();
        return patch::RUN_ORIGINAL;
    }
    note_result(j.result, j.info);
    if (j.result == gpu::DRAWN) {
        note_cost(started);
        frontend::presenter::note_gpu_drawn(now);   // the back buffer really took a frame (arming needs one)
    }
    const bool shown = j.result == gpu::DRAWN || j.result == gpu::READY;
    if (shown && (j.hud != 0 || j.menus != 0)) {
        __atomic_store_n(&g_present_ms, now != 0 ? now : uint64_t{1}, __ATOMIC_RELEASE);   // overlay_live's frame
    }
    if (shown && j.hud != 0) {
        // Served: its input was there and it fitted. No target and an empty log are served with nothing to show.
        const uint32_t cut = j.hud_out.refused;
        if ((j.hud & HAVE_TI) != 0 && (cut & (1u << hud_scene::EL_TARGET)) == 0) {
            hud::target_info::note_composed(now);   // TI-01 keeps the native window closed meanwhile
            hide::note_presented(hide::ELEM_TARGET, now);
        }
        if ((j.hud & HAVE_LOG) != 0 && (cut & (1u << hud_scene::EL_LOG)) == 0) {
            hide::note_presented(hide::ELEM_LOG, now);
        }
        if ((j.hud_out.drawn & (1u << hud_scene::EL_PARTY)) != 0) {
            hide::note_presented(hide::ELEM_PARTY, now);
            if (j.picker_handle != 0 && hud_scene::picker_row(&g_snap, j.picker_handle, j.picker_member) >= 0) {
                note_picker_shown(now);   // the vanilla picker panel may stay hidden: ours shows its cursor row
            }
        }
        store(g_counters.hud_quads_party, j.hud_out.quads[hud_scene::EL_PARTY]);
        store(g_counters.hud_quads_target, j.hud_out.quads[hud_scene::EL_TARGET]);
        store(g_counters.hud_quads_log, j.hud_out.quads[hud_scene::EL_LOG]);
        if (j.hud_out.refused != 0) {
            bump(g_counters.hud_refused);
        }
        bump(g_counters.hud_frames);
    }
    if (shown && j.menus != 0 && j.menus_out.drawn != 0) {
        hide::note_presented(hide::ELEM_HELP, now);   // the windows' footer help is on screen
    }
    if (shown && j.menus != 0) {
        const uint64_t stamp = now != 0 ? now : 1;
        g_last_dropped = j.menus_out.dropped;
        const uint32_t expected = j.p1 != 0 ? 0u : 1u;   // P1 on the game's own menu: its window is never ours
        if ((j.menus_out.dropped & ~expected) != 0) {
            bump(g_counters.dropped_frames);
        }
        __atomic_add_fetch(&g_counters.windows, static_cast<uint64_t>(j.menus_out.drawn), __ATOMIC_RELAXED);
        frontend::presenter::note_dropped(j.menus_out.dropped, stamp);
        frontend::presenter::note_drawn(stamp);
        frontend::presenter::note_run(stamp);
        bump(g_counters.stamps);
    } else if (j.menus != 0) {
        frontend::presenter::note_failed(now);   // nothing of the menus on screen: P1 goes back to vanilla at once
    } else {
        frontend::presenter::break_run();        // the test card or the HUD elements alone present no menus
    }
    return patch::RUN_ORIGINAL;
}

// ---- co-op thread ------------------------------------------------------------------------------------------------------------
void step(uint64_t now_ms)
{
    theme::step(now_ms);
    backdrop::step(now_ms);
    menu_aa::step(now_ms);
    icons::step(now_ms);
    log_events();
    if (g_hook_logged == 0 && patch::current_mode() == patch::MODE_LIVE &&
        control::current_state() == control::STATE_ON) {
        g_hook_logged = 1;
        const status_view st = status();
        if (st.attached == 0) {
            log::post(log::ERR, "overlay: not attached (atlas, guard or handler): no overlay, the guests' menus stay idle");
        } else if (st.row_hooked == 0) {
            log::post(log::WARNING, "overlay: OV-01 is not hooked (another mod changed the present call, or a gate row "
                                    "differs): no overlay, the guests' menus stay idle");
        } else if (hud::status().row_hooked == 0) {
            log::post(log::WARNING, "overlay: the HUD heartbeat (HD-01) is not hooked: the overlay never draws");
        }
    }
    if (__atomic_load_n(&g_developer, __ATOMIC_ACQUIRE) == 0) {
        return;
    }
    if (g_report_ms == 0 || now_ms - g_report_ms >= REPORT_MS) {
        g_report_ms = now_ms != 0 ? now_ms : 1;
        report(now_ms);
    }
}

void stop()
{
    // The D3D objects belong to the render thread and are left to the process exit: releasing them from here could
    // race a frame in flight.
    __atomic_store_n(&g_test_card, 0u, __ATOMIC_RELEASE);
}

const counters* stats()
{
    return &g_counters;
}

uint64_t last_frame_ms()
{
    return __atomic_load_n(&g_frame_ms, __ATOMIC_ACQUIRE);
}

status_view status()
{
    status_view v = {};
    v.attached = __atomic_load_n(&g_attached, __ATOMIC_ACQUIRE) != 0 ? 1 : 0;
    v.row_hooked = patch::trampoline(static_cast<uint32_t>(ROW_OV)) != nullptr ? 1 : 0;
    v.test_card = __atomic_load_n(&g_test_card, __ATOMIC_ACQUIRE) != 0 ? 1 : 0;
    v.dead = __atomic_load_n(&g_dead, __ATOMIC_ACQUIRE) != 0 ? 1 : 0;
    return v;
}

// ---- host tests ------------------------------------------------------------------------------------------------------------
uint32_t test_picker_member() { return g_picker_member; }

void test_reset()
{
    __atomic_store_n(&g_attached, 0u, __ATOMIC_RELEASE);
    g_picker_handle = 0;
    g_picker_member = sf::MEMBER_NONE;
    g_picker_ms = 0;
    g_wipe_ms = 0;
    g_picker_shown_ms = 0;
    static_assert(sizeof(counters) % sizeof(uint64_t) == 0, "counters are 64-bit fields");
    volatile uint64_t* field = &g_counters.reached;
    for (uint32_t k = 0; k < sizeof(counters) / sizeof(uint64_t); ++k) {
        field[k] = 0;
    }
    __atomic_store_n(&g_dead, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&g_frame_ms, uint64_t{0}, __ATOMIC_RELEASE);
    __atomic_store_n(&g_present_ms, uint64_t{0}, __ATOMIC_RELEASE);
    __atomic_store_n(&g_force_live, -1, __ATOMIC_RELEASE);
    g_streak = live_streak{};
    __atomic_store_n(&g_test_card, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&g_developer, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&g_inject, 0u, __ATOMIC_RELEASE);
    gpu::test_set_fault(0);
    g_last_call = 0;
    g_last_dropped = 0;
    g_logged = 0;
    g_report_ms = 0;
    g_hook_logged = 0;
    g_batch.clear();
}

void test_set_test_card(bool on)
{
    __atomic_store_n(&g_test_card, on ? 1u : 0u, __ATOMIC_RELEASE);
}

void test_set_heartbeat(uint64_t ms, uint32_t alpha)
{
    store(g_counters.hud_alpha, alpha);
    // As if HD-01 had run (alpha > 0) or never run this launch (alpha 0): note_ui_tick needs one HD-01 heartbeat.
    store(g_counters.heartbeats, alpha != 0 ? (load(g_counters.heartbeats) != 0 ? load(g_counters.heartbeats) : 1) : 0);
    __atomic_store_n(&g_counters.hud_ms, ms, __ATOMIC_RELEASE);
}

void test_force_live(int32_t state)
{
    __atomic_store_n(&g_force_live, state, __ATOMIC_RELEASE);
}

void test_set_presented(uint64_t ms)
{
    __atomic_store_n(&g_present_ms, ms, __ATOMIC_RELEASE);
}

void test_inject_fault(uint32_t where)
{
    __atomic_store_n(&g_inject, where, __ATOMIC_RELEASE);
    if (where == 0) {
        gpu::test_set_fault(0);
    }
}

const void* test_last_batch()
{
    return &g_batch;
}

uint32_t test_last_dropped()
{
    return g_last_dropped;
}

}  // namespace ilc::overlay
