// Job-tied stat growth (see growth.h).
#include "growth/growth.h"

#include "growth/growth_facts.h"
#include "online/rules.h"
#include "online/visit.h"
#include "patch/call_island.h"
#include "runtime/log.h"
#include "runtime/probe.h"
#include "session/session.h"

#include "growth/growth_table.inc"

namespace ilc::growth {
namespace {

using patch::ctx;
using patch::RUN_ORIGINAL;

constexpr bool same_id(const char* a, const char* b)
{
    while (*a != '\0' && *a == *b) {
        ++a;
        ++b;
    }
    return *a == *b;
}

constexpr int32_t find_row(const char* id)
{
    for (uint32_t r = 0; r < patch::SITE_COUNT; ++r) {
        if (same_id(patch::SITES[r].id, id)) {
            return static_cast<int32_t>(r);
        }
    }
    return -1;
}

constexpr bool optional_core_detour(int32_t row, uintptr_t va)
{
    return row >= 0 && patch::SITES[row].policy == ILC_SITE_POLICY_PATCH &&
           patch::SITES[row].subsystem == ILC_SITE_SUBSYS_CORE && patch::SITES[row].kind == ILC_SITE_KIND_DETOUR &&
           patch::SITES[row].hook_len == 7 && (patch::SITES[row].flags & ILC_SITE_FLAG_OPTIONAL) != 0 &&
           patch::SITES[row].rva == va - facts::IMAGE_VA && !patch::island::is_call_row(static_cast<uint32_t>(row));
}

constexpr int32_t GA01 = find_row("GA-01");
constexpr int32_t GA02 = find_row("GA-02");
static_assert(optional_core_detour(GA01, facts::PRE_STEP), "GA-01 is an optional seven-byte CORE MinHook detour");
static_assert(optional_core_detour(GA02, facts::POST_STEP), "GA-02 is an optional seven-byte CORE MinHook detour");

constexpr uint32_t gate_rows()
{
    uint32_t n = 0;
    for (uint32_t r = 0; r < patch::SITE_COUNT; ++r) {
        n += patch::SITES[r].policy == ILC_SITE_POLICY_GATE && patch::SITES[r].gate == static_cast<uint32_t>(GA01);
    }
    return n;
}
static_assert(gate_rows() == 6, "GA-V1..GA-V6 gate GA-01");
static_assert(facts::K_MP_ACC == facts::K_HP_ACC + 4 && facts::K_STR_ACC == facts::K_HP_ACC + 8, "accs layout");
static_assert(facts::K_JOB1 == facts::K_LEVEL + 1 && facts::K_JOB2 == facts::K_LEVEL + 2, "level and jobs");

constexpr uint32_t EVENT_CAP = 16;   // a power of two
constexpr uint32_t SEQ_TRIES = 4;
constexpr uint8_t ALL = (1u << MEMBERS) - 1;

enum event_kind : uint8_t {
    EV_ADOPTED = 1,    // the loaded record matched
    EV_NO_RECORD = 2,  // started at the current level: no record for this member
    EV_MISMATCH = 3,   // started at the current level: the loaded record did not match the keep record
    EV_CHANGED = 4,    // started at the current level: the keep record changed outside a level-up (another save)
    EV_REPLAY = 5,     // an init replay ended
    EV_BROKEN = 6,     // an init replay missed a step
};

struct event {
    uint8_t member;
    uint8_t kind;
    uint8_t level;
    uint8_t tracked_from;
    uint8_t before;    // EV_REPLAY: the level the history ended at before the replay
    uint8_t reserved[3];
};

struct snapshot {
    uint32_t thread;
    uint8_t valid;
    uint8_t member;
    uint8_t level;
    uint8_t reserved;
    uintptr_t keep;
    accs old;
};

counters g_counters;
volatile uintptr_t g_image_base = facts::IMAGE_VA;
volatile uint8_t g_attached = 0;
volatile uint8_t g_setting = 1;
const row_mods* volatile g_table = nullptr;

// The history and the snapshot: whoever takes g_busy owns them; nobody waits for it.
volatile uint32_t g_busy = 0;
history g_hist[MEMBERS];
snapshot g_snap;
uint8_t g_await = ALL;            // bit m: validate member m at the next eligible world
uint8_t g_early = 0;              // bit m: g_loaded matched member m in the world it arrived in; checked again at the next
uint64_t g_early_missed[MEMBERS]; // missed_steps() up to the level an early match stands at
bool g_pending = false;           // a LOAD record waits in g_loaded
ilc_growth g_loaded;
uint8_t g_loaded_had_world = 0;
uint32_t g_loaded_epoch = 0;
bool g_have_world = false;
uint32_t g_world = 0;
uint32_t g_set_seen = 0;

// Game thread -> bridge.
volatile uint32_t g_pub_seq = 0;
ilc_growth_member g_pub[MEMBERS];

// Bridge -> game thread.
volatile uint32_t g_set_lock = 0;
volatile uint32_t g_set_seq = 0;
ilc_growth g_set;
uint8_t g_set_had_world = 0;
uint32_t g_set_epoch = 0;

// Single producer (the tick), single consumer (the co-op thread).
event g_ring[EVENT_CAP];
volatile uint32_t g_head = 0;
volatile uint32_t g_tail = 0;

bool g_status_logged = false;
uint64_t g_logged_io = 0;   // gets + sets when the counters were last logged

void bump(volatile uint64_t& counter)
{
    __atomic_add_fetch(&counter, 1, __ATOMIC_RELAXED);
}

template <typename T>
T load(const volatile T& v)
{
    return __atomic_load_n(&v, __ATOMIC_ACQUIRE);
}

template <typename T>
void store(volatile T& v, T value)
{
    __atomic_store_n(&v, value, __ATOMIC_RELEASE);
}

bool try_take()
{
    return __atomic_exchange_n(&g_busy, 1u, __ATOMIC_ACQUIRE) == 0;
}

void give_back()
{
    __atomic_store_n(&g_busy, 0u, __ATOMIC_RELEASE);
}

uint32_t thread_id()
{
    uint32_t id;
    __asm__ volatile("movl %%gs:0x48, %0" : "=r"(id));   // TEB ClientId.UniqueThread
    return id;
}

bool same_template(const tmpl& t, const character& ch)
{
    if (t.hp != ch.hp || t.mp != ch.mp || t.hp_ext != 0 || t.hp_mult != ch.hp_mult || t.mp_mult != ch.mp_mult) {
        return false;
    }
    for (uint32_t s = 0; s < STATS; ++s) {
        if (t.base[s] != ch.base[s] || t.mod[s] != ch.mod[s]) {
            return false;
        }
    }
    return true;
}

tmpl parse_template(const uint8_t* raw)
{
    tmpl t = {};
    __builtin_memcpy(&t.hp, raw + (facts::T_HP - facts::T_FIRST), 2);
    __builtin_memcpy(&t.mp, raw + (facts::T_MP - facts::T_FIRST), 2);
    t.hp_ext = raw[facts::T_HP_EXT - facts::T_FIRST];
    t.hp_mult = raw[facts::T_HP_MULT - facts::T_FIRST];
    t.mp_mult = raw[facts::T_MP_MULT - facts::T_FIRST];
    for (uint32_t s = 0; s < STATS; ++s) {
        t.base[s] = raw[facts::T_STR - facts::T_FIRST + s * facts::T_STAT_STRIDE];
        t.mod[s] = raw[facts::T_STR - facts::T_FIRST + s * facts::T_STAT_STRIDE + 1];
    }
    return t;
}

bool read_accs(uintptr_t keep, accs* out)
{
    uint8_t raw[facts::K_ACC_SPAN];
    if (!read_game(raw, reinterpret_cast<const void*>(keep + facts::K_HP_ACC), sizeof(raw))) {
        return false;
    }
    __builtin_memset(out, 0, sizeof(*out));
    __builtin_memcpy(&out->hp, raw, 4);
    __builtin_memcpy(&out->mp, raw + (facts::K_MP_ACC - facts::K_HP_ACC), 2);
    __builtin_memcpy(out->stat, raw + (facts::K_STR_ACC - facts::K_HP_ACC), sizeof(out->stat));
    return true;
}

uint32_t float_bits(float f)
{
    uint32_t b;
    __builtin_memcpy(&b, &f, 4);
    return b;
}

void set_jobs(history& h, uint32_t t, uint8_t job1, uint8_t job2)
{
    if (t < LEVELS) {
        h.jobs[t][0] = job1;
        h.jobs[t][1] = job2;
    }
}

void clear(history& h)
{
    __builtin_memset(&h, 0, sizeof(h));
    __builtin_memset(h.jobs, NO_JOB, sizeof(h.jobs));
}

void push(uint32_t member, uint8_t kind, const history& h, uint8_t before)
{
    const uint32_t head = g_head;
    if (head - load(g_tail) >= EVENT_CAP) {
        return;
    }
    event& e = g_ring[head & (EVENT_CAP - 1)];
    e = {};
    e.member = static_cast<uint8_t>(member);
    e.kind = kind;
    e.level = h.max;
    e.tracked_from = h.tracked_from;
    e.before = before;
    store(g_head, head + 1);
}

bool pop(event* e)
{
    const uint32_t tail = g_tail;
    if (tail == load(g_head)) {
        return false;
    }
    *e = g_ring[tail & (EVENT_CAP - 1)];
    store(g_tail, tail + 1);
    return true;
}

// `level`: the member's level now, which tells a shorter rebuild from one whose last steps were missed.
void settle_logged(uint32_t member, history& h, uint32_t level)
{
    const uint8_t was = h.replay;
    const uint8_t before = h.replay_max;
    const bool cut_short = was == REPLAY_RUNNING && level > h.max && h.max < before;
    if (cut_short) {
        h.max = static_cast<uint8_t>(level < before ? level : before);
    } else if (was == REPLAY_BROKEN && level == h.replay_last) {
        for (uint32_t k = h.max + 1u; k <= level; ++k) {
            set_jobs(h, k, NO_JOB, NO_JOB);
        }
        h.max = static_cast<uint8_t>(level);
    }
    settle(h);
    if (was == REPLAY_RUNNING) {
        push(member, cut_short ? EV_BROKEN : EV_REPLAY, h, before);
    }
}

void publish()
{
    __atomic_add_fetch(&g_pub_seq, 1u, __ATOMIC_ACQ_REL);
    for (uint32_t m = 0; m < MEMBERS; ++m) {
        export_member(g_hist[m], &g_pub[m]);
    }
    __atomic_add_fetch(&g_pub_seq, 1u, __ATOMIC_ACQ_REL);
}

// Takes a SET_GROWTH record the bridge left, if a new one is complete.
void take_set()
{
    const uint32_t seq = load(g_set_seq);
    if (seq == g_set_seen || (seq & 1u) != 0) {
        return;
    }
    static ilc_growth copy;
    __builtin_memcpy(&copy, &g_set, sizeof(copy));
    const uint8_t had_world = g_set_had_world;
    const uint32_t epoch = g_set_epoch;
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    if (load(g_set_seq) != seq) {
        return;   // torn: next tick
    }
    g_set_seen = seq;
    for (uint32_t m = 0; m < MEMBERS; ++m) {
        clear(g_hist[m]);
    }
    g_snap.valid = 0;
    g_await = ALL;
    g_early = 0;
    g_pending = (copy.flags & ILC_GROWTH_LOAD) != 0;
    if (g_pending) {
        __builtin_memcpy(&g_loaded, &copy, sizeof(g_loaded));
        g_loaded_had_world = had_world;
        g_loaded_epoch = epoch;
    }
}

uintptr_t keep_of(uint32_t member)
{
    const uintptr_t base = load(g_image_base);
    uint64_t keeps = 0;
    if (!load_game(&keeps, reinterpret_cast<const void*>(base + (facts::KEEP_BASE_PTR - facts::IMAGE_VA)), 8) ||
        keeps == 0) {
        return 0;
    }
    return static_cast<uintptr_t>(keeps) + facts::KEEP_FIRST + member * facts::KEEP_STRIDE;
}

// Level-up steps that ran without our handlers: GA-02 left stock, or its GA-01 was.
uint64_t missed_steps()
{
    const patch::site_stats* s = patch::stats(static_cast<uint32_t>(GA02));
    return (s != nullptr ? load(s->stock) : 0) + load(g_counters.no_snapshot);
}

// Tells a level this member gained in a missed step from another save's record going in at a higher level: the steps
// were counted, and the accumulators are the ones native steps lead to (HP and MP roll, the stats do not).
bool gained_natively(uint32_t member, const history& h, uint32_t level, const accs& now)
{
    if (level <= h.max || missed_steps() - g_early_missed[member] < level - h.max || now.hp < h.fp.hp ||
        now.mp < h.fp.mp) {
        return false;
    }
    for (uint32_t s = 0; s < STATS; ++s) {
        float want = h.fp.stat[s];
        for (uint32_t k = h.max; k < level; ++k) {
            want = stat_step(want, table::CHARACTERS[member].mod[s]);
        }
        if (float_bits(want) != float_bits(now.stat[s])) {
            return false;
        }
    }
    return true;
}

// A party member's keep record as the tick needs it: id, kind 0, level 1..99, accumulators.
bool read_member(uint32_t member, uint32_t* level, accs* now)
{
    const uintptr_t rec = keep_of(member);
    uint8_t head[2];
    uint8_t lv = 0;
    if (rec == 0 || !read_game(head, reinterpret_cast<const void*>(rec + facts::K_ID), sizeof(head)) ||
        !read_game(&lv, reinterpret_cast<const void*>(rec + facts::K_LEVEL), 1) || head[0] != member ||
        head[1] != 0 || lv == 0 || lv > facts::LEVEL_MAX || !read_accs(rec, now)) {
        return false;
    }
    *level = lv;
    return true;
}

const char* event_text(uint8_t kind)
{
    switch (kind) {
    case EV_ADOPTED:
        return "history loaded with the save";
    case EV_NO_RECORD:
        return "no history in the save; levels from now on are recorded";
    case EV_MISMATCH:
        return "the save's history does not match the party record; levels from now on are recorded";
    case EV_CHANGED:
        return "the party record changed outside a level-up (another save?); levels from now on are recorded";
    case EV_BROKEN:
        return "a level rebuild missed a step; those levels grew natively, the recorded jobs are kept";
    default:
        return "?";
    }
}

void log_event(const event& e)
{
    log::line l;
    l.s("job growth: ").s(member_name(e.member));
    if (e.kind == EV_REPLAY) {
        l.s(" rebuilt to level ").u(e.level).s(" (history to level ").u(e.before).s(", native to level ")
            .u(e.tracked_from).s(")");
    } else {
        l.s(" level ").u(e.level).s(": ").s(event_text(e.kind));
        if (e.kind == EV_ADOPTED) {
            l.s(" (native to level ").u(e.tracked_from).s(")");
        }
    }
    log::post(e.kind == EV_MISMATCH || e.kind == EV_CHANGED || e.kind == EV_BROKEN ? log::WARNING : log::INFO, l);
}

enum grade_result : uint8_t { GRADE_NATIVE = 0, GRADE_APPLIED = 1, GRADE_TEMPLATE = 2 };

uint8_t grade(uint32_t member, int32_t row, const tmpl& t, const accs& old, accs* stepped, carry* c)
{
    if (row < 0 || row >= static_cast<int32_t>(ROWS) || member >= MEMBERS) {
        return GRADE_NATIVE;
    }
    if (!same_template(t, table::CHARACTERS[member])) {
        return GRADE_TEMPLATE;
    }
    const row_mods& m = row_entry(member, static_cast<uint32_t>(row));
    const uint8_t mods[STATS] = {m.str, m.mag, m.vit, m.spd};
    accs out = *stepped;
    for (uint32_t s = 0; s < STATS; ++s) {
        if (mods[s] != t.mod[s]) {
            out.stat[s] = stat_step(old.stat[s], mods[s]);
        }
    }
    carry next = *c;
    const int64_t dhp = static_cast<int64_t>(stepped->hp) - static_cast<int64_t>(old.hp);
    if (m.hp_permille != 1000 && dhp >= 0) {
        const uint64_t g = static_cast<uint64_t>(dhp) * m.hp_permille + c->hp;
        const uint64_t hp = static_cast<uint64_t>(old.hp) + g / 1000;
        if (hp <= UINT32_MAX) {
            out.hp = static_cast<uint32_t>(hp);
            next.hp = static_cast<uint16_t>(g % 1000);
        }
    }
    const int32_t dmp = static_cast<int32_t>(stepped->mp) - static_cast<int32_t>(old.mp);
    if (m.mp_permille != 1000 && dmp >= 0) {
        const uint64_t g = static_cast<uint64_t>(dmp) * m.mp_permille + c->mp;
        const int64_t mp = static_cast<int64_t>(old.mp) + static_cast<int64_t>(g / 1000);
        if (mp <= 0x7FFF) {
            out.mp = static_cast<int16_t>(mp);
            next.mp = static_cast<uint16_t>(g % 1000);
        }
    }
    *stepped = out;
    *c = next;
    return GRADE_APPLIED;
}

// Accumulator writes, HP, MP and the stat block; on a refused write the earlier ones are put back.
bool write_accs(uintptr_t keep, const accs& want, const accs& was)
{
    void* hp = reinterpret_cast<void*>(keep + facts::K_HP_ACC);
    void* mp = reinterpret_cast<void*>(keep + facts::K_MP_ACC);
    void* st = reinterpret_cast<void*>(keep + facts::K_STR_ACC);
    if (!store_game(hp, &want.hp, 4)) {
        return false;
    }
    if (!store_game(mp, &want.mp, 2)) {
        store_game(hp, &was.hp, 4);
        return false;
    }
    if (!store_game(st, want.stat, sizeof(want.stat))) {
        store_game(hp, &was.hp, 4);
        store_game(mp, &was.mp, 2);
        return false;
    }
    return true;
}

}  // namespace

int32_t row_of(uint8_t job1, uint8_t job2)
{
    const bool a = job1 < JOBS;
    const bool b = job2 < JOBS;
    if (a && b && job1 != job2) {
        const int32_t lo = job1 < job2 ? job1 : job2;
        const int32_t hi = job1 < job2 ? job2 : job1;
        return static_cast<int32_t>(JOBS) + lo * static_cast<int32_t>(JOBS - 1) - lo * (lo - 1) / 2 + (hi - lo - 1);
    }
    if (a) {
        return job1;
    }
    return b ? job2 : -1;
}

bool valid_pair(uint8_t job1, uint8_t job2)
{
    if ((job1 >= JOBS && job1 != NO_JOB) || (job2 >= JOBS && job2 != NO_JOB)) {
        return false;
    }
    return job1 == NO_JOB || job1 != job2;
}

float stat_step(float acc, uint32_t mod)
{
    float x = static_cast<float>(static_cast<int32_t>(mod)) * facts::STAT_SCALE;
    x = x + acc;
    if (x > facts::STAT_LIMIT) {
        float cap;
        const uint32_t bits = facts::STAT_CAP_BITS;
        __builtin_memcpy(&cap, &bits, 4);
        return cap;
    }
    return x;
}

bool grade_step(uint32_t member, int32_t row, const tmpl& t, const accs& old, accs* stepped, carry* c)
{
    return grade(member, row, t, old, stepped, c) == GRADE_APPLIED;
}

const row_mods& row_entry(uint32_t member, uint32_t row)
{
    const row_mods* t = load(g_table);
    return t != nullptr ? t[member * ROWS + row] : table::ROWS_BY_MEMBER[member][row];
}

const character& character_entry(uint32_t member)
{
    return table::CHARACTERS[member < MEMBERS ? member : 0];
}

const char* row_name(int32_t row)
{
    return row >= 0 && row < static_cast<int32_t>(ROWS) ? table::ROW_NAMES[row] : "native";
}

const char* member_name(uint32_t member)
{
    static const char* const NAMES[MEMBERS] = {"Vaan", "Ashe", "Fran", "Balthier", "Basch", "Penelo"};
    return member < MEMBERS ? NAMES[member] : "?";
}

int32_t decide(history& h, bool live, uint32_t t, uint8_t job1, uint8_t job2, bool on, uint8_t* kind)
{
    const int32_t now = on ? row_of(job1, job2) : -1;
    const uint8_t j1 = now >= 0 ? job1 : NO_JOB;
    const uint8_t j2 = now >= 0 ? job2 : NO_JOB;
    if (t == 0 || t >= LEVELS) {
        *kind = STEP_UNTRACKED;
        return -1;
    }
    if (live) {
        if (h.known == 0) {
            *kind = now >= 0 ? STEP_LOOSE : STEP_UNTRACKED;
            return now;
        }
        settle(h);
        for (uint32_t k = h.max + 1u; k < t; ++k) {
            set_jobs(h, k, NO_JOB, NO_JOB);   // levels gained where no step was seen
        }
        if (t - 1u < h.max) {
            h.max = static_cast<uint8_t>(t - 1u);
            settle(h);
        }
        set_jobs(h, t, j1, j2);
        h.max = static_cast<uint8_t>(t);
        *kind = now >= 0 ? STEP_CURRENT : STEP_NATIVE;
        return now;
    }
    if (t == 1) {
        h.c = {0, 0};
        if (h.known != 0) {
            if (h.replay == REPLAY_RUNNING && h.max < h.replay_max) {
                h.max = h.replay_max;
            }
            settle(h);
            h.replay = REPLAY_RUNNING;
            h.replay_max = h.max;
            h.replay_last = 0;
        }
    }
    if (h.known == 0 || h.replay != REPLAY_RUNNING || t != h.replay_last + 1u) {
        *kind = STEP_UNTRACKED;
        if (h.known != 0) {
            if (h.replay != REPLAY_BROKEN || t <= h.replay_last) {
                *kind = STEP_BROKEN;
            }
            if (h.replay == REPLAY_RUNNING && h.max < h.replay_max) {
                h.max = h.replay_max;
            }
            h.replay = REPLAY_BROKEN;
            h.replay_max = h.max;
            h.replay_last = static_cast<uint8_t>(t);
            h.c = {0, 0};
        }
        return -1;
    }
    h.replay_last = static_cast<uint8_t>(t);
    int32_t row;
    if (t <= h.tracked_from) {
        row = -1;
        *kind = STEP_NATIVE;
    } else if (t <= h.replay_max) {
        row = row_of(h.jobs[t][0], h.jobs[t][1]);
        *kind = STEP_RECORDED;
    } else {
        row = now;
        set_jobs(h, t, j1, j2);
        *kind = now >= 0 ? STEP_CURRENT : STEP_NATIVE;
    }
    h.max = static_cast<uint8_t>(t);
    return row;
}

void settle(history& h)
{
    h.replay = REPLAY_NONE;
    if (h.known == 0) {
        return;
    }
    if (h.tracked_from > h.max) {
        h.tracked_from = h.max;
    }
    for (uint32_t t = 0; t < LEVELS; ++t) {
        if (t <= h.tracked_from || t > h.max) {
            set_jobs(h, t, NO_JOB, NO_JOB);
        }
    }
}

bool same_accs(const accs& a, const accs& b)
{
    if (a.hp != b.hp || a.mp != b.mp) {
        return false;
    }
    for (uint32_t s = 0; s < STATS; ++s) {
        if (float_bits(a.stat[s]) != float_bits(b.stat[s])) {
            return false;
        }
    }
    return true;
}

bool adopt(history& h, const ilc_growth_member* m, uint32_t level, const accs& now)
{
    clear(h);
    h.known = 1;
    h.tracked_from = static_cast<uint8_t>(level);
    h.max = static_cast<uint8_t>(level);
    h.fp = now;
    if (m == nullptr || m->valid != 1 || level == 0 || level > facts::LEVEL_MAX || m->max_level != level ||
        m->fp_level != level || m->tracked_from > m->max_level || m->carry_hp > 999 || m->carry_mp > 999) {
        return false;
    }
    accs fp = {};
    fp.hp = m->fp_hp;
    __builtin_memcpy(&fp.mp, &m->fp_mp, 2);
    __builtin_memcpy(fp.stat, m->fp_stat, sizeof(fp.stat));
    if (!same_accs(fp, now)) {
        return false;
    }
    for (uint32_t t = 0; t < LEVELS; ++t) {
        const uint8_t a = m->jobs[2 * t];
        const uint8_t b = m->jobs[2 * t + 1];
        const bool inside = t > m->tracked_from && t <= m->max_level;
        if (inside ? !valid_pair(a, b) : (a != NO_JOB || b != NO_JOB)) {
            return false;
        }
    }
    h.tracked_from = m->tracked_from;
    h.c = {m->carry_hp, m->carry_mp};
    for (uint32_t t = 0; t < LEVELS; ++t) {
        set_jobs(h, t, m->jobs[2 * t], m->jobs[2 * t + 1]);
    }
    return true;
}

void export_member(const history& h, ilc_growth_member* out)
{
    __builtin_memset(out, 0, sizeof(*out));
    if (h.known == 0 || h.max == 0) {
        return;
    }
    out->valid = 1;
    out->tracked_from = h.tracked_from <= h.max ? h.tracked_from : h.max;
    out->max_level = h.max;
    out->fp_level = h.max;
    out->carry_hp = h.c.hp;
    out->carry_mp = h.c.mp;
    out->fp_hp = h.fp.hp;
    __builtin_memcpy(&out->fp_mp, &h.fp.mp, 2);
    for (uint32_t s = 0; s < STATS; ++s) {
        out->fp_stat[s] = float_bits(h.fp.stat[s]);
    }
    for (uint32_t t = 0; t < LEVELS; ++t) {
        const bool inside = t > out->tracked_from && t <= h.max;
        out->jobs[2 * t] = inside ? h.jobs[t][0] : NO_JOB;
        out->jobs[2 * t + 1] = inside ? h.jobs[t][1] : NO_JOB;
    }
}

int32_t ga01(ctx* c, uint32_t epoch)
{
    (void)epoch;
    if (load(g_attached) == 0 || online::visit_away()) {
        return RUN_ORIGINAL;
    }
    const uintptr_t keep = c->rdi;
    uint8_t head[2];
    uint8_t level = 0;
    accs old;
    if (!read_game(head, reinterpret_cast<const void*>(keep + facts::K_ID), sizeof(head)) ||
        !read_game(&level, reinterpret_cast<const void*>(keep + facts::K_LEVEL), 1) || !read_accs(keep, &old)) {
        bump(g_counters.unreadable);
        return RUN_ORIGINAL;
    }
    if (head[0] >= MEMBERS || head[1] != 0) {
        bump(g_counters.not_main);
        return RUN_ORIGINAL;
    }
    if (!try_take()) {
        bump(g_counters.busy);
        return RUN_ORIGINAL;
    }
    g_snap.thread = thread_id();
    g_snap.valid = 1;
    g_snap.member = head[0];
    g_snap.level = level;
    g_snap.keep = keep;
    g_snap.old = old;
    give_back();
    return RUN_ORIGINAL;
}

int32_t ga02(ctx* c, uint32_t epoch)
{
    (void)epoch;
    if (load(g_attached) == 0 || online::visit_away()) {
        return RUN_ORIGINAL;
    }
    const uintptr_t keep = c->rdi;
    uint8_t head[2];
    uint8_t lj[3];
    accs stepped;
    if (!read_game(head, reinterpret_cast<const void*>(keep + facts::K_ID), sizeof(head)) ||
        !read_game(lj, reinterpret_cast<const void*>(keep + facts::K_LEVEL), sizeof(lj)) ||
        !read_accs(keep, &stepped)) {
        bump(g_counters.unreadable);
        return RUN_ORIGINAL;
    }
    if (head[0] >= MEMBERS || head[1] != 0) {
        bump(g_counters.not_main);
        return RUN_ORIGINAL;
    }
    if (!try_take()) {
        bump(g_counters.busy);
        return RUN_ORIGINAL;
    }
    const snapshot snap = g_snap;
    g_snap.valid = 0;
    const uint32_t member = head[0];
    if (snap.valid == 0 || snap.thread != thread_id() || snap.keep != keep || snap.member != member ||
        snap.level != lj[0] || lj[0] >= facts::LEVEL_MAX || static_cast<uint32_t>(c->r13) > 1u) {
        give_back();
        bump(g_counters.no_snapshot);
        return RUN_ORIGINAL;
    }
    bump(g_counters.steps);
    const bool live = static_cast<uint32_t>(c->r13) == 1u;
    const uint32_t t = lj[0] + 1u;
    history& h = g_hist[member];
    if (live) {
        settle_logged(member, h, t - 1u);
    }
    uint8_t kind = STEP_UNTRACKED;
    const int32_t row = decide(h, live, t, lj[1], lj[2], online::rule_on(online::RULE_JOB_GROWTH, load(g_setting) != 0), &kind);
    if (!live) {
        bump(g_counters.replays);
    }
    if (kind == STEP_RECORDED) {
        bump(g_counters.recorded);
    }
    if (kind == STEP_UNTRACKED || kind == STEP_LOOSE || kind == STEP_BROKEN) {
        bump(g_counters.untracked);
    }
    if (kind == STEP_BROKEN) {
        push(member, EV_BROKEN, h, 0);
    }
    uint8_t traw[facts::T_SPAN];
    tmpl t_row = {};
    const bool have_template =
        row >= 0 && read_game(traw, reinterpret_cast<const void*>(c->rbp + facts::T_FIRST), sizeof(traw));
    if (have_template) {
        t_row = parse_template(traw);
    }
    accs out = stepped;
    carry next = h.c;
    uint8_t result = GRADE_NATIVE;
    if (row >= 0) {
        result = have_template ? grade(member, row, t_row, snap.old, &out, &next) : static_cast<uint8_t>(GRADE_TEMPLATE);
    }
    if (result == GRADE_APPLIED && !same_accs(out, stepped)) {
        if (write_accs(keep, out, stepped)) {
            bump(g_counters.changed);
        } else {
            bump(g_counters.write_failed);
            result = GRADE_NATIVE;
            out = stepped;
        }
    }
    if (result == GRADE_APPLIED) {
        h.c = next;
        bump(g_counters.graded);
    } else {
        if (result == GRADE_TEMPLATE) {
            bump(g_counters.template_differs);
        } else {
            bump(g_counters.native);
        }
        if (kind == STEP_CURRENT) {
            set_jobs(h, t, NO_JOB, NO_JOB);   // grew natively: replays must too
        }
    }
    if (h.known != 0) {
        h.fp = out;
    }
    give_back();
    return RUN_ORIGINAL;
}

int32_t row_pre()
{
    return GA01;
}

int32_t row_post()
{
    return GA02;
}

bool attach(uintptr_t image_base)
{
    store(g_image_base, image_base);
    const uint32_t pre = static_cast<uint32_t>(GA01);
    const uint32_t post = static_cast<uint32_t>(GA02);
    bool hooked = patch::trampoline(pre) != nullptr && patch::trampoline(post) != nullptr &&
                  patch::set_handler(pre, ga01) && patch::set_handler(post, ga02);
    hooked = hooked && patch::set_site_armed(post, true) && patch::set_site_armed(pre, true);
    if (!hooked) {
        patch::set_site_armed(pre, false);
        patch::set_site_armed(post, false);
    }
    store(g_attached, static_cast<uint8_t>(hooked ? 1 : 0));
    return hooked;
}

void configure_from_settings(const ilc_settings& s)
{
    store(g_setting, static_cast<uint8_t>(s.job_growth != 0 ? 1 : 0));
}

void tick(uint32_t epoch)
{
    (void)epoch;
    // The history belongs to this player's save, not to the characters of a host's world.
    if (load(g_attached) == 0 || online::visit_away() || !try_take()) {
        return;
    }
    take_set();
    session::session_record s;
    const bool world = session::read(&s) && (s.head.flags & session::GATE_WORLD) != 0 &&
                       (s.phase == session::PHASE_FIELD || s.phase == session::PHASE_MENU);
    if (world) {
        const bool new_world = !g_have_world || s.world_epoch != g_world;
        const bool eligible = !g_pending || g_loaded_had_world == 0 || s.world_epoch != g_loaded_epoch;
        for (uint32_t m = 0; m < MEMBERS; ++m) {
            history& h = g_hist[m];
            uint32_t level = 0;
            accs now;
            if (!read_member(m, &level, &now)) {
                continue;
            }
            const uint8_t bit = static_cast<uint8_t>(1u << m);
            const ilc_growth_member* rec = g_pending ? &g_loaded.members[m] : nullptr;
            if ((g_await & bit) != 0) {
                if (!eligible) {
                    // The world the record belongs to, or the one being left: only an exact match counts yet.
                    history trial;
                    if (rec->valid != 0 && adopt(trial, rec, level, now)) {
                        h = trial;
                        g_await = static_cast<uint8_t>(g_await & ~bit);
                        g_early = static_cast<uint8_t>(g_early | bit);
                        g_early_missed[m] = missed_steps();
                        bump(g_counters.adopted);
                        push(m, EV_ADOPTED, h, 0);
                    }
                    continue;
                }
                if (adopt(h, rec, level, now)) {
                    bump(g_counters.adopted);
                    push(m, EV_ADOPTED, h, 0);
                } else {
                    bump(g_counters.fallbacks);
                    const bool offered = rec != nullptr && rec->valid != 0;
                    if (offered) {
                        bump(g_counters.mismatches);
                    }
                    push(m, offered ? EV_MISMATCH : EV_NO_RECORD, h, 0);
                }
                g_await = static_cast<uint8_t>(g_await & ~bit);
                continue;
            }
            if (h.known == 0) {
                continue;
            }
            settle_logged(m, h, level);
            if ((g_early & bit) != 0) {
                if (eligible) {
                    g_early = static_cast<uint8_t>(g_early & ~bit);
                    history trial;
                    if (adopt(trial, rec, level, now)) {
                        h = trial;
                        continue;
                    }
                } else if (gained_natively(m, h, level, now)) {
                    g_early_missed[m] = missed_steps();   // kept: extended below like any level outside our steps
                } else if (level != h.max || !same_accs(now, h.fp)) {   // the save's image is going in
                    clear(h);
                    g_early = static_cast<uint8_t>(g_early & ~bit);
                    g_await = static_cast<uint8_t>(g_await | bit);
                    continue;
                }
            }
            if (new_world && (level != h.max || !same_accs(now, h.fp))) {
                adopt(h, nullptr, level, now);
                bump(g_counters.fallbacks);
                bump(g_counters.mismatches);
                push(m, EV_CHANGED, h, 0);
                continue;
            }
            for (uint32_t k = h.max + 1u; k <= level; ++k) {
                set_jobs(h, k, NO_JOB, NO_JOB);
            }
            h.max = static_cast<uint8_t>(level);
            settle(h);
            h.fp = now;
        }
        if (g_await == 0 && g_early == 0) {
            g_pending = false;
        }
        g_world = s.world_epoch;
        g_have_world = true;
    }
    publish();
    give_back();
}

int32_t get_record(ilc_growth* out)
{
    bump(g_counters.gets);
    bool ok = false;
    for (uint32_t k = 0; k < SEQ_TRIES && !ok; ++k) {
        const uint32_t seq = load(g_pub_seq);
        if ((seq & 1u) != 0) {
            continue;
        }
        __builtin_memcpy(out->members, g_pub, sizeof(g_pub));
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        ok = load(g_pub_seq) == seq;
    }
    if (!ok) {
        bump(g_counters.gets_busy);
        return ILC_E_BUSY;
    }
    for (uint32_t m = 0; m < MEMBERS; ++m) {
        ilc_growth_member& e = out->members[m];
        if (e.valid == 0) {
            continue;
        }
        uint32_t level = 0;
        accs now;
        accs fp = {};
        fp.hp = e.fp_hp;
        __builtin_memcpy(&fp.mp, &e.fp_mp, 2);
        __builtin_memcpy(fp.stat, e.fp_stat, sizeof(fp.stat));
        if (!read_member(m, &level, &now) || level != e.max_level || !same_accs(now, fp)) {
            __builtin_memset(&e, 0, sizeof(e));
        }
    }
    uint32_t flags = 0;
    flags |= load(g_attached) != 0 ? static_cast<uint32_t>(ILC_GROWTH_ATTACHED) : 0u;
    flags |= load(g_setting) != 0 ? static_cast<uint32_t>(ILC_GROWTH_ON) : 0u;
    out->flags = flags;
    return 0;
}

int32_t set_record(const ilc_growth& in)
{
    if (__atomic_exchange_n(&g_set_lock, 1u, __ATOMIC_ACQUIRE) != 0) {
        return ILC_E_BUSY;
    }
    session::session_record s;
    const patch::read_result got = session::slot().try_read(s);
    // For a LOAD "no world" would let the next tick judge the record against the old party. A RESET uses no world.
    if (got == patch::READ_TORN && (in.flags & ILC_GROWTH_LOAD) != 0) {
        __atomic_store_n(&g_set_lock, 0u, __ATOMIC_RELEASE);
        return ILC_E_BUSY;
    }
    const bool known = got == patch::READ_OK;
    __atomic_add_fetch(&g_set_seq, 1u, __ATOMIC_ACQ_REL);
    __builtin_memcpy(&g_set, &in, sizeof(g_set));
    g_set_had_world = known && (s.head.flags & session::GATE_WORLD) != 0 ? 1 : 0;
    g_set_epoch = known ? s.world_epoch : 0;
    __atomic_add_fetch(&g_set_seq, 1u, __ATOMIC_ACQ_REL);
    __atomic_store_n(&g_set_lock, 0u, __ATOMIC_RELEASE);
    bump(g_counters.sets);
    return 0;
}

void step(uint64_t now)
{
    (void)now;
    if (!g_status_logged) {
        g_status_logged = true;
        log::line l;
        if (load(g_attached) != 0) {
            char digest[13];
            __builtin_memcpy(digest, ILC_GROWTH_TABLE_DIGEST, 12);
            digest[12] = '\0';
            l.s("job growth: GA-01/GA-02 hooked, setting ").s(load(g_setting) != 0 ? "on" : "off").s(", table ")
                .s(digest);
        } else {
            l.s("job growth: GA-01/GA-02 not hooked (their bytes or a GA-V pin differ); every member grows natively");
        }
        log::post(load(g_attached) != 0 ? log::INFO : log::WARNING, l);
    }
    event e;
    uint32_t n = 0;
    while (n < 8 && pop(&e)) {
        log_event(e);
        ++n;
    }
    const counters& k = g_counters;
    const uint64_t io = load(k.gets) + load(k.sets);
    if (io != g_logged_io && load(g_attached) != 0) {   // once per save or load
        g_logged_io = io;
        log::line a;
        a.s("job growth: steps ").u(load(k.steps)).s(" graded ").u(load(k.graded)).s(" changed ").u(load(k.changed))
            .s(" native ").u(load(k.native)).s(" replays ").u(load(k.replays)).s(" recorded ").u(load(k.recorded))
            .s(" untracked ").u(load(k.untracked)).s(" not_main ").u(load(k.not_main));
        log::post(log::INFO, a);
        log::line b;
        b.s("job growth: no_snapshot ").u(load(k.no_snapshot)).s(" busy ").u(load(k.busy)).s(" template_differs ")
            .u(load(k.template_differs)).s(" write_failed ").u(load(k.write_failed)).s(" unreadable ")
            .u(load(k.unreadable)).s(" adopted ").u(load(k.adopted)).s(" fallbacks ").u(load(k.fallbacks))
            .s(" mismatches ").u(load(k.mismatches)).s(" sets ").u(load(k.sets)).s(" gets ").u(load(k.gets));
        log::post(load(k.template_differs) + load(k.write_failed) != 0 ? log::WARNING : log::INFO, b);
    }
}

const counters* stats()
{
    return &g_counters;
}

status_view status()
{
    status_view v = {};
    v.attached = load(g_attached);
    v.setting = load(g_setting);
    v.awaiting = g_await;
    for (uint32_t m = 0; m < MEMBERS; ++m) {
        v.known = static_cast<uint8_t>(v.known | (g_hist[m].known != 0 ? 1u << m : 0u));
        v.tracked_from[m] = g_hist[m].tracked_from;
        v.max[m] = g_hist[m].max;
    }
    return v;
}

void test_reset()
{
    __builtin_memset(&g_counters, 0, sizeof(g_counters));
    g_logged_io = 0;
    store(g_image_base, facts::IMAGE_VA);
    store(g_attached, static_cast<uint8_t>(0));
    store(g_setting, static_cast<uint8_t>(1));
    store(g_table, static_cast<const row_mods*>(nullptr));
    store(g_busy, 0u);
    for (uint32_t m = 0; m < MEMBERS; ++m) {
        clear(g_hist[m]);
    }
    __builtin_memset(&g_snap, 0, sizeof(g_snap));
    g_await = ALL;
    g_early = 0;
    g_pending = false;
    __builtin_memset(&g_loaded, 0, sizeof(g_loaded));
    g_loaded_had_world = 0;
    g_loaded_epoch = 0;
    g_have_world = false;
    g_world = 0;
    store(g_set_lock, 0u);
    store(g_set_seq, 0u);
    g_set_seen = 0;
    store(g_pub_seq, 0u);
    __builtin_memset(g_pub, 0, sizeof(g_pub));
    store(g_head, 0u);
    store(g_tail, 0u);
    g_status_logged = false;
}

void test_set_base(uintptr_t base)
{
    store(g_image_base, base);
}

void test_set_table(const row_mods* rows)
{
    store(g_table, rows);
}

void test_set_attached(bool attached)
{
    store(g_attached, static_cast<uint8_t>(attached ? 1 : 0));
}

void test_set_setting(bool on)
{
    store(g_setting, static_cast<uint8_t>(on ? 1 : 0));
}

bool test_history(uint32_t member, history* out)
{
    if (member >= MEMBERS) {
        return false;
    }
    *out = g_hist[member];
    return true;
}

bool test_set_history(uint32_t member, const history& h)
{
    if (member >= MEMBERS) {
        return false;
    }
    g_hist[member] = h;
    g_await = static_cast<uint8_t>(g_await & ~(1u << member));
    return true;
}

}
