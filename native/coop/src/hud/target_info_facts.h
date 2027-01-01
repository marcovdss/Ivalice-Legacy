// Read only, except TI-01's two argument registers, which turn the open request into a close request.
#pragma once

#include <stdint.h>

namespace ilc::hud::tifacts {

constexpr uint64_t PINNED_BASE = 0x120000;

// 0x2BE1A0 calls the set routine 0x2BE300(slot = UI + 0x8FA0 + 0xAC0, edx = mode, r8d = id, r9d = handle) at TI-01,
// its only caller. r9d < 0 with r8d == 0 is the close request: clears slot +0x570 / +0x57E and closes any open window
// through 0x2BEA40 without creating one.
constexpr uint64_t TI_OPEN_CALL = 0x2BE20E;     // VA: TI-01, call 0x2BE300 (the row carries it)
constexpr uint64_t TI_SET = 0x2BE300;           // VA: the set routine
constexpr uint32_t CLOSE_ID = 0;                // r8d of the close request
constexpr uint32_t CLOSE_HANDLE = 0xFFFFFFFFu;  // NOTADDR: r9d of the close request (any negative value)

constexpr uint32_t ACTOR_UNIT = 0x10;           // pointer to the unit block
constexpr uint32_t UNIT_NAME = 0xF8;            // pointer to the name text (game encoding, NUL-terminated)
constexpr uint32_t UNIT_INSTANCE = 0x100;       // u16 copy number (1 = A), s16 name id: with one there is no letter (0x263A10)
constexpr uint32_t ACTOR_BATTLE = 0x698;        // pointer to the battle record
constexpr uint32_t ACTOR_EXT = 0x6A0;           // pointer to the extended battle block
constexpr uint32_t EXT_STEAL_LEFT = 0x14;       // u16: bit per steal slot still available (clear = already stolen)
constexpr uint32_t ACTOR_LOOT = 0xE60;          // pointer to the loot record (the area's unit record)
constexpr uint32_t ACTOR_CLASS = 0xE68;         // pointer to the class record
constexpr uint32_t CLASS_BESTIARY = 0x52;       // u16: bestiary index (0xFFFF none)
constexpr uint32_t REC_STATUS_BLOCK = 0x38;     // u32: statuses the status writer 0x30E360 refuses to add (op 3)

// 0x50 bytes read: u16 item ids, 0xFFFF = empty, 0xE000..0xEFFF = gil.
constexpr uint32_t LOOT_SIZE = 0x50;
constexpr uint32_t LOOT_DROPS = 0x28;           // 5 slots
constexpr uint32_t LOOT_STEALS = 0x32;          // 3 slots
constexpr uint32_t LOOT_POACHES = 0x44;         // 2 slots
constexpr uint32_t LOOT_SPECIAL_0 = 0x4A;       // Monograph drop
constexpr uint32_t LOOT_SPECIAL_1 = 0x4E;       // Canopic Jar drop
constexpr uint16_t NO_ITEM = 0xFFFF;
constexpr uint16_t GIL_FIRST = 0xE000;
constexpr uint16_t GIL_LAST = 0xEFFF;

// The native TI hides a foe's level and numbers under Anti-Libra via `test byte [rdi+0x111],2` at CD-01; a mod that
// patches it out (TIBB's noAntiLibra) makes Anti-Libra read absent.
constexpr uint64_t ANTI_LIBRA_TEST = 0x2BFFAA;  // VA: CD-01
constexpr uint8_t ANTI_LIBRA_STOCK[7] = {0xF6, 0x87, 0x11, 0x01, 0x00, 0x00, 0x02};

// Hunter's Insight replaces the call at CD-02 with a `jmp` into its code. Save block: u32 count (0x200), then 4 bytes
// per bestiary index (page 0 steals, 1 drops, 2 Monograph/Canopic, 3 poaches; bit = slot obtained). Settings: u32 cycle
// frames, u32 alwaysShowItems. Both addresses are read out of HI's code (find_hi).
constexpr uint64_t HI_HOOK = 0x2C0ACF;          // VA: CD-02
constexpr uint8_t HI_HOOK_STOCK[5] = {0xE8, 0x8C, 0x58, 0xFD, 0xFF};
constexpr uint32_t HI_CAVE_SCAN = 0x1800;       // NOTADDR: bytes of HI's code scanned from its jump target
constexpr uint32_t HI_SAVE_COUNT = 0x200;       // NOTADDR
constexpr uint32_t HI_PAGE_STEALS = 0;
constexpr uint32_t HI_PAGE_DROPS = 1;
constexpr uint32_t HI_PAGE_SPECIAL = 2;
constexpr uint32_t HI_PAGE_POACHES = 3;

// Loader 0x236C30 registers st2e tables via 0x3845F0 and section 61 via 0x3846F0, which rewrites the directory in
// place: section +4 + 4 * g = group g, group +4 + 4 * e = string e (u16 counts at +0); text starts 2 bytes in.
// Addresses are absolute only while the resource base is 0.
constexpr uint64_t RESOURCE_BASE_PTR = 0x1F83530;  // VA: u64, 0 in practice
constexpr uint64_t NAME_TEXT = 0x2EBF170;          // VA: u32, section 61 (0x236FD6)
constexpr uint32_t TEXT_GROUPS_MAX = 64;
constexpr uint32_t TEXT_STRINGS_MAX = 0x800;       // NOTADDR: entry bits of a text link
constexpr uint32_t TEXT_PREFIX = 2;
constexpr uint32_t TABLE_COUNT = 0x04;             // st2e: u32 rows
constexpr uint32_t TABLE_STRIDE = 0x08;            // st2e: u16 row size
constexpr uint32_t TABLE_ROWS = 0x0C;              // st2e: u32 address of the first row (relocated)

// Text link u16 = group << 11 | entry.
struct item_table {
    uint16_t first;
    uint16_t stride;     // the row size the link offset belongs to
    uint16_t link;       // offset of the u16 text link
    uint16_t reserved;
    uint64_t global;     // VA of the table pointer
};
constexpr item_table ITEM_TABLES[] = {
    {0x0000, 12, 8, 0, 0x2EBF100},   // VA: consumables, section 18 (0x236DCE)
    {0x1000, 52, 2, 0, 0x2EBF0F8},   // VA: equipment, section 13 (0x238169)
    {0x2000, 10, 6, 0, 0x2EBF098},   // VA: loot, section 32 (0x236E72)
};

}
