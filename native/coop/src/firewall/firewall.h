// Semantic input firewall (FW-01..05) and stock-frontend gate (FG-01..07). Every pad maps to semantic ids 0x0B..0x1B
// through one get-button shared by DirectInput, XInput and Steam; hooks compare device pointers only and fail open.
// A guest's pulse reads on P1's device on purpose. FG-07 only counts: swapping the callback would leave a live object
// in the tree slot that blocks every later open.
#pragma once

#include <stdint.h>

#include "firewall/policy.h"
#include "ilc/bridge_abi.h"
#include "patch/detour.h"

namespace ilc::firewall {

// Next to policy.h's policy_flag bits.
enum identity_flag : uint32_t {
    FWF_P1_ALL_PADS = 0x0004,  // no guest device and P1 not substituted: every pad object is P1's
    FWF_P1_NATIVE = 0x0008,    // p1_slot names P1's own XInput object
    FWF_P1_HOST = 0x0010,      // isolation's host object is P1's device
    FWF_PULSE_ANY = 0x0020,    // P1 has no pad object: the pulse reads high on every pad object
    FWF_DESKTOP_P1 = 0x0200,   // FW-03 uses P1's mask, else the other mask
};

struct fw_record {
    patch::record_head head;  // flags = policy_flag | identity_flag
    uint32_t p1_mask;         // bit (id - 0x0B)
    uint32_t other_mask;
    uint32_t refused;         // frontend ids (bit id) refused while FWF_GATE
    uint16_t pulse;           // semantic id high on P1's device until pulse_until, 0 = none
    uint8_t p1_slot;          // XInput user index, 0xFF none
    uint8_t p1_menus;         // the gate may also be armed by the block
    uint64_t pulse_until;     // module clock
};
static_assert(sizeof(fw_record) == 40, "fw_record layout (host tests read it)");

// Until one arrives only the guest-side walls apply.
struct menu_report {
    uint8_t p1_menus;         // battle and leader frontends
    uint8_t p1_open;          // open, in a transition or inside its release guard
    uint8_t p1_target;
    uint8_t leader_selector;
    uint8_t guests_open;      // bit s: seat s+1's menu open, in a transition or release guard
    uint8_t party_request;
    uint8_t quickening;       // quickening_block bits
    uint8_t suppressed;       // suspended for an external frontend
    uint8_t leader_pending;   // KO-leader recovery pending
    uint8_t party_pulse;      // seat (1..) wanting a PARTY pulse, 0 none;
                              // taken only from a report posted this beat
    uint8_t presenter_live;   // drawn within the presenter window;
                              // without it p1_menus, leader_pending and leader_gate count for nothing
    uint8_t leader_gate;      // stock id 3 (KO path included) is refused with the battle menu;
                              // clear: id 3 passes to stock
    uint8_t quickening_command_seat;  // seat (1..) whose QUICKENING press pulses COMMAND
    uint8_t quickening_confirm_seat;  // and CONFIRM (follows native party slots 1 and 2)
    uint8_t p1_battle;        // P1's own native battle screen: passthrough,
                              // never driven by guest edges
    uint8_t vanilla_block;    // FORCED_OFF: ids 1 and 4 refused even while P1 is not
                              // armed
};
static_assert(sizeof(menu_report) == 16, "menu_report layout");

void start(uintptr_t image_base, uint64_t now_ms);
void configure_from_settings(const ilc_settings& s);  // keyboard/mouse holder, configured guest devices
// A menu layer that stops posting hands P1's stock frontends back within two beats.
constexpr uint64_t MENU_REPORT_BEATS = 2;
void post_menus(const menu_report& m);
void step(uint64_t now_ms);                           // after isolation::publish
void stop();                                          // every hook is stock
// The game's can_use byte blips to 0 for a frame; P1's real CONFIRM stays unmasked, so A must not open P1's menu.
constexpr uint64_t PROMPT_GRACE_MS = 250;
bool p1_prompt_ready();
// 0 = ready.
enum prompt_block : uint32_t {
    PB_INACTIVE = 0x01,       // co-op off, FIREWALL_MENUS not live, no world
    PB_DRIVER = 0x02,
    PB_NO_REPLACEMENT = 0x04, // P1 on the vanilla menu: A is native anyway
    PB_MENU_OPEN = 0x08,      // open, in a transition or inside its release guard
    PB_NO_PROMPT = 0x10,      // state 0 or unreadable
    PB_FOE = 0x20,
};
uint32_t p1_prompt_why();
// Co-op thread, this beat: player 1 is in the field, our HUD is on screen and no menu wants Left or Right.
bool p1_dpad_free();
// Whether or not P1's buttons are withheld: P1's A then went to the prompt.
bool p1_prompt_near();
// Any thread; the vanilla block alone does not count. No epoch check: a stalled co-op thread leaves the last record.
bool menus_own_p1();
// Cross when unreadable.
uint32_t decide_button();

// All or none: false if a row is missing or a continuation lacks its expected bytes.
bool attach();

// Host tests drive beat() with their own.
struct beat_inputs {
    uint32_t epoch;
    uint64_t generation;
    uint32_t gates;
    uint32_t facts;
    uint8_t phase;
    uint8_t switched_on;      // ON, not releasing or off
    uint8_t live;
    uint8_t paused;
    uint8_t target_info;
    uint8_t tree_active;      // UI tree slot, active-menu global
    uint8_t prompt_state;     // 0 none; a live foe reads 0
    uint8_t driver;           // session seat 1.., 0 none
    uint8_t kbm_seat;         // 0 none, 1 = P1, 2.. guests
    uint8_t prompt_foe;
    uint32_t iso_flags;       // 0 = none published
    uint8_t p1_slot;          // 0xFF none
    uint8_t guest_devices;    // bit s: seat s+1 has a guest device or the keyboard
    uint8_t seat_playing;     // bit s: seat s+1 in session and under manual control
    uint32_t act_pressed[ILC_SEATS];  // index = seat - 1
    uint32_t act_held[ILC_SEATS];
    uint32_t pad_pressed[ILC_SEATS];  // a P1 edge counts as a pad edge only with one
    menu_report menus;
    uint8_t ti_element;       // the Target Info element is on
    uint8_t overlay_live;
    uint8_t field_open;
    uint8_t stock_frontend;   // 1 open or unreadable
};
fw_record beat(const beat_inputs& in, uint64_t now_ms);  // does not publish

struct counters {
    volatile uint64_t published;
    volatile uint64_t masked;          // FW-01/03 reads answered 0
    volatile uint64_t pulsed;          // FW-01 reads answered 1 by a pulse
    volatile uint64_t axes_zeroed;     // FW-02
    volatile uint64_t wheel_consumed;  // FW-04
    volatile uint64_t look_cleared;    // FW-05
    volatile uint64_t refused[7];      // FG-01..07 (FG-07: forbidden objects seen; never refused)
    volatile uint64_t passed;          // FG-01/05/06
    volatile uint64_t pulses_started;
    volatile uint64_t pulses_p1;       // P1's parity pulses
    volatile uint64_t pulses_dropped;  // older than PULSE_STALE_MS, or dropped by a context change
    volatile uint64_t decide_reads;
    volatile uint64_t probe_failed;
    volatile uint64_t refused_battle;  // ids 1 and 4 refused at FG-01, or FG-02 behind it
    volatile uint64_t left_masked;     // P1 D-pad Left / Right presses kept from the game for the Target Info card
    volatile uint64_t right_masked;
};
const counters* stats();

struct debug_view {
    uint64_t pulse_until;
    uint64_t next_free;
    uint64_t target_info_next;
    uint16_t pulse;
    uint16_t pending[ILC_SEATS];  // index = seat - 1; 0 none
    uint8_t source;               // 0 none
    uint8_t rr;
    uint8_t p1_prompt_ready;
    uint8_t decide;
    uint32_t last_p1_kind;
};
void test_debug(debug_view* out);

patch::record_slot<fw_record>& slot();
void test_reset();
void test_publish(const fw_record& r);
void test_set_image_base(uintptr_t base);    // 0 = the started one
void test_host_source(uint64_t (*source)()); // nullptr = isolation's host object
void test_p1_source(uint64_t (*source)());   // nullptr = isolation's P1 object
uint64_t test_fg07_last();
int32_t fw01(patch::ctx* c, uint32_t epoch);
int32_t fw02(patch::ctx* c, uint32_t epoch);
int32_t fw03(patch::ctx* c, uint32_t epoch);
int32_t fw04(patch::ctx* c, uint32_t epoch);
int32_t fw05(patch::ctx* c, uint32_t epoch);
int32_t fg01(patch::ctx* c, uint32_t epoch);
int32_t fg02(patch::ctx* c, uint32_t epoch);
int32_t fg03(patch::ctx* c, uint32_t epoch);
int32_t fg04(patch::ctx* c, uint32_t epoch);
int32_t fg05(patch::ctx* c, uint32_t epoch);
int32_t fg06(patch::ctx* c, uint32_t epoch);
int32_t fg07(patch::ctx* c, uint32_t epoch);

}
