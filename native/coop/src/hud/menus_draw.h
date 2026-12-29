// Co-op battle menus in the game's window style, drawn last. P1's window sits at the native command window (groups 14
// and 11); guest windows slide out of their party rows and stack in one column. draw() is pure in view, snapshot and time.
#pragma once

#include <stdint.h>

#include "hud/canvas.h"
#include "hud/driver.h"
#include "hud/snapshot.h"
#include "ilc/bridge_abi.h"
#include "menu/catalog.h"
#include "menu/gambits.h"
#include "menu/model.h"
#include "patch/detour.h"
#include "targets/targets.h"

namespace ilc::hud::menus_draw {

constexpr uint32_t SEATS = 4;
constexpr uint32_t VIEW_ROWS = 8;       // a window around the cursor
constexpr uint32_t ROW_TEXT = 24;       // NUL included
constexpr uint32_t ROW_VALUE = 8;       // MP cost or item count, NUL included
constexpr uint32_t TITLE_TEXT = 32;
constexpr uint32_t HELP_TEXT = 128;      // the footer carousels it; 64 cut long lines
constexpr uint64_t VIEW_STALE_MS = 250;
constexpr uint64_t SLIDE_MS = 150;      // native open table 0x915A58: 150, offset -40
constexpr int32_t SLIDE_DISTANCE = 40;  // authoring units

// The menus draw last and fit what is left.
constexpr uint32_t COMMAND_CAP = 120;
constexpr uint32_t TEXT_CAP = 1400;

// Reserved by the frame driver so no open window is dropped for room: four seats with every optional piece.
constexpr uint32_t FLOOR_COMMANDS_MAX = 113;
constexpr uint32_t FLOOR_TEXT_MAX = 738;
static_assert(FLOOR_COMMANDS_MAX <= COMMAND_CAP && COMMAND_CAP <= MAX_COMMANDS,
              "the menu share holds four floor windows, and fits the frame");
static_assert(FLOOR_TEXT_MAX <= TEXT_CAP && TEXT_CAP <= TEXT_POOL, "the menu text share holds four floor windows");

enum window_kind : uint8_t {
    WK_NONE = 0,
    WK_LIST = 1,
    WK_TARGET = 2,         // the pending action's candidates of one group
    WK_SELECTOR = 3,       // Change Leader, Change Character or KO recovery
};

enum row_flag : uint8_t {
    RF_GREY = 0x01,        // MP, status, seal, none left, not selectable
    RF_PAGE = 0x02,
    RF_TOGGLE = 0x04,      // the Gambits row: ON/OFF plate drawn
    RF_ON = 0x08,
    RF_KNOWN = 0x10,       // the state was read
    RF_ISSUER = 0x20,      // a target row that is the seat's own character
};

struct view_row {
    char text[ROW_TEXT];
    char value[ROW_VALUE]; // right-aligned; "" = none
    uint8_t flags;
    uint8_t reserved[7];
};
static_assert(sizeof(view_row) == 40, "view_row layout (host tests read it)");

struct seat_view {
    uint8_t kind;
    uint8_t selector;      // while WK_SELECTOR
    uint8_t row_count;
    uint8_t cursor;        // 0xFF none
    uint16_t first;        // rows[0] is item `first` of `total`
    uint16_t total;
    uint16_t member;       // party id, targets::MEMBER_NONE unknown
    uint8_t page;          // WK_LIST
    uint8_t group;         // WK_TARGET
    uint8_t groups;        // bit = target_group
    uint8_t depth;         // WK_LIST
    uint8_t colour_index;
    uint8_t reserved;
    uint32_t colour;       // packed rgba, 0x80 = 1.0
    uint32_t reserved2;
    uint64_t opened_ms;    // slide-in start
    char title[TITLE_TEXT];
    char name[ROW_TEXT];   // Player 1's header
    char help[HELP_TEXT];
    view_row rows[VIEW_ROWS];
};
static_assert(sizeof(seat_view) == 536, "seat_view layout (host tests read it)");

enum view_flag : uint32_t {
    VIEW_REDUCED = 0x01,
};

struct menu_view {
    patch::record_head head;   // epoch = session epoch, flags = view_flag, generation = build counter
    uint64_t built_ms;
    uint32_t open_mask;
    uint32_t reserved;
    seat_view seats[SEATS];
};
static_assert(sizeof(menu_view) == 32 + SEATS * sizeof(seat_view), "menu_view layout");

struct box {
    int16_t x, y, w, h;
};

// The reduced party list leaves it alone.
struct p1_geometry {
    int16_t list_x, list_y;    // G14.x + E0.x, G14.y + E0.y + E0.h - 14
    box help;                  // G11 + G11 E0
    box header;                // group 14's rect
    box name;                  // G14 E1
    box leader;                // G15 E0 at G14 E2
    box flag;                  // G15 E1
    box footer_l1, footer_r1;  // G30 footer: G31 E0, G32 E0
};
p1_geometry p1_native();

// HUD order; from the party-target hand to the screen's right.
box party_row(uint32_t index, uint32_t rows, bool reduced);
box party_list(uint32_t rows, bool reduced);

// Without the boss gauge; layout() uses the snapshot's flag.
box target_info_zone();
box log_zone();
// P1's window at its tallest, open or not.
box p1_window_zone();

struct window_layout {
    uint8_t seat;
    uint8_t kind;
    uint8_t visible;
    uint8_t start;
    uint8_t row_index;         // 0xFF: P1's native place, or no row
    uint8_t pushed;            // moved up to keep clear of another window
    uint8_t connector;
    uint8_t help_glass;
    box frame;
    box rows;                  // rows bottom-anchored
    box help;
    int16_t pitch;
    int16_t text_scale;
    uint32_t commands;
    uint32_t text_bytes;
    uint32_t reserved;
};
static_assert(sizeof(window_layout) == 48, "window_layout layout (host tests read it)");

struct frame_layout {
    uint32_t count;
    uint32_t commands;
    uint32_t text_bytes;
    uint32_t dropped;          // no room at all
    window_layout w[SEATS];
};

void layout(const menu_view& v, const hud_snapshot& snap, uint32_t commands, uint32_t text, frame_layout* out);

// Game thread; reads nothing but its arguments. Returns the windows drawn.
uint32_t draw(canvas& cv, const menu_view& v, const hud_snapshot& snap, uint64_t now_ms, uint8_t layout_mode);

// *dropped = bit per seat whose window was left out or lost a command to a full canvas.
uint32_t draw_seats(canvas& cv, const menu_view& v, const hud_snapshot& snap, uint64_t now_ms, uint8_t layout_mode,
                    uint32_t* dropped);

struct footprint {
    uint32_t commands;
    uint32_t text;
};
footprint floor_cost(const menu_view& v, const hud_snapshot& snap);

// A torn copy is retried once, else the last good copy of this epoch while fresh.
footprint prepare(const driver::pass_input& in);
// False: nothing drawn and the frame must not count as presenting.
bool pass(canvas& cv, const driver::pass_input& in);
// Game thread, after the passes.
uint32_t last_dropped();

void start(uintptr_t image_base, uint64_t now_ms);
void configure_from_settings(const ilc_settings& s);   // by seat or by character
void step(uint64_t now_ms);                             // or withdraw
void stop();

// Packed rgba (0x80 = 1.0); *index = the ilc_colour used.
uint32_t seat_colour(uint32_t seat, uint32_t member, uint8_t* index);

void publish(const menu_view& v);
void withdraw();
bool read(menu_view& out);   // any thread, wait-free; false if none, withdrawn or torn

// st2e characters, colour tokens skipped.
uint32_t decode_game_text(const uint8_t* in, uint32_t in_len, char* out, uint32_t cap);
// nullptr when none.
// skills: the character's Quickening rows are class skills.
const char* role_label(const menu::entry& e, bool skills);
const char* page_title(uint32_t page, bool skills);
const char* group_name(uint32_t group);

struct names {
    bool (*action)(void* ctx, uint32_t action, char* out, uint32_t cap);
    bool (*member)(void* ctx, uint32_t member, char* out, uint32_t cap);
    bool (*foe)(void* ctx, uint64_t name_text, char* out, uint32_t cap);
    void* ctx;
    // nullptr or false = the built-in line.
    bool (*help)(void* ctx, uint32_t action, char* out, uint32_t cap);
    // Whether a Quickening row is a class skill now; nullptr = never.
    bool (*skill)(void* ctx, uint32_t action);
};
// Pure given `n`. selector kind SEL_NONE = none.
struct seat_source {
    const menu::menu_model* model;
    const menu::gambit_state* gambits;
    const targets::candidate_list* cands;
    const void* selector;      // const frontend::selector*
    uint16_t member;
    uint8_t seat;
    uint8_t has_prev;          // the last window's kind, page and first item (scrolls at the edges)
    uint16_t prev_first;
    uint8_t prev_page;
    uint8_t prev_kind;
};
void build_seat(const seat_source& src, const names& n, seat_view* out);

struct counters {
    volatile uint64_t built;
    volatile uint64_t withdrawn;
    volatile uint64_t name_misses;    // shown as '?'
    volatile uint64_t drawn_frames;
    volatile uint64_t drawn_windows;
    volatile uint64_t stale;
    volatile uint64_t torn;
    volatile uint64_t squeezed;       // fewer rows than they had (frame share)
    volatile uint64_t dropped;
};
const counters* stats();

// kind 1 action, 2 character (party id), 3 foe name text pointer. Unreadable gives "?" and false.
bool live_name(uint32_t kind, uint32_t id, uint64_t pointer, char* out, uint32_t cap);
// nullptr past the last.
const char* builtin_help(uint32_t index);

void test_reset();
void test_set_image_base(uintptr_t image_base);
// nullptr: the live frontend.
void test_set_view_source(const menu_view* v);
bool test_build(uint64_t now_ms, menu_view* out);   // not published
// -1: the live relayout state.
void test_force_reduced(int32_t reduced);
// 0 = none.
void test_force_dropped(uint32_t mask);
// Uncached; kind 4 is an action's help line.
bool test_live_name(uint32_t kind, uint32_t id, uint64_t pointer, char* out, uint32_t cap);
const names& test_live_names();
// Through the caches, at this time; kind 0 empties them.
bool test_cached_name(uint32_t kind, uint32_t id, uint64_t now_ms, char* out, uint32_t cap);

}
