// Guarded calls into game code: a vectored handler resumes at the guard's exit with non-volatile registers and RSP
// restored, returning FAULTED. Half-done work is not undone; the caller disarms so the fault cannot repeat.
// One call per slot at a time. The handler acts only on the slot's thread, never on probe faults, guard pages,
// breakpoints or C++/SEH codes. Installed by attach() off the game thread; without it call() returns NOT_READY.
#pragma once

#include <stdint.h>

namespace ilc::guard {

enum result : int32_t { RETURNED = 0, FAULTED = 1, BUSY = 2, NOT_READY = 3 };

using fn = void (*)(void* arg);

bool attach();     // idempotent
bool ready();
int32_t call(fn f, void* arg);
// Second slot for a worker thread: only faults in this module, the game image or ucrtbase.dll are taken.
int32_t call_filtered(fn f, void* arg);
// Third slot, the input service thread's: the same filter.
int32_t call_service(fn f, void* arg);
// Fourth slot, for the picture on the render thread: any fault site, and never BUSY because the game thread draws its HUD.
int32_t call_picture(fn f, void* arg);

struct fault_view {
    uint64_t faults;   // since start
    uint32_t code;     // of the last one
    uint32_t reserved;
    uint64_t rip;
};
fault_view last_fault();

void test_reset();
bool test_filter_takes(uint64_t rip);   // call_filtered()'s module test for this address

}
