// See rules.h.
#include "online/rules.h"

#include <string.h>

#include "online/visit.h"

namespace ilc::online {
namespace {

static_assert(RULE_WORDS == 2 * RULES && sizeof(rules_record) == RULES * sizeof(uint32_t));

volatile uint32_t* words() { return const_cast<volatile uint32_t*>(visit_words()); }

void say(uint32_t word, uint32_t value)
{
    if (words()[word] != value) {
        __atomic_store_n(&words()[word], value, __ATOMIC_RELEASE);
    }
}

}

void rules_want(bool want)
{
    if (!want) {
        say(WORD_RULES_HERE, 0);
    }
    say(WORD_RULES_WANTED, want ? 1 : 0);
}

bool rules_here(rules_record* out)
{
    if (__atomic_load_n(&words()[WORD_RULES_HERE], __ATOMIC_ACQUIRE) == 0) {
        return false;
    }
    for (uint32_t i = 0; i < RULES; ++i) {
        out->value[i] = words()[WORD_RULES + i];
    }
    return true;
}

void rules_show(const scene& s)
{
    if (!s.rules_told) {
        return;
    }
    for (uint32_t i = 0; i < RULES; ++i) {
        say(WORD_RULES + RULES + i, s.rules.value[i]);
    }
    say(WORD_RULES_TOLD, 1);
}

void rules_skip() { say(WORD_RULES_TOLD, 0); }

bool rule_on(uint32_t slot, bool own)
{
    if (slot == 0 || slot > RULES || !visit_away() || __atomic_load_n(&words()[WORD_RULES_TOLD], __ATOMIC_ACQUIRE) == 0) {
        return own;
    }
    const uint32_t v = words()[WORD_RULES + RULES + slot - 1];
    return v == NO_RULE ? own : v != RULE_ZERO;
}

}
