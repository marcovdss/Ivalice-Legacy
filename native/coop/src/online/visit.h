// A friend's way into the host's world, on with the host from area to area, and back into their own. Game thread only.
#pragma once

#include <stdint.h>

#include "session/reader.h"

namespace ilc::online {

// The game's own functions, in the order of the game's load.
struct visit_calls {
    void (*scripts_from_image)();                                            // 0x5843E0
    void (*settle_image)();                                                  // 0x584210
    void (*start_world)();                                                   // 0x36FCC0: locks the field, takes the image, goes to its area
    void (*end_scripts)(int32_t group);                                      // 0x26B8E0, 0 to 3
    void (*put_there)(uintptr_t actor, const float* at, int32_t home, int32_t always);
    void (*start_party)();
    void (*reset_menus)();
    void (*close_title)();
    void (*ready_field)();
    void (*go_to_area)();
    void (*use_settings)();
    void (*to_title)();
    void (*store_explored)();                                                // 0x3C8670
};
visit_calls visit_calls_at(uintptr_t image_base);

// The squares of the map this player has uncovered in the area go into the image in use. Before a copy of it is taken.
void keep_explored(session::game_reader& r, const visit_calls& calls);

struct visit_wish {
    bool stay;              // false: back home
    const uint8_t* image;   // the host's world, null while none is ready
    uint32_t location;
    uint32_t number;        // another one for every world to go into
    bool early;             // the host is on the way there: the area loads here and waits for the final image of the same number
    bool in_field;          // this game stands in a field, no menu or scene
    bool party_down;        // everybody is down: no way in, but a way out
    bool from_title;        // the title waits for this world: there is no own one to keep, and the way home ends at the title
    bool at_title;          // the title is up, so no world runs
    bool passed_by;         // the host went on from the last world that came
    uint64_t now;
};

enum visit_event : uint32_t {
    VISIT_NOTHING = 0,
    VISIT_CANNOT = 1,       // another mod owns a part this needs: nothing was changed
    VISIT_BEGAN = 2,
    VISIT_OVER = 3,         // home again
    VISIT_LEFT = 4,         // the player loaded a save, began a new game or is back at the title
};
visit_event visit_step(session::game_reader& r, const visit_wish& w, const visit_calls& calls);

enum visit_place : uint32_t {
    VISIT_HOME = 0,
    VISIT_ON_THE_WAY = 1,   // the area loads
    VISIT_THERE = 2,
    VISIT_GOING_HOME = 3,
};
visit_place visit_where();
// Not at home, or the files are still locked.
bool visit_busy();

// Why the way in, or on to the next world, is not open yet.
enum visit_wait : uint32_t {
    VISIT_WAITS_FOR_NOTHING = 0,
    VISIT_WAITS_FOR_FIELD = 1,
    VISIT_WAITS_FOR_OWN = 2,   // this player's own world cannot be kept at this point
};
visit_wait visit_waits();

// This game stands in the world that came with `number`.
bool visit_stands(uint32_t number);

// Any thread. [0]: 1 while the memory is another host's world and not this player's; [1]: rises with every world started for a visit.
// [5]: how the last visit ended, 1 = in the world the player left. The co-op script writes the rest, for Second Accessory: see visit_keep.lua.
constexpr uint32_t WORD_SECOND_GEAR = 2;   // u64
constexpr uint32_t WORD_GEAR_KEPT = 4;
constexpr uint32_t WORD_OWN_WORLD = 5;
constexpr uint32_t WORD_LOOKS_WANTED = 6;  // looks.h
constexpr uint32_t WORD_LOOKS_HERE = 7;
constexpr uint32_t WORD_LOOKS_TOLD = 8;
constexpr uint32_t WORD_LOOKS = 10;        // two tables of look_record: here, told
constexpr uint32_t LOOK_WORDS = 1920;
constexpr uint32_t WORD_RULES_WANTED = WORD_LOOKS + LOOK_WORDS;   // rules.h
constexpr uint32_t WORD_RULES_HERE = WORD_RULES_WANTED + 1;
constexpr uint32_t WORD_RULES_TOLD = WORD_RULES_WANTED + 2;
constexpr uint32_t WORD_RULES = WORD_RULES_WANTED + 4;            // two tables: here, told
constexpr uint32_t RULE_WORDS = 128;
constexpr uint32_t WORLD_WORDS = WORD_RULES + RULE_WORDS;
const volatile uint32_t* visit_words();
uint32_t visit_worlds();   // counts every world that was put in place
bool visit_away();
uint32_t visit_worlds();           // counts every world that was put in place
// {u16 worn, u16 seized} for each of 40 members. 0 without that mod, and in another world until this player's own are kept.
uintptr_t visit_second_gear();

void test_visit_away(bool away);
void test_visit_clear();

}
