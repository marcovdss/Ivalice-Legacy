// FFXII_TZA.exe 1.0.4.0 functions, called on the game thread from the UI-tick callback.
#pragma once

#include <stdint.h>

namespace ilc::submit::facts {

constexpr uintptr_t IMAGE_VA = 0x120000;   // VA: the fixed image base

// int (u32 issuer, u32 target, u16 action, u32 flag = 0): queue a manual action; wraps 0x311B20 with party id 0.
// Negative when the issuer or target does not resolve.
constexpr uintptr_t FN_SUBMIT_ACTION = 0x311CD0;   // VA
// int (u32 issuer, u32 target = 0, u8 party id, u16 action, u32 flag = 0): the same for a reserve member.
constexpr uintptr_t FN_SUBMIT_RESERVE = 0x311B20;  // VA
// void (u32 flag = 0): stock Dismiss; in summon mode queues action 0x113 on the Esper in party slot 3.
constexpr uintptr_t FN_DISMISS = 0x3138D0;         // VA
// int (actor*, u16 action): 0 admitted; 0x12 blocked, 0x13 MP short, 0x14 charges short, 0x15 gil short.
// A null actor is admitted and actor+0x698 is read unchecked: pass a live actor with a record.
constexpr uintptr_t FN_ADMISSION = 0x303BD0;       // VA
// int (u8 party id, u16 action, int = 0): 1 = owned (or in a guest's fixed list) and licensed.
constexpr uintptr_t FN_AVAILABLE = 0x3064F0;       // VA
// int 0x309B40(u8 id): gambits on (record +0 bit 2); void 0x311AF0(u8 id, int on): set or clear it.
constexpr uintptr_t FN_GAMBITS_QUERY = 0x309B40;   // VA
constexpr uintptr_t FN_GAMBITS_SET = 0x311AF0;     // VA
// record* (u8 id): [0x2EBF190] + 8 + id * 0x1C8, or null past 0x27.
constexpr uintptr_t FN_RECORD = 0x320A40;          // VA
// node* (ui manager*, u32 source, u32 target): the combat indicator line. Null when source == target (the node is
// retired instead).
constexpr uintptr_t FN_INDICATOR = 0x291010;       // VA
// int (u32 sound id): a UI sound.
constexpr uintptr_t FN_UI_SOUND = 0x249C60;        // VA

constexpr uintptr_t UI_MANAGER_PTR = 0x209BE80;    // VA: UI manager (UT-01 passes it to the tick)
constexpr uintptr_t BATTLE_STATE_PTR = 0x2EBF190;  // VA: party block (member records)
constexpr uint32_t MEMBER_RECORDS = 0x08;
constexpr uint32_t MEMBER_RECORD_SIZE = 0x1C8;
constexpr uint32_t MEMBER_LIMIT = 0x28;            // the record getter's bound
constexpr uint32_t LAYOUT_TABLE = 0x5A48;          // party layouts (9 u16 each)
constexpr uint32_t LAYOUT_STRIDE = 0x12;
constexpr uint32_t LAYOUT_CURRENT = 1;

// Actor.
constexpr uint32_t ACTOR_HANDLE = 0x08;
constexpr uint32_t ACTOR_BATTLE = 0x698;
constexpr uint32_t ACTOR_TARGET = 0x710;            // u32 handle of the current target (0 none)

// Combat indicator node.
constexpr uint32_t NODE_SOURCE = 0x2D0;            // u32 handle
constexpr uint32_t NODE_TARGET = 0x2D4;            // u32 handle
constexpr uint32_t NODE_FLAGS = 0x2EC;             // u32: bit 0 shown
constexpr uint32_t NODE_STATE = 0x2F0;             // u16: 1 starting, 2 active

// Statuses.
constexpr uint32_t ST_KO = 1u << 0;
constexpr uint32_t ST_STONE = 1u << 1;
constexpr uint32_t ST_BERSERK = 1u << 27;
constexpr uint32_t ST_NO_COMMAND = 0x8000203Bu;    // NOTADDR: KO, Stone, Stop, Sleep, Confuse, Disable, X-Zone

// Actions.
constexpr uint16_t ACTION_ATTACK = 0x96;
constexpr uint16_t ACTION_DISMISS = 0x113;
constexpr uint16_t ESPER_FIRST = 0x106;            // summons 0x106..0x112
constexpr uint16_t ESPER_LAST = 0x112;
constexpr uint16_t MEMBER_ESPER_FIRST = 27;        // party ids of materialized Espers
constexpr uint16_t MEMBER_ESPER_LAST = 39;
constexpr uint16_t MEMBER_NONE = 0xFFFF;

// The only UI sounds passed to the sound function, chest (0x27) included.
constexpr uint32_t SOUND_CHEST = 0x27;
constexpr uint32_t SOUND_REFUSED = 5;       // the stock menus' answer to a choice that cannot be made
constexpr uint32_t SOUND_IDS[] = {0x12, 0x13, 0x0A, 1, 2, 3, 4, SOUND_REFUSED, SOUND_CHEST};

// Pinned prologues; attach() compares them and registers nothing on a mismatch.
constexpr uint32_t PROLOGUE = 12;
struct prologue {
    uintptr_t va;
    uint8_t bytes[PROLOGUE];
};
constexpr prologue PROLOGUES[] = {
    {FN_SUBMIT_ACTION, {0x48, 0x83, 0xEC, 0x38, 0x44, 0x89, 0x4C, 0x24, 0x20, 0x45, 0x0F, 0xB7}},
    {FN_SUBMIT_RESERVE + 5, {0x89, 0x54, 0x24, 0x10, 0x55, 0x57, 0x41, 0x54, 0x41, 0x57, 0x48, 0x83}},   // WH-12 hooks the first five
    {FN_DISMISS, {0x40, 0x56, 0x48, 0x83, 0xEC, 0x30, 0x8B, 0xF1, 0xE8, 0xC3, 0xA0, 0xFF}},
    {FN_ADMISSION, {0x48, 0x89, 0x5C, 0x24, 0x10, 0x57, 0x48, 0x83, 0xEC, 0x20, 0x0F, 0xB7}},
    {FN_AVAILABLE, {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x57, 0x48}},
    {FN_GAMBITS_QUERY, {0x48, 0x83, 0xEC, 0x28, 0xE8, 0xF7, 0x6E, 0x01, 0x00, 0x48, 0x85, 0xC0}},
    {FN_GAMBITS_SET, {0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x8B, 0xDA, 0xE8, 0x43, 0xEF, 0x00}},
    {FN_RECORD, {0x80, 0xF9, 0x27, 0x76, 0x03, 0x33, 0xC0, 0xC3, 0x0F, 0xB6, 0xC1, 0x48}},
    {FN_INDICATOR, {0x40, 0x53, 0x56, 0x57, 0x48, 0x83, 0xEC, 0x60, 0x48, 0x8B, 0x05, 0x11}},
    {FN_UI_SOUND, {0x48, 0x83, 0xEC, 0x28, 0x83, 0x3D, 0x2D, 0x74, 0xE4, 0x01, 0x00, 0x75}},
};

}
