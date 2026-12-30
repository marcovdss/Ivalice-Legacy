// Started by the init thread or a host test, never from DllMain. Readers get whole snapshots via seqlock; never waits.
#pragma once

#include <stdint.h>

#include "ilc/bridge_abi.h"
#include "ilc/seat_input.h"
#include "input/actions.h"
#include "input/input_api.h"
#include "input/input_core.h"
#include "input/keyboard.h"
#include "input/seat_control.h"

namespace ilc::input {

enum run_state : uint32_t {
    RUN_STOPPED = 0,
    RUN_STARTING = 1,
    RUN_RUNNING = 2,
    RUN_FAILED = 3,  // neither XInput nor SDL could be started, or a pass faulted
};

enum backend_bit : uint32_t {
    BACKEND_XINPUT = 0x1,
    BACKEND_SDL = 0x2,
    BACKEND_MANUAL = 0x80,  // driven tick by tick by a host test
};

// Bits, reported in the snapshot.
enum start_issue : uint32_t {
    ISSUE_XINPUT_LOAD = 0x01,    // System32 xinput1_4.dll did not load or lacks XInputGetState
    ISSUE_SDL_INIT = 0x02,       // SDL_Init(GAMECONTROLLER) failed
    ISSUE_TIMER = 0x04,          // no high-resolution waitable timer; a normal one is used
    ISSUE_THREAD = 0x08,
    ISSUE_FAULT = 0x10,          // a pass faulted: the service ended and does not start again
};

struct control_view {
    uint8_t pairing_stage;
    uint8_t pairing_seat;   // 0 none
    uint8_t capture_seat;   // 0 none; a seat-0 capture shows in kill_capture
    uint8_t override_active;
    uint8_t parked;         // bit s = seat s+1 parked, as the core resolves
    uint8_t focused;
    uint8_t kill_capture;   // the co-op on/off key is being captured
    uint8_t reserved;
    uint32_t move_request[SEATS];
    uint8_t move_character[SEATS];
    uint32_t events_dropped;
};

struct snapshot {
    uint32_t state;
    uint32_t backends;
    uint32_t issues;
    uint32_t session;    // non-zero per service run
    uint32_t seq;
    uint32_t inventory_count;
    uint64_t time_us;
    ilc_seat_input_frame frames[SEATS];
    ilc_device_entry inventory[ILC_DEVICES_MAX];
    core_counters counters;
    ilc_seat_action_frame actions[SEATS];
    control_view control;
};

// False before the first publish (state then reads STOPPED).
bool snapshot_read(snapshot* out);

// One atomic load: bit 0 running, bits 1..31 a serial moving at every start and end (0 = none ever ran).
uint32_t kill_capture_word();

// Thread-safe, applied at the start of the next tick.
void configure(const config& cfg);
void configure_from_settings(const ilc_settings& settings);
// Game-thread variant: try-lock only; false = busy, nothing staged.
bool try_configure_from_settings(const ilc_settings& settings);

// GET_DEVICES body without the header. NOT_READY with no entries while the service is not running.
uint32_t devices_view(ilc_devices_reply* reply);

// start returns false if a service runs or the thread cannot start; stop waits up to timeout_ms.
bool start_live();
bool stop_live(uint32_t timeout_ms);
// Any thread: a pass faulted. No seat has input any more, so co-op turns itself off (control.cpp).
bool faulted();

// Host tests: no thread, one tick per step() on the caller's thread.
void manual_begin(xinput_api* xinput, sdl_api* sdl, uint32_t session);
void manual_step(uint64_t now_us);
void manual_end();
bool test_start_live(xinput_api* xinput, sdl_api* sdl);  // the service thread on these backends
// What a fault leaves: bit 0 the queues' lock held, bit 1 the config lock held, bit 2 the snapshot half written.
void test_abandon(uint32_t left_open);
void test_forget_fault();

// Local devices.
seat_frame_source& local_frames();
seat_action_source& local_actions();

// Any thread: 0 = queued, ILC_E_NOT_READY while stopped, ILC_E_BUSY when full. A full outbox drops its oldest.
int32_t post_command(const command_msg& m);
uint32_t drain_events(control_event* out, uint32_t max);

// Any thread: bit s = seat s belongs to a friend in another game. A pad of that seat does nothing.
void set_remote_seats(uint32_t seats);

// Thread-safe, read at the next tick. Seat 1..4.
void set_fast(uint32_t seat, bool on);
void set_decide_swap(bool circle_confirms);
bool decide_swap_knob();  // the firewall's host tests read it

// null = none, the default.
void manual_keyboard(keyboard_api* keyboard);

}
