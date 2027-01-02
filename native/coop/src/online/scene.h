// A friend's table of what the host told, without touching the game. Game thread only.
#pragma once

#include <stdint.h>

#include "online/stream.h"

namespace ilc::online {

constexpr uint32_t UNITS_MAX = 64;
constexpr uint32_t HITS_KEPT = 64;
constexpr uint32_t LINES_KEPT = 32;

struct scene_unit {
    bool taken;
    bool moved;             // `move` is valid
    unit_in_record who;
    unit_record values;
    uint32_t told;          // another number for every UNIT, 0 none yet
    move_entry move;
    uint32_t move_ms;
    act_record act;         // the last action
    uint32_t acts;          // another number for every action, 0 none yet
    bool looks;             // `look` is valid
    look_record look;
};

struct scene_gear {
    uint32_t told;          // another number for every GEAR, 0 none yet
    uint16_t worn[GEAR_SLOTS];
};

struct scene_member {
    uint32_t told;          // another number for every MEMBER, 0 none yet
    member_record is;
};

struct scene_sheet {
    uint32_t told;          // another number for every SHEET, 0 none yet
    uint8_t page;
    sheet is;
};

struct scene_bag {
    uint32_t told;          // another number for every BAG, 0 none yet
    uint32_t gil;
    uint16_t amounts[BAG_PLACES];
};

struct door_part {
    uint8_t flags;          // door_part_bit
    uint32_t v[4];          // floats by door_part_value
    uint32_t told;          // the change that named it last
};

constexpr uint32_t DOOR_SIGN_TOLD = 1u << 31;   // NOTADDR

struct door_states {
    bool told;
    uint32_t changes;       // another number for every DOORS
    uint32_t surfaces[DOOR_GROUPS + 2][2];
    uint8_t effects[DOOR_EFFECTS];
    uint8_t movers[DOOR_MOVERS];
    uint16_t part_count;
    uint16_t object_count;
    door_part parts[DOOR_PARTS];
    uint32_t signs[DOOR_OBJECTS];   // DOOR_SIGN_TOLD and what a press can start there
};

struct scene {
    bool entered;           // nothing counts before the first AREA
    area_record area;
    party_record party;
    bool party_told;
    seat_record seat;       // this friend's
    uint32_t seats;         // another number for every SEAT
    uint32_t refused;       // how many wishes the host refused
    uint8_t still;          // still_why
    uint8_t pace;           // still_record
    leave_record leave;
    vote_record vote;
    scene_unit units[UNITS_MAX];
    uint32_t count;
    uint32_t checks_ok;
    uint32_t checks_bad;    // the table and the host disagree
    uint32_t told;
    uint32_t acts;
    hit_record hits[HITS_KEPT];   // hit n is in place n % HITS_KEPT
    uint32_t hit_count;
    line_record lines[LINES_KEPT];   // the same way
    uint32_t line_count;
    scene_gear gear[GEAR_MEMBERS];
    uint32_t gears;
    scene_member members[GEAR_MEMBERS];
    uint32_t members_told;
    scene_sheet sheets[GEAR_MEMBERS];
    uint32_t sheets_told;
    uint32_t musics;        // another number for every MUSIC, 0 none yet
    int16_t music;
    bool rules_told;
    rules_record rules;
    scene_bag bag;
    uint32_t bags_told;
    bool chests_told;
    uint32_t chests;        // chests_record
    uint32_t marks_told;    // another number for every MARKS
    marks_record marks;
    door_states doors;
    bool traps_told;
    uint32_t traps;         // traps_record
    uint32_t traps_gone;    // stood when this area was told first
    film_record film;
    uint32_t films;         // another number for every FILM
};

void scene_clear(scene& s);
// False when the record makes no sense here: a unit nobody announced, or more than the table holds.
bool scene_apply(scene& s, const record& r);
void doors_apply(door_states& s, const doors_record& r);
const scene_unit* scene_find(const scene& s, uint32_t number);

}
