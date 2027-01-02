// Where the game decides something by itself, for a friend's game that shows another host's world. Image VAs.
#pragma once

#include <stdint.h>

namespace ilc::online::hold_facts {

constexpr uintptr_t IMAGE_VA = 0x120000;       // VA
constexpr uint32_t CALL_BYTES = 5;

constexpr uintptr_t DECIDE = 0x305CC0;         // VA: (actor, program, u32, u32) -> 0 nothing chosen. Foes and gambits alike.
constexpr uintptr_t NO_EFFECT = 0x30B770;      // VA: () -> 1 or 2: HP, MP, Mist and statuses stay. Other values cancel actions.
constexpr uintptr_t PAY = 0x305640;            // VA: (caster, action row, u32 force)
constexpr uintptr_t EXIT_TEST = 0x25B600;      // VA: ()
constexpr uintptr_t ROLL = 0x303830;           // VA: (actor, action row, targets)

constexpr uintptr_t ORDER = 0x311B20;          // VA: (source, target, u8 reserve, u16 action, u32 all) -> below 0 not taken. Every menu's orders.

constexpr uintptr_t HIT_TEST_CALL = 0x319340;  // VA: 0x2FFA60(action, target) -> 0 goes around the hit 0x307300
constexpr uintptr_t ITEM_CALL = 0x304962;      // VA: 0x30EF20 takes the item and the gil of an action
constexpr uintptr_t ADMIT_ORDER_CALL = 0x305B09;  // VA: 0x2FFCF0(action, actor) -> 0 allowed. Its menu callers stay as they are.
constexpr uintptr_t ADMIT_TICK_CALL = 0x2FFC7C;   // VA
constexpr uintptr_t REWARD_CALL = 0x30E884;    // VA: 0x312280(killer record, victim)
constexpr uintptr_t FAR_AWAY_CALL = 0x234022;  // VA: 0x2350C0(field object) removes units nobody is near

constexpr uintptr_t PRESS = 0x268D10;          // VA: () starts what the player's press found
constexpr uintptr_t FOUND_REGISTRY = 0x209A2B4;   // VA: i32, below 0 = nothing found
constexpr uintptr_t PRESSED = 0x209A2C4;       // VA: the press and three permissions, bit 0 of each byte
constexpr uint32_t PRESSED_ALL = 0x01010101;   // NOTADDR
constexpr uintptr_t EVENT = 0x3DBCF0;          // VA: (object, event, u32) -> 1 the script event is queued
constexpr uintptr_t EVENT_FILLED = 0x3DBBD3;   // VA: its return into 0x3DBB60(object, level, event, u32, u32), which fills the event
constexpr uint32_t EVENT_FRAME = 0x50;         // from the one return address to the one of 0x3DBB60
constexpr uintptr_t AREA_CHANGE = 0x314440;    // VA: (location, position, flags, u32) -> 0 taken
constexpr uint32_t TITLE = 12;                 // the location of the title; 0 means it too

constexpr uintptr_t CHEST_CALL = 0x354454;     // VA: 0x267CB0(row) -> 1 the chest stands. rbp = its script.
constexpr uintptr_t ENTER = 0x2697A0;          // VA: (thread) every spawner's script calls it once it has decided to let its foe in

constexpr uintptr_t SYSTEM_SCREEN = 0x35C7B0;  // VA: (screen, u32) asked for on every tick while it is due
constexpr uint32_t GAME_OVER = 0x0B;           // 0x18 is the choice of another party member
constexpr uintptr_t GAME_OVER_BEHIND_MENU = 0x27EFA0;   // VA: () the party fell behind an open menu: the menu becomes the Game Over

// Where 0x3DBB60 returns to when the leader comes near, touches or enters something, or leaves it.
constexpr uintptr_t LEADER_EVENTS[] = {
    0x25B3C8, 0x25BD6A, 0x25C4F9, 0x25C5BE, 0x25C66E, 0x25C7EC, 0x25D00A, 0x25D0BA, 0x25D187, 0x25D2E5, 0x25D3A0,   // VA
};

constexpr uintptr_t RETURN = 0x305CB4;         // VA: a `ret`
constexpr uint8_t RETURN_BYTE = 0xC3;
constexpr uint32_t NOT_TAKEN = 0xFFFFFFFF;     // NOTADDR

// The roll's third argument: s32 count at +4, then 16 bytes a target with the outcome at +8 of each.
constexpr uint32_t TARGET_COUNT = 0x04;
constexpr uint32_t TARGET_OUTCOME = 0x10;
constexpr uint32_t TARGET_BYTES = 0x10;
constexpr uint32_t TARGETS_MAX = 32;
constexpr uint32_t OUTCOME_HIT = 0;

}
