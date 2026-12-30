// Patch layer around MinHook. Preflight pins base 0x120000, timestamp 0x5DCA7FD7, SizeOfImage 0x2F76000 and every row's
// bytes. Install is all or nothing after a quiescence probe; rollback keeps MinHook buffers mapped because a thread may
// still return into one. DRY mode keeps every non-CORE gate closed. A closed gate is four instructions that touch no
// register or flag. Call rows retarget their rel32 through call_island.h. Not reentrant; never call on a game thread.
#pragma once

#include <stdint.h>

#include "patch/site_table.h"

namespace ilc::patch {

enum result : int32_t {
    OK = 0,
    // preflight
    BAD_BASE = 1,           // module base is not 0x120000
    HEADERS_UNREADABLE = 2,
    BAD_PE = 3,
    BAD_TIMESTAMP = 4,
    BAD_SIZE = 5,
    SITE_UNREADABLE = 6,    // PATCH: executable
    SITE_MISMATCH = 7,
    SITE_INTERIOR = 8,
    SITE_OVERLAP = 9,
    // install
    ALREADY_INSTALLED = 20,
    INSTALL_RETIRED = 21,   // no hot reinstall
    MH_INIT_FAILED = 22,
    CREATE_FAILED = 23,     // detail = MH_STATUS
    QUEUE_FAILED = 24,
    APPLY_FAILED = 25,      // detail = MH_STATUS
    VERIFY_FAILED = 26,     // site lacks MinHook's jump to our stub after enabling
    ROLLBACK_FAILED = 27,   // critical
    NOTHING_TO_PATCH = 28,
    QUIESCE_BUSY = 29,      // site = that row; nothing written
    QUIESCE_FAILED = 30,    // snapshot failed or more than QUIESCE_MAX_THREADS threads
    SITE_CHANGED = 31,      // PATCH/REQUIRE bytes or a GATE decision changed before
                            // the enable (site = row); nothing enabled
    ISLAND_FAILED = 32,     // site = row, detail = island::result; nothing
                            // enabled
    ISLAND_COMMIT_FAILED = 33,  // detail = island::result; rolled back
};

constexpr uint32_t QUIESCE_ATTEMPTS = 8;      // the first plus 7 retries
constexpr uint32_t QUIESCE_DELAY_MS = 2;      // install() never runs on a game thread
constexpr uint32_t QUIESCE_MAX_THREADS = 1024;

enum mode : uint32_t {
    MODE_DRY = 0,   // hooks installed; only CORE rows (tick, background) run
    MODE_LIVE = 1,
};
constexpr uint32_t FAULT_CORE = 0x40000000u;  // NOTADDR: CORE rows have no subsystem bit
constexpr uint32_t FAULT_ALL = 0xFFFFFFFFu;   // NOTADDR

enum state : uint32_t {
    STATE_IDLE = 0,
    STATE_INSTALLED = 1,
    STATE_RETIRED = 2,      // buffers kept, stubs point at the restored sites
};

struct report {
    int32_t result;
    int32_t site;           // or -1
    int32_t detail;         // MH_STATUS, or preflight result for ROLLBACK/VERIFY
    uint32_t state;
    uint32_t patch_rows;
    uint32_t hooked;        // 0 unless OK
    uint32_t gated_off;     // their GATE row did not match
    uint32_t info_mismatch;
    uint32_t mh_calls;      // 0 = MinHook untouched
    uint32_t rolled_back;
    uint32_t retained;
    uint32_t quiesce_retries;  // 0 = the first probe was clean
    uint32_t threads_probed;   // last probe
    uint32_t threads_busy;     // last probe
    uint32_t threads_vanished; // last probe; a thread that cannot be opened or suspended counts as busy
    uint32_t reserved;
};
static_assert(sizeof(report) == 64, "report layout (host tests read it)");

// Offsets are fixed: the stub's assembly writes them.
struct ctx {
    uint64_t xmm[6][2];     // 0x00 XMM0..XMM5
    uint64_t resume;        // 0x60 with RESUME: continue here instead of the original
    uint64_t reserved;      // 0x68 call rows: exit mode chosen by the dispatcher (stub-internal)
    uint64_t rax, rcx, rdx, rbx, rsp, rbp, rsi, rdi;  // 0x70 (rsp = value at the site; changes are ignored)
    uint64_t r8, r9, r10, r11, r12, r13, r14, r15;    // 0xB0
    uint64_t rflags;        // 0xF0
    uint64_t index;         // 0xF8 site row; overwritten by the continuation on the way out
};
static_assert(sizeof(ctx) == 0x100 && __builtin_offsetof(ctx, rax) == 0x70 && __builtin_offsetof(ctx, r8) == 0xB0 &&
              __builtin_offsetof(ctx, rflags) == 0xF0 && __builtin_offsetof(ctx, index) == 0xF8, "stub layout");

// RESUME on a call row skips the callee as if it returned. CALL_AROUND needs set_after (call rows only).
enum handler_result : int32_t { RUN_ORIGINAL = 0, RESUME = 1, CALL_AROUND = 2 };
using handler_fn = int32_t (*)(ctx* c, uint32_t epoch);
// ctx holds the callee's return registers; may edit them and set ctx->resume (0 = return address).
using after_fn = void (*)(ctx* c, uint32_t epoch);

// `armed` is written under the layer lock; epoch and heartbeat_ms by the co-op tick in a seqlock (odd seq = writing).
// Game-thread readers wait out a write for a bounded number of pauses; a sample still torn counts as stale and runs stock.
struct liveness {
    volatile uint32_t armed;         // exactly 1 = armed
    volatile uint32_t epoch;         // 0 = no world yet = stock
    volatile uint64_t heartbeat_ms;  // module clock
    volatile uint32_t seq;           // over epoch + heartbeat_ms, even = stable
    uint32_t reserved;
};
static_assert(__builtin_offsetof(liveness, epoch) == 4 && __builtin_offsetof(liveness, heartbeat_ms) == 8 &&
              __builtin_offsetof(liveness, seq) == 16, "liveness layout (host tests write it)");
constexpr uint64_t LIVENESS_STALE_MS = 2000;

struct liveness_view {
    uint32_t armed;
    uint32_t epoch;
    uint64_t heartbeat_ms;
    uint64_t now_ms;
    bool coherent;
    bool fresh;     // coherent, armed == 1, epoch != 0 and now - heartbeat <= LIVENESS_STALE_MS
};

struct site_stats {
    volatile uint64_t entered;  // gate was open
    volatile uint64_t stock;    // a check failed
    volatile uint64_t handled;
    volatile uint64_t declined; // handler chose stock
};

int32_t preflight(uintptr_t base, report* out);
int32_t install(uintptr_t base, report* out);
uint32_t current_state();

// Each call recomputes the gates.
void apply_subsystems(uint32_t mask);              // at the safe point
bool set_site_armed(uint32_t row, bool armed);     // false for a non-PATCH row
bool set_handler(uint32_t row, handler_fn handler);
bool set_after(uint32_t row, after_fn after);      // false unless a call row
// CORE call rows only: runs when every check passes but the sample is stale. Its return value is ignored.
bool set_stale_handler(uint32_t row, handler_fn stale);
// CORE MinHook rows only: the handler runs without a world epoch or heartbeat. It must use nothing but its ctx.
bool set_beatless(uint32_t row, bool on);
// CORE rows only: while armed the handler runs whatever happens to co-op (stopped, faulted, no heartbeat), until the hooks go.
bool set_pinned(uint32_t row, bool on);
// Gate open, handler set, not faulted; the heartbeat is not looked at. Lock-free.
bool row_open(uint32_t row);
bool is_call_row(uint32_t row);
void set_armed(bool armed);
void heartbeat(uint32_t epoch);                    // co-op tick, single writer
void set_mode(uint32_t mode);                      // others ignored
uint32_t current_mode();
// Try-lock only; false = busy or bad mode.
bool try_set_mode(uint32_t mode);
// Stale or torn liveness fallbacks across every row. Any thread.
uint64_t stale_fallbacks();
// Never block. fault_subsystem() latches with one atomic OR; the dispatcher honours it at once, the gates next recompute.
bool try_apply_subsystems(uint32_t mask);
void fault_subsystem(uint32_t bits);
uint32_t faulted_mask();
uint32_t subsystems_mask();
// LIVE, armed == 1, the bit armed (CORE: always) and not faulted. Lock-free.
bool subsystem_live(uint32_t subsystem);
// Bounded: at most RECORD_RETRIES pauses.
liveness_view sample_liveness();
uint64_t now_ms();
void note_declined(uint32_t row);                  // counted per row

// Introspection for host tests (and later the Status page).
void* stub_address(uint32_t row);
void* trampoline(uint32_t row);    // nullptr unless hooked; retired: the site itself
uint8_t gate(uint32_t row);
const liveness* liveness_record();
const site_stats* stats(uint32_t row);

// Host tests only (no export reaches these in the shipped DLL).
enum test_stage : uint32_t {
    TEST_NONE = 0,
    TEST_FAIL_CREATE = 1,
    TEST_FAIL_APPLY = 2,
    TEST_FAIL_VERIFY = 3,
    TEST_FAIL_DISABLE = 4,          // `row` fails verify and the rollback never queues its disable, so its jump stays
    TEST_CHANGE_BEFORE_APPLY = 5,   // runs the quiesce hook before the last look, so a test can write a row in between
};
void test_inject(uint32_t stage, uint32_t row);   // APPLY: row ignored
// Runs between quiescence probes and after the clean one, before MinHook. nullptr in the shipped DLL.
enum quiesce_phase : uint32_t { QUIESCE_PHASE_BUSY = 0, QUIESCE_PHASE_CLEAN = 1, QUIESCE_PHASE_BEFORE_APPLY = 2 };
using quiesce_hook_fn = void (*)(uint32_t phase, uint32_t attempt);
void test_set_quiesce_hook(quiesce_hook_fn hook);
void test_seq_poke(uint32_t seq);                  // torn-sample tests
void test_hold_lock(bool hold);
void* test_original(uint32_t row);                 // as MH_CreateHook returned it
int32_t test_release_all();                        // back to IDLE
void* test_clock_slot();
volatile uint8_t* test_gate_array();
void* const* test_trampoline_array();

}
