// Battle log. Sources: LG-01 at emitter 0x46AB10 (templates carry no numbers), HR-01/02/05 bracketing hits in 0x307300,
// HR-03 at pop-up 0x3283D0 (inside the bracket only), KR-01 at kill pop-up 0x28FB80, and HP/status diffs.
// The Forge calls the pop-up from its Lua thread while the hit's thread is parked before HR-02; those calls count.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "hud/canvas.h"
#include "hud/driver.h"
#include "patch/detour.h"
#include "patch/patch_engine.h"

namespace ilc::hud::battle_log {

constexpr uint32_t RING = 256;            // entries; fixed, never grows
constexpr uint32_t EVENT_ARGS = 0x30;     // NOTADDR: bytes of the emitter's argument block

enum event_flag : uint16_t {
    EV_ARGS = 0x01,
};

struct event {
    volatile uint32_t stamp;              // 2 * seq when complete, odd while written (seq is 1-based)
    uint16_t msg;                         // edx
    uint16_t flags;                       // event_flag
    uint64_t time_ms;
    uint64_t key;                         // rcx; the native dedupe ring's key
    uint8_t args[EVENT_ARGS];
};
static_assert(sizeof(event) == 72, "event layout (host tests read it)");

// Any thread; a full ring overwrites its oldest entry.
void ring_push(uint32_t msg, uint64_t key, uint64_t args_address, uint64_t now_ms);
// Co-op thread only; stops at an entry still being written.
uint32_t ring_drain(event* out, uint32_t cap, uint32_t* lost);

struct ring_view {
    uint32_t written;
    uint32_t read;
    uint64_t lost;                        // overwritten before they were drained
    uint64_t torn;                        // copied while overwritten (discarded)
    uint64_t unreadable;                  // argument blocks the probe could not read
};
ring_view ring_stats();

// Hook events share the ring: msg >= EV_HOOK_FIRST, key = thread id.
enum hook_event : uint16_t {
    EV_HOOK_FIRST = 0x8001,
    EV_HIT_BEGIN = 0x8001,                // HR-01
    EV_HIT_OUTCOME = 0x8002,              // HR-02
    EV_HIT_NUMBER = 0x8003,               // HR-03
    EV_HIT_END = 0x8004,                  // HR-05: the hit left 0x307300
    EV_KILL = 0x8005,                     // KR-01
};

// hook_payload.known (which fault-safe reads succeeded).
enum hook_known : uint8_t {
    HK_ACTOR = 0x01, HK_TARGET = 0x02, HK_OUTCOME = 0x04, HK_ELEMENT = 0x08, HK_AFFINITY = 0x10, HK_WEAPON = 0x20,
    HK_RECORDS = 0x40,
};

struct hook_payload {                     // 0x30 bytes
    uint32_t serial;                      // 0x00 bracket serial (0 = none open)
    uint32_t actor;                       // 0x04 caster; the number's unit for NUMBER, victim for KILL
    uint32_t target;                      // 0x08
    uint16_t action;                      // 0x0C
    uint8_t outcome;                      // 0x0E slot +8
    uint8_t flags;                        // 0x0F al & 0xF
    uint64_t actor_record;                // 0x10
    uint64_t target_record;               // 0x18
    int32_t value;                        // 0x20 NUMBER: signed amount; KILL: EXP
    int32_t value2;                       // 0x24 NUMBER: heal flag; KILL: LP
    uint16_t weapon;                      // 0x28 caster weapon id (record +0x50)
    uint8_t kind;                         // 0x2A 0 HP, 1 MP
    uint8_t element;                      // 0x2B action row element mask
    uint8_t affinity[3];                  // 0x2C target record +0x40 weak, +0x41 absorb, +0x43 immune
    uint8_t known;                        // 0x2F
};
static_assert(sizeof(hook_payload) == EVENT_ARGS, "a hook payload fills one event's args");

void ring_put(uint32_t msg, uint64_t key, const hook_payload& p, uint64_t now_ms);

// Hears every hook event at once, on the thread that made it, with the log switched off too. `slot`: HR-02 only, the target's word at slot +8.
// Numbers outside a hit come with serial 0.
using hook_listener = void (*)(uint32_t msg, const hook_payload& p, uint32_t slot);
void set_hook_listener(hook_listener listener);
// Hears every line the game posts (LG-01), before the game's own tests. `args`: EVENT_ARGS bytes.
using line_listener = void (*)(uint32_t msg, uint64_t key, const void* args);
void set_line_listener(line_listener listener);

constexpr uint32_t NAME = 24;             // bytes incl. NUL
constexpr uint32_t ACTION_NAME = 24;

enum side : uint8_t { SIDE_NONE = 0, SIDE_PARTY = 1, SIDE_FOE = 2 };

struct who {
    uint32_t handle;                      // 0 = not a followable actor
    uint8_t side;
    uint8_t seat;                         // 1..4 seat; 0 = gambit ally or foe
    uint16_t member;                      // 0xffff none
    char name[NAME];
};
static_assert(sizeof(who) == 32, "who layout");

struct message {
    uint32_t seq;
    uint16_t msg;
    uint16_t action;                      // block +0x28 (0xffff none)
    uint64_t time_ms;
    int32_t value;                        // +0x10
    int32_t status;                       // +0x18
    int32_t level;                        // +0x1C
    int32_t item;                         // +0x20
    int32_t count;                        // +0x24
    uint32_t reserved;
    who a;
    who b;
    char action_name[ACTION_NAME];
    char item_name[ACTION_NAME];
};
static_assert(sizeof(message) == 152, "message layout (host tests build it)");

enum obs_flag : uint8_t {
    OBS_PRESENT = 0x01,
    OBS_TARGET = 0x02,
};

struct unit_obs {
    uint32_t handle;
    uint8_t side;
    uint8_t seat;
    uint8_t flags;
    uint8_t weakness;
    uint32_t hp;
    uint32_t hp_max;
    uint32_t status;
    uint32_t target;
    uint16_t action_now;                  // 0xffff none
    uint16_t member;
    char name[NAME];
    char action_name[ACTION_NAME];        // empty for none or Attack
};
static_assert(sizeof(unit_obs) == 76, "unit_obs layout (host tests build it)");

// Weakness bit order.
constexpr uint8_t ELEMENT_UNKNOWN = 0xFF;
using element_fn = uint8_t (*)(void* ctx, uint16_t action);

constexpr uint32_t HISTORY = 32;
constexpr uint32_t COMPACT_LINES = 5;
constexpr uint32_t EXPANDED_LINES = 20;
static_assert(EXPANDED_LINES == ILC_LOG_LINES_MAX && COMPACT_LINES <= ILC_LOG_LINES_COMPACT_MAX, "the settings ranges match the view");
constexpr uint32_t TARGETS_SHOWN = 3;     // distinct target names on one line
constexpr uint32_t AMOUNTS_SHOWN = 4;     // the count keeps going past this
constexpr uint32_t ICONS = 4;

constexpr uint64_t ATTRIB_MS = 6000;      // an action event this recent names an HP or status change
constexpr uint64_t MERGE_MS = 2500;       // a repeat this soon merges into the line
constexpr uint64_t KO_MERGE_MS = 2000;    // a KO message and KO diff of one unit merge
constexpr uint64_t LIFE_MS = 6000;
constexpr uint64_t LINGER_MS = 12000;
constexpr uint64_t FADE_MS = 1000;
constexpr uint64_t HEADER_HOLD_MS = 20000;// compact view
constexpr uint64_t HINT_MS = 500;         // a CRIT/MISS hint joins a damage line this close in time
constexpr uint64_t LIVE_MS = 250;         // a view this fresh keeps the native log hidden

enum line_class : uint8_t {
    LK_NONE = 0,
    LK_DAMAGE,
    LK_HEAL,
    LK_ACTION,                            // no number yet
    LK_STATUS,
    LK_KO,                                // also X-Zone and stone
    LK_REVIVE,
    LK_KILL,
    LK_REWARD,                            // loot, gil, level up without a kill line
    LK_STEAL,
    LK_SYSTEM,                            // fields, back attack, cancels, foe calls
    LK_NOTICE,                            // Online: who, and in extra what; empty = wants to join, without a name how to answer. No filter hides it
};

enum line_flag : uint8_t {
    LF_IMPORTANT = 0x01,                  // lingers (readies, KO, stone, doom, X-Zone, back attack)
    LF_PARTY_HIT = 0x02,                  // amounts in red
    LF_ATTACK = 0x04,
    LF_SINGLE_TARGET = 0x08,              // every merged hit was on the first target ("xN")
    LF_LOOT = 0x10,                       // item in extra; none = failed
    LF_POACH = 0x20,
    LF_REVIVE = 0x40,                     // the action revived its target
};

enum line_flag2 : uint8_t {
    F2_COUNTER = 0x01,                    // a tag: the hit was a counter
    F2_MORE = 0x02,                       // more amounts than AMOUNTS_SHOWN
    F2_TRAP = 0x04,                       // "B triggered <trap>"; takes the victim's next HP change
    F2_JOINT = 0x08,                      // actor_name lists every caster whose hit shared one HP change
    F2_LEVEL = 0x10,                      // level-ups; more members are the targets
    F2_CASTER_MP = 0x20,                  // mp is the caster's gain (Syphon), named on the line
};

enum tag_bit : uint8_t {
    TAG_CRIT = 0x01, TAG_WEAK = 0x02, TAG_MISS = 0x04, TAG_HOLDING = 0x08, TAG_BLOCK = 0x10, TAG_PARRY = 0x20,
    TAG_IMMUNE = 0x40, TAG_REFLECT = 0x80,
};

enum dot_kind : uint8_t {
    DOT_NONE = 0,                         // 1..4: the seat
    DOT_GAMBIT = 5,                       // silver
    DOT_FOE = 6,                          // copper
    DOT_REWARD = 7,                       // green
    DOT_SYSTEM = 8,                       // grey
};

enum tone : uint8_t {
    TONE_TEXT = 0,
    TONE_SEAT1 = 1,                       // 1..4 seat colours
    TONE_GAMBIT = 5,
    TONE_FOE = 6,
    TONE_DAMAGE = 7,
    TONE_HURT = 8,
    TONE_HEAL = 9,
    TONE_REWARD = 10,
    TONE_DIM = 11,
    TONE_IMPORTANT = 12,
    TONE_CRIT = 13,
    TONE_WEAK = 14,
    TONE_MISS = 15,
    TONE_HOLDING = 16,
    TONE_BUFF = 17,
    TONE_AILMENT = 18,
    TONE_COUNT
};

enum category : uint8_t { CAT_PARTY = 0x01, CAT_FOE = 0x02, CAT_STATUS = 0x04, CAT_REWARD = 0x08, CAT_SYSTEM = 0x10 };
enum filter : uint8_t { FILTER_ALL = 0, FILTER_PARTY = 1, FILTER_FOES = 2, FILTER_STATUSES = 3, FILTER_MINE = 4,
                        FILTER_COUNT };

constexpr uint8_t ICON_OFF = 0x80;        // status id | ICON_OFF when it wore off

struct line {
    uint32_t id;                          // 0 = empty slot
    uint8_t cls;
    uint8_t flags;
    uint8_t tags;
    uint8_t dot;
    uint8_t categories;
    uint8_t seats;                        // bit s: seat s + 1 acts or is hit (Mine filter)
    uint8_t actor_tone;
    uint8_t target_tone;
    uint8_t count;
    uint8_t target_count;
    uint8_t amount_count;                 // <= AMOUNTS_SHOWN
    uint8_t icon_count;
    uint8_t icons[ICONS];
    uint16_t action;                      // 0xffff none
    uint8_t flags2;                       // line_flag2
    uint8_t joint;                        // joint casters whose names did not fit actor_name
    uint32_t actor;                       // merge keys
    uint32_t target;
    int32_t amounts[AMOUNTS_SHOWN];       // < 0 damage, > 0 healing; gil on a kill line
    uint64_t born_ms;
    uint64_t touched_ms;                  // fade and merge clock
    char actor_name[NAME];
    char body[ACTION_NAME];               // action name, or a system line's verb text
    char target_name[NAME];               // more targets are counted in target_count
    char extra[NAME];                     // kill line loot names, cancel reason
    uint32_t exp;                         // LK_NOTICE: its key, 0 = a question
    uint16_t lp;
    uint16_t chain;                       // after the kill
    uint8_t chain_level;                  // 0..3
    uint8_t reward;
    int16_t mp;                           // MP restored, shown dim
    int32_t caster_hp;                    // HP the caster gained from the hit (Drain)
};
static_assert(sizeof(line) == 176 && offsetof(line, mp) == 170 && offsetof(line, caster_hp) == 172,
              "line layout (host tests read it)");

enum reward_bit : uint8_t { REWARD_EXP = 0x01, REWARD_CHAIN = 0x02 };

constexpr uint32_t TRACKED = 24;

struct tracked {
    uint32_t handle;
    uint8_t side;
    uint8_t seat;
    uint8_t seen;                         // 1 = hp/status are a baseline
    uint8_t weakness;
    uint32_t hp;
    uint32_t hp_max;                      // sizes a DoT tick (0 unknown: never taken for a tick)
    uint32_t status;
    uint32_t target;
    uint16_t action_now;
    uint16_t event_action;                // 0xffff none
    uint64_t event_ms;                    // 0 none
    uint64_t sampled_ms;
    uint8_t event_kind;                   // message 13/14/15
    uint8_t reserved[3];
    int32_t absorb;                       // HP change already shown as exact numbers, absorbed from the next diff
    uint64_t absorb_ms;
    uint64_t claim_ms;                    // a pending hit took this unit's HP change into line claim_id
    uint32_t claim_id;
    uint32_t reserved2;
    char name[NAME];
    char event_name[ACTION_NAME];
    char action_name[ACTION_NAME];
};

// A hit without its amount: the victim's next HP change within PENDING_MS is attributed to it.
constexpr uint32_t PENDING = 8;
constexpr uint64_t PENDING_MS = 400;
constexpr uint64_t ABSORB_MS = 1000;
constexpr uint64_t TICK_SHARE = 8;        // a DoT tick moves at most 1/8 of max HP; larger is a real hit

struct pending {
    uint32_t victim;                      // 0 = free
    uint32_t actor;
    uint8_t side;
    uint8_t seat;
    uint8_t tags;
    uint8_t count;                        // same caster and action
    uint16_t action;
    uint8_t victim_side;
    uint8_t victim_seat;
    uint64_t ms;
    char name[NAME];
    char action_name[ACTION_NAME];
    char victim_name[NAME];
    uint8_t tags2;                        // F2_COUNTER
    uint8_t counted;                      // the hit's line already counts it (an MP or caster number made it)
    uint8_t reserved[6];
};

struct model {
    uint32_t next_id;
    uint32_t head;                        // ring of HISTORY
    uint32_t count;
    uint8_t hits;                         // the per-hit feed reports outcomes: a drop without a hit is no attack
    uint8_t reserved[3];
    uint64_t last_kill_ms;
    uint32_t last_kill_id;
    uint32_t hint_victim;
    uint64_t hint_ms;
    uint8_t hint_tags;
    uint8_t reserved2[7];
    line lines[HISTORY];
    tracked units[TRACKED];
    pending pend[PENDING];
};

void model_reset(model* m);
// Returns the id of the line created or changed, 0 if none.
uint32_t model_message(model* m, const message& msg);
// element may be null.
void model_units(model* m, uint64_t now, const unit_obs* units, uint32_t n, element_fn element, void* ctx);
// Two lines, because one is too narrow for the sentence.
void model_join(model* m, const char* name, uint64_t now);
// The one line of this key (not 0) stays as long as it is asked for, with `what` after the name. Empty = it goes at once.
void model_state(model* m, uint32_t key, const char* name, const char* what, uint64_t now);
// A unit held back for an open hit: its absorb and pending clocks wait with it.
void model_hold(model* m, uint32_t handle, uint64_t now);
// A damage line on `victim` within HINT_MS gets the tags, now or when it appears.
void model_hint(model* m, uint32_t victim, uint8_t tags, uint64_t now);
// Oldest first by born time.
uint32_t model_lines(const model& m, line* out, uint32_t cap);

// One hit from the per-hit feed (resolved by the co-op thread).
constexpr uint8_t OUTCOME_UNKNOWN = 0xFF; // bracketed but HR-02 did not report it

struct hit {
    uint32_t serial;
    uint16_t action;
    uint8_t outcome;                      // or OUTCOME_UNKNOWN
    uint8_t flags;
    uint64_t time_ms;
    who caster;
    who target;
    uint8_t weak;                         // no immunity or absorption
    uint8_t pinned;                       // HR-03 numbers from inside the bracket
    uint8_t amount_count;
    uint8_t more;                         // more HP numbers than AMOUNTS_SHOWN
    int32_t amounts[AMOUNTS_SHOWN];
    int32_t total;
    int16_t mp;                           // MP numbers on the target
    int16_t caster_mp;                    // MP numbers on the caster (Syphon)
    char action_name[ACTION_NAME];
    int32_t caster_hp;                    // HP numbers on the caster (Drain)
    uint64_t delivered_ms;                // the beat that drained it (0 = time_ms); clock of its absorb and pending
};
static_assert(sizeof(hit) == 144, "hit layout (host tests build it)");

struct kill {
    uint64_t time_ms;
    who victim;
    uint32_t exp;
    uint32_t lp;
    uint8_t chain_known;
    uint8_t chain_level;
    uint16_t chain;                       // as the game shows it
    uint32_t reserved;
};
static_assert(sizeof(kill) == 56, "kill layout (host tests build it)");

// MISS, BLOCK, PARRY, IMMUNE, REFLECT; 0 for a hit, skip or unknown.
uint8_t outcome_tags(uint8_t outcome);
// Unpinned hits become a pending attribution for the victim's next HP change.
uint32_t model_hit(model* m, const hit& h);
// Creates the victim's kill line or joins one within KO_MERGE_MS.
uint32_t model_kill(model* m, const kill& k);

enum view_flag : uint32_t {
    VIEW_EXPANDED = 0x01,
    VIEW_FEED = 0x02,                     // else lines come from diffs only
    VIEW_HITS = 0x04,
    VIEW_PINNED = 0x08,
    VIEW_KILLS = 0x10,
    VIEW_CHAIN = 0x20,                    // chain rows seen stock and globals read
};

struct view {
    patch::record_head head;              // flags = view_flag
    uint64_t built_ms;
    uint8_t filter;
    uint8_t filter_seat;                  // 1..4 for FILTER_MINE
    uint8_t line_count;
    uint8_t reserved;
    uint32_t seat_colour[4];              // packed rgba, 0x80 = 1.0
    uint8_t compact_lines;                // 0 = built-in default
    uint8_t expanded_lines;
    uint8_t fade_s;
    uint8_t reserved2;
    line lines[HISTORY];
};

// Authoring units (1920x1080).
constexpr int16_t LINE_SCALE = 80;        // text scale x100
constexpr int16_t LINE_PITCH = 30;
constexpr int16_t LINES_DY = 34;
constexpr int16_t DOT_SIZE = 30;          // core sits at the centre
constexpr int16_t TEXT_DX = 24;
constexpr int16_t ICON_W = 20;
constexpr int16_t ICON_H = 24;
constexpr int16_t RIGHT_LIMIT = 1904;     // menus keep clear of {1360, 16, 544, 680}
constexpr uint32_t MAX_COMMANDS_LOG = 44; // compact: 5 lines of <= 8; expanded: 20 of 2 + header
constexpr uint32_t MENU_RESERVE = 48;     // left for the menu pass, drawn after the log
constexpr uint32_t LOG_FLOOR = 12;        // always available to the pass; held back while party extras and Target Info draw
constexpr uint32_t LOG_TEXT_FLOOR = 160;
constexpr uint32_t TEXT_RESERVE = 700;
constexpr uint8_t DOT_CLUT = 6;           // white palette, tinted per line
constexpr uint8_t DIM_POS3 = 92;          // compact 4th newest line alpha (0x80 = 1.0)
constexpr uint8_t DIM_POS4 = 58;          // compact 5th newest line alpha

// Alpha 0..0x80; important lines hold twice as long.
uint8_t time_alpha(const line& l, uint64_t now, uint64_t life_ms = LIFE_MS);
uint32_t compact_lines(const view& v);
uint32_t expanded_lines(const view& v);
uint64_t life_ms(const view& v);
bool passes(const line& l, uint8_t filter, uint8_t filter_seat);
// Indices into v.lines, oldest first, with alpha per line.
uint32_t select(const view& v, uint64_t now, uint8_t* index, uint8_t* alpha, uint32_t cap);
bool header_shown(const view& v, uint64_t now);
// Single-run text for the expanded view and tests.
uint32_t line_text(const line& l, char* out, uint32_t cap);

// `tags` is the first tag run, n when none.
constexpr uint32_t RUN_TEXT = 160;
constexpr uint32_t RUNS = 24;
constexpr uint32_t TAG_RUNS = 8;         // kept for the tags, so a long body cannot take their colours
struct runs {
    char text[RUN_TEXT];
    uint8_t start[RUNS];
    uint8_t len[RUNS];
    uint8_t tone[RUNS];
    uint32_t n;
    uint32_t used;
    uint32_t tags;
    uint32_t cap;                         // runs the text being put may open
};
void build_runs(const line& l, runs& r, bool status_words);
// Blue when it lands; a foe losing one still logs (Dispel).
bool helpful_status(uint32_t bit);
uint8_t line_tone(const line& l);
// Status bit order; "" beyond 31.
const char* status_name(uint32_t status_id);

// False when the chain rows are not stock. Any thread, wait-free.
bool chain_now(uint16_t* shown, uint8_t* level);
// dy: boss-gauge drop; the expanded log keeps its bottom and drops its oldest lines.
uint32_t compose(canvas& cv, const view& v, uint64_t now, int16_t dy = 0);

struct settings {
    uint8_t enabled;                      // on by default
    uint8_t expanded;
    uint8_t expand_control;               // 0 = none, else ilc_pad_control 1..24; any seat toggles
    uint8_t filter;
    uint8_t filter_seat;                  // 1..4 for FILTER_MINE
    uint8_t compact_lines;                // 1..ILC_LOG_LINES_COMPACT_MAX, 0 = COMPACT_LINES
    uint8_t expanded_lines;               // 5..EXPANDED_LINES, 0 = EXPANDED_LINES
    uint8_t fade_s;                       // hold seconds 3..15, 0 = LIFE_MS
};
settings defaults();
void configure(const settings& s);
settings current();
void toggle_expanded();

bool attach(uintptr_t image_base);       // false leaves the row stock (diffs only)
void step(uint64_t now_ms);              // co-op thread, after the snapshot
void stop();                             // the native log draws again
// Co-op thread. False while the log is off or has no world to draw in.
bool announce_join(const char* name, uint64_t now_ms);
bool announce_state(uint32_t key, const char* name, const char* what, uint64_t now_ms);

// Game thread.
void draw(canvas& cv, const driver::pass_input& in);
// Game thread, atomics only.
bool replaces_native(uint32_t epoch, uint64_t now_ms);
// Holds exactly while replaces_native does. Game thread, atomics only.
bool log_floor_due(uint32_t epoch, uint64_t now_ms);
void note_native_hidden();

// Copy-only, always RUN_ORIGINAL.
int32_t lg01(patch::ctx* c, uint32_t epoch);
// Copy-only, always RUN_ORIGINAL.
int32_t hr01(patch::ctx* c, uint32_t epoch);   // 0x307300 entry
int32_t hr02(patch::ctx* c, uint32_t epoch);   // 0x307601
int32_t hr03(patch::ctx* c, uint32_t epoch);   // 0x3283d0 entry; the bracket's thread, or any while it is parked
int32_t hr05(patch::ctx* c, uint32_t epoch);   // 0x307b91
int32_t kr01(patch::ctx* c, uint32_t epoch);   // 0x28fb80 entry

// HROW_NUMBER needs HROW_BEGIN and HROW_END, which are set together.
enum hit_row : uint8_t {
    HROW_BEGIN = 0x01, HROW_OUTCOME = 0x02, HROW_NUMBER = 0x04, HROW_END = 0x08, HROW_KILL = 0x10,
};
constexpr uint64_t BRACKET_MS = 1000;     // a bracket older than this pins nothing
uint64_t current_thread();                // from the TEB, no import

bool latest(view& out);                  // any thread, wait-free

struct counters {
    volatile uint64_t pushed;
    volatile uint64_t declined;
    volatile uint64_t drained;
    volatile uint64_t filtered;          // dropped like the emitter's own action >= 0x1ff test
    volatile uint64_t unresolved;
    volatile uint64_t lines;
    volatile uint64_t published;
    volatile uint64_t withdrawn;
    volatile uint64_t drawn;
    volatile uint64_t skipped;
    volatile uint64_t capped;
    volatile uint64_t toggles;
    volatile uint64_t native_hidden;
    volatile uint64_t hits;
    volatile uint64_t numbers;           // HR-03 copied into a bracket
    volatile uint64_t foreign;           // HR-03 not copied: no bracket, stale, or another thread after HR-02
    volatile uint64_t kills;
    volatile uint64_t chain_off;
    volatile uint64_t held;              // beats without a world that kept the ring
    volatile uint64_t discarded;         // drained with no world in another area
    volatile uint64_t aged;              // kept through a gap but older than LIFE_MS on return
    volatile uint64_t parked;            // of numbers: from another thread while the bracket's thread waited
    volatile uint64_t strays;            // copied numbers on neither the hit's caster nor its target
    volatile uint64_t waited;            // beats that held a hit's units back: the hit was still open at the drain
};
const counters* stats();

struct status_view {
    uint8_t attached;
    uint8_t feed;
    uint8_t enabled;
    uint8_t expanded;
    uint8_t hit_rows;
    uint8_t chain;
    uint8_t reserved[2];
};
status_view status();

void test_reset();
void test_set_image_base(uintptr_t image_base);
void test_set_attached(bool on);
// Runs the step on a given snapshot and drains the ring.
bool test_step(const void* snapshot, uint64_t now_ms, view* out);
void test_publish(const view& v);
model* test_model();
bool test_resolve(uint64_t record, who* out);
void test_set_names_only(bool on);
// -2 the session's, -1 unknown, else that id.
void test_force_location(int64_t location);
void test_set_hit_rows(uint8_t rows);
void test_set_bracket(uint32_t serial, uint64_t thread, uint64_t ms);
void test_set_outcome(uint32_t serial);   // the bracket with this serial has passed HR-02
// True with counter and level, false when off.
bool test_chain(uint16_t* shown, uint8_t* level);
uint64_t test_ring_address();
uint64_t test_ring_write_address();

}
