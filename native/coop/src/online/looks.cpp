// See looks.h.
#include "online/looks.h"

#include <string.h>

#include "online/mirror.h"
#include "online/visit.h"

namespace ilc::online {
namespace {

static_assert(LOOK_WORDS == 2 * LOOKS * sizeof(look_record) / sizeof(uint32_t));

volatile uint32_t* words() { return const_cast<volatile uint32_t*>(visit_words()); }

look_record* table(uint32_t which)
{
    return reinterpret_cast<look_record*>(const_cast<uint32_t*>(&words()[WORD_LOOKS])) + which * LOOKS;
}

void say(uint32_t word, uint32_t value)
{
    if (words()[word] != value) {
        __atomic_store_n(&words()[word], value, __ATOMIC_RELEASE);
    }
}

}

void looks_want(bool want)
{
    if (!want) {
        say(WORD_LOOKS_HERE, 0);
    }
    say(WORD_LOOKS_WANTED, want ? 1 : 0);
}

uint32_t looks_here(look_record* out)
{
    const uint32_t count = __atomic_load_n(&words()[WORD_LOOKS_HERE], __ATOMIC_ACQUIRE);
    if (count == 0 || count > LOOKS) {
        return 0;
    }
    memcpy(static_cast<void*>(out), table(0), count * sizeof(*out));
    return count;
}

void looks_show(const scene& s)
{
    look_record* const to = table(1);
    uint32_t count = 0;
    for (const scene_unit& u : s.units) {
        uint32_t ours = 0;
        if (u.taken && u.looks && mirror_actor(u.who.number, &ours) != 0) {
            look_record l = u.look;
            l.number = ours;
            if (memcmp(&to[count], &l, sizeof(l)) != 0) {
                memcpy(static_cast<void*>(&to[count]), &l, sizeof(l));
            }
            ++count;
        }
    }
    say(WORD_LOOKS_TOLD, count);
}

void looks_skip() { say(WORD_LOOKS_TOLD, 0); }

}
