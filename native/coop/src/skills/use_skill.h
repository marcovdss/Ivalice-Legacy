// USE_SKILL: a class skill for a party member nobody plays. Lua asks, one game-thread operation proves the member, the
// row and the target and gives the game the order; the co-op thread reports the result as a COMMAND_RESULT event.
#pragma once

#include <stdint.h>

#include "ilc/bridge_abi.h"
#include "runtime/game_thread.h"

namespace ilc::skills {

constexpr uint16_t OP_USE_SKILL = 22;      // runtime/game_thread.h table; CORE, so it runs with co-op off
constexpr uint32_t USE_TTL_MS = 400;       // an older order is dropped, never given late
constexpr uint32_t USE_MEMBERS = ILC_CHARACTERS;

// Operation results: OPR_SENT, or USE_REJECT - ilc_use_result - (admission code << 8).
constexpr int32_t OPR_SENT = 1;
constexpr int32_t USE_REJECT = -0x100;

// Before gtq::seal() and after submit::attach().
bool attach_use();
// Any thread: 0, ILC_E_NOT_READY, or ILC_E_BUSY while that member's last order has no result.
int32_t post_use(uint32_t request_id, uint32_t member, uint16_t action, uint32_t target);
// Co-op thread, every beat.
void use_step();

int32_t op_use(const gtq::job& j);
// COMMAND_RESULT b for a queue or operation result: ilc_use_result | admission code << 8.
uint32_t use_outcome(int32_t result);

void test_reset_use();

}
