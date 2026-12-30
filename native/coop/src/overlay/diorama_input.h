// IN-G skips the dispatcher 0x2481C0 while the focus [0x208EBC0] is the never-drawn list 0x280DE0 or panel 0x285290.
// HN-1 skips the hand 0x367940 while the window it points at [0x22CBE68] is one of them. Both windows ignore message 0xB.
#pragma once

#include <stdint.h>

#include "overlay/diorama.h"
#include "patch/detour.h"

namespace ilc::overlay::diorama_input {

namespace facts {
constexpr uint64_t PINNED_BASE = 0x120000;
constexpr uint64_t DISPATCH_SITE = 0x2505A3;     // VA: IN-G, `call 0x2481C0`
constexpr uint64_t DISPATCHER = 0x2481C0;        // VA
constexpr uint64_t DISPATCH_RESUME = 0x2505A8;   // VA
constexpr uint64_t DISPATCH_SITE_B = 0x250666;   // VA: IN-G2, the same call on the unpaused branch (the menu's usual one)
constexpr uint64_t DISPATCH_RESUME_B = 0x25066B; // VA
constexpr uint64_t FOCUS_PTR = 0x208EBC0;        // VA: u64, the window the dispatcher feeds
constexpr uint64_t HAND_SITE = 0x245580;         // VA: HN-1, `call 0x367940`
constexpr uint64_t HAND_DRAW = 0x367940;         // VA
constexpr uint64_t HAND_RESUME = 0x245585;       // VA
constexpr uint64_t HAND_OWNER_PTR = 0x22CBE68;   // VA: u64, stored by 0x368360
constexpr uint64_t MANAGER_PTR = 0x209AC30;      // VA: u64 -> the main menu manager
constexpr uint32_t MGR_LIST = 0xD8;              // u64
constexpr uint32_t MGR_PANEL = 0xF8;             // u64
constexpr uint32_t MGR_INFO = 0xAC8;             // u64[9] member info, index = panel row
constexpr uint64_t NOTIFY = 0x247510;            // VA: int (window, event, value), message 0xC
constexpr uint64_t PANEL_ROW = 0x285A10;         // VA: void (row)
constexpr uint64_t PANEL_MODE = 0x285B20;        // VA: void (mode, row)
constexpr uint64_t PARTY_TOGGLE = 0x284C90;      // VA: void (panel, row window)
constexpr uint64_t MEMORY_SET = 0x2527B0;        // VA: void (6, k, value)
constexpr uint64_t UI_SOUND = 0x249C60;          // VA: int (id)
constexpr uint64_t CLOSE_CHECK = 0x2823E6;       // VA: the list's close-time party check (another mod may own it)
constexpr uint64_t ELIGIBLE_CHECK = 0x28266F;    // VA: the Equip/Licenses member re-check (another mod may own it)
constexpr uint64_t TOGGLE_GUEST_CHECK = 0x284CC4;   // VA: the toggle's guest refusal (another mod may own it)
constexpr uint32_t MGR_LOCKS = 0xD3C;            // u32
constexpr uint32_t LOCK_PARTY = 0x04;            // NOTADDR: party change locked
constexpr uint32_t LOCK_FIXED = 0x08;            // NOTADDR: rows with ROW_FIXED stay
constexpr uint32_t LIST_STATE = 0xC0;            // u32: 0 top, 4 member pick
constexpr uint32_t LIST_COUNT_AT = 0xD0;         // u16
constexpr uint32_t LIST_CHOSEN = 0x268;          // u64 -> the record the last accepted confirm chose
constexpr uint32_t LIST_FRAMED = 0x260;          // u64: the framed child
constexpr uint32_t FRAMED_STATE = 0xE0;          // u32
constexpr uint32_t FRAMED_IDLE = 0x200000;       // NOTADDR: framed +0xE0 bit 21, the top page takes input
constexpr uint32_t FRAMED_MUTE = 0x400000;       // NOTADDR: framed +0xE0, no refusal sound
constexpr uint32_t FRAMED_SCROLL = 0xF2;         // s16: the first row shown
constexpr uint32_t FRAMED_ROW = 0xF4;            // s16: the cursor's row on screen
constexpr uint32_t FRAMED_REFUSED = 0xFD;        // s8: the refusal sound, 0 = 5, -1 none
constexpr uint32_t LIST_PICKING = 0x80000;       // NOTADDR: list flags while the member pick is open
constexpr uint32_t PANEL_ROWS = 0xC0;            // u64[9]: the stats rows (0x283BB0)
constexpr uint32_t PANEL_MODE_AT = 0x110;        // u16: 2 takes input
constexpr uint32_t PANEL_CURSOR = 0x114;         // s16
constexpr uint32_t PANEL_PENDING = 0x116;        // u8: toggle slides still running
constexpr uint32_t PANEL_PICK = 0x11C;           // u16: confirm mask of the member pick (0 on the Party page)
constexpr uint32_t PANEL_PARTY = 0x120;          // u16: confirm mask of the Party page
constexpr uint32_t ROW_INDEX = 0xC0;             // s32: the row's info index
constexpr uint32_t ROW_FLAGS = 0xFC;             // u32
constexpr uint32_t ROW_IN_PARTY = 0x08;          // NOTADDR
constexpr uint32_t ROW_HELD_BACK = 0x04;         // NOTADDR: the close check refuses when every active carries it
constexpr uint32_t ROW_FIXED = 0x20;             // NOTADDR
constexpr uint32_t INFO_TARGETED = 0x20000;      // NOTADDR: info dword 0, a foe targets the member (help 0xC9C)
constexpr uint32_t INFO_MEMBER = 0x60;           // s16, -1 empty
constexpr uint32_t INFO_GUEST = 0x02;            // NOTADDR: info dword 0
constexpr uint32_t EV_MOVE = 0x8000;             // NOTADDR
constexpr uint32_t EV_CONFIRM = 0x8001;          // NOTADDR: returns 1 when refused
constexpr uint32_t EV_BACK = 0x8002;             // NOTADDR
constexpr int32_t PANEL_CONFIRMED = 3;           // NOTADDR
constexpr int32_t PANEL_LEFT = 4;                // NOTADDR
constexpr int32_t MEMORY_MENU = 6;               // NOTADDR
constexpr int32_t MEMORY_MEMBER = 4;             // NOTADDR
constexpr uint32_t SOUND_CURSOR = 1;             // NOTADDR
constexpr uint32_t SOUND_CONFIRM = 2;            // NOTADDR
constexpr uint32_t SOUND_BACK = 3;               // NOTADDR
constexpr uint32_t SOUND_REFUSED = 5;            // NOTADDR
constexpr uint16_t TEXT_STATUS = 0x4B4;          // NOTADDR
constexpr uint16_t TEXT_LICENSES = 0x4B5;        // NOTADDR
constexpr uint16_t TEXT_EQUIP = 0x4B6;           // NOTADDR
constexpr uint16_t TEXT_GAMBITS = 0x4B9;         // NOTADDR
constexpr int16_t MEMBER_LAST_MAIN = 5;          // NOTADDR: stock Equip/Licenses take members 0..5, no guest
constexpr uint64_t FRAMED_HANDLER = 0x2D2DB0;    // VA
constexpr uint64_t LABEL_HANDLER = 0x2CD170;     // VA
constexpr uint64_t FRAMED_EXTRA_HANDLER = 0x2D1420;  // VA
constexpr uint64_t PORTRAIT_HANDLER = 0x284450;  // VA
constexpr uint64_t STATS_HANDLER = 0x283BB0;     // VA
constexpr uint32_t FLAG_DRAWN = 0x001;           // NOTADDR
constexpr uint32_t FLAG_INPUT = 0x008;           // NOTADDR
constexpr uint32_t FLAG_OPENING = 0x200;         // NOTADDR
constexpr uint32_t FLAG_DYING = 0x400;           // NOTADDR
}  // namespace facts

constexpr uint64_t LIVE_MS = 250;          // the diorama's frames and player 1's input both this recent
constexpr uint64_t QUEUE_AGE_MS = 300;
constexpr uint64_t CONFIRM_AGE_MS = 600;   // a Confirm or Back may wait this long for a slide or a page
constexpr uint64_t CLOSE_AGAIN_MS = 2000;  // a second Back this soon after a refused close is sent anyway
constexpr uint32_t QUEUE = 8;
constexpr uint32_t CHAIN_MAX = 8;          // parent hops to the list or the panel
constexpr uint32_t ROOT_MAX = 32;          // parent hops of the delivery check
constexpr uint32_t ROWS = 9;
constexpr uint32_t BOXES = diorama::ACTIVE_MAX + diorama::RESERVE_MAX;   // 0-3 the active slots, then the reserve
constexpr uint64_t REPEAT_FIRST_MS = 250;  // the stick and the arrow keys, as the action layer repeats MENU_*
constexpr uint64_t REPEAT_NEXT_MS = 100;
constexpr uint64_t SWAP_WAIT_MS = 2000;    // Party page ready (+0x116 == 0) this long and a swap step still cannot run
constexpr uint64_t CARDS_WAIT_MS = 1000;   // an A held for the party record to draw the toggled rows, then the buzzer
constexpr uint64_t REOPEN_MS = 60;         // the greyed list after a member screen, before it is confirmed again
constexpr uint64_t STALL_MS = 200;         // ours but on no page this long: the dispatcher runs (SWAP_WAIT_MS mid-swap)
constexpr uint64_t PICK_OPEN_MS = 1000;    // the member pick reopening after a re-confirm (or opening) may take this long
constexpr uint64_t EXPECT_MS = 500;        // back on the list with a pick command chosen: ours before the diorama draws
constexpr uint64_t CODE_MS = 1000;         // the three code-site checks are read again this often
constexpr uint16_t NO_MEMBER = 0xFFFF;

// OURS_HUD_PARTY: the field party panel (the stock leader picker) while it is in the never-draw set.
enum ours : uint8_t { OURS_NONE = 0, OURS_LIST = 1, OURS_PANEL = 2, OURS_HUD_PARTY = 3 };

// ---- IN-G and HN-1 ---------------------------------------------------------------------------------------------------
struct ing_in {
    uint8_t rows_armed;
    uint8_t option_on;
    uint8_t coop_on;
    uint8_t menu;          // mode 3, frontend 2 open
    uint8_t focus;         // ours: the focused window
    uint8_t drawing;       // the diorama drew within LIVE_MS
    uint8_t pad_live;      // player 1's input ticked within LIVE_MS
    uint8_t reserved;
};
static_assert(sizeof(ing_in) == 8, "ing_in layout (host tests)");

enum why_bit : uint32_t {
    WHY_ROWS = 0x01, WHY_OPTION = 0x02, WHY_COOP = 0x04, WHY_MENU = 0x08, WHY_FOCUS = 0x10, WHY_DRAWING = 0x20,
    WHY_PAD = 0x40, WHY_STALLED = 0x80,
};
// 0: IN-G skips the dispatcher; else the bit of the first failing condition.
uint32_t ing_gate(const ing_in& in);

struct hand_in {
    uint8_t rows_armed;
    uint8_t option_on;
    uint8_t coop_on;
    uint8_t owner;         // ours: the hand window's chain
};
// 0: HN-1 skips the hand.
uint32_t hand_gate(const hand_in& in);

// ---- the driver (pure) -----------------------------------------------------------------------------------------------
enum command : uint8_t { CMD_NONE = 0, CMD_UP, CMD_DOWN, CMD_LEFT, CMD_RIGHT, CMD_CONFIRM, CMD_BACK, CMD_CLOSE, CMD_REMOVE };
constexpr uint8_t CMD_REPEAT = 0x80;       // on a direction: a repeat pulse, which stops at the ends instead of wrapping
constexpr uint8_t CMD_MASK = 0x7F;
// Game thread: player 1's commands since the last call (at most 3), for a menu that is open while the main menu is not.
uint32_t player_commands(uint64_t now, uint8_t out[3]);
bool player_connected(uint64_t now);
enum dir_bit : uint32_t { DIR_UP = 1, DIR_DOWN = 2, DIR_LEFT = 4, DIR_RIGHT = 8 };

struct pad_in {
    uint32_t act_pressed;
    uint32_t act_repeated;
    uint32_t act_held;
    uint32_t pad_held;             // ilc_pad_control bits (the left stick)
    uint32_t keys_held;            // dir_bit: the arrow keys (the seat owns the keyboard, the game is in front)
    uint32_t pad_pressed;          // ilc_pad_control bits: X, which P1 leaves unbound to reach the game
};
struct hold_state {
    uint32_t held;                 // dir_bit: the stick, MOVE_* and the arrows last call
    uint32_t reserved;
    uint64_t next_ms;              // the next repeat pulse
};
// Player 1's input to commands, in order: a vertical step, a horizontal step, then confirm, back or the list's close
// shortcut (the game's 0x1000 button, Y: player 1's PARTY). MENU_* repeat in the action layer; the stick, MOVE_* and
// the arrows repeat here (a repeat carries CMD_REPEAT). A stick held diagonally keeps the axis it held first.
// Returns the count (<= 3).
uint32_t commands_of(const pad_in& in, hold_state& h, uint64_t now, uint8_t out[3]);

struct queue {
    uint8_t cmd[QUEUE];
    uint64_t at[QUEUE];
    uint8_t head;
    uint8_t n;
    uint8_t reserved[6];
};
bool push(queue& q, uint8_t cmd, uint64_t now);   // false when full
uint32_t expire(queue& q, uint64_t now);          // heads past their age removed; returns how many
void restamp(queue& q, uint64_t now);             // queued directions made fresh (they wait for a page that is opening)
uint8_t front(const queue& q);                    // CMD_NONE when empty
void pop(queue& q);

// The game's state at one IN-G call.
struct view {
    uint64_t list;
    uint64_t panel;
    uint64_t row_window[ROWS];
    uint32_t list_state;
    uint32_t list_flags;
    uint32_t framed_state;
    uint32_t framed_cursor;        // scroll + row
    uint32_t count;
    uint32_t locks;                // mgr +0xD3C
    uint32_t info_flags[ROWS];
    uint32_t row_flags[ROWS];
    int32_t row_index[ROWS];
    int16_t member[ROWS];          // -1 empty or unreadable
    uint16_t text_id[diorama::LABELS_MAX];
    uint16_t panel_mode;
    uint16_t panel_pick;
    uint16_t panel_party;
    int16_t panel_cursor;
    int16_t refused_sound;         // -1 none
    uint16_t chosen_text;          // [list +0x268] text id, 0 unread
    uint8_t panel_pending;
    uint8_t panel_ok;
    uint8_t rows_ok;
    uint8_t focus;                 // ours
    uint8_t deliver;               // vanilla would deliver message 0xA to the focused window now
    uint8_t eligible_any;          // the Equip/Licenses re-check is not stock: any member is taken
    uint8_t close_stock;           // the close-time party check is stock
    uint8_t toggle_guests;         // the toggle refuses guests (stock)
    uint8_t reserved[6];
};

struct boxes {
    uint16_t member[BOXES];        // NO_MEMBER: an empty box
    uint8_t slot[BOXES];           // the drawn card's slot (what the scene marks), 0xFF none
    uint8_t drawn;                 // built from a party record
    uint8_t reserved[2];
};
// The cards as the scene draws them: boxes 0-3 the clusters left to right, 4-8 the reserve cards top to bottom. A box
// is never a panel row: every action resolves its member to the row that holds it.
void boxes_of(const diorama::party_record* p, boxes* out);

enum page : uint8_t { PAGE_BUSY = 0, PAGE_TOP = 1, PAGE_PICK = 2, PAGE_PARTY = 3 };
uint8_t page_of(const view& v);

enum sub : uint8_t { SUB_NONE = 0, SUB_LICENSES = 1 };   // our member pick for Licenses, the game on its top page

struct driver {
    uint64_t list;                 // the list the cursors were seeded on (0: seed at the next call)
    uint64_t close_refused_ms;
    uint64_t swap_ms;              // since when the Party page has been ready for the swap step, 0 not ready
    uint64_t held_ms;              // when the held A was pressed
    uint16_t box_member;
    uint16_t pick_text;            // the command whose member pick the game opened
    uint16_t first_text;           // the records the top cursor was seeded on
    uint16_t mark;                 // the member A marked on the Party page, NO_MEMBER none
    uint16_t swap_first;           // the swap under way: toggled first, then second
    uint16_t swap_second;
    uint16_t last_active;          // the member the cursor last rested on in each group, for Up and Down
    uint16_t last_reserve;
    uint16_t held;                 // the member an A waits on while the cards lag the rows, NO_MEMBER none
    uint16_t reserved16;
    uint8_t count;
    uint8_t top;
    uint8_t box;
    uint8_t page;
    uint8_t sub;
    uint8_t swapping;              // swap_phase
    uint8_t first_was_in;          // the first member's in-party bit before its toggle
    uint8_t shown_page;            // the last page that was not PAGE_BUSY (held for the highlight through busy frames)
};

enum call_id : uint8_t {
    CALL_NOTIFY = 1, CALL_PANEL_ROW = 2, CALL_PANEL_MODE = 3, CALL_TOGGLE = 4, CALL_MEMORY = 5, CALL_SOUND = 6,
};
enum call_flag : uint8_t { CF_STOP_IF_REFUSED = 0x01, CF_IF_REFUSED = 0x02 };   // after a confirm the list refused
struct call {
    uint8_t id;
    uint8_t flags;
    uint8_t reserved[6];
    uint64_t a, b, c;
};
enum result : uint8_t { RES_DONE = 0, RES_WAIT = 1, RES_DROP = 2 };
enum drop_why : uint8_t {
    DROP_NONE = 0, DROP_EMPTY = 1, DROP_INELIGIBLE = 2, DROP_PARTY = 3, DROP_ROW = 4, DROP_NO_ROWS = 5,
    DROP_REFUSED = 6,              // done with the refusal sound only
    DROP_SWAP = 7,                 // a swap's first toggle never settled: the second is not sent
};
constexpr uint32_t PLAN_CALLS = 4;
struct plan {
    uint8_t n;
    uint8_t result;
    uint8_t why;                   // drop_why
    uint8_t reserved[5];
    call calls[PLAN_CALLS];
};
static_assert(sizeof(call) == 32 && sizeof(plan) == 8 + 32 * PLAN_CALLS, "plan layout (host tests)");

// Follows the game before a command: a new list seeds the cursors from the game's own, a page change seeds the member
// cursor from the panel's, and a member the formation moved keeps the cursor.
void sync(driver& d, const view& v, const boxes& b);
void plan_command(driver& d, const view& v, const boxes& b, uint8_t cmd, uint64_t now, plan* out);
enum swap_phase : uint8_t {
    SWAP_NONE = 0,
    SWAP_SECOND = 1,               // the first toggle is sent: the second waits for the Party page with +0x116 == 0
    SWAP_UNDO = 2,                 // the second cannot follow: the first toggles back once the Party page is ready
};
// The swap under way or the held A, before any command: RES_WAIT while it waits (or none runs), else its toggle or
// the refusal. The swap survives other pages and a give-back; its clock runs only while the Party page is ready.
void plan_pending(driver& d, const view& v, const boxes& b, uint64_t now, plan* out);
// Called whenever IN-G gives the menu back: a swap under way turns into its undo, and its clock restarts.
void paused(driver& d);
bool close_ok(const view& v);
bool eligible(const view& v, uint32_t row, uint16_t text_id);
// The toggle's own refusals (0x284C90): the guest test only while it is stock, the party and fixed locks, a targeted
// member.
bool toggle_refused(const view& v, uint32_t row);
// A join stays within the close check's live limit (stock 3 non-guests, rewritten 4 actives); 0x284C90 has none.
bool join_fits(const view& v, uint32_t row);
bool toggle_ok(const view& v, uint32_t row);
// Seat 1 has a connected pad or the keyboard (a configured pad alone may be unplugged).
bool seat_live(uint32_t frame_flags, uint32_t action_flags);
// The row whose info (mgr +0xAC8[row] +0x60) holds the member, -1 none.
int32_t row_of(const view& v, uint16_t member);
// row_of, and the panel row window [panel +0xC0 + 8 * row] reads with that same info index at +0xC0 (what 0x284C90
// and the order builder 0x284970 both rely on); -1 otherwise.
int32_t toggle_row(const view& v, uint16_t member);

enum swap_why : uint8_t {
    SW_OK = 0, SW_EMPTY = 1, SW_ROW = 2, SW_REFUSED = 3, SW_LIMIT = 4,
    SW_SAME_SIDE = 5,              // both active or both reserve: the order is rebuilt from the rows, no reorder exists
};
struct swap_order {
    uint16_t first;
    uint16_t second;
    uint8_t why;
    uint8_t reserved[3];
};
// An active and a reserve member trade places as two toggles: the join first while it fits the live limit, else the
// leave first; both members are checked before anything is sent, so no half swap starts.
uint8_t swap_order_of(const view& v, uint16_t a, uint16_t b, swap_order* out);

// ---- module ------------------------------------------------------------------------------------------------------------
void attach(uintptr_t image_base);   // boot: IN-G and HN-1 registered and armed (stock until their gates hold)
bool armed();                        // both rows hooked with open gates
void step(uint64_t now_ms);          // co-op thread: hook.log lines

// Render thread: the cursors to draw while the driver owns the input (false: the game's own).
struct cursor_view {
    uint8_t top;
    uint8_t focus;                 // diorama::focus_kind
    uint8_t page;
    uint8_t reserved;
    uint16_t member;               // the member under the cursor, NO_MEMBER none (the scene finds its drawn card)
    uint16_t mark;                 // the Party page's marked member, NO_MEMBER none
};
bool cursor(uint64_t now_ms, cursor_view* out);

struct counters {
    volatile uint64_t owned;        // IN-G calls skipped
    volatile uint64_t commands;     // commands read from player 1
    volatile uint64_t sent;         // commands that reached the game
    volatile uint64_t refused;      // confirms the list refused; closes and toggles refused with the buzzer
    volatile uint64_t dropped;      // commands dropped (precondition, age, queue full)
    volatile uint64_t give_backs;   // ownership given back because the diorama or the input went silent
    volatile uint64_t hand_skipped;
    volatile uint64_t gate_dropped; // commands read on frames the gate gave to stock (never sent)
    volatile uint64_t expected;     // frames kept ours before the diorama drew, back on a pick command
    volatile uint64_t reopens;      // pick commands confirmed again after a member screen
    volatile uint64_t top_restored; // our top cursor pushed back to the list after a give-back
    volatile uint64_t passed;       // frames the dispatcher ran while the reopening panel takes no pad input
    volatile uint64_t pick_open_ms; // the last time from a re-confirm to the first owned member pick frame
};
const counters* stats();

struct status_view {
    uint8_t armed;
    uint8_t owning;      // the last IN-G decision skipped the dispatcher and is recent
    uint8_t page;
    uint8_t reserved;
    uint32_t why;        // the last IN-G decision's why_bit (0 = ours); WHY_MENU once none is recent
};
status_view status();

// ---- host tests ---------------------------------------------------------------------------------------------------------
struct test_calls {
    int32_t (*notify)(uint64_t window, uint64_t event, uint64_t value);
    void (*panel_row)(int32_t row);
    void (*panel_mode)(int32_t mode, int32_t row);
    void (*toggle)(uint64_t panel, uint64_t row);
    void (*memory)(int32_t menu, int32_t k, int32_t value);
    int32_t (*sound)(uint32_t id);
};
void test_reset();
void test_set_base(uintptr_t image_base);
void test_set_calls(const test_calls* calls);   // nullptr: the game's
void test_force_armed(int32_t state);           // -1 the rows; 0 / 1 forced
void test_force_coop(int32_t state);            // -1 control and RENDER; 0 / 1 forced
void test_force_drawing(int32_t state);         // -1 the diorama; 0 / 1 forced
void test_force_pad(int32_t state);             // -1 the input service; 0 / 1 forced (forced: no edges read)
void test_push_input(const pad_in& in);         // read at the next IN-G call
int32_t test_ing(patch::ctx* c);
int32_t test_ing_unpaused(patch::ctx* c);
int32_t test_hand(patch::ctx* c);
bool test_view(view* out);
uint8_t test_ours_of(uint64_t window, bool focus_rules);
void test_driver(driver* out);

}  // namespace ilc::overlay::diorama_input
