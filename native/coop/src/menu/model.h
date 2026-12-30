// Pure, one per seat. A catalog refresh keeps open pages that still link, the cursor row, and a still-enabled pending action.
#pragma once

#include <stdint.h>

#include "menu/catalog.h"

namespace ilc::menu {

constexpr uint32_t MAX_DEPTH = 4;   // root -> Magicks & Technicks -> school, or root -> Mist -> Quickening

enum menu_mode : uint8_t {
    MODE_CLOSED = 0,
    MODE_LIST = 1,
    MODE_TARGET = 2,
};

enum event_kind : uint8_t {
    EV_IGNORED = 0,
    EV_OPENED = 1,
    EV_CLOSED = 2,
    EV_CURSOR = 3,
    EV_PAGE_OPENED = 4,
    EV_PAGE_CLOSED = 5,
    EV_TARGET_OPENED = 6,
    EV_TARGET_CLOSED = 7,
    EV_TARGET_MOVED = 8,
    EV_TARGET_GROUP = 9,
    EV_SUBMIT = 10,           // the caller resolves the candidate
    EV_TOGGLE_GAMBITS = 11,
    EV_INVALID_TARGET = 12,
    EV_DENIED = 13,           // CONFIRM on a row that cannot be used now
};

struct menu_event {
    uint8_t kind;
    uint8_t page;             // PG_NONE when closed
    uint16_t index;           // cursor, or target index
    uint16_t action;
    uint8_t group;            // TG_COUNT = the character itself
    uint8_t reserved;
};
static_assert(sizeof(menu_event) == 8, "menu_event layout (host tests read it)");

struct frame {
    uint8_t page;
    uint8_t reserved;
    uint16_t index;
};

struct commit_result {
    uint8_t changed;
    uint8_t depth;
    uint8_t target_kept;
    uint8_t target_cancelled;
};
static_assert(sizeof(commit_result) == 4, "commit_result layout");

struct menu_model {
    uint8_t mode;
    uint8_t depth;
    uint8_t target_group;
    uint8_t reserved;
    uint16_t target_index;
    uint16_t target_count;    // set by the caller that gathers them
    frame stack[MAX_DEPTH];
    entry pending;
    catalog pages;
};

void model_reset(menu_model* m);
// nullptr when closed, in target mode, or on an empty page.
const entry* model_selected(const menu_model& m);
// Every page row opens a page it contains, and there is a root page.
bool catalog_is_valid(const catalog& c);

int32_t model_commit(menu_model* m, const catalog& c, commit_result* result);  // 0, or -1 (nothing changed)
menu_event model_open(menu_model* m);
menu_event model_close(menu_model* m);
menu_event model_toggle(menu_model* m);
menu_event model_navigate(menu_model* m, int32_t delta, bool wrap);
menu_event model_navigate_page(menu_model* m, int32_t direction, uint32_t page_size);
menu_event model_confirm(menu_model* m);
menu_event model_back(menu_model* m);
// `available`: bit = target_group, walked in the pending action's order.
void model_set_target_count(menu_model* m, uint16_t count);
// Ignored past the count.
void model_set_target_index(menu_model* m, uint16_t index);
menu_event model_cycle_group(menu_model* m, int32_t direction, uint8_t available);

}
