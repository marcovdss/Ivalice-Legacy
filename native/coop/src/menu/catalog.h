// Pure. Entries carry action ids, never text, so renamed actions read correctly. Story guests on the game's fixed list
// (7..0x19, 0x1B..0x27) use it instead of licences. Items: available = owned - (counter >> 10), so a seat cannot pick
// the last unit another seat queued. Berserk leaves only Attack; Silence greys the schools; seals grey their family.
#pragma once

#include <stdint.h>

#include "menu/tables.h"

namespace ilc::menu {

struct shared_state {
    uint32_t menu_flags;
    uint8_t magick_owned[12];
    uint8_t technick_owned[4];
    uint8_t mist_owned[4];
    uint8_t seals;
    uint8_t order_known;      // 1 = item_order holds the player's saved order
    uint8_t order_count;
    uint8_t reserved;
    uint16_t item_counts[ITEM_CAP];  // owned = value & 0x3FF, available = owned - (value >> 10)
    uint16_t item_order[ITEM_CAP];
    int32_t gil;              // the admission compares it signed
};
static_assert(sizeof(shared_state) == 288, "shared_state layout (host tests build it)");

struct seat_state {
    uint16_t member;
    uint8_t record_state;     // member record +0: bit 2 = gambits on
    uint8_t side;             // member record +5
    int16_t mp;
    uint8_t charges;          // member record +0x4E
    uint8_t esper_owner;      // an Esper is out and this character summoned it
    uint32_t status;          // timed | lasting
    uint8_t licences[46];
    uint8_t magick_licences[23];
    uint8_t augments[12];     // timed | lasting
    uint8_t magick;           // member record +0x2B; Legacy's MP economy scales with it
    uint8_t reserved[2];
    int32_t gil_reserved;     // actor +0xE58: gil already put aside for the queued action
};
static_assert(sizeof(seat_state) == 100, "seat_state layout (host tests build it)");

enum page_id : uint8_t {
    PG_ROOT = 0,
    PG_MAGICKS = 1,
    PG_WHITE = 2,             // PG_WHITE + school (0..4)
    PG_BLACK = 3,
    PG_TIME = 4,
    PG_GREEN = 5,
    PG_ARCANE = 6,
    PG_TECHNICKS = 7,
    PG_MIST = 8,
    PG_QUICKENINGS = 9,
    PG_SUMMONS = 10,
    PG_ITEMS = 11,
    PG_COUNT = 12,
    PG_NONE = 0xFF,
};
constexpr uint32_t SCHOOLS = 5;

enum entry_kind : uint8_t {
    EK_LABEL = 0,             // "No actions available": never selectable
    EK_PAGE = 1,
    EK_ACTION = 2,
    EK_TOGGLE = 3,
};

enum entry_flag : uint8_t {
    EF_ENABLED = 0x01,
    EF_SELF_ONLY = 0x02,      // no target picker: the character itself
    EF_REVIVE = 0x04,         // the picker offers KO allies
    EF_PARTY_FIRST = 0x08,    // party groups first, else foes first
    EF_MP_SHORT = 0x10,
    EF_SEALED = 0x20,         // a status or a command seal
    EF_COST_UNKNOWN = 0x40,   // effective cost unknown; not greyed for MP
    EF_HELD_BACK = 0x80,      // available 0
};

enum cost_flag : uint8_t {
    CF_SURCHARGE = 0x01,      // shown MP includes Legacy's surcharge
    CF_GIL = 0x02,            // Offering
    CF_CHARGES = 0x04,        // `cost` is Mist charges, not MP
    CF_GIL_SHORT = 0x08,
    CF_CHARGES_SHORT = 0x10,
};

enum target_group : uint8_t {
    TG_FOES = 0,
    TG_NEUTRALS = 1,
    TG_PARTY = 2,
    TG_RESERVE = 3,
    TG_COUNT = 4,
};

// Actions carry ROLE_ACTION.
enum entry_role : uint8_t {
    ROLE_ACTION = 0,
    ROLE_ATTACK = 1,
    ROLE_MAGICKS = 2,
    ROLE_MIST = 3,
    ROLE_DISMISS = 4,
    ROLE_GAMBITS = 5,
    ROLE_ITEMS = 6,
    ROLE_SCHOOL = 7,
    ROLE_TECHNICKS = 8,
    ROLE_QUICKENING = 9,
    ROLE_SUMMON = 10,
    ROLE_EMPTY = 11,
};

struct entry {
    uint8_t kind;
    uint8_t flags;
    uint8_t page;             // EK_PAGE: the page it opens; else PG_NONE
    uint8_t groups;           // bit = target_group
    uint16_t action;          // EK_ACTION
    uint16_t display;         // the action whose name/help to show (items: their +8 is a text link)
    uint16_t quantity;        // items: owned minus what is held back
    int16_t cost;             // game price plus Legacy's surcharge in MP, Mist charges for
                              // kinds 5/6; -1 unknown
    uint8_t default_group;
    uint8_t area;             // 0 for Quickenings
    uint8_t role;
    uint8_t cost_flags;
};
static_assert(sizeof(entry) == 16, "entry layout (host tests read it)");

constexpr uint32_t ENTRY_CAP = 256;

struct page_slot {
    uint16_t first;
    uint16_t count;
    uint8_t present;
    uint8_t reserved[3];
};
static_assert(sizeof(page_slot) == 8, "page_slot layout");

struct catalog {
    uint32_t valid;           // 1 = a complete tree
    uint16_t member;
    uint16_t used;
    uint64_t signature;       // tables, shared and seat state
    page_slot pages[PG_COUNT];
    entry entries[ENTRY_CAP];
};

enum build_status : int32_t {
    BUILD_OK = 0,
    BUILD_NO_TABLES = -1,
    BUILD_NO_MEMBER = -2,     // not a character with a menu
    BUILD_NO_FIXED = -3,      // a fixed-list guest, and the party-member table is unknown
    BUILD_FULL = -4,          // a foreign table
    BUILD_INVALID = -5,       // never expected from build_catalog
};

// Costs and the admission's cost checks: menu/cost.h.

// Includes Legacy's economy parameters in force.
uint64_t catalog_signature(const catalog_tables& t, const shared_state& sh, const seat_state& s);

// On failure `out` is left invalid.
int32_t build_catalog(const catalog_tables& t, const shared_state& sh, const seat_state& s, catalog* out);

// 0: not one of the six regular characters.
uint16_t first_quickening(uint32_t member);

inline const entry* page_entries(const catalog& c, uint32_t page)
{
    return page < PG_COUNT && c.pages[page].present ? &c.entries[c.pages[page].first] : nullptr;
}
inline uint32_t page_count(const catalog& c, uint32_t page)
{
    return page < PG_COUNT && c.pages[page].present ? c.pages[page].count : 0;
}

}
