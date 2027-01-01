// Party-extras pass. Row k of n is at y = G40.y - gap * (n - 1 - k) in layout units; an unknown layout draws nothing.
// The low-HP glow goes through the game's own digit colour (HD-02/03).
#pragma once

#include <stdint.h>

#include "hud/canvas.h"
#include "hud/driver.h"
#include "hud/snapshot.h"
#include "ilc/bridge_abi.h"
#include "patch/patch_engine.h"

namespace ilc::hud::party_rows {

enum geometry_id : uint8_t {
    GEOMETRY_STOCK = 0,
    GEOMETRY_REDUCED = 1,   // relayout.h, or another writer's identical values
    GEOMETRY_COUNT,
    GEOMETRY_NONE = 0xFF,
};

uint8_t geometry_of(uint32_t layout_state);

// Canvas units.
struct anchor {
    int16_t top;
    int16_t pitch;
    int16_t name_x;         // the native party-target cursor's tip x
    int16_t name_y;
    int16_t edge_x, edge_y, edge_w, edge_h;
    int16_t numeral_x, numeral_y;                  // text origin
    uint16_t numeral_scale;                        // x100
    int16_t gauge_x, gauge_y, gauge_w, gauge_h;    // G40 E6
    int16_t status_x, status_y;
    int16_t status_w, status_h, status_stride;
    int16_t timer_dx, timer_dy;                    // relative to its icon
    uint16_t timer_scale;
    int16_t label_x, label_y;                      // native ACTION label (G50 E1)
    uint16_t label_scale;
    int16_t suffix_x, suffix_y;                    // after the native action gauge (G50 E0); nothing drawn there
    uint16_t suffix_scale;
    int16_t cursor_x, cursor_y;                    // top-left of the sprite, tip on the right
    int16_t cursor_w, cursor_h;
};
// rows 1..4; false for a bad argument or GEOMETRY_NONE.
bool row_anchor(uint8_t geometry, uint32_t index, uint32_t rows, anchor* out);
// Layout-unit y; also its canvas y.
int32_t row_layout_y(uint8_t geometry, uint32_t index, uint32_t rows);
int32_t canvas_y(uint8_t geometry, int32_t layout_y);

constexpr uint32_t STATUS_HP_CRITICAL = 1u << 29;
constexpr uint32_t STATUS_BUBBLE = 1u << 28;
constexpr uint32_t STATUS_KO = 1u << 0;
constexpr uint32_t STATUS_PETRIFY = 2;    // status ids holding a step counter instead of ticks
constexpr uint32_t STATUS_DOOM = 6;
constexpr uint32_t MAX_STATUS_ICONS = 2;  // room right of the native MP number
constexpr uint32_t DIM_LAST_S = 5;        // a beneficial status dims in its last seconds

// The most HP a unit with those statuses can have (0x300530).
uint32_t effective_max(uint32_t hp_max, uint32_t status);

// HP Critical (bit 29), or HP below max/5 (max doubled under Bubble). Never at 0 HP or KO.
bool low_hp(uint32_t hp, uint32_t hp_max, uint32_t status);

// Red pulsing between full and GLOW_LOW_ALPHA over GLOW_PERIOD_MS.
constexpr uint64_t GLOW_PERIOD_MS = 1400;
constexpr uint8_t GLOW_LOW_ALPHA = 0x4C;   // 0.6 at the trough
uint32_t glow_rgba(uint64_t now_ms);

// Seconds = ticks / (300 * tick_scale), rounded up: "12", "1:05" or "12m" (99m max). Doom and Petrify show value - 1.
uint32_t format_timer(int32_t ticks, uint32_t tick_scale, uint32_t status_id, char* out, uint32_t cap);
// -1 when unknown.
int32_t seconds_left(int32_t ticks, uint32_t tick_scale);
bool beneficial(uint32_t status_id);
// By group, then soonest to expire (unknown last), then bit.
struct status_pick {
    uint8_t id;
    uint8_t group;          // 0 ailment, 1 timed buff, 2 buff with no countdown
    uint8_t reserved[2];
    int32_t seconds;        // Doom/Petrify: step count; -1 unknown
};
uint32_t pick_statuses(const hud_unit& u, uint32_t tick_scale, status_pick* out, uint32_t cap);

// With more picks than slots the last slot cycles through the rest every CYCLE_MS.
constexpr uint64_t CYCLE_MS = 2000;
uint32_t cycle_overflow(status_pick* picks, uint32_t n, uint32_t slots, uint64_t now_ms);

// '1'..'4' for a seat, 'G' for a gambit ally, 0 for nothing.
char seat_glyph(uint8_t seat, bool party_member);

constexpr uint8_t COLOUR_NONE = 0xFF;
// PLAYER mode colours by seat; CHARACTER uses the regular's colour (guests and Espers use the seat's).
uint8_t row_colour(uint8_t colour_mode, const uint8_t seat_colours[ILC_SEATS], const uint8_t character_colours[6],
                   uint8_t seat, uint16_t member);
rgba colour_rgba(uint8_t colour_index);   // COLOUR_NONE = gambit silver

constexpr uint64_t GHOST_HOLD_MS = 1200;
constexpr uint64_t GHOST_DRAIN_MS = 400;
struct ghost {
    uint16_t member;        // 0xFFFF = empty
    uint16_t reserved;
    uint32_t hp_max;
    uint32_t hp;
    uint32_t from;          // HP when the drain started, or before the hit while held
    uint64_t hit_ms;
};
// Returns the HP the ghost shows (>= hp; == hp: no ghost).
uint32_t ghost_step(ghost& g, uint16_t member, uint32_t hp, uint32_t hp_max, uint64_t now_ms);

enum extra_flag : uint8_t {
    EXTRA_GAMBITS_ON = 0x01,
    EXTRA_ACTING = 0x02,            // battle action id below the table's bound
    EXTRA_CHOOSING = 0x04,          // P1's battle menu is open for this member and no guest window is open
    EXTRA_CHOOSING_TARGET = 0x08,   // on a target page
    EXTRA_READ = 0x10,
};
struct row_extra {
    uint16_t member;        // MEMBER_NONE = unused
    uint8_t flags;
    uint8_t colour;         // COLOUR_NONE if none
    uint16_t action;        // 0xFFFF none
    uint16_t reserved;
};
static_assert(sizeof(row_extra) == 8, "row_extra layout");

struct rows_record {
    patch::record_head head;
    uint64_t sampled_ms;
    uint8_t geometry;
    uint8_t enabled;
    uint8_t reserved[2];
    uint8_t seat_colour[SNAP_SEATS];    // ilc_colour per seat, COLOUR_NONE
    row_extra rows[SNAP_MEMBERS];
};
static_assert(sizeof(rows_record) == 64, "rows_record layout");

bool attach(uintptr_t image_base);                    // HP colour call rows, pins checked
void configure_from_settings(const ilc_settings& s);
void step(uint64_t now_ms);                           // co-op thread, after the snapshot
void stop();
bool read(rows_record* out);                          // any thread, wait-free; false: none/torn
void set_enabled(bool on);
bool enabled();
// GLOW off runs the HP rows stock; a still-coloured row is forced once more with the native colour.
enum part : uint32_t {
    PART_EDGE = 0x01,
    PART_GLOW = 0x02,       // HD-02/HD-03
    PART_GHOST = 0x04,      // tracked while off, so turning it on shows no old hit
    PART_ACTION = 0x08,
    PART_TIMERS = 0x10,
    PART_CURSORS = 0x20,
    PART_ALL = 0x3F,
};
void set_parts(uint32_t parts);
uint32_t parts();

// Game thread.
void draw(canvas& cv, const driver::pass_input& in);

// HD-02: HP digits call (rcx = row window, edx = HP, r8d = status, rbx = party-HUD record); a low-HP row gets
// row +0xE0 set to -1 around it to force a redraw. HD-03: digit setter call (rcx = first digit node, r9d = colour, rdi = row).
int32_t hp_call(patch::ctx* c, uint32_t epoch);
void hp_after(patch::ctx* c, uint32_t epoch);
int32_t digits_call(patch::ctx* c, uint32_t epoch);

struct counters {
    volatile uint64_t samples;
    volatile uint64_t drawn_frames;
    volatile uint64_t no_geometry;     // unknown layout
    volatile uint64_t no_record;       // torn, other epoch, stale
    volatile uint64_t capped;
    volatile uint64_t forced;          // glow, or a last native recolour
    volatile uint64_t glowed;
    volatile uint64_t hp_declined;     // switch, RENDER, unreadable record
};
const counters* stats();

struct status_view {
    uint8_t attached;
    uint8_t enabled;
    uint8_t hp_rows_hooked;            // no gate or optional skip
    uint8_t geometry;
};
status_view status();

constexpr uint32_t PASS_MAX_COMMANDS = 40;   // 4 rows + 4 cursors
constexpr uint64_t RECORD_STALE_MS = 250;

void test_reset();
void test_publish(const rows_record& r);
bool test_read(rows_record* out);
void test_set_image_base(uintptr_t base);
void test_set_attached(bool on);
void test_force_layout_state(int32_t state);   // -1 = the live one
int32_t test_row(uint32_t which);   // 0 = HD-02, 1 = HD-03
bool test_glow_pending(uint64_t* row, uint32_t* rgba);
uint32_t test_coloured_rows();
const ghost* test_ghosts();

}
