// What the host's game tells a friend's: records of a kind, a length and flat little-endian fields. Both games have the
// same build id, so an unknown kind or another length is damage, never a newer version.
#pragma once

#include <stdint.h>

namespace ilc::online {

enum record_kind : uint8_t {
    REC_NONE = 0,
    REC_AREA = 1,       // forgets every unit
    REC_UNIT_IN = 2,
    REC_UNIT_OUT = 3,
    REC_MOVE = 4,       // may be lost, all others arrive in order
    REC_UNIT = 5,
    REC_PARTY = 6,
    REC_CHECK = 7,
    REC_ACT = 8,
    REC_SEAT = 9,       // to one friend
    REC_STEER = 10,     // from a friend, may be lost
    REC_WISH = 11,      // from a friend
    REC_REFUSED = 12,   // to one friend: the last wish
    REC_HIT = 13,
    REC_STILL = 14,     // why the host's world stands still
    REC_LEAVE = 15,     // who waits at an exit
    REC_GEAR = 16,      // from a friend: what they chose
    REC_MEMBER = 17,
    REC_BAG = 18,
    REC_LINE = 19,      // of the battle log
    REC_CHESTS = 20,
    REC_MARKS = 30,     // may come four times a second
    REC_DOORS = 21,
    REC_TRAPS = 22,
    REC_FILM = 23,      // the host watches one
    REC_VOTE = 24,      // on the speed
    REC_LICENCES = 25,  // from a friend: what they bought
    REC_SHEET = 26,     // from a friend too: what they chose
    REC_LOOK = 27,
    REC_MUSIC = 28,
    REC_RULES = 29,     // the host's game settings
};

enum stream_number : uint32_t { STREAM_WORLD = 0, STREAM_MOVE = 1, STREAM_IMAGE = 2, STREAM_MODS = 3 };   // world_image.h, mod_list.h

constexpr uint32_t MOVE_UNITS = 38;       // the most that fit a message that may be lost
constexpr uint32_t PARTY_LAYOUT = 9;
constexpr uint32_t PARTY_BITS = 5;            // a member in a wish
constexpr uint16_t PARTY_NOBODY = 31;
constexpr uint32_t STATUSES = 32;
constexpr uint32_t RECORD_HEAD = 3;
constexpr uint32_t RECORD_MAX = 1100;
constexpr uint16_t NO_MEMBER = 0xFFFF;
constexpr uint16_t NO_FOE = 0xFFFF;
constexpr uint8_t NO_SLOT = 0xFF;
constexpr uint32_t GEAR_SLOTS = 6;
constexpr uint16_t NO_GEAR_SLOT = 0xFFFE;   // that game has no second accessory
constexpr uint32_t GEAR_MEMBERS = 40;
constexpr uint32_t LICENCE_BYTES = 46;
constexpr uint32_t MEMBER_JOBS = 3;
constexpr uint8_t LEVEL_MOST = 99;
constexpr uint32_t BAG_ENTRIES = 200;
constexpr uint32_t LINE_VALUES = 7;
constexpr uint32_t BAG_PLACES = 1901;     // everything the party can own

struct area_record {
    uint32_t location;
    uint8_t visit;          // counts up with every AREA; MOVE names it because it travels on its own
    uint8_t world;          // counts up with every area the host enters, loads or starts in: friends go in anew
};

// `number` is the host's actor handle. A friend's game has other handles and keeps a table.
struct unit_in_record {
    uint32_t number;
    uint16_t member;        // NO_MEMBER for everybody outside the party
    uint16_t foe;           // bestiary index, NO_FOE none
    uint16_t copy;          // the game's own letter, 1 = A
    uint8_t type;
    uint8_t slot;           // the area's own number for this foe, the same in every game; NO_SLOT none
    float at[3];
};

struct unit_out_record {
    uint32_t number;
};

struct move_entry {
    uint32_t number;
    float at[3];
    float heading;
    float facing;
    float speed;
};

struct move_record {
    uint8_t visit;
    uint8_t count;
    uint32_t ms;            // the host's clock
    move_entry units[MOVE_UNITS];
};

struct unit_record {
    uint32_t number;
    uint32_t hp;
    uint32_t hp_max;
    int16_t mp;
    int16_t mp_max;
    int16_t mist;
    uint8_t level;
    uint8_t cover;                // why nobody sees this foe yet, foe_facts.h
    uint32_t affinity;            // of a foe, one byte each: weak, absorbs, half, immune
    uint32_t timed;
    uint32_t lasting;
    uint32_t left_ms[STATUSES];   // travels for the bits of `timed` only
};

struct party_record {
    uint16_t layout[PARTY_LAYOUT];   // who has a body
    uint16_t leader;
    uint16_t roster[PARTY_LAYOUT];   // four in front, then who waits behind
};

// Weapon, off hand, head, body, accessory, second accessory: content ids as the game keeps them, 0xFFFF empty.
struct gear_record {
    uint16_t member;
    uint16_t worn[GEAR_SLOTS];
};

// What everything else about a member is counted from.
struct member_record {
    uint16_t member;
    int16_t mp;
    int32_t hp;
    float stats[4];         // strength, magick, vitality, speed
    int32_t exp;
    int32_t lp;
    uint8_t licences[LICENCE_BYTES];
    uint8_t jobs[MEMBER_JOBS];   // first, second, the board that is shown
    uint8_t bars;           // of Mist
    uint8_t level;
    uint8_t reserved;
};
static_assert(sizeof(member_record) == 84);

struct licences_record {
    uint16_t member;
    uint8_t bought[LICENCE_BYTES];
};

constexpr uint32_t SHEET_ROWS = 12;
constexpr uint32_t SHEETS_EACH = 3;

// The gambits a member uses, as the game keeps them.
struct sheet {
    uint16_t rows[SHEET_ROWS][2];   // target, action, 0xFFFF none
    uint16_t on;                    // one bit a row
    uint16_t slots;
};
static_assert(sizeof(sheet) == 0x34);

struct sheet_record {
    uint16_t member;
    uint8_t page;
    sheet is;
};

constexpr uint32_t LOOK_TEXT = 40;
constexpr uint16_t LOOK_EFFECTS = 10000;

// What the scripts of the host's game made of a foe. Their own shared table has the same fields.
struct look_record {
    uint32_t number;
    uint16_t effect;        // 1 + the effect it wears, 0 none
    uint16_t size[3];
    uint32_t tint;          // of the effect, 0 none
    uint32_t colour;        // of the body, 0x80 in each byte is its own
    uint8_t name[LOOK_TEXT];   // as the game writes it, when a script gave it one; zeros fill it up
};
static_assert(sizeof(look_record) == 60);

constexpr int16_t NO_MUSIC = -1;
constexpr int16_t MUSIC_LAST = 255;

struct music_record {
    int16_t track;
};

constexpr uint32_t RULES = 64;
constexpr uint32_t NO_RULE = 0;       // the host's game has no such setting
constexpr uint32_t RULE_ZERO = 1;     // a value is told as 1 + 1000 times itself

struct rules_record {
    uint32_t value[RULES];
};

struct bag_entry {
    uint16_t id;            // the game's content id
    uint16_t amount;        // owned, worn ones too; 0 or 1 for what is only known
};

struct bag_record {
    uint32_t gil;
    uint8_t fresh;          // 1: whatever is not named from here on is not owned
    uint8_t count;
    bag_entry changed[BAG_ENTRIES];
};

// The game's own line, with unit numbers in place of battle records, 0 = nobody.
struct line_record {
    uint8_t id;
    uint16_t quiet;
    uint32_t who;
    uint32_t a;
    uint32_t b;
    int32_t values[LINE_VALUES];
};

struct chests_record {
    uint32_t stand;         // one bit a chest number
};

constexpr uint32_t MARKS_FOES = 8;
constexpr uint32_t MARKS_WORDS = 4;
constexpr uint32_t MARKS_PROCS = 8;

// The meanings are those of ilc_hud_foe, ilc_hud_word and ilc_hud_proc.
struct mark_foe {
    uint32_t number;
    uint8_t flags;
    uint8_t broken_s;
    uint8_t dent;
    uint8_t tired;
    uint8_t spotter;
    uint8_t crown;
    uint8_t chain;
    uint8_t chain_s;
};

struct mark_word {
    uint16_t member;
    uint8_t kind;
    uint8_t value;
};

struct mark_proc {
    uint32_t number;
    uint8_t tag;
    uint16_t age;           // ms
};

struct marks_record {
    uint8_t foes;
    uint8_t words;
    uint8_t procs;
    mark_foe foe[MARKS_FOES];
    mark_word word[MARKS_WORDS];
    mark_proc proc[MARKS_PROCS];
};

// What an area's scripts can move, open, close, light and put a sign on. An id is one of these numbers plus a place.
constexpr uint32_t DOOR_GROUPS = 80;          // of floors, walls and exits, behind them the parts forced to show and forced away
constexpr uint32_t DOOR_EFFECTS = 64;
constexpr uint32_t DOOR_MOVERS = 512;
constexpr uint32_t DOOR_PARTS = 256;
constexpr uint32_t DOOR_OBJECTS = 512;
constexpr uint32_t DOOR_FIRST_EFFECT = 0x60;  // NOTADDR
constexpr uint32_t DOOR_FIRST_MOVER = 0x100;  // NOTADDR
constexpr uint32_t DOOR_FIRST_PART = 0x300;   // NOTADDR
constexpr uint32_t DOOR_FIRST_SIGN = 0x400;   // NOTADDR
constexpr uint32_t NO_DOOR = 0xFF;
constexpr uint32_t DOOR_ENTRIES = 50;

enum door_mover : uint8_t { DOOR_NO_MOVER = 0, DOOR_MOVER_NEVER = 1, DOOR_MOVER_ONCE = 2, DOOR_MOVER_AGAIN = 3 };   // AGAIN: over and over
enum door_effect : uint8_t { DOOR_EFFECT_RUNS = 1, DOOR_EFFECT_ALLOWED = 2, DOOR_EFFECT_FAR = 4 };   // the upper four bits: its last event
enum door_part_bit : uint8_t { DOOR_PART_ON = 1, DOOR_PART_REPEATS = 2, DOOR_PART_ENDED = 4, DOOR_PART_TOLD = 0x80 };
enum door_part_value : uint8_t { DOOR_PART_FROM = 0, DOOR_PART_TO = 1, DOOR_PART_RATE = 2, DOOR_PART_TIME = 3 };   // TIME: 0 while it moves

struct door_entry {
    uint16_t id;
    uint8_t flags;
    uint32_t v[4];          // door_words of them travel
};

struct doors_record {
    uint16_t parts;         // how many the area has
    uint16_t objects;
    uint8_t fresh;          // 1: whatever is not named from here on is as the map has it
    uint8_t count;
    door_entry changed[DOOR_ENTRIES];
};

struct traps_record {
    uint32_t stand;         // one bit a trap
};

constexpr uint8_t NO_FILM = 0xFF;
enum film_how : uint8_t { FILM_OVER = 0, FILM_PLAYS = 1, FILM_CUT = 2 };   // CUT: the host skipped it

struct film_record {
    uint8_t number;
    film_how how;
};

struct check_record {
    uint16_t units;
    uint32_t sum;
};

enum act_step : uint8_t { ACT_BEGINS = 1, ACT_GOES = 2, ACT_STOPS = 3 };   // GOES: the charge is over. STOPS: done or given up

struct act_record {
    uint32_t number;
    uint32_t target;        // a number too
    uint16_t action;
    uint8_t step;
    uint8_t outcome;        // GOES: what the game rolled for the target, 0 = it hits
    uint16_t effect;        // a class skill's: what it looks like this time, 0 = as always
};
constexpr uint16_t EFFECT_LAST = 396;         // NOTADDR: the last file of effect_finish/us/magic

enum number_how : uint8_t { NUMBER_HEALS = 1, NUMBER_MP = 2, NUMBER_OVER_CASTER = 4, NUMBER_ALL = 7 };
constexpr uint32_t HIT_NUMBERS = 4;
constexpr uint16_t HIT_RESULT = 0x0FFF;       // NOTADDR: the outcome, and above it the game's own bits for a combo, a critical and the like
constexpr uint16_t NO_RESULT = 0xFFFF;
constexpr uint16_t ACTION_FALL = 0xFFFF;      // NOTADDR: a hit without a caster whose two numbers are the EXP and LP of a fallen foe

struct hit_number {
    int32_t amount;
    uint8_t how;            // number_how
};

// One unit touched another, or a number rose over somebody without that.
struct hit_record {
    uint32_t target;
    uint32_t caster;        // 0 none
    uint16_t action;
    uint16_t result;        // NO_RESULT: numbers only
    uint8_t count;
    hit_number numbers[HIT_NUMBERS];
};

enum still_why : uint8_t {
    STILL_NO = 0, STILL_MENU = 1, STILL_SHOP = 2, STILL_TALK = 3, STILL_SCENE = 4, STILL_PAUSED = 5, STILL_LOADING = 6, STILL_TITLE = 7,
};

struct still_record {
    uint8_t why;            // still_why
    uint8_t pace;           // 0 normal, 1 x2, 2 x4
};

constexpr uint8_t PLAYERS_MOST = 4;

struct vote_record {
    uint8_t pace;           // asked for, 0 = no vote runs
    uint8_t yes;
    uint8_t needed;
};

constexpr uint8_t LEAVE_SECONDS = 20;

struct leave_record {
    uint8_t here;
    uint8_t of;             // 0 = nobody waits at an exit
    uint8_t seconds;
};

constexpr uint8_t NO_SEAT = 0;

struct seat_record {
    uint8_t seat;           // 1 to 3 = Player 2 to 4, NO_SEAT while none is free
    uint16_t member;        // the character that is theirs, NO_MEMBER while none is free
    uint8_t gambits;        // whether that character's are on
};

// Where a friend's own character stands in the friend's game.
struct steer_record {
    uint8_t visit;
    uint32_t ms;            // the friend's clock
    float at[3];
    float heading;
    float facing;
    float speed;
};

enum wish_kind : uint8_t { WISH_CHARACTER = 1, WISH_GAMBITS = 2, WISH_ORDER = 3, WISH_USE = 4, WISH_PACE = 5, WISH_PARTY = 6 };   // USE: whatever is in front of them

// What a friend chose in the menus of their own game. The host's game decides.
struct wish_record {
    uint8_t visit;
    uint8_t kind;
    uint16_t what;          // the character, 0 or 1, or the action
    uint32_t target;        // the host's number, 0 = the reserve member
    uint16_t reserve;
};

// The nine places of a party in `what` and `target`. False: a member without a number there.
bool pack_party(const uint16_t* members, wish_record* out);
void unpack_party(const wish_record& w, uint16_t* members);

struct record {
    record_kind kind;
    union {
        area_record area;
        unit_in_record unit_in;
        unit_out_record unit_out;
        move_record move;
        unit_record unit;
        party_record party;
        check_record check;
        act_record act;
        seat_record seat;
        steer_record steer;
        wish_record wish;
        still_record still;
        leave_record leave;
        hit_record hit;
        gear_record gear;
        member_record member;
        bag_record bag;
        line_record line;
        chests_record chests;
        marks_record marks;
        doors_record doors;
        traps_record traps;
        film_record film;
        vote_record vote;
        licences_record licences;
        sheet_record sheet;
        look_record look;
        music_record music;
        rules_record rules;
    };
};

// Bytes written, 0 when it does not fit or cannot be sent.
uint32_t write_record(const record& r, uint8_t* out, uint32_t cap);
// Bytes read, 0 when the bytes are damaged.
uint32_t read_record(const uint8_t* bytes, uint32_t len, record* out);

// Where an id of a bag_entry stands among BAG_PLACES, BAG_PLACES for none.
uint32_t bag_place(uint16_t id);

// How many values an entry with this id has, NO_DOOR for no such id.
uint32_t door_words(uint16_t id);
// False when a part's values are no numbers.
bool door_fits(const door_entry& e);

// The others a friend's game writes by itself.
bool line_travels(uint32_t id);

// Sums in any order. Remaining times are left out: they run on by themselves.
uint32_t sum_of(const unit_record& u);
uint32_t sum_of(const party_record& p);

}
