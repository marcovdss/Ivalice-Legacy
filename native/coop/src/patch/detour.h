// Fail-open detour template. record_slot<T>: one co-op-thread writer, a seqlock whose sequence only grows; readers
// copy, wait out a publish in progress and discard torn copies. fail_open re-checks subsystem_live and the record's
// epoch, else RUN_ORIGINAL. An epoch match is not a valid world: Bodies touching world objects must check GATE_WORLD.
// Isolation, TW-01 and the camera rows are documented exceptions. Mid-function Bodies never call game functions;
// call-row Bodies may.
// The stub does not save YMM upper halves, so mid-function Bodies must not call UCRT string functions (AVX), and records
// read there must stay small enough that the fixed-size memcpy is inlined.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <type_traits>

#include "patch/patch_engine.h"

namespace ilc::patch {

struct record_head {
    uint32_t epoch;       // must equal the dispatcher's sample
    uint32_t flags;       // subsystem-defined
    uint64_t generation;
};

enum read_result : uint32_t { READ_OK = 0, READ_NONE = 1, READ_TORN = 2 };  // NONE: never published, or withdrawn

constexpr uint32_t RECORD_RETRIES = 64;   // one pause each: about a microsecond, past any 640-byte publish
constexpr uint32_t VIEW_RETRIES = 256;    // for records of several KiB

template <typename Copy>
[[gnu::always_inline]] inline read_result read_seqlock_once(const volatile uint32_t& seq, const volatile uint32_t& valid,
                                                            Copy copy)
{
    const uint32_t first = __atomic_load_n(&seq, __ATOMIC_ACQUIRE);
    if ((first & 1u) != 0) [[unlikely]] {
        return READ_TORN;
    }
    const uint32_t ok = valid;
    copy();
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    if (__atomic_load_n(&seq, __ATOMIC_RELAXED) != first) [[unlikely]] {
        return READ_TORN;
    }
    return ok == 1 ? READ_OK : READ_NONE;
}

// Waits out a publish in progress, at most `retries` pauses. An undisturbed read is one pass.
template <typename Copy>
[[gnu::always_inline]] inline read_result read_seqlock(const volatile uint32_t& seq, const volatile uint32_t& valid,
                                                       uint32_t retries, Copy copy)
{
    read_result r = read_seqlock_once(seq, valid, copy);
    while (r == READ_TORN && retries != 0) [[unlikely]] {
        --retries;
        __builtin_ia32_pause();
        r = read_seqlock_once(seq, valid, copy);
    }
    return r;
}

template <typename T>
struct record_slot {
    static_assert(std::is_trivially_copyable_v<T>, "records are copied as bytes");
    static_assert(sizeof(T) <= 640, "records are copied onto a game thread's stack");

    // Grows by 2 per write and is never reset, so a reader preempted across any number of writes sees a change.
    // `valid` is written inside the same seqlock: 0 = never published or withdrawn.
    volatile uint32_t seq;
    volatile uint32_t valid;
    T value;

    // Single writer: the co-op thread.
    void publish(const T& next)
    {
        const uint32_t odd = begin_write();
        __builtin_memcpy(const_cast<T*>(&value), &next, sizeof(T));
        valid = 1;
        end_write(odd);
    }

    // Readers fall back to stock.
    void withdraw()
    {
        const uint32_t odd = begin_write();
        valid = 0;
        end_write(odd);
    }

    // Any thread, bounded. READ_TORN only when the writer stopped mid-publish for all of RECORD_RETRIES.
    read_result try_read(T& out) const
    {
        return read_seqlock(seq, valid, RECORD_RETRIES,
                            [&] { __builtin_memcpy(&out, const_cast<const T*>(&value), sizeof(T)); });
    }

    bool read(T& out) const { return try_read(out) == READ_OK; }

private:
    uint32_t begin_write()
    {
        const uint32_t odd = (seq + 1u) | 1u;  // seq + 1; odd even if it was not
        __atomic_store_n(&seq, odd, __ATOMIC_RELAXED);
        __atomic_thread_fence(__ATOMIC_RELEASE);
        return odd;
    }

    void end_write(uint32_t odd)
    {
        __atomic_store_n(&seq, odd + 1u, __ATOMIC_RELEASE);
    }
};

template <typename Record, record_slot<Record>& Slot, int32_t (*Body)(ctx*, const Record&)>
int32_t fail_open(ctx* c, uint32_t epoch)
{
    static_assert(offsetof(Record, head) == 0, "a record starts with its record_head");
    const uint32_t row = static_cast<uint32_t>(c->index);  // dispatch has checked it
    if (row >= SITE_COUNT || !subsystem_live(SITES[row].subsystem)) {
        note_declined(row);
        return RUN_ORIGINAL;
    }
    Record copy;
    if (!Slot.read(copy) || copy.head.epoch != epoch || copy.head.epoch == 0) {
        note_declined(row);
        return RUN_ORIGINAL;
    }
    return Body(c, copy);
}

}
