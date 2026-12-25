// Overlay drawn inside the game's frame (RENDER).
//
// The game presents through one wrapper, 0x6234a0(renderer), called only from the Present case of the render-command
// dispatcher (0x607588, row OV-01). The handler runs there, on the render-ring consumer thread that owns the immediate
// context, draws into the back buffer with our own D3D11 objects (gpu.h) and lets the wrapper flush and present.
//
// Draws only while the HUD heartbeat (note_ui_tick, note_hud) is at most HUD_FRESH_MS old and the field gate is open, at
// the HUD's own alpha. Seat menus may open, take input and hold Wait only on frames the overlay presents them
// (presenter::note_drawn / note_run); without stamps they go idle 250 ms later.
//
// Fails closed: any failure draws and stamps nothing. A fault restores the saved pipeline state and latches RENDER
// faulted. The render thread never logs; step() on the co-op thread writes its counters and events to hook.log.
#pragma once

#include <stdint.h>

#include "ilc/bridge_abi.h"
#include "patch/patch_engine.h"

namespace ilc::overlay {

constexpr uint64_t HUD_FRESH_MS = 100;    // the HUD drew this recently: the overlay may draw
constexpr uint64_t REPORT_MS = 30000;     // the Developer options report
constexpr uint64_t LIVE_MS = 250;         // overlay_live: an overlay frame presented this recently (and its hysteresis)

// ---- overlay_live: the one switch of the vanilla HUD blocker ---------------------------------------------
// Live while co-op and RENDER are on, an overlay frame presented within LIVE_MS, the HUD heartbeat as fresh, and the
// field gate open with no pause. While live every vanilla battle HUD piece stays hidden (hide.h).
// Any thread: the field gate now: hide::field_ui on COMMAND_FLAG / COMMAND_ACTOR (no frontend, or only P1's battle
// frontends 1/3/4) and both pause pointers (0x209ad28 / 0x209ad30) null. A failed read is a closed gate.
bool field_open_now();
// Any thread.
bool live(uint64_t now_ms);
// Any thread: the overlay can present at all (attached, RENDER live, no render fault); no freshness test.
bool usable();
// Co-op thread, once per beat (the frontend's arming): the current live streak. since = the first beat of the streak
// (gaps of at most LIVE_MS do not break it), 0 while not live; last = the last beat live held (0 never).
struct live_streak {
    uint64_t since;
    uint64_t last;
};
live_streak live_track(uint64_t now_ms);
// Co-op thread: restart the streak, so a re-arm always needs LIVE_MS of overlay_live again.
void live_restart();
uint64_t presented_ms();                  // any thread: the last frame that presented (0 never)

// Boot thread: the atlas decoded, the guard installed, OV-01's handler set and armed. False: no overlay (logged).
bool attach(uintptr_t image_base);
// Co-op thread (and the boot): the test card switch (Developer options and the Diagnostics test switch).
void configure_from_settings(const ilc_settings& s);
// Game thread, from HD-01 (rcx = log manager, rdx = draw context): the secondary heartbeat, counted only while the
// field gate is open and no pause is up (the HUD keeps drawing while it fades out under the Y menu).
void note_hud(uint64_t manager, uint64_t context);
// Game thread, every UI tick in LIVE mode: the primary heartbeat, refreshed at the HUD window's alpha while UI_READY
// and RENDER_FLAGS bit 3 hold, the field gate is open, and window [0x209be80] + 0x8fa0 has handler 0x2be490,
// (flags & 0x405) == 5 and alpha (+0xa0) > 0. A native TARGET INFO request fades the log out and silences HD-01.
void note_ui_tick();
// Stock leader picker (frontend 3): its Target Info fades the combat log out (0x2BE1CE), so HD-01 stops; its party
// panel [ui + 0x10F78] (handler 0x29BE50) drawn with alpha > 0 is the heartbeat. UI_READY is set only in the draw pass.
struct picker_in {
    uint32_t command_flag;
    uint32_t command_actor;
    uint64_t pause_a;
    uint64_t pause_b;
    uint32_t render_flags;
    uint32_t panel_flags;
    uint64_t panel;
    uint64_t panel_handler;   // the handler as read from the panel (+0)
    uint64_t expected;        // the party panel's handler at the current image base
    uint8_t panel_alpha;
    uint8_t reserved[7];
};
bool picker_gate(const picker_in& in);
// Game thread, every UI tick in LIVE mode: the picker heartbeat, and the member handle under its cursor
// (panel + 0xB48, s8 row, into the party-HUD array 0x22C8060 + 0x24 + row * 0xC0).
void note_picker_tick();
// Any thread: the handle under the picker's cursor while the picker beat within LIVE_MS, else 0.
uint32_t picker_handle(uint64_t now_ms);
// Host tests: the party id published with the last picker beat.
uint32_t test_picker_member();
// Render thread: our party list showed that row this frame. Game thread: it did within LIVE_MS.
void note_picker_shown(uint64_t now_ms);
bool picker_shown(uint64_t now_ms);
// Party wipe ("Reform the party", frontend 0x18): the game tears down the HUD window and the log, so neither heartbeat
// runs, and keeps its party panel drawn. That panel is the heartbeat while every regular in the current party is KO by
// its battle record. The HUD's field gate opens for it; firewall::field_open (input) does not.
constexpr uint32_t FRONTEND_WIPE = 0x18;
struct wipe_in {
    uint32_t command_flag;
    uint32_t command_actor;
    uint64_t pause_a;
    uint64_t pause_b;
    uint32_t render_flags;
    uint32_t panel_flags;
    uint64_t panel;
    uint64_t panel_handler;
    uint64_t expected;
    uint8_t panel_alpha;
    uint8_t regulars;         // regulars in the current party's four slots
    uint8_t down;             // ... of them fallen (HP 0, KO or Stone)
    uint8_t reserved[5];
};
bool wipe_gate(const wipe_in& in);
// Game thread, every UI tick in LIVE mode.
void note_wipe_tick();
// Any thread: a wipe beat within LIVE_MS and the wipe prompt still up with no pause.
bool wipe_open(uint64_t now_ms);
// The HUD's field gate: field_open_now() or wipe_open().
bool hud_open_now(uint64_t now_ms);
// Any thread: the HUD heartbeat is at most HUD_FRESH_MS old and hud_open_now: the overlay should be drawing its HUD.
bool hud_beating(uint64_t now_ms);
// Co-op thread, once per beat: hook.log lines for what the render thread recorded.
void step(uint64_t now_ms);
void stop();

// Game thread (HD-01): skip the stock log text while live and our battle log element is on.
bool log_replaces_native(uint64_t now_ms);

// The OV-01 handler (render thread; host tests call it with a synthetic ctx).
int32_t frame_hook(patch::ctx* c, uint32_t epoch);

enum event_bit : uint32_t {
    EV_FIRST_FRAME = 0x0001,
    EV_CREATE_FAILED = 0x0002,
    EV_MISMATCH = 0x0004,
    EV_BAD_BACK_BUFFER = 0x0008,
    EV_FAULT = 0x0010,
    EV_NO_RENDERER = 0x0020,
    EV_DEVICE_REMOVED = 0x0040,
    EV_GPU_OTHER = 0x0080,      // no back buffer, render target view or map failed
};

struct counters {
    volatile uint64_t reached;
    volatile uint64_t declined;       // not attached or dead
    volatile uint64_t hidden;         // the HUD heartbeat was stale: nothing drawn
    volatile uint64_t idle;           // nothing to draw (no test card, guests' menus not presentable)
    volatile uint64_t drawn;
    volatile uint64_t ready;          // frames with nothing to draw but a ready GPU side
    volatile uint64_t failures;       // frames the GPU side refused (gpu::result other than DRAWN/READY)
    volatile uint64_t busy;           // the guard was busy or not ready
    volatile uint64_t faults;
    volatile uint64_t stamps;
    volatile uint64_t windows;        // guest windows drawn (sum over frames)
    volatile uint64_t dropped_frames; // stamped frames that left a guest's open window out
    volatile uint64_t no_view;        // menus not presentable: no fresh menu view of this epoch
    volatile uint64_t no_snapshot;    // ... no fresh HUD snapshot of this epoch
    volatile uint64_t quads_last;
    volatile uint64_t cost_us_last;   // the handler's own time on the last drawn frame
    volatile uint64_t cost_us_max;
    volatile uint64_t cost_us_total;
    volatile uint64_t frame_us;       // smoothed time between handler calls
    volatile uint64_t hud_ms;         // module clock of the last HUD heartbeat
    volatile uint64_t hud_alpha;      // its alpha (0x80 = 1.0)
    volatile uint64_t last_result;    // the last gpu::result
    volatile uint64_t heartbeats;     // note_hud calls that counted
    volatile uint64_t bb_w, bb_h, bb_format;
    volatile uint64_t events;         // event_bit, OR-ed by the render thread
    volatile uint64_t tick_heartbeats;// note_ui_tick calls that refreshed the heartbeat
    volatile uint64_t hud_frames;     // frames that composed the HUD elements
    volatile uint64_t hud_refused;    // ... with an element left out (its budget or the batch ran out)
    volatile uint64_t hud_quads_party;// quads of each element on the last such frame (the timing report)
    volatile uint64_t hud_quads_target;
    volatile uint64_t hud_quads_log;
    volatile uint64_t picker_beats;   // note_picker_tick calls that refreshed the heartbeat
    volatile uint64_t wipe_beats;     // note_wipe_tick calls that refreshed the heartbeat
};
const counters* stats();
// Any thread: module clock of the frame hook's last call (0 = never), stamped first thing in the handler: proof the
// game still presents frames.
uint64_t last_frame_ms();

struct status_view {
    uint8_t attached;
    uint8_t row_hooked;     // OV-01 holds our call island
    uint8_t test_card;
    uint8_t dead;           // a fault latched the overlay off
};
status_view status();

// ---- host tests -------------------------------------------------------------------------------------------------------
void test_reset();
bool test_attach(uintptr_t image_base);    // attach without the patch layer (handler not registered)
void test_set_test_card(bool on);
void test_set_heartbeat(uint64_t ms, uint32_t alpha);
void test_force_live(int32_t state);       // -1 the real overlay_live; 0 / 1 forced
void test_set_presented(uint64_t ms);      // the last presented frame, as if the frame hook had stamped it
// 1: the frame's job faults right after the pipeline state was changed (the restore drill); 0: off.
void test_inject_fault(uint32_t where);
const void* test_last_batch();             // overlay::batch* of the last composed frame
uint32_t test_last_dropped();

}  // namespace ilc::overlay
