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

// Phases of a real action (0x304850): 1 a short random pause, 4 charges and comes near, 5 to 8 loads the motion, 9 and 10 strikes.
constexpr uint8_t PHASE_PAUSE = 1;
constexpr uint8_t PHASE_CHARGE = 4;
constexpr uint8_t PHASE_STRIKE = 5;
constexpr uint32_t ACTOR_PAUSE = 0x764;      // s32: +0x760 counts up to it
constexpr uint32_t ACTOR_CHARGED = 0x768;    // s32: counts up to the next field
constexpr uint32_t ACTOR_CHARGE = 0x76C;     // s32
constexpr uint32_t ACTOR_ORDER = 0xBA0;      // the command a waiting order becomes: u16 action, s16 at +4 below 0 = until it is done
constexpr uint32_t ORDER_KIND = 0x04;
constexpr uint16_t ORDER_TO_THE_END = 0x8000;    // NOTADDR

constexpr uintptr_t GIVE_ORDER = 0x311CF0;   // VA
constexpr uintptr_t START_ACTION = 0x30F760; // VA
constexpr uintptr_t WAIT_COMMAND = 0x1EEC298;    // VA: what a unit does that has nothing to do
constexpr uint16_t WAIT_ACTION = 0x4021;     // NOTADDR
constexpr uint16_t NO_ACTION = 0xFFFF;
constexpr uintptr_t PUT_THERE = 0x300310;    // VA

}
