// How a spawner of an area lets its foe in and out. Image VAs.
#pragma once

#include <stdint.h>

namespace ilc::online::foe_facts {

// A spawner is an actor whose script lets one foe at a time in. Its list names the slots of the area it can fill, the same ones in every game.
constexpr uintptr_t ACTORS_PTR = 0x208E688;    // VA
constexpr uintptr_t ACTORS_COUNT = 0x208E6A0;  // VA: s32
constexpr uint32_t ACTORS_MOST = 64;
constexpr uint32_t ACTOR_BYTES = 0xF50;        // NOTADDR
constexpr uint32_t ACTOR_THREAD = 0x10;        // its script, which points back
constexpr uint32_t ACTOR_SLOTS = 0x40;         // pointer: u8 count, then one slot a group
constexpr uint32_t ACTOR_GROUP = 0x57;         // s8: the group it works for now
constexpr uint64_t ACTOR_FIGHTS = 0x10;        // NOTADDR
constexpr uint64_t ACTOR_PLACED = 0x4000000;   // NOTADDR: the place in the slot is taken as it is
constexpr uint32_t REC_IS_FOE = 0x05;          // u8: 0 the party
constexpr uint32_t STATUS_DOWN = 0x80000003;   // NOTADDR: nothing leaves by distance with one of these

constexpr uint32_t THREAD_REGISTRY = 0x15;     // u8
constexpr uint32_t THREAD_ACTOR = 0x30;
constexpr uintptr_t REGISTRIES = 0x2098E10;    // VA
constexpr uint32_t REGISTRY_BYTES = 0x288;
constexpr uint32_t REGISTRIES_MOST = 6;
constexpr uint32_t KINDS[] = {0, 1, 4, 2, 3};  // every kind of function a group has, in the order of 0x34FA70

constexpr uintptr_t SLOTS_PTR = 0x208E690;     // VA
constexpr uint32_t SLOTS = 64;
constexpr uint32_t SLOT_BYTES = 0x250;
constexpr uint32_t SLOT_PLACE = 0x50;          // float[3]
constexpr uint32_t SLOT_PLACE_NOW = 0x60;      // float[3]
constexpr uint32_t SLOT_LEFT = 1;              // no kill is counted, and the group does not take it for beaten

constexpr uintptr_t USE_GROUP = 0x239840;      // VA: (thread, s32 group, s32 -1)
constexpr uintptr_t BIND_GROUP = 0x25AD10;     // VA: (registry, thread, u32 kind, u16 group)
constexpr uintptr_t CANCEL = 0x3DB420;         // VA: (thread, s32 level, s32 how) ends what a script does on that level
constexpr int32_t THIS_LEVEL = 3;
constexpr uintptr_t START = 0x269640;          // VA: (thread) asks for the group's entry function on level 1
constexpr uintptr_t RESET_SLOT = 0x237080;     // VA: (slot) its foe comes new
constexpr uintptr_t REMOVED = 0x300E40;        // VA: (actor, s32 1)
constexpr uintptr_t DESPAWN = 0x306E60;        // VA: (actor, s32 0)

}
