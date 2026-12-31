// See marks.h.
#include "online/marks.h"

#include "online/mirror.h"
#include "overlay/states.h"

namespace ilc::online {
namespace {

namespace states = overlay::states;

static_assert(MARKS_FOES == states::FOES && MARKS_WORDS == states::WORDS && MARKS_PROCS == states::PROCS);

uint32_t g_push = 0;       // the last one told
bool g_empty = true;       // it held nothing
uint32_t g_shown = 0;

}

bool marks_tell(uint64_t now, marks_record* out)
{
    states::record here;
    *out = {};
    const bool some = states::read(here) && here.foe_count + here.word_count + here.proc_count != 0;
    if (!some) {
        const bool gone = !g_empty;
        g_empty = true;
        return gone;
    }
    if (!g_empty && here.head.generation == g_push) {
        return false;
    }
    g_push = here.head.generation;
    g_empty = false;
    out->foes = here.foe_count;
    out->words = here.word_count;
    out->procs = here.proc_count;
    for (uint32_t i = 0; i < here.foe_count; ++i) {
        const states::foe& f = here.foes[i];
        out->foe[i] = {f.handle, f.flags, f.broken_s, f.dent_pct, f.tired, f.spotter_seat, f.crown_element, f.chain, f.chain_s};
    }
    for (uint32_t i = 0; i < here.word_count; ++i) {
        out->word[i] = {here.words[i].member, here.words[i].kind, here.words[i].value};
    }
    for (uint32_t i = 0; i < here.proc_count; ++i) {
        const states::proc& p = here.procs[i];
        const uint64_t age = now > p.at_ms ? now - p.at_ms : 0;
        out->proc[i] = {p.handle, p.tag, static_cast<uint16_t>(age < 0xFFFF ? age : 0xFFFF)};   // NOTADDR
    }
    return true;
}

void marks_again()
{
    g_empty = true;
}

void marks_show(const scene& s, uint64_t now)
{
    if (s.marks_told == g_shown) {
        return;
    }
    g_shown = s.marks_told;
    states::record r = {};
    r.head.generation = s.marks_told;
    r.built_ms = r.pushed_ms = now;
    for (uint32_t i = 0; i < s.marks.foes; ++i) {
        const mark_foe& f = s.marks.foe[i];
        uint32_t ours = 0;
        if (mirror_actor(f.number, &ours) != 0) {
            r.foes[r.foe_count++] = {ours, f.flags, f.broken_s, f.dent, f.tired, f.spotter, f.crown, f.chain, f.chain_s};
        }
    }
    for (uint32_t i = 0; i < MARKS_WORDS; ++i) {
        const bool told = i < s.marks.words;
        r.words[i] = {told ? s.marks.word[i].member : NO_MEMBER, told ? s.marks.word[i].kind : uint8_t{0}, told ? s.marks.word[i].value : uint8_t{0}};
    }
    r.word_count = s.marks.words;
    for (uint32_t i = 0; i < s.marks.procs; ++i) {
        const mark_proc& p = s.marks.proc[i];
        uint32_t ours = 0;
        if (mirror_actor(p.number, &ours) != 0) {
            r.procs[r.proc_count++] = {ours, p.tag, {}, now > p.age ? now - p.age : 1};
        }
    }
    states::told(r);
}

void marks_skip(const scene& s)
{
    g_shown = s.marks_told;
}

}
