// See moments.h.
#include "online/moments.h"

#include "runtime/log.h"

namespace ilc::online {
namespace {

struct noted {
    moment what;
    uint32_t location;
    uint32_t world;
    uint32_t bytes;
    uint64_t at;
};

// One writer and one reader. When the reader is a whole ring behind, the newest are left out.
constexpr uint32_t KEPT = 16;
noted g_noted[KEPT];
volatile uint32_t g_written = 0;
volatile uint32_t g_read = 0;

constexpr const char* WORDS[] = {"the host leaves", "the host stands there", "world sent", "world came", "start here", "stands here", "waits here for the host", "goes on here"};
static_assert(sizeof(WORDS) / sizeof(WORDS[0]) == MOMENTS);

}

void note_moment(moment what, uint32_t location, uint32_t world, uint32_t bytes, uint64_t now)
{
    const uint32_t n = g_written;
    if (n - __atomic_load_n(&g_read, __ATOMIC_ACQUIRE) < KEPT) {
        g_noted[n % KEPT] = {what, location, world, bytes, now};
        __atomic_store_n(&g_written, n + 1, __ATOMIC_RELEASE);
    }
}

void log_moments()
{
    const uint32_t end = __atomic_load_n(&g_written, __ATOMIC_ACQUIRE);
    for (uint32_t n = g_read; n != end; ++n) {
        const noted& m = g_noted[n % KEPT];
        log::line l;
        l.s("online: ms ").u(m.at).s(", area ").u(m.location).s(", world ").u(m.world).s(": ").s(WORDS[m.what]);
        if (m.bytes != 0) {
            l.s(", bytes ").u(m.bytes);
        }
        log::post(log::INFO, l);
        __atomic_store_n(&g_read, n + 1, __ATOMIC_RELEASE);
    }
}

}
