// Battle record and actor fields the online records carry.
#pragma once

#include <stdint.h>

namespace ilc::online::unit_facts {

constexpr uint32_t REC_MIST = 0x06;          // s16
constexpr uint32_t REC_MP_MAX = 0x28;        // s16
constexpr uint32_t REC_MP = 0x4C;            // s16
constexpr uint32_t ACTOR_SPEED = 0x158;      // float: 0x23A070 pushes these three to the body; 0 for whoever a stick steers
constexpr uint32_t ACTOR_HEADING = 0x15C;    // float
constexpr uint32_t ACTOR_FACING = 0x160;     // float
constexpr uint64_t ACTOR_KEEPS_SPEED = 0x40000;   // NOTADDR: a flag. 0x236300 sets it for a leader who runs, and the push then skips the speed

constexpr uintptr_t PUT_THERE = 0x300310;    // VA

}
