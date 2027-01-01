// Libra: party targets always reveal; a foe reveals while a party member has Libra unless it has Anti-Libra and CD-01
// is stock. Drops follow Hunter's Insight's save block, found via its code at CD-02. TI-01 turns native open requests into closes.
#pragma once

#include <stdint.h>

#include "hud/canvas.h"
#include "hud/driver.h"
#include "hud/snapshot.h"
#include "patch/detour.h"

namespace ilc::hud::target_info {

// Authoring units (1920x1080), anchored on the native TARGET INFO header (G22 E14) at 0.75 window scale.
namespace corner {
constexpr int16_t AUTHOR_W = 1920;
constexpr int16_t AUTHOR_H = 1080;
constexpr int16_t MARGIN_X = 47;        // from the left edge (TI) and the right edge (log)
constexpr int16_t HEADER_Y = 50;
constexpr uint16_t HEADER_SCALE = 75;   // native scale 100 at 0.75
constexpr int16_t RULE_DY = 20;
constexpr uint16_t RULE_W = 420;
constexpr uint16_t RULE_H = 2;
constexpr uint16_t ADVANCE_X100 = 1400; // estimated glyph advance at scale 100, x100; no text metrics

enum side : uint8_t { LEFT = 0, RIGHT = 1 };

struct box {
    int32_t x, y, w, h;
};
// In authoring units, or on a screen of that size (16:9 letterboxed).
box header_box(side s);
box header_box_on(side s, uint32_t screen_w, uint32_t screen_h);
// Authoring units.
int32_t text_width(uint32_t chars, uint16_t scale);
// alpha 0..0x80.
void header(canvas& cv, side s, int16_t y, const char* label, uint8_t alpha);
}

constexpr uint32_t NAME_MAX = 32;          // bytes incl. NUL
constexpr uint32_t ITEM_TEXT = 24;         // bytes incl. NUL
constexpr uint32_t DROP_LINES = 8;
constexpr uint32_t STATUS_SLOTS = 10;
constexpr uint64_t LIVE_MS = 250;          // presented within this keeps the native TI closed
constexpr uint64_t KO_FADE_MS = 300;
constexpr uint64_t GONE_HOLD_MS = 750;     // then fades
constexpr uint64_t GHOST_HOLD_MS = 250;    // then eases down
constexpr uint64_t GHOST_EASE_MS = 400;
constexpr uint32_t DANGER_LEVELS = 10;     // levels above the party's highest: red name
constexpr uint32_t MAX_COMMANDS_TI = 72;

enum view_flag : uint32_t {
    VIEW_SHOWN = 0x0001,
    VIEW_PARTY = 0x0002,
    VIEW_REVEAL = 0x0004,
    VIEW_LIBRA = 0x0008,
    VIEW_ANTI_LIBRA = 0x0010,
    VIEW_NAME = 0x0020,
    VIEW_DROPS = 0x0040,       // knowledge source found
    VIEW_DANGER = 0x0080,
    VIEW_BOSS = 0x0100,        // no source yet, never set
    VIEW_FAMILY = 0x0200,      // no source yet, never set
    VIEW_ELEMENTS_EXT = 0x0400,// Half/Null masks; no source yet, never set
    VIEW_IMMUNE = 0x0800,
    VIEW_KO = 0x1000,
    VIEW_GONE = 0x2000,
    VIEW_TIMERS = 0x4000,      // status seconds are meaningful
    VIEW_HP = 0x8000,
};

enum drop_kind : uint8_t { DROP = 0, STEAL = 1, SPECIAL = 2, POACH = 3 };
enum drop_state : uint8_t { ITEM_KNOWN = 0, ITEM_UNKNOWN = 1 };
enum drop_flag : uint8_t { DROP_TAKEN = 0x01, DROP_RARE = 0x02, DROP_GIL = 0x04 };
// Chain table tiers (section06): common 0, uncommon 1, rare 2, very rare 3, guaranteed 4.
constexpr uint32_t RARE_SLOT = 2;
constexpr uint32_t VERY_RARE_SLOT = 3;

struct drop_line {
    uint8_t kind;
    uint8_t state;
    uint8_t slot;
    uint8_t flags;
    char text[ITEM_TEXT];      // ASCII; "???" when unknown
};
static_assert(sizeof(drop_line) == 28, "drop_line layout");

enum status_flag : uint8_t { STATUS_ACTIVE = 0x01, STATUS_IMMUNE = 0x02, STATUS_TIMED = 0x04 };

struct view {
    patch::record_head head;   // flags = view_flag; generation = build counter
    uint64_t built_ms;
    uint64_t fade_from_ms;     // KO or gone: start of the hold or fade; 0 = none
    uint32_t handle;
    uint8_t seat;              // 1..4, 0 none; its colour edges the block
    uint8_t level;
    uint8_t weakness;          // battle_4_c 10.0 cell order
    uint8_t half;
    uint8_t null_;
    uint8_t status_count;
    uint8_t drop_count;
    uint8_t reserved;
    uint32_t seat_colour;      // packed rgba, 0x80 = 1.0
    uint32_t hp;
    uint32_t hp_max;
    uint32_t ghost;            // >= hp
    uint8_t status_id[STATUS_SLOTS];
    uint8_t status_flags[STATUS_SLOTS];
    uint16_t status_secs[STATUS_SLOTS];   // STATUS_TIMED only
    char name[NAME_MAX];
    drop_line drops[DROP_LINES];
};
static_assert(sizeof(view) <= 512, "the pass copies a view onto the game thread's stack");

// Foe aims first (latest since_ms, ties to the lower seat; seat 0's native aim wins), then an ally on a page.
// Returns seat 0..3 and the target index, or -1.
int32_t select_seat(const hud_snapshot& snap, int32_t* target_index);

// Left toggles the card; a press and P1's target mode edge within PAIR_MS count once. Aiming any action follows the hovered
// foe; an accepted Attack keeps its target until the actor turns away or the seat does something else.
constexpr uint64_t PAIR_MS = 250;
constexpr uint64_t LOST_MS = GONE_HOLD_MS + KO_FADE_MS;
constexpr uint64_t MATCH_MS = 2000;
constexpr uint16_t ACTION_ATTACK = 0x96;   // NOTADDR

enum want_source : uint8_t { WANT_NONE = 0, WANT_TOGGLE = 1, WANT_HOVER = 2, WANT_ATTACK = 3 };

struct want_in {
    uint8_t press;
    uint8_t native;              // seat 0: the field target mode holds focus on native_aim
    uint16_t confirmed_action;   // 0 none
    uint32_t native_aim;
    uint32_t current;            // 0 none
    uint32_t hovered;            // 0 none
    uint32_t confirmed_target;
    uint8_t pending;             // a command the game has not answered yet
    uint8_t reserved[3];
    uint64_t confirmed_ms;
};
static_assert(sizeof(want_in) == 32, "want_in layout (host tests build it)");

struct want_state {
    uint32_t toggle;             // 0 off
    uint32_t attack;             // 0 none
    uint32_t hovered;
    uint8_t native_was;
    uint8_t matched;
    uint8_t reserved[2];
    uint64_t toggle_ms;          // or the cursor it follows
    uint64_t hover_ms;
    uint64_t attack_ms;
    uint64_t confirmed_ms;
    uint64_t press_ms;
    uint64_t edge_ms;
    uint64_t toggle_bad_ms;      // 0 fine
    uint64_t attack_bad_ms;
};
static_assert(sizeof(want_state) == 80, "want_state layout (host tests build it)");

struct want {
    uint32_t handle;             // 0 = no card
    uint8_t source;
    uint8_t native;
    uint8_t reserved[2];
    uint32_t cut;                // stopped on purpose this beat: no gone hold
    uint32_t reserved2;
    uint64_t since_ms;
};
static_assert(sizeof(want) == 24, "want layout (host tests build it)");

want want_step(want_state* st, const want_in& in, const hud_snapshot& snap, uint64_t now);
// P1 reads its pad's D-pad Left since its MENU_LEFT carries LB too. Only with the seat's menu and selector closed.
bool left_press(uint32_t seat, uint32_t act_pressed, uint32_t pad_pressed, bool menu_closed, bool stock_frontend);
void apply_wants(hud_snapshot* snap, const want wants[SNAP_SEATS]);

struct gate_in {
    uint8_t party;
    uint8_t libra_known;
    uint8_t libra;
    uint8_t anti_libra;
    uint8_t anti_libra_stock;  // not patched out
};
// VIEW_REVEAL, VIEW_LIBRA, VIEW_ANTI_LIBRA.
uint32_t gate(const gate_in& in);

// Holds GHOST_HOLD_MS after a drop, eases over GHOST_EASE_MS, rises with HP at once.
struct ghost_state {
    uint32_t handle;
    uint32_t ghost;
    uint32_t from;
    uint32_t last_hp;
    uint64_t hit_ms;
};
uint32_t ghost_step(ghost_state* g, uint32_t handle, uint32_t hp, uint64_t now);

// Order: drops, steals, special drops, poaches; at most DROP_LINES. Null HI knowledge = not found.
using name_fn = bool (*)(void* ctx, uint16_t item, char* out, uint32_t cap);
uint32_t build_drops(const uint8_t* loot, const uint8_t* known, uint16_t steal_left, name_fn names, void* ctx,
                     drop_line* out, uint32_t cap);

// Single-byte game text to ASCII: control tokens skipped, unknown glyphs '?', newlines as spaces, trimmed.
uint32_t decode_text(const uint8_t* text, uint32_t len, char* out, uint32_t cap);
// " B" behind the name of the second foe of a kind; a long name is cut, never the letter. instance = the word at UNIT_INSTANCE.
void add_letter(char* name, uint32_t cap, uint32_t instance);

// KO, HP Critical and Libra left out; immune ones greyed when revealed. seconds = ticks / (300 * tick_scale).
uint32_t build_statuses(const hud_unit& u, uint32_t block, bool show_immune, uint32_t tick_scale, uint8_t* ids,
                        uint8_t* flags, uint16_t* secs);

// Alpha 0..0x80.
uint8_t fade_alpha(const view& v, uint64_t now);

// dy: the headers' boss-gauge drop.
uint32_t compose(canvas& cv, const view& v, uint64_t now, int16_t dy = 0);

// TI-01: whether the native window's open request becomes a close request now.
struct native_in {
    uint8_t enabled;
    uint8_t coop_on;           // not after the kill switch
    uint8_t attached;
    uint8_t p1_owned;          // clear: P1 may be on the stock battle menu, whose target list needs the native window
    uint64_t now;
    uint64_t last_drawn;       // 0 never
    uint64_t last_stamp;       // the overlay presented a frame; 0 never
};
bool hide_native(const native_in& in);
// Live inputs; TI-01 and the native give-back share it.
bool native_hidden_now(uint64_t now);

bool attach(uintptr_t image_base);   // false leaves the row stock
void step(uint64_t now_ms);          // co-op thread, after hud::snapshot::step
void stop();
void set_enabled(bool on);           // on by default
bool enabled();

// Game thread.
void draw(canvas& cv, const driver::pass_input& in);
// Render thread: an overlay frame that presented composed this element (its live view), as draw() does for the replay
// layer. TI-01's other stamp is overlay::presented_ms().
void note_composed(uint64_t now_ms);

int32_t ti01(patch::ctx* c, uint32_t epoch);

// Why an item name lookup missed (the battle log's diagnostic line names the stage).
enum name_miss : uint8_t {
    NM_OK = 0,
    NM_RESOURCE = 1,   // resource base not 0, or text global unreadable
    NM_NO_TABLE = 2,
    NM_TABLE = 3,      // pointer, header or stride
    NM_ROW = 4,
    NM_SECTION = 5,    // section 61 missing or implausible group count
    NM_GROUP = 6,
    NM_ENTRY = 7,
    NM_TEXT = 8,
};

// Co-op thread; shared with the battle log.
bool item_name_now(uint16_t item, char* out, uint32_t cap, uint8_t* why = nullptr);

bool latest(view& out);              // any thread, wait-free

enum hi_state : uint8_t {
    HI_UNKNOWN = 0,
    HI_ABSENT = 1,                   // CD-02 is stock: HI is not running
    HI_FOREIGN = 2,                  // CD-02 rewritten, not into a recognised block
    HI_FOUND = 3,
};

struct counters {
    volatile uint64_t built;
    volatile uint64_t empty;
    volatile uint64_t withdrawn;
    volatile uint64_t drawn;
    volatile uint64_t skipped_epoch; // other epoch, torn or absent
    volatile uint64_t native_closed;
    volatile uint64_t native_stock;
    volatile uint64_t name_misses;
    volatile uint64_t hi_scans;
};
const counters* stats();

struct status_view {
    uint8_t attached;
    uint8_t enabled;
    uint8_t hi;
    uint8_t text_ready;              // at the last lookup
    uint8_t anti_libra_stock;        // at the last read
    uint8_t reserved[3];
};
status_view status();

void test_reset();
void test_set_image_base(uintptr_t image_base);
void test_set_attached(bool on);
// The step without reading the published snapshot.
bool test_build(const hud_snapshot& snap, uint64_t now_ms, view* out);
bool test_build_wants(const hud_snapshot& snap, uint64_t now_ms, const want wants[SNAP_SEATS], view* out);
void test_publish(const view& v);
// 1 (default): select from the snapshot's seats; -1: from step()'s wants.
void test_force_seats(int32_t on);
void test_step_wants(const hud_snapshot& snap, uint64_t now_ms, want out[SNAP_SEATS]);   // no press
// FRONTEND_ACTIVE: 1 open, 0 closed, -1 unknown.
int32_t test_stock_frontend();
void test_set_last(uint64_t drawn_ms, uint64_t stamp_ms);
void test_set_p1_owned(int32_t owned);   // -1: the firewall record; 0 / 1 forced
bool test_item_name(uint16_t item, char* out, uint32_t cap);
// Returns hi_state and the save block address.
uint32_t test_find_hi(uint64_t* save_out, uint64_t* settings_out);
// Writes code in both shapes HI discovery reads.
constexpr uint32_t TEST_HI_SAVE_AT = 0x1A;
constexpr uint32_t TEST_HI_FLAGS_AT = 0x80;
uint32_t test_hi_code(uint8_t* out, uint32_t cap, uint64_t save, int32_t flag_disp);

}
