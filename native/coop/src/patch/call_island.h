// Call rows rewrite only the E8's rel32: MinHook would relocate the call as `call [rip+2]`, leaving a return address
// without unwind data. game: call island_k -> island (jmp [rip+0], within +-2 GiB, a leaf) -> entry_k: jmp [slot_k].
// slot_k is the callee while the gate is closed (nothing of ours on the stack) or slow_k, which has static unwind
// data, while open. RUN_ORIGINAL tail-jumps to the callee; RESUME skips it (RSP = entry + 8); CALL_AROUND calls it
// (shadow space and ten stack qwords copied) and then the after-handler. Commit and revert write all rel32s inside
// one thread freeze; islands stay mapped once committed since a thread may be on one.
#pragma once

#include <stdint.h>

#include "patch/site_table.h"

namespace ilc::patch::island {

constexpr uint32_t NO_CALL = 0xFFu;

// NO_CALL if none.
constexpr uint32_t call_offset(const site& s)
{
    if (s.policy != ILC_SITE_POLICY_PATCH) {
        return NO_CALL;
    }
    const auto b = [&s](uint32_t k) { return static_cast<uint8_t>(s.expected[k]); };
    if (s.kind == ILC_SITE_KIND_CALL && s.length == 5 && s.hook_len == 5 && b(0) == 0xE8) {
        return 0;
    }
    // mov rcx, r64 (REX.W 8B, ModRM 11 001 rrr); call rel32
    if (s.kind == ILC_SITE_KIND_DETOUR && s.length == 8 && s.hook_len == 8 && b(0) == 0x48 && b(1) == 0x8B &&
        (b(2) & 0xF8) == 0xC8 && b(3) == 0xE8) {
        return 3;
    }
    return NO_CALL;
}

constexpr bool is_call_row(uint32_t row)
{
    return row < SITE_COUNT && call_offset(SITES[row]) != NO_CALL;
}

constexpr uint32_t count_call_rows()
{
    uint32_t n = 0;
    for (uint32_t row = 0; row < SITE_COUNT; ++row) {
        n += is_call_row(row) ? 1 : 0;
    }
    return n;
}

constexpr uint32_t ROWS = count_call_rows();  // keep in step with ILC_CALL_ROWS in call_stubs.cpp
static_assert(ROWS == 45, "the call-type rows: 41 CALL rows plus four `mov rcx, reg; call` rows");

// Call index k is in site-table order.
constexpr uint32_t row_of(uint32_t k)
{
    for (uint32_t row = 0, n = 0; row < SITE_COUNT; ++row) {
        if (is_call_row(row) && n++ == k) {
            return row;
        }
    }
    return SITE_COUNT;
}

constexpr int32_t index_of(uint32_t row)
{
    int32_t n = 0;
    for (uint32_t r = 0; r < SITE_COUNT && r <= row; ++r) {
        if (is_call_row(r)) {
            if (r == row) {
                return n;
            }
            ++n;
        }
    }
    return -1;
}

// site + offset + 5 + rel32.
constexpr uint64_t callee_rva(uint32_t row)
{
    const site& s = SITES[row];
    const uint32_t at = call_offset(s);
    uint32_t rel = 0;
    for (uint32_t k = 0; k < 4; ++k) {
        rel |= static_cast<uint32_t>(static_cast<uint8_t>(s.expected[at + 1 + k])) << (8 * k);
    }
    return static_cast<uint64_t>(static_cast<int64_t>(s.rva + at + 5) + static_cast<int32_t>(rel));
}

constexpr uint32_t ISLAND_STRIDE = 16;  // FF 25 00000000 <abs64> CC CC

enum result : int32_t {
    ISLAND_OK = 0,
    ISLAND_NO_MEMORY = 1,    // no free region near the image, or VirtualAlloc/VirtualProtect failed
    ISLAND_OUT_OF_RANGE = 2, // beyond rel32 reach of a site
    ISLAND_BUSY = 3,         // a thread stayed inside a rel32 for every attempt
    ISLAND_FREEZE_FAILED = 4,// snapshot failed, too many threads, or a suspend failed
    ISLAND_WRITE_FAILED = 5, // VirtualProtect on the image refused
};

// All under the patch layer's lock.
int32_t prepare(uintptr_t base, const bool skip[SITE_COUNT], uint32_t fail_row);  // fail_row: test injection
int32_t commit(uintptr_t base);
int32_t revert(uintptr_t base, uint32_t keep_row);  // keep_row: test injection
void release();                                      // nothing may point at them
bool prepared(uint32_t row);
bool committed();
bool holds_island(uintptr_t base, uint32_t row);    // E8 -> island -> entry(row)
uint64_t island_address(uint32_t row);              // 0 unless prepared
void* entry(uint32_t row);                          // what the island jumps to
void* slow(uint32_t row);
uint64_t callee(uint32_t row);                      // valid after prepare
// Any thread; one aligned pointer store.
void sync(uint32_t row, bool open);

struct stats_view {
    uint64_t region;          // 0 = none
    uint32_t commits;         // freeze rounds that wrote
    uint32_t reverts;
    uint32_t busy_attempts;   // found a thread inside a rel32
    uint32_t threads_frozen;  // in the last freeze
};
stats_view stats();

// SITE_COUNT = none. Cleared by release().
void test_fail_write(uint32_t row, uint32_t restore_row);

}
