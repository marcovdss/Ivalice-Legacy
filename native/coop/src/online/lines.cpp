// See lines.h.
#include "online/lines.h"

#include <string.h>
#include <windows.h>

#include "hud/battle_log.h"
#include "hud/battle_log_facts.h"
#include "online/mirror.h"
#include "session/game_facts.h"

namespace ilc::online {
namespace {

namespace bf = hud::battle_log::facts;
namespace gf = session::facts;

constexpr uint32_t KEPT = 32;

#pragma pack(push, 1)
struct arguments {
    uint64_t a;
    uint64_t b;
    int32_t values[LINE_VALUES];
    uint16_t quiet;
    uint16_t reserved;
};
#pragma pack(pop)
static_assert(sizeof(arguments) == bf::ARGS_SIZE);

SRWLOCK g_lock = SRWLOCK_INIT;
posted_line g_lines[KEPT];
uint32_t g_count = 0;
uint32_t g_heard = 0;       // scene::line_count up to which lines were shown

void note(uint32_t id, uint64_t who, const void* args)
{
    if (!line_travels(id)) {
        return;
    }
    arguments v;
    memcpy(&v, args, sizeof(v));
    AcquireSRWLockExclusive(&g_lock);
    if (g_count < KEPT) {
        posted_line& l = g_lines[g_count++];
        l = {static_cast<uint8_t>(id), v.quiet, static_cast<uintptr_t>(who), static_cast<uintptr_t>(v.a), static_cast<uintptr_t>(v.b), {}};
        memcpy(l.values, v.values, sizeof(l.values));
    }
    ReleaseSRWLockExclusive(&g_lock);
}

// 0: nobody. False: somebody this game does not have.
bool battle_record_of(session::game_reader& r, uint32_t number, uintptr_t* out)
{
    *out = 0;
    uint32_t ours = 0;
    const uintptr_t actor = number != 0 ? mirror_actor(number, &ours) : 0;
    return number == 0 || (actor != 0 && r.ptr(actor + gf::ACTOR_BATTLE, out) && *out != 0);
}

}

void lines_listen(bool on)
{
    hud::battle_log::set_line_listener(on ? note : nullptr);
    if (!on) {
        AcquireSRWLockExclusive(&g_lock);
        g_count = 0;
        ReleaseSRWLockExclusive(&g_lock);
    }
}

void lines_take(line_fn each, void* self)
{
    posted_line taken[KEPT];
    AcquireSRWLockExclusive(&g_lock);
    const uint32_t n = g_count;
    memcpy(static_cast<void*>(taken), g_lines, n * sizeof(posted_line));
    g_count = 0;
    ReleaseSRWLockExclusive(&g_lock);
    for (uint32_t i = 0; i < n; ++i) {
        each(self, taken[i]);
    }
}

post_fn post_at(uintptr_t image)
{
    return reinterpret_cast<post_fn>(bf::FN_MESSAGE + (image - gf::IMAGE_VA));
}

void lines_skip(const scene& s)
{
    g_heard = s.line_count;
}

void lines_show(session::game_reader& r, const scene& s, post_fn post)
{
    if (s.line_count - g_heard > LINES_KEPT) {
        g_heard = s.line_count - LINES_KEPT;
    }
    for (; g_heard != s.line_count; ++g_heard) {
        const line_record& l = s.lines[g_heard % LINES_KEPT];
        arguments v = {};
        uintptr_t who = 0;
        uintptr_t a = 0;
        uintptr_t b = 0;
        if (battle_record_of(r, l.who, &who) && battle_record_of(r, l.a, &a) && battle_record_of(r, l.b, &b)) {
            v.a = a;
            v.b = b;
            memcpy(v.values, l.values, sizeof(v.values));
            v.quiet = l.quiet;
            post(who, l.id, &v);
        }
    }
}

}
