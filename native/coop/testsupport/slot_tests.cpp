// Host tests only: seqlock readers against a writer that is mid-publish, and what one uncontended read costs.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <string.h>

#include "hud/battle_log.h"
#include "hud/battle_log_internal.h"
#include "hud/target_info.h"
#include "hud/target_info_internal.h"
#include "patch/detour.h"
#include "session/session.h"

using namespace ilc;

namespace {

struct small_record {
    patch::record_head head;
    uint64_t word;
};
struct wide_record {
    patch::record_head head;
    uint8_t body[624];
};
static_assert(sizeof(wide_record) == 640, "the largest record a slot takes");

patch::record_slot<small_record> g_small;
patch::record_slot<wide_record> g_wide;
session::session_record g_session_out;
small_record g_small_out;
wide_record g_wide_out;
hud::battle_log::view g_log_out;
hud::target_info::view g_target_out;
volatile uint32_t g_liveness_unused;   // the liveness record has no valid word

enum kind : uint32_t { KIND_SMALL = 0, KIND_WIDE = 1, KIND_SESSION = 2, KIND_LOG = 3, KIND_TARGET = 4, KIND_LIVENESS = 5 };

volatile uint32_t* seq_of(uint32_t k)
{
    switch (k) {
    case KIND_SMALL: return &g_small.seq;
    case KIND_WIDE: return &g_wide.seq;
    case KIND_SESSION: return &session::slot().seq;
    case KIND_LOG: return &hud::battle_log::detail::g_slot.seq;
    case KIND_TARGET: return &hud::target_info::detail_ti::g_view.seq;
    case KIND_LIVENESS: return const_cast<volatile uint32_t*>(&patch::liveness_record()->seq);
    default: return nullptr;
    }
}

volatile uint32_t* valid_of(uint32_t k)
{
    switch (k) {
    case KIND_SMALL: return &g_small.valid;
    case KIND_WIDE: return &g_wide.valid;
    case KIND_SESSION: return &session::slot().valid;
    case KIND_LOG: return &hud::battle_log::detail::g_slot.valid;
    case KIND_TARGET: return &hud::target_info::detail_ti::g_view.valid;
    case KIND_LIVENESS: return &g_liveness_unused;
    default: return nullptr;
    }
}

bool read_one(uint32_t k)
{
    switch (k) {
    case KIND_SMALL: return g_small.read(g_small_out);
    case KIND_WIDE: return g_wide.read(g_wide_out);
    case KIND_SESSION: return session::read(&g_session_out);
    case KIND_LOG: return hud::battle_log::latest(g_log_out);
    case KIND_TARGET: return hud::target_info::latest(g_target_out);
    case KIND_LIVENESS: return patch::sample_liveness().coherent;
    default: return false;
    }
}

struct finisher {
    volatile uint32_t* seq;
    volatile uint32_t round;     // the reader is about to read
    volatile uint32_t done;      // the write of that round is finished
    volatile uint32_t stop;
    uint32_t spins;
};
finisher g_finisher;

DWORD WINAPI finish_writes(void*)
{
    finisher& f = g_finisher;
    uint32_t seen = 0;
    while (__atomic_load_n(&f.stop, __ATOMIC_ACQUIRE) == 0) {
        const uint32_t r = __atomic_load_n(&f.round, __ATOMIC_ACQUIRE);
        if (r == seen) {
            continue;
        }
        seen = r;
        for (uint32_t k = 0; k < f.spins; ++k) {
            __builtin_ia32_pause();
        }
        __atomic_store_n(f.seq, *f.seq + 1u, __ATOMIC_RELEASE);
        __atomic_store_n(&f.done, r, __ATOMIC_RELEASE);
    }
    return 0;
}

}

extern "C" {

// Each round starts a read while the slot's write is open; another thread closes it `spins` pauses later.
// Returns the reads that failed, or -1.
int32_t ILCT_SlotMidPublish(uint32_t k, uint32_t rounds, uint32_t spins)
{
    volatile uint32_t* seq = seq_of(k);
    if (seq == nullptr) {
        return -1;
    }
    *valid_of(k) = 1;
    finisher& f = g_finisher;
    memset(&f, 0, sizeof(f));
    f.seq = seq;
    f.spins = spins;
    HANDLE t = CreateThread(nullptr, 0, finish_writes, nullptr, 0, nullptr);
    if (t == nullptr) {
        return -1;
    }
    int32_t failed = 0;
    for (uint32_t r = 1; r <= rounds; ++r) {
        __atomic_store_n(seq, (*seq + 1u) | 1u, __ATOMIC_RELEASE);
        __atomic_store_n(&f.round, r, __ATOMIC_RELEASE);
        failed += read_one(k) ? 0 : 1;
        while (__atomic_load_n(&f.done, __ATOMIC_ACQUIRE) != r) {
            __builtin_ia32_pause();
        }
    }
    __atomic_store_n(&f.stop, 1u, __ATOMIC_RELEASE);
    WaitForSingleObject(t, INFINITE);
    CloseHandle(t);
    *valid_of(k) = 0;
    return failed;
}

// Opens (1) or closes (0) a write on the slot, as a writer stopped in the middle would leave it.
void ILCT_SlotHold(uint32_t k, int32_t open)
{
    volatile uint32_t* seq = seq_of(k);
    if (((*seq & 1u) != 0) != (open != 0)) {
        __atomic_store_n(seq, *seq + 1u, __ATOMIC_RELEASE);
    }
}

// The slot's write stays open: one read's result, and its cost in ns (what a stopped writer can cost a reader).
int32_t ILCT_SlotStuckWriter(uint32_t k, uint64_t* ns)
{
    volatile uint32_t* seq = seq_of(k);
    LARGE_INTEGER f, a, b;
    QueryPerformanceFrequency(&f);
    *valid_of(k) = 1;
    *seq = (*seq + 1u) | 1u;
    QueryPerformanceCounter(&a);
    int32_t got = 0;
    for (uint32_t n = 0; n < 100; ++n) {
        got += read_one(k) ? 1 : 0;
    }
    QueryPerformanceCounter(&b);
    *seq = *seq + 1u;
    *valid_of(k) = 0;
    *ns = static_cast<uint64_t>(b.QuadPart - a.QuadPart) * 1000000000ull / static_cast<uint64_t>(f.QuadPart) / 100u;
    return got;
}

// Uncontended reads in batches: out[b] = picoseconds a read in batch b.
void ILCT_SlotReadBench(uint32_t k, uint32_t batches, uint32_t reads, uint64_t* out)
{
    LARGE_INTEGER f, a, b;
    QueryPerformanceFrequency(&f);
    *valid_of(k) = 1;
    for (uint32_t n = 0; n < batches; ++n) {
        QueryPerformanceCounter(&a);
        for (uint32_t r = 0; r < reads; ++r) {
            read_one(k);
        }
        QueryPerformanceCounter(&b);
        out[n] = static_cast<uint64_t>(b.QuadPart - a.QuadPart) * 1000000000000ull / static_cast<uint64_t>(f.QuadPart) /
                 reads;
    }
    *valid_of(k) = 0;
}

}
