// The main menu diorama composed into the quad batch (pure: its arguments and the active theme), 1920x1080 units.
// The footer replaces the native help line, gil box and play time/steps box (never drawn with the menu): the help line
// and a rule over GIL / STEPS / TIME bottom left, the button hints bottom right.
#pragma once

#include <stdint.h>

#include "overlay/batch.h"
#include "overlay/diorama.h"
#include "overlay/icons.h"

namespace ilc::overlay::diorama_scene {

constexpr float LIST_X = 70.0f;
constexpr float LIST_HEADER_Y = 204.0f;
constexpr float LIST_TOP = 258.0f;         // the first row's top
constexpr float LIST_PITCH = 38.0f;
constexpr float LIST_GAP = 14.0f;          // after the fifth row, as the native list spaces them
constexpr uint32_t LIST_GAP_AFTER = 5;
constexpr float LIST_EM = 30.0f;
constexpr float LIST_BAND_W = 360.0f;
constexpr float CLUSTER_LEFT = 540.0f;
constexpr float CLUSTER_PITCH = 320.0f;
constexpr float CLUSTER_TOP = 716.0f;
constexpr float CLUSTER_W = 300.0f;
constexpr float CLUSTER_H = 176.0f;
constexpr float CARD_X = 1640.0f;
constexpr float CARD_TOP = 150.0f;
constexpr float CARD_PITCH = 92.0f;
constexpr float CARD_W = 250.0f;
constexpr uint32_t CLUSTER_STATUSES = 5;
constexpr float FOOT_X = 70.0f;            // the help line, the rule and the meta row
constexpr float HELP_Y = 958.0f;           // the "?" tag's top (32 high)
constexpr float HELP_TAG = 32.0f;
constexpr float HELP_EM = 28.0f;
constexpr float HELP_W = 1180.0f;          // the help text's widest
constexpr float RULE_Y = 1000.0f;
constexpr float META_Y = 1012.0f;          // the numbers' line top
constexpr float META_EM = 26.0f;
constexpr float META_LABEL_EM = 16.0f;
constexpr float META_GAP = 34.0f;
constexpr float HINTS_RIGHT = 1850.0f;
constexpr float HINTS_Y = 1010.0f;
constexpr float HINT_H = 30.0f;
constexpr float HINT_EM = 24.0f;
constexpr float HINT_GAP = 28.0f;
constexpr uint32_t HINTS_MAX = 4;

struct input {
    const diorama::menu_state* state;
    const diorama::labels_record* labels;
    const diorama::party_record* party;
    const diorama::footer_record* footer;   // null: no meta row, the built-in help only
    uint64_t now;
    const icons::set* icon_set;    // the status icon set (its texture bound), or null: the theme's icons or tokens
    uint8_t theme_icons;
    uint8_t reserved[7];
    margins edge;                  // what the window shows past the canvas: the darkening covers it too
};

enum part_bit : uint8_t {
    PART_SEAT = 0x01, PART_NAME = 0x02, PART_LEVEL = 0x04, PART_HP = 0x08, PART_MP = 0x10, PART_LP = 0x20,
    PART_SELECTED = 0x40, PART_TARGETED = 0x80,
};

// A member is KO on its card while its record reads HP 0 with a known max: name and HP in red, a small "KO" tag.
bool card_ko(const diorama::member_card& m);

// The footer's parts (output.footer).
enum footer_bit : uint8_t {
    FB_HELP_GAME = 0x01,      // the game's help text
    FB_HELP_OURS = 0x02,      // the built-in help of the command under the cursor
    FB_RULE = 0x04,
    FB_GIL = 0x08, FB_STEPS = 0x10, FB_TIME = 0x20,
    FB_HINTS = 0x40,
};

enum hint_key : uint8_t { KEY_A = 1, KEY_B = 2, KEY_Y = 3, KEY_LEFT_RIGHT = 4, KEY_X = 5 };
enum hint_label : uint8_t { HL_SELECT = 1, HL_BACK = 2, HL_CLOSE = 3, HL_TOGGLE = 4, HL_SWAP = 5, HL_CANCEL = 6, HL_REMOVE = 7 };
struct hint {
    uint8_t key;
    uint8_t label;
};

struct output {
    uint32_t quads;
    uint8_t rows;                          // command rows drawn
    uint8_t clusters;
    uint8_t cards;
    uint8_t highlight;                     // the row on the gold bar (0xFF none)
    float highlight_y;                     // its top
    uint8_t parts[diorama::ACTIVE_MAX];    // part_bit per cluster
    uint8_t statuses[diorama::ACTIVE_MAX]; // status marks per cluster
    uint8_t card_parts[diorama::RESERVE_MAX];
    uint8_t refused;                       // the batch ran out of room
    uint8_t footer;                        // footer_bit
    uint8_t hints;                         // hints drawn
    uint16_t marked;                       // the marked card: bits 0-3 the clusters, bits 4-8 the reserve cards
    float help_x;                          // the help text's left (0 none)
    float meta_right;                      // the meta row's right end (0 none)
    float hints_left;                      // the leftmost hint's left (0 none)
};

// False when nothing could be drawn (no state, labels or party).
bool compose(batch& b, const input& in, output* out);

// ---- pure helpers -----------------------------------------------------------------------------------------------------
float list_row_top(uint32_t row);
float cluster_x(uint32_t index);
float card_top(uint32_t index);
// ASCII upper case into out (cap bytes, NUL included); returns the length.
uint32_t upper(const char* in, char* out, uint32_t cap);
// The opening fade, 0..1 over diorama::FADE_MS.
float fade(uint64_t opened_ms, uint64_t now_ms);
// The button hints for the page the input driver reports (diorama_input::page), the focus and whether the Party page
// has a marked member: the order drawn left to right. Returns the count (<= HINTS_MAX).
// remove_ok: the Party page's cursor rests on an active member's card (X only removes those).
uint32_t hints_of(uint8_t page, uint8_t focus, bool marked, hint out[HINTS_MAX], bool remove_ok = true);
// "h:mm:ss" (hours capped at 999); returns the length.
uint32_t play_time(uint32_t hours, uint32_t minutes, uint32_t seconds, char* out, uint32_t cap);
// The built-in help line of a command by its text id (nullptr when there is none).
const char* command_help(uint16_t text_id);
// The Party page's help with nothing marked, when the game shows none.
constexpr const char PARTY_HELP[] = "Select two members to swap them. X sends an active member to the reserve.";
constexpr uint32_t PROMPT_CHARS = 64;
constexpr const char TARGETED_HELP[] = "An enemy is targeting this member, so they cannot leave the party right now.";
// The Party page's help while a member is marked: whom to choose next. Returns the length, 0 when the marked slot has
// no drawn card.
uint32_t swap_prompt(const diorama::party_record& p, int8_t marked, char* out, uint32_t cap);

}  // namespace ilc::overlay::diorama_scene
