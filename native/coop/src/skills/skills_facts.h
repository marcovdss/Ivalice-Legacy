// FFXII_TZA.exe 1.0.4.0: VAs at image base 0x120000.
#pragma once

#include <stdint.h>

namespace ilc::skills::facts {

constexpr uintptr_t IMAGE_VA = 0x120000;            // VA: the fixed image base

// The action step 0x304850: at both points r13w = action id, r15 = its action row, rdi = actor, rsi = action state.
constexpr uintptr_t STEP_TEST = 0x304F00;           // VA: SK-01, mov eax, 0xD0; sub r13w, ax; cmp r13w, 0x21; jbe
constexpr uintptr_t STEP_HITS = 0x304F10;           // VA: the call 0x303830(actor, row, state + 0xC8)

// The leader's stick lock 0x23B040, every tick: rdi = the leader's actor, rax = the flags that lock stick and turning.
constexpr uintptr_t STICK_LOCK = 0x23B0E6;          // VA: SK-02, test [rdi], rax; cmovne ebx, r14d

constexpr uint16_t SKIP_FIRST = 0xD0;
constexpr uint16_t SKIP_SPAN = 0x21;                // 0xD0..0xF1 skip the call
constexpr uint32_t ROW_FLAGS = 0x0C;                // u32
constexpr uint32_t ROW_CINEMATIC = 1u << 30;

constexpr uint32_t ACTOR_FLAGS = 0x00;              // u64
constexpr uint64_t ACTOR_ORDER_WAITS = 1u << 14;    // a manual order waits at +0xBA0 (0x311CF0 sets it)
constexpr uint64_t ACTOR_HOLDS_BATTLE = 1u << 13;   // everyone else is held until this actor's action ends (0x313DB0)
constexpr uint32_t ACTOR_ACTION = 0x714;            // u16, 0xFFFF = none
constexpr uint16_t SKILL_SPAN = 0x11;               // 0xD0..0xE1, the Quickening rows
constexpr uint32_t ACTOR_COMMAND = 0x708;           // u64, the command the current action came from (0x30F760)
constexpr uint32_t ACTOR_OWN_ORDER = 0xBA0;         // the slot of an order given by hand
constexpr uint16_t ACTION_LAST = 0x21E;             // above it the phase byte says nothing (0x2FFB60)
constexpr uint8_t PHASE_EXECUTING = 9;              // an order no longer replaces the action (0x2FFB60)

}
