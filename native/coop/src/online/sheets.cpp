// See sheets.h.
#include "online/sheets.h"

#include <string.h>

#include "online/friends.h"
#include "online/member.h"
#include "online/save_facts.h"
#include "online/units_here.h"
#include "online/watch.h"
#include "runtime/probe.h"
#include "session/game_facts.h"
#include "skills/skills_facts.h"

namespace ilc::online {
namespace {

namespace gf = session::facts;
using skills::facts::ACTION_LAST;
using save_facts::SHEET_BYTES;
using save_facts::SHEET_IN_USE;
using save_facts::SHEETS;

static_assert(sizeof(sheet) == SHEET_BYTES && SHEETS_EACH == save_facts::SHEETS_A_MEMBER);

constexpr uintptr_t SET_SHEET = 0x3282D0;      // VA
constexpr uintptr_t TARGETS_PTR = 0x2EBF0D8;   // VA: the table of conditions, u32 count at +4
constexpr uint32_t TABLE_COUNT = 4;
constexpr uint16_t FIRST_TARGET = 0x6000;      // NOTADDR: a content id
constexpr uint16_t NOTHING = 0xFFFF;

struct waiting {
    bool open;
    uint8_t seat;
    sheet_record is;
};

struct followed {
    bool known;
    uint32_t told;          // the last word of the host that was done
    sheet_record is;
};

waiting g_wishes[GEAR_MEMBERS];
bool g_any_wish = false;
followed g_here[GEAR_MEMBERS];
uint64_t g_next = 0;

// The game looks both up without a limit.
bool fits(session::game_reader& r, const sheet& s)
{
    uintptr_t table = 0;
    uint32_t count = 0;
    if (!r.ptr(r.global(TARGETS_PTR), &table) || table == 0 || !r.u32(table + TABLE_COUNT, &count)) {
        return false;
    }
    for (const uint16_t (&row)[2] : s.rows) {
        if ((row[0] != NOTHING && (row[0] < FIRST_TARGET || row[0] - uint32_t{FIRST_TARGET} >= count)) || (row[1] != NOTHING && row[1] > ACTION_LAST)) {
            return false;
        }
    }
    return true;
}

// How many rows there are comes from the licences, so it stays as it is here.
bool use(session::game_reader& r, set_sheet_fn set, const sheet_record& here, const sheet_record& wanted)
{
    uintptr_t battle = 0;
    if (!fits(r, wanted.is) || !r.ptr(r.global(gf::BATTLE_STATE_PTR), &battle) || battle == 0) {
        return false;
    }
    const int32_t page = wanted.page;
    sheet made = wanted.is;
    made.slots = here.is.slots;
    store_game(reinterpret_cast<void*>(battle + SHEET_IN_USE + 4 * uintptr_t{wanted.member}), &page, sizeof(page));
    set(static_cast<uint8_t>(wanted.member), &made);
    return true;
}

}

set_sheet_fn set_sheet_at(uintptr_t image)
{
    return reinterpret_cast<set_sheet_fn>(SET_SHEET + image - gf::IMAGE_VA);
}

bool sheet_here(session::game_reader& r, uint16_t member, sheet_record* out)
{
    uintptr_t battle = 0;
    uint32_t page = 0;
    memset(static_cast<void*>(out), 0, sizeof(*out));
    if (member_record_at(r, member) == 0 || !r.ptr(r.global(gf::BATTLE_STATE_PTR), &battle) ||
        !r.u32(battle + SHEET_IN_USE + 4 * uintptr_t{member}, &page) || page >= SHEETS_EACH ||
        !r.read(battle + SHEETS + (uintptr_t{member} * SHEETS_EACH + page) * SHEET_BYTES, &out->is, sizeof(out->is))) {
        return false;
    }
    out->member = member;
    out->page = static_cast<uint8_t>(page);
    return out->is.slots <= SHEET_ROWS;
}

bool same_sheet(const sheet_record& a, const sheet_record& b)
{
    return a.page == b.page && a.is.on == b.is.on && memcmp(a.is.rows, b.is.rows, sizeof(a.is.rows)) == 0;
}

void sheets_clear()
{
    memset(static_cast<void*>(g_wishes), 0, sizeof(g_wishes));
    g_any_wish = false;
    sheets_skip();
}

void sheets_skip()
{
    memset(static_cast<void*>(g_here), 0, sizeof(g_here));
    g_next = 0;
}

void sheet_wished(uint8_t seat, const sheet_record& wish)
{
    g_wishes[wish.member] = {true, seat, wish};
    g_any_wish = true;
}

void sheets_grant(session::game_reader& r, set_sheet_fn set)
{
    for (uint16_t m = 0; g_any_wish && m < GEAR_MEMBERS; ++m) {
        waiting& w = g_wishes[m];
        sheet_record here;
        if (!w.open) {
            continue;
        }
        w.open = false;
        if (!sheet_here(r, m, &here) || !use(r, set, here, w.is)) {
            refuse_wish(w.seat);
        }
        watch_sheet_again(m);
    }
    g_any_wish = false;
}

void sheets_follow(session::game_reader& r, const scene& s, set_sheet_fn set, uint64_t now, tell_sheet_fn tell, void* self)
{
    uint16_t roster[PARTY_LAYOUT];
    if (now < g_next || s.still != STILL_NO || !roster_here(r, roster)) {
        return;
    }
    g_next = now + SHEETS_LOOK_MS;
    for (const uint16_t member : roster) {
        sheet_record here;
        if (member >= GEAR_MEMBERS || !sheet_here(r, member, &here)) {
            continue;
        }
        followed& h = g_here[member];
        const scene_sheet& host = s.sheets[member];
        if (h.known && !same_sheet(h.is, here)) {
            record out = {};
            out.kind = REC_SHEET;
            out.sheet = here;
            tell(self, out);
            h.told = host.told;   // the host answers every wish, so an older word no longer counts
        }
        h.known = true;
        h.is = here;
        if (host.told == h.told) {
            continue;
        }
        h.told = host.told;
        const sheet_record theirs = {member, host.page, host.is};
        if (!same_sheet(theirs, here) && use(r, set, here, theirs)) {
            sheet_here(r, member, &h.is);
        }
    }
}

}
