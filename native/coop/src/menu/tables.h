// Read from what the game loaded (Legacy's when replaced). One parser for live rows and host-test section files.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace ilc::menu {

constexpr uint32_t ACTION_CAP = 1024;
constexpr uint32_t LICENCE_CAP = 368;    // 46 bytes of licence bits
constexpr uint32_t ITEM_CAP = 64;
constexpr uint32_t MAGICK_CAP = 96;      // 12 bytes of ownership bits
constexpr uint32_t TECHNICK_CAP = 32;    // 4 bytes of ownership bits
constexpr uint32_t MEMBER_CAP = 40;      // party ids 0..0x27
constexpr uint32_t FIXED_SLOTS = 10;
constexpr uint32_t LICENCE_ACTIONS = 8;
constexpr uint32_t MAX_STRIDE = 1024;  // the live reader copies rows in chunks

struct action_rule {
    uint8_t present;
    uint8_t cost;
    uint8_t area;
    uint8_t targeting;    // self / allies / foes / initial target
    uint8_t kind;
    uint8_t cinematic;    // a Quickening with its own scene and chain
    uint16_t rules;       // school, KO/stone allies, no licence needed
    uint16_t target_flags;
    uint16_t content;     // what the party must own
};
static_assert(sizeof(action_rule) == 12, "action_rule layout (host tests read it)");

struct content_row {
    uint16_t action;
    uint16_t display;     // items; = action otherwise
    uint8_t sort;
    uint8_t reserved[3];
};
static_assert(sizeof(content_row) == 8, "content_row layout");

struct licence_node {
    uint8_t type;
    uint8_t count;
    uint16_t action[LICENCE_ACTIONS];
};
static_assert(sizeof(licence_node) == 18, "licence_node layout");

enum table_status : int32_t {
    TABLES_OK = 0,
    TABLES_MISSING = -1,
    TABLES_UNREADABLE = -2,
    TABLES_BAD_LAYOUT = -3,   // outside what the menu can use
    TABLES_MOVED = -4,
    TABLES_BAD_BASE = -5,     // rows are not where the game reads them
};

enum table_id : uint32_t {
    T_ACTIONS = 0,
    T_LICENCES = 1,
    T_MEMBERS = 2,
    T_ITEMS = 3,
    T_MAGICKS = 4,
    T_TECHNICKS = 5,
    T_AUGMENTS = 6,
    T_COUNT = 7,
};

struct catalog_tables {
    uint32_t status;
    uint32_t action_count;
    uint32_t licence_count;
    uint32_t item_count;
    uint32_t magick_count;
    uint32_t technick_count;
    uint32_t fixed_known;
    uint32_t channeling_known;
    uint16_t channeling[3];       // augments 91, 92, 93
    uint16_t ready;               // 1 = finish_tables returned TABLES_OK
    int32_t optional_status;      // live reader: first error of an optional table,
                                  // which leaves the catalog usable
    uint32_t reserved;
    uint64_t signature;           // FNV-1a over every parsed field
    action_rule actions[ACTION_CAP];
    licence_node licences[LICENCE_CAP];
    content_row items[ITEM_CAP];
    content_row magicks[MAGICK_CAP];
    content_row technicks[TECHNICK_CAP];
    uint16_t fixed[MEMBER_CAP][FIXED_SLOTS];   // only fixed-list guests use them
};

// Rows are read through `rows`, which the front end has checked.
struct table_view {
    const uint8_t* rows;
    uint32_t count;
    uint32_t stride;
};

// ST2E: magic, u32 count at +4, u16 row size at +8, u32 first-row offset at +12.
bool view_section(const uint8_t* section, size_t size, table_view* out);

// Others are left as they are. false = unusable layout.
bool parse_table(catalog_tables* t, table_id which, const table_view& v);
// Chunked form: begin (checks the shape, clears the table), rows, end (records the count).
bool begin_table(catalog_tables* t, table_id which, uint32_t count, uint32_t stride);
void parse_rows(catalog_tables* t, table_id which, uint32_t first, const uint8_t* rows, uint32_t n, uint32_t stride);
void end_table(catalog_tables* t, table_id which, uint32_t count);

// Every required table parsed, signature computed.
int32_t finish_tables(catalog_tables* t, uint32_t parsed_mask);

// nullptr if none.
const action_rule* rule_of(const catalog_tables& t, uint32_t action);

}
