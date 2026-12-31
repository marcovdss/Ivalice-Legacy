// Keep running in background (CORE rows, no session needed). Unfocused, the screen state clears its active byte,
// pushes it into app+0x27 once per loop, and the field tick opens the PauseMenu. FP-01 forces the app active in
// windowed and borderless mode only while IN-06 is hooked, else P1's last pad would stay latched. Exclusive
// fullscreen stays stock. Off until the first settings record from Lua.
#pragma once

#include <stdint.h>

#include "ilc/bridge_abi.h"
#include "patch/detour.h"

namespace ilc::focus {

// Co-op thread.
void configure_from_settings(const ilc_settings& s);   // keep_running

// Any thread.
bool keep_running();            // off until a settings record from Lua was applied
bool neutral_ready();           // IN-06 is hooked with our handler: FP-01 may act
bool window_focused();          // unreadable or no window yet = focused
bool running_unfocused();       // keep_running() and another window has the foreground
bool other_copy_in_front();     // running_unfocused() and that window is another copy of the game: the pads are its
int32_t own_pad();              // the one XInput slot this copy may read, in front or not; -1 = no such rule

// Before arming. An unhooked row stays stock; FP-01 needs IN-06. False if a handler could not be registered.
bool attach();
// After attach(). config\IvaliceLegacy\controller.txt holds 1 to 4 when a split-screen launcher gave this copy its own controller.
void read_own_pad(const wchar_t* x64_dir);

struct counters {
    volatile uint64_t forced;        // FP-01: Window/Borderless held active
    volatile uint64_t passed;        // FP-01: another state: stock
    volatile uint64_t declined;      // FP-01: setting off or IN-06 not hooked: stock
    volatile uint64_t xinput;        // IN-06: XInput updates through the focused path while unfocused
    volatile uint64_t dinput_pad;    // FP-03: neutral pad while unfocused
    volatile uint64_t dinput_mouse;  // FP-04: neutral mouse while unfocused
    volatile uint64_t probe_failed;  // a probe read or write failed: stock
};
const counters* stats();

struct status_view {
    uint8_t keep_running;
    uint8_t fp01_armed;             // FP-01 hooked (FP-V1 matched) and its handler registered
    uint8_t in06_armed;             // IN-06 hooked (IN-06a matched)
    uint8_t fp03_armed;
    uint8_t fp04_armed;
    uint8_t reserved[3];
};
static_assert(sizeof(status_view) == 8, "status_view layout (host tests read it)");
status_view status();

void test_set_keep_running(bool on);
void test_set_foreground(int32_t forced);   // -1 = ask Windows; 0 = another window; 1 = the game; 2 = another copy
void test_set_neutral_ready(bool ready);     // as attach() would decide
void test_set_own_pad(int32_t slot);         // -1 = none
void test_reset();
int32_t fp01(patch::ctx* c, uint32_t epoch);
int32_t fp03(patch::ctx* c, uint32_t epoch);
int32_t fp04(patch::ctx* c, uint32_t epoch);
int32_t in06(patch::ctx* c, uint32_t epoch);
int32_t fp05(patch::ctx* c, uint32_t epoch);

}
