// Job-tied stat growth: each level-up step of members 0..5 grows with the row of the jobs held at that step (GA-01
// snapshots the accumulators, GA-02 rewrites the stepped ones). Init replays (0x30C470) follow the per-save history.
#pragma once

#include <stdint.h>

#include "ilc/bridge_abi.h"
#include "patch/patch_engine.h"

namespace ilc::growth {

constexpr uint32_t MEMBERS = 6;
constexpr uint32_t JOBS = 12;
constexpr uint32_t ROWS = JOBS + JOBS * (JOBS - 1) / 2;
constexpr uint32_t STATS = 4;   // Str, Mag, Vit, Spd
constexpr uint32_t LEVELS = 100;
constexpr uint8_t NO_JOB = 0xFF;
static_assert(MEMBERS == ILC_CHARACTERS && LEVELS * 2 == ILC_GROWTH_JOB_BYTES, "wire layout");

struct character {
    uint16_t hp;
    uint16_t mp;
    uint8_t hp_mult;
    uint8_t mp_mult;
    uint16_t hp_zero;
    uint16_t mp_zero;
    uint8_t base[STATS];
    uint8_t mod[STATS];
};

struct row_mods {
    uint8_t str;
    uint8_t mag;
    uint8_t vit;
    uint8_t spd;
    uint16_t hp_permille;
    uint16_t mp_permille;
};
static_assert(sizeof(row_mods) == 8, "row layout (host tests read it)");

// The live template row, parsed.
struct tmpl {
    uint16_t hp;
    uint16_t mp;
    uint8_t hp_ext;
    uint8_t hp_mult;
    uint8_t mp_mult;
    uint8_t reserved;
    uint8_t base[STATS];
    uint8_t mod[STATS];
};
static_assert(sizeof(tmpl) == 16, "tmpl layout (host tests write it)");

// The six accumulators of a keep record.
struct accs {
    uint32_t hp;
    int16_t mp;
    uint16_t reserved;
    float stat[STATS];
};
static_assert(sizeof(accs) == 24, "accs layout (host tests write it)");

struct carry {
    uint16_t hp;
    uint16_t mp;
};

// Pure rules (any thread).
int32_t row_of(uint8_t job1, uint8_t job2);   // -1: no job
bool valid_pair(uint8_t job1, uint8_t job2);
float stat_step(float acc, uint32_t mod);     // 0x2F9BD0
// One step with row `row` (-1 native): `stepped` holds the native step from `old`. Returns false when it kept native.
bool grade_step(uint32_t member, int32_t row, const tmpl& t, const accs& old, accs* stepped, carry* c);
const row_mods& row_entry(uint32_t member, uint32_t row);
const character& character_entry(uint32_t member);
const char* row_name(int32_t row);
const char* member_name(uint32_t member);

// The per-member history (game thread).
struct history {
    uint8_t known;          // 1: tracked_from, max and jobs are this save's
    uint8_t tracked_from;   // steps to levels up to this one grew natively (before the history began)
    uint8_t max;            // the level the history ends at
    uint8_t replay;         // replay_state
    uint8_t replay_max;     // max when the replay began
    uint8_t replay_last;    // the last level the replay reached
    carry c;
    uint8_t jobs[LEVELS][2];   // jobs[t]: the step that reached level t; NO_JOB NO_JOB = native
    accs fp;                // the accumulators at level max
};

enum replay_state : uint8_t {
    REPLAY_NONE = 0,
    REPLAY_RUNNING = 1,   // every step so far was seen: max follows it
    REPLAY_BROKEN = 2,    // a step was missed: the rest of it is native, max and the recorded jobs are the old ones
};

enum step_kind : uint8_t {
    STEP_NATIVE = 0,     // native, recorded as native
    STEP_CURRENT = 1,    // the jobs held now, recorded
    STEP_RECORDED = 2,   // a replay of a recorded step
    STEP_UNTRACKED = 3,  // native, not recorded (unknown history or a broken replay)
    STEP_LOOSE = 4,      // the jobs held now, not recorded (unknown history)
    STEP_BROKEN = 5,     // native: the first step after a replay missed one
};

// The step to level t: which row it grows with (-1 native) and how the history changes. Updates h.
int32_t decide(history& h, bool live, uint32_t t, uint8_t job1, uint8_t job2, bool on, uint8_t* kind);
// Ends a finished replay and keeps tracked_from <= max.
void settle(history& h);
// A member's history from a loaded record, or the native fallback (tracked_from = max = level).
bool adopt(history& h, const ilc_growth_member* m, uint32_t level, const accs& now);
void export_member(const history& h, ilc_growth_member* out);
bool same_accs(const accs& a, const accs& b);

// GA-01/GA-02 handlers (the level-up loop's thread, mid-function: no game calls).
int32_t ga01(patch::ctx* c, uint32_t epoch);
int32_t ga02(patch::ctx* c, uint32_t epoch);
int32_t row_pre();
int32_t row_post();

// Boot, after install: arms both rows when both are hooked.
bool attach(uintptr_t image_base);
// Co-op thread.
void configure_from_settings(const ilc_settings& s);
void step(uint64_t now);
// Game thread, inside UT-01 (any mode).
void tick(uint32_t epoch);

// Bridge (any Lua thread).
int32_t get_record(ilc_growth* out);          // ILC_E_BUSY while the game thread publishes
int32_t set_record(const ilc_growth& in);     // validated by the bridge

struct counters {
    volatile uint64_t steps;          // GA-02 with a matching snapshot
    volatile uint64_t graded;         // steps that grew with a row
    volatile uint64_t changed;        // graded steps whose accumulators differ from native
    volatile uint64_t native;         // setting off, no job or a native recorded step
    volatile uint64_t replays;        // replay steps
    volatile uint64_t recorded;       // replay steps with recorded jobs
    volatile uint64_t untracked;      // steps with no history
    volatile uint64_t not_main;
    volatile uint64_t template_differs;
    volatile uint64_t unreadable;
    volatile uint64_t write_failed;
    volatile uint64_t no_snapshot;    // GA-02 without its GA-01 (another thread, or a kind != 0 record)
    volatile uint64_t busy;           // a handler met the tick (or another thread) holding the history
    volatile uint64_t adopted;        // members taken from a loaded record
    volatile uint64_t fallbacks;      // members started at their level (no record, or it did not match)
    volatile uint64_t mismatches;     // fallbacks because a record or the in-memory history did not match the keep
    volatile uint64_t sets;
    volatile uint64_t gets;
    volatile uint64_t gets_busy;
};
const counters* stats();

struct status_view {
    uint8_t attached;
    uint8_t setting;
    uint8_t known;        // bit m: member m's history is known
    uint8_t awaiting;     // bit m: member m waits for validation
    uint8_t tracked_from[MEMBERS];
    uint8_t max[MEMBERS];
};
static_assert(sizeof(status_view) == 16, "status layout (host tests read it)");
status_view status();

// Host tests only.
void test_reset();
void test_set_base(uintptr_t base);            // the image (or a twin) the tick reads
void test_set_table(const row_mods* rows);     // MEMBERS * ROWS entries; nullptr: the built-in table
void test_set_attached(bool attached);
void test_set_setting(bool on);
bool test_history(uint32_t member, history* out);
bool test_set_history(uint32_t member, const history& h);

}
