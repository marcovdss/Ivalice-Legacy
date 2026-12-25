// Main menu drawn by the overlay (settings main_menu). The native command list, party panel and full-screen layer are
// put in the never-draw set (never_draw.h, SUBTREE) while the diorama's frames reach the GPU; no flag is written, so
// update, opening and input run stock. The set is cleared at once when the option or co-op goes off, a pin fails, the
// frame hook goes silent, or no frame reached the GPU for FRESH_MS. The footer pieces join the set; the diorama draws them.
// UT-01 never runs in mode 3 (it sits in 0x28E290, called only by the field UI update 0x2507C0; mode 3 updates the UI
// through 0x250540), so the frame hook (OV-01) publishes the set and the co-op thread clears it once that hook is silent.
#pragma once

#include <stdint.h>

#include "ilc/bridge_abi.h"
#include "patch/detour.h"

namespace ilc::overlay::diorama {

// ---- game facts (FFXII_TZA.exe 1.0.4.0, VAs at the pinned base 0x120000) ---------------------------------------------
namespace facts {
constexpr uint64_t PINNED_BASE = 0x120000;
constexpr uint64_t GAME_MODE = 0x2064AD3;        // VA: u8 main-loop selector
constexpr uint8_t MODE_FULLMENU = 3;             // NOTADDR
constexpr uint64_t FRONTEND_ID = 0x2092730;      // VA: u32, masked 0x7FFF
constexpr uint64_t FRONTEND_FLAG = 0x2092734;    // VA: u32, 1 while a frontend is open
constexpr uint32_t FRONTEND_ID_MASK = 0x7FFF;
constexpr uint32_t FRONTEND_MAIN_MENU = 2;       // NOTADDR
constexpr uint64_t LIST_PTR = 0x209AD38;         // VA: u64, the main menu command list window (manager 0x209AC60 + 0xD8)
constexpr uint64_t LIST_HANDLER = 0x280DE0;      // VA
constexpr uint32_t LIST_COUNT = 0xD0;            // u16 items
constexpr uint32_t LIST_RECORDS = 0xD8;          // u64 -> the item records (list + 0xE0 live)
constexpr uint32_t RECORD_STRIDE = 0x20;
constexpr uint32_t RECORD_TEXT_ID = 0x00;        // u32
constexpr uint32_t RECORD_TEXT = 0x10;           // u64 -> the label text (st2e)
constexpr uint64_t FRAMED_HANDLER = 0x2D2DB0;    // VA: the list's framed child
constexpr uint32_t FRAMED_COUNT = 0xF0;          // u16 (+0xF2 is the scroll)
constexpr uint32_t FRAMED_SCROLL = 0xF2;         // s16: the first row shown
constexpr uint32_t FRAMED_CURSOR = 0xF4;         // s16: the cursor's row on screen (the item is scroll + row)
constexpr uint64_t PANEL_HANDLER = 0x285290;     // VA: the party panel (a root child)
constexpr uint32_t PANEL_CURSOR = 0x114;         // s16: the Party screen's member cursor (party panel row)
constexpr uint64_t SHADE_HANDLER = 0x29E110;     // VA: the full-screen layer (a root child)
constexpr uint64_t UI_MANAGER_PTR = 0x209BE80;   // VA
constexpr uint32_t UI_HUD = 0x8FA0;              // the HUD window, embedded; its parent is the UI root
constexpr uint64_t HUD_HANDLER = 0x2BE490;       // VA
constexpr uint32_t WINDOW_PARENT = 0x10;
constexpr uint32_t WINDOW_CHILD = 0x18;
constexpr uint32_t WINDOW_NEXT = 0x20;
constexpr uint32_t WINDOW_FLAGS = 0x40;          // u32
constexpr uint32_t FLAG_DRAWN = 0x001;           // NOTADDR
constexpr uint32_t FLAG_FOCUS = 0x010;           // NOTADDR: the window takes the menu's input
constexpr uint32_t FLAG_DYING = 0x400;           // NOTADDR: being destroyed
constexpr uint32_t ROOT_CHILDREN_MAX = 128;      // NOTADDR: 61 windows live under the main menu
constexpr uint32_t LIST_CHILDREN_MAX = 16;       // NOTADDR
// Battle state: layouts and member records (snapfacts).
constexpr uint32_t LAYOUT_ALL = 0;               // all members in party-panel order
constexpr uint32_t LAYOUT_ACTIVE = 2;            // the active party in HUD order; towns collapse it to the leader
constexpr uint32_t LAYOUT_ENTRIES = 9;
constexpr uint32_t SLOT_MEMBERS = 0x5A90;        // u8 per party slot at +2k, kept whole in towns; >= MEMBER_IDS none
constexpr uint32_t SLOTS = 4;
constexpr uint32_t REC_LP = 0x190;               // u32 License Points (Ivalice modding manual ch. 18; before REC_LICENCES)
constexpr uint32_t REC_MP_MAX = 0x28;            // s16
constexpr uint32_t REC_MP = 0x4C;                // s16
constexpr uint32_t REC_STATE = 0x00;             // u8: bit 2 gambits on
constexpr uint32_t REC_JOBS = 0x1C3;             // u8[2]: the native job ids (0..11), 0xFF none
constexpr uint8_t REC_GAMBITS_ON = 0x04;
// The footer windows. The time box is also created by 0x281A10 and 0x57B890, the gil box is shared with the shops.
constexpr uint64_t MENU_MANAGER_PTR = 0x209AC30; // VA: u64 -> the main menu manager
constexpr uint32_t MGR_TIME_BOX = 0x278;         // u64: the play time/steps box (0x2CF8B0 creates it)
constexpr uint64_t TIME_HANDLER = 0x2CF940;      // VA
constexpr uint64_t GIL_BOX_PTR = 0x209C4C8;      // VA: u64, the gil box singleton
constexpr uint64_t GIL_HANDLER = 0x2A1FB0;       // VA
constexpr uint32_t HUD_HELP0 = 0x0C0;            // the two embedded help line slots (0x2BF4F0 alternates them)
constexpr uint32_t HUD_HELP1 = 0x5C0;
constexpr uint64_t HELP_HANDLER = 0x2BF690;      // VA
constexpr uint32_t HUD_HELP_PENDING = 0x10D0;    // u64: the text 0x2BE110 queued, 0 once 0x2BF4F0 took it
constexpr uint32_t HUD_HELP_SHOWN = 0x1048;      // u64: the slot showing the help line, 0 none
constexpr uint32_t HELP_TEXT = 0x4F0;            // u64: that slot's text (0x2BF887, 0x2BFCED)
constexpr uint64_t GIL = 0x2164288;              // VA: u32
constexpr uint64_t STEPS = 0x216428C;            // VA: u32
constexpr uint64_t PLAY_HOURS = 0x2164298;       // VA: u16
constexpr uint64_t PLAY_MINUTES = 0x216429A;     // VA: u8
constexpr uint64_t PLAY_SECONDS = 0x216429B;     // VA: u8
constexpr uint32_t PLAY_HOURS_MAX = 999;         // NOTADDR
// Member info (mgr +0xAC8[9], 0x2834E5): dword 0 bit 17 is the member being targeted (0x329398: 0x30C2C0, actor +4
// bit 20); 0x284C90 refuses the toggle and 0x285E12 shows help 0xC9C for it.
constexpr uint32_t MGR_INFO = 0xAC8;
constexpr uint32_t INFO_ROWS = 9;
constexpr uint32_t INFO_MEMBER = 0x60;           // s16, -1 empty
constexpr uint32_t INFO_TARGETED = 0x20000;      // NOTADDR
}  // namespace facts

constexpr uint64_t FRESH_MS = 250;        // a record or a drawn frame this recent still counts (the hysteresis)
constexpr uint64_t FOCUS_HOLD_MS = 200;   // a list <-> panel focus flip may leave neither focused this long
constexpr uint64_t SILENT_MS = 300;       // the frame hook silent this long with windows held: the co-op thread gives back
constexpr uint64_t FADE_MS = 150;

constexpr uint32_t LABELS_MAX = 12;
constexpr uint32_t LABEL_CHARS = 24;
constexpr uint32_t ACTIVE_MAX = 4;
constexpr uint32_t RESERVE_MAX = 5;          // six regulars, at least one active
constexpr uint32_t PICKS = 6;
constexpr uint32_t NAME_CHARS = 20;

enum piece : uint32_t {
    PIECE_LIST = 0,       // the command list and its subtree (framed list, labels, both hand pointers)
    PIECE_PANEL = 1,      // the party panel and its rows
    PIECE_SHADE = 2,      // the full-screen layer
    PIECE_COUNT = 3,
};
constexpr uint32_t PIECES_ALL = (1u << PIECE_COUNT) - 1;

// The footer pieces, never drawn with the others (status_view.held bits PIECE_COUNT + k).
enum foot_piece : uint32_t {
    FOOT_TIME = 0,        // the play time/steps box
    FOOT_GIL = 1,
    FOOT_HELP0 = 2,       // the help line slots, only while hide holds neither
    FOOT_HELP1 = 3,
    FOOT_COUNT = 4,
};
constexpr uint32_t FOOT_ALL = (1u << FOOT_COUNT) - 1;
constexpr uint32_t FOOT_HELPS = (1u << FOOT_HELP0) | (1u << FOOT_HELP1);

enum focus_kind : uint8_t { FOCUS_NONE = 0, FOCUS_LIST = 1, FOCUS_PARTY = 2 };

// ---- the co-op thread's records ----------------------------------------------------------------------------------------
struct labels_record {
    patch::record_head head;          // epoch = session epoch
    uint64_t built_ms;
    uint64_t list;                    // the list window the labels were read from
    uint8_t count;
    uint8_t reserved[7];
    uint16_t text_id[LABELS_MAX];
    char text[LABELS_MAX][LABEL_CHARS];
};
static_assert(sizeof(labels_record) == 352, "labels_record layout");

enum member_flag : uint8_t {
    MF_PRESENT = 0x01,
    MF_LEADER = 0x02,
    MF_GAMBITS = 0x04,
    MF_LP = 0x08,         // lp was read
    MF_MP = 0x10,         // mp and mp_max were read
    MF_TARGETED = 0x20,   // a foe targets the member: the game refuses to remove it from the party
};

struct member_card {
    uint16_t member;
    uint8_t flags;                    // member_flag
    uint8_t seat;                     // 1..4, 0 none
    uint32_t colour;                  // rgba of the seat (0: none)
    uint8_t level;
    uint8_t slot;                     // the row in the party panel (layout 0 index)
    uint8_t pick_count;
    uint8_t jobs;                     // first job + 1 | (second job + 1) << 4; 0 none
    uint32_t hp, hp_max;
    int16_t mp, mp_max;
    uint32_t lp;
    uint32_t status;                  // timed | lasting
    char name[NAME_CHARS];
};
static_assert(sizeof(member_card) == 52, "member_card layout");
constexpr uint8_t JOB_COUNT = 12;

struct pick {
    uint8_t id;
    uint8_t group;
    int16_t seconds;                  // -1 unknown
};

struct active_card {
    member_card m;
    pick picks[PICKS];
};
static_assert(sizeof(active_card) == 76, "active_card layout");

struct party_record {
    patch::record_head head;
    uint64_t built_ms;
    uint8_t active_count;
    uint8_t reserve_count;
    uint8_t reserved[6];
    active_card active[ACTIVE_MAX];
    member_card reserve[RESERVE_MAX];
};
static_assert(sizeof(party_record) == 600, "party_record layout");

constexpr uint32_t HELP_CHARS = 112;
enum footer_flag : uint8_t { FT_GIL = 0x01, FT_STEPS = 0x02, FT_TIME = 0x04, FT_HELP = 0x08 };
struct footer_record {
    patch::record_head head;
    uint64_t built_ms;
    uint32_t gil;
    uint32_t steps;
    uint16_t hours;                   // capped at PLAY_HOURS_MAX
    uint8_t minutes;
    uint8_t seconds;
    uint8_t flags;                    // footer_flag: what was read
    uint8_t reserved[3];
    uint64_t help_at;                 // the help text's address (0: none)
    char help[HELP_CHARS];
};
static_assert(sizeof(footer_record) == 160, "footer_record layout");

// ---- what a frame draws (render thread -> diorama_scene) ------------------------------------------------------------------
struct menu_state {
    uint8_t count;
    uint8_t cursor;                   // the list's cursor (framed window +0xF4)
    uint8_t focus;                    // focus_kind
    int8_t member_cursor;             // the slot of the card drawn for the member under the cursor, -1 none
    uint8_t page;                     // diorama_input::page while the driver owns the input, else PAGE_BUSY
    int8_t marked;                    // the slot of the card drawn for the Party page's marked member, -1 none
    uint8_t reserved[2];
    uint64_t opened_ms;               // when the menu first became ours (the fade)
};

// ---- pure rules (tested directly) ----------------------------------------------------------------------------------------
// The main menu is up: FULLMENU mode, frontend 2 open, the list window present with its handler.
bool menu_gate(uint8_t mode, uint32_t frontend_id, uint32_t frontend_flag, uint64_t list, uint64_t list_handler,
               uint64_t expected_handler);
uint8_t focus_of(uint32_t list_flags, uint32_t panel_flags, bool panel_found);

struct want_in {
    uint64_t now;
    uint64_t drawn_ms;                // the last diorama frame the GPU took (0 never)
    uint64_t focus_ms;                // the last frame with a focused list or panel (0 never)
    uint64_t opened_ms;               // the first frame of the current presentable stretch (0 none)
    uint8_t option_on;
    uint8_t coop_on;
    uint8_t render_live;
    uint8_t pins_ok;
    uint8_t gate;
    uint8_t records;                  // fresh labels matching the list, and a fresh party record
    uint8_t other_focus;              // another root window holds the input focus (a sub-screen opened)
    uint8_t reserved;
};
// Draw this frame: everything holds, no other window has the focus, and a list or panel was focused within
// FOCUS_HOLD_MS.
bool presentable(const want_in& in);
// The pieces never drawn now: presentable, and a diorama frame was taken within FRESH_MS (or the menu became
// presentable within FRESH_MS: the first frames of an open or of a return from a sub-screen).
uint32_t wanted(const want_in& in);
// The footer pieces to publish with the others (bit per foot_piece): the help slots only while hide holds
// neither (hide::status().held, its PIECE_HELP0/HELP1 bits), so a window is never held twice.
uint32_t footer_pieces(uint32_t hud_held);
// The help text to read: the pending one when queued, else the shown slot's while that slot is a live help window.
uint64_t help_text_of(uint64_t pending, uint64_t shown_handler, uint64_t expected_handler, uint32_t shown_flags,
                      uint64_t shown_text);
// Member bits (bit = party id < 64) the menu's info rows mark as targeted.
uint64_t targeted_mask(const int16_t member[facts::INFO_ROWS], const uint32_t info_flags[facts::INFO_ROWS]);

// ---- module ---------------------------------------------------------------------------------------------------------------
void attach(uintptr_t image_base);
void configure_from_settings(const ilc_settings& s);   // co-op thread and the boot
bool enabled();                                        // any thread: the option asks for the diorama
void step(uint64_t now_ms);                            // co-op thread: sample, publish, log, watch
void stop();                                           // co-op thread: withdraw

// Render thread, every frame-hook call before anything else: reads the gate and cursors, hides or gives back.
// True: the main menu is ours this frame; *state, *labels and *party are what to draw.
bool begin(uint64_t now_ms, menu_state* state, labels_record* labels, party_record* party);
// Render thread: the diorama frame begin() asked for was taken by the GPU (drawn or ready).
void note_drawn(uint64_t now_ms);
// Any thread: the last begin() ran within limit_ms and held the native pieces (wanted()). False while the GPU takes no
// frame, so the native menu has its input back.
bool drawing_now(uint64_t now_ms, uint64_t limit_ms);
// Any thread: the party record the co-op thread published (false: none).
bool read_party(party_record* out);
// Any thread: the footer record, built within FRESH_MS of now (false: none).
bool read_footer(uint64_t now_ms, footer_record* out);
void restore_at_exit();                                // cleanup thread, hooks disarmed: give everything back

struct counters {
    volatile uint64_t frames;
    volatile uint64_t hides[PIECE_COUNT];       // a piece's window entered the never-draw set
    volatile uint64_t give_backs[PIECE_COUNT];  // a piece left the set
    volatile uint64_t silent_restores;// the set cleared by the co-op thread after the frame hook went silent
    volatile uint64_t exit_restores;
    volatile uint64_t labels_built;
    volatile uint64_t party_built;
    volatile uint64_t label_misses;   // a label the game text did not give
    volatile uint64_t footer_hides[FOOT_COUNT];
    volatile uint64_t footer_give_backs[FOOT_COUNT];
    volatile uint64_t footer_built;
};
const counters* stats();

enum why_bit : uint32_t {
    WHY_OPTION = 0x01, WHY_COOP = 0x02, WHY_PINS = 0x04, WHY_GATE = 0x08, WHY_LABELS = 0x10, WHY_PARTY = 0x20,
    WHY_FOCUS = 0x40, WHY_FRAMED = 0x80, WHY_GPU = 0x100,
};
struct status_view {
    uint32_t held;                    // bit per piece in the never-draw set now (footer pieces from PIECE_COUNT)
    uint32_t why;                     // why_bit: what kept the last frame vanilla (0: drawn)
    uint8_t open;                     // the main menu gate held at the last frame
    uint8_t drawing;                  // the menu on screen is the diorama
    uint8_t focus;
    uint8_t reserved;
    uint8_t entries;                  // never-draw entries published now
    uint8_t reserved3;
    uint16_t reserved2;
};
status_view status();

// ---- host tests -----------------------------------------------------------------------------------------------------------
void test_reset();
void test_set_image_base(uintptr_t image_base);
void test_force_gate(int32_t coop_and_render);   // -1 the live gate; 0 shut; 1 open
void test_force_pins(int32_t ok);                // -1 the HH-V rows (HH-V8 included); 0 / 1 forced
void test_set_enabled(bool on);
void test_publish(const labels_record* labels, const party_record* party);   // nullptr: withdrawn
// The labels and party records step() would publish now from the game (false: none).
bool test_sample(uint64_t now_ms, labels_record* labels, party_record* party);
bool test_sample_footer(uint64_t now_ms, footer_record* footer);
void test_publish_footer(const footer_record* footer);   // nullptr: withdrawn
// The co-op thread's watch as step() runs it.
void test_watch(uint64_t now_ms);

}  // namespace ilc::overlay::diorama
