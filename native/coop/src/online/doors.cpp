// See doors.h.
#include "online/doors.h"

#include <string.h>

#include "interaction/interaction_facts.h"

namespace ilc::online {
namespace {

using session::game_reader;
namespace xf = interaction::facts;

constexpr uintptr_t IMAGE_VA = 0x120000;       // VA

constexpr uintptr_t SURFACES = 0x209A3E0;      // VA: 80 x {u32 changed bits, u32 their values}: 32 floors, 32 walls, 16 exits
constexpr uintptr_t MODELS = 0x209A6C0;        // VA: u64 parts forced to show, u64 parts forced away
constexpr uintptr_t PARTS_COUNT = 0x2EBB6E0;   // VA: i32
constexpr uintptr_t PARTS = 0x2EBB6F0;         // VA: pointer to the moving parts of the map
constexpr uint32_t PART_BYTES = 0x50;
constexpr uint32_t PART_RATE = 0x38;           // float
constexpr uint32_t PART_FROM = 0x3C;           // float
constexpr uint32_t PART_TO = 0x40;             // float
constexpr uint32_t PART_TIME = 0x44;           // float
constexpr uint32_t PART_FLAGS = 0x4C;          // u32: 1 on, 2 repeats, 4 has ended

// Groups of up to 100 movers. A mover starts a part, lights, an effect and a sound together.
constexpr uintptr_t MOVERS = 0x2B5D080;        // VA: pointer
constexpr uint32_t MOVERS_BYTES = 6;           // u16, of one mover
constexpr uint32_t MOVERS_LAST = 8;            // u16, every number is below it
constexpr uint32_t MOVERS_GROUPS = 12;         // u16, where {s16 groups, then s16 movers and u16 where} stands
constexpr uint32_t GROUP_OF = 100;
constexpr uint32_t MOVER_BYTES_MOST = 64;
constexpr uint32_t MOVER_READY = 1;
constexpr uint32_t MOVER_HOW = 0x12;           // u8, upper half 3: never played. 0 there and in the next byte: starts over by itself
constexpr uint32_t MOVER_NEVER = 3;

constexpr uintptr_t EFFECTS = 0x2091100;       // VA: pointer to the first effect of the map that runs
constexpr uint32_t EFFECT_NUMBER = 4;          // u16
constexpr uint32_t EFFECT_NEXT = 0x348;        // pointer
constexpr uint32_t EFFECT_STAGE = 0x370;       // u8, 3 = over
constexpr uint32_t EFFECT_OVER = 3;
constexpr uint32_t EFFECT_EVENT = 0x378;       // u16, lower four bits: the event a script sent it last
constexpr uint32_t EFFECT_READ = 0x380 - EFFECT_NEXT;
constexpr uint32_t EFFECTS_RUN_MOST = 256;
constexpr uintptr_t EFFECT_BITS = 0x2F8F23C;   // VA: 64 x u8: 1 allowed, 2 allowed far away

constexpr uintptr_t SET_RANGE = 0x467660;      // VA: (i32 part, float, float)
constexpr uintptr_t SET_TIME = 0x467730;       // VA: (i32 part, float)
constexpr uintptr_t SET_REPEAT = 0x4676C0;     // VA: (i32 part, u32)
constexpr uintptr_t SET_RATE = 0x467700;       // VA: (i32 part, float)
constexpr uintptr_t SET_ON = 0x467620;         // VA: (i32 part, u32)
constexpr uintptr_t PLAY_MOVER = 0x3E88C0;     // VA: (u8 registry, i32 mover)
constexpr uintptr_t STOP_MOVER = 0x3E8BF0;     // VA: (i32 mover)
constexpr uintptr_t ALLOW_EFFECT = 0x2700F0;   // VA: (i32 effect, i32)
constexpr uintptr_t ALLOW_FAR = 0x270130;      // VA: (i32 effect, u8)
constexpr uintptr_t EFFECT = 0x473640;         // VA: (i32 effect, i32 on, u32 registry)
constexpr uintptr_t SEND_EFFECT = 0x270150;    // VA: (u16 effect, i32 event)
constexpr uintptr_t SIGN = 0x26B4A0;           // VA: (object, u8 kind)
constexpr uintptr_t NO_SIGN = 0x25D5E0;        // VA: (object, s32 kind)
constexpr uintptr_t PATHS = 0x3278D0;          // VA: ()

constexpr uint32_t SIGNS = xf::E_FLAG_TALK | xf::E_FLAG_OTHER | xf::E_FLAG_AUX | 0x108;   // what a press can start
constexpr uint32_t KINDS = 14;
constexpr uint32_t OBJECT_READ = 0x38;
constexpr uint32_t NO_NUMBER = 0x7F800000;     // NOTADDR: a float with all of these bits

constexpr uint64_t LOOK_MS = 100;
constexpr uint64_t SETTLE_MS = 3000;           // the area's own scripts put their doors in place first
constexpr uint32_t FIXES = 40;                 // the area's own script wants it otherwise again and again
constexpr uint32_t EFFECT_STAYS = 5;           // looks at an effect the host has no more, until it is taken away

struct {
    uint32_t world;
    uint64_t settled_at;
    uint64_t look_at;
    uint32_t seen;                   // the host's last word
    uint32_t fixes;
    uint32_t part_done[DOOR_PARTS];
    uint8_t mover_done[DOOR_MOVERS];
    uint8_t effect_done[DOOR_EFFECTS];
    uint8_t effect_stays[DOOR_EFFECTS];
} g;

door_states g_own;

float number(uint32_t bits)
{
    float f;
    memcpy(&f, &bits, sizeof(f));
    return f;
}

uint32_t at32(const uint8_t* p)
{
    uint32_t v;
    memcpy(&v, p, sizeof(v));
    return v;
}

uint16_t at16(const uint8_t* p)
{
    uint16_t v;
    memcpy(&v, p, sizeof(v));
    return v;
}

void put(uintptr_t at, uint32_t value) { *reinterpret_cast<volatile uint32_t*>(at) = value; }

bool stands_still(const door_part& p) { return (p.flags & DOOR_PART_ON) == 0 || (p.v[DOOR_PART_RATE] << 1) == 0; }

bool read_surfaces(game_reader& r, door_states* out)
{
    if (!r.read(r.global(SURFACES), out->surfaces, DOOR_GROUPS * 8) || !r.read(r.global(MODELS), out->surfaces[DOOR_GROUPS], 16)) {
        return false;
    }
    for (uint32_t i = 0; i < DOOR_GROUPS; ++i) {
        out->surfaces[i][1] &= out->surfaces[i][0];
    }
    return true;
}

void read_parts(game_reader& r, door_states* out)
{
    static uint8_t bytes[DOOR_PARTS * PART_BYTES];
    uintptr_t first = 0;
    uint32_t count = 0;
    if (!r.u32(r.global(PARTS_COUNT), &count) || !r.ptr(r.global(PARTS), &first) || first == 0 || count > DOOR_PARTS || !r.read(first, bytes, count * PART_BYTES)) {
        return;
    }
    out->part_count = static_cast<uint16_t>(count);
    for (uint32_t i = 0; i < count; ++i) {
        const uint8_t* const p = bytes + i * PART_BYTES;
        door_part& d = out->parts[i];
        d.flags = static_cast<uint8_t>(DOOR_PART_TOLD | (at32(p + PART_FLAGS) & (DOOR_PART_ON | DOOR_PART_REPEATS)));
        d.v[DOOR_PART_FROM] = at32(p + PART_FROM);
        d.v[DOOR_PART_TO] = at32(p + PART_TO);
        d.v[DOOR_PART_RATE] = at32(p + PART_RATE);
        d.v[DOOR_PART_TIME] = 0;
        if (stands_still(d)) {
            d.v[DOOR_PART_TIME] = at32(p + PART_TIME);
        } else if ((d.flags & DOOR_PART_REPEATS) == 0) {
            d.flags |= at32(p + PART_FLAGS) & DOOR_PART_ENDED;
        }
    }
}

void read_movers(game_reader& r, door_states* out)
{
    static uint8_t bytes[GROUP_OF * MOVER_BYTES_MOST];
    uintptr_t table = 0;
    uint16_t size = 0;
    uint16_t last = 0;
    uint16_t at = 0;
    uint16_t groups = 0;
    if (!r.ptr(r.global(MOVERS), &table) || table == 0 || !r.u16(table + MOVERS_BYTES, &size) || !r.u16(table + MOVERS_LAST, &last) ||
        !r.u16(table + MOVERS_GROUPS, &at) || !r.u16(table + at, &groups) || size < MOVER_HOW + 2 || size > MOVER_BYTES_MOST) {
        return;
    }
    for (uint32_t k = 0; k < groups && k * GROUP_OF < DOOR_MOVERS; ++k) {
        uint8_t head[4];
        if (!r.read(table + at + 2 + 4 * k, head, sizeof(head))) {
            return;
        }
        const uint32_t count = at16(head);
        if (count > GROUP_OF || !r.read(table + at16(head + 2), bytes, count * size)) {
            continue;
        }
        for (uint32_t i = 0; i < count && k * GROUP_OF + i < last && k * GROUP_OF + i < DOOR_MOVERS; ++i) {
            const uint8_t* const m = bytes + i * size;
            const uint32_t flags = at16(m);
            if ((flags & MOVER_READY) != 0) {
                const bool never = m[MOVER_HOW] >> 4 == MOVER_NEVER;
                const bool again = ((m[MOVER_HOW] | m[MOVER_HOW + 1]) & 0xF0) == 0;
                out->movers[k * GROUP_OF + i] = static_cast<uint8_t>(never ? DOOR_MOVER_NEVER : again ? DOOR_MOVER_AGAIN : DOOR_MOVER_ONCE);
            }
        }
    }
}

void read_effects(game_reader& r, door_states* out)
{
    uint8_t bits[DOOR_EFFECTS];
    uintptr_t at = 0;
    if (!r.read(r.global(EFFECT_BITS), bits, sizeof(bits)) || !r.ptr(r.global(EFFECTS), &at)) {
        return;
    }
    for (uint32_t i = 0; i < DOOR_EFFECTS; ++i) {
        out->effects[i] = static_cast<uint8_t>((bits[i] & 3) << 1);
    }
    for (uint32_t n = 0; at != 0 && n < EFFECTS_RUN_MOST; ++n) {
        uint8_t tail[EFFECT_READ];
        uint16_t number = 0;
        if (!r.u16(at + EFFECT_NUMBER, &number) || !r.read(at + EFFECT_NEXT, tail, sizeof(tail))) {
            return;
        }
        if (number < DOOR_EFFECTS && tail[EFFECT_STAGE - EFFECT_NEXT] != EFFECT_OVER) {
            out->effects[number] = static_cast<uint8_t>((out->effects[number] & 0xF) | DOOR_EFFECT_RUNS | (tail[EFFECT_EVENT - EFFECT_NEXT] & 0xF) << 4);
        }
        memcpy(&at, tail, sizeof(at));
    }
}

uintptr_t object_table(game_reader& r, uint32_t* count)
{
    uintptr_t table = 0;
    return r.ptr(r.global(xf::REGISTRY_BASE) + xf::REG_TABLE, &table) && table != 0 && r.u32(table + xf::TABLE_COUNT, count) && *count <= DOOR_OBJECTS ? table : 0;
}

// Units and chests are told in other ways.
bool sign_of(game_reader& r, uintptr_t object, uint32_t* out)
{
    uint8_t bytes[OBJECT_READ];
    uint16_t name = 0;
    if (object == 0 || !r.read(object, bytes, sizeof(bytes)) || at32(bytes + xf::E_ACTOR) != 0 || at32(bytes + xf::E_ACTOR + 4) != 0 ||
        !r.u16(object + xf::E_NAME_KEY, &name) || name == static_cast<uint16_t>(xf::TREASURE_NAME_KEY)) {
        return false;
    }
    *out = at32(bytes + xf::E_FLAGS) & SIGNS;
    return true;
}

void read_signs(game_reader& r, door_states* out)
{
    static uintptr_t objects[DOOR_OBJECTS];
    uint32_t count = 0;
    const uintptr_t table = object_table(r, &count);
    if (table == 0 || !r.read(table + xf::TABLE_ENTRIES, objects, count * sizeof(objects[0]))) {
        return;
    }
    out->object_count = static_cast<uint16_t>(count);
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t sign = 0;
        if (sign_of(r, objects[i], &sign)) {
            out->signs[i] = DOOR_SIGN_TOLD | sign;
        }
    }
}

struct teller {
    record out;
    tell_doors_fn tell;
    void* self;

    void add(uint32_t id, uint8_t flags, const uint32_t* v, uint32_t words)
    {
        door_entry& e = out.doors.changed[out.doors.count++];
        e = {};
        e.id = static_cast<uint16_t>(id);
        e.flags = flags;
        memcpy(e.v, v, words * sizeof(e.v[0]));
        if (out.doors.count == DOOR_ENTRIES) {
            flush();
        }
    }

    void flush()
    {
        tell(self, out);
        out.doors.count = 0;
        out.doors.fresh = 0;
    }
};

// Whether the host's word has to be brought into this game, here and now.
bool fix_surfaces(game_reader& r, const door_states& told, const door_calls& calls)
{
    bool walks = false;
    bool any = false;
    for (uint32_t i = 0; i < DOOR_GROUPS + 2; ++i) {
        if (memcmp(g_own.surfaces[i], told.surfaces[i], sizeof(told.surfaces[i])) != 0) {
            const uintptr_t at = i < DOOR_GROUPS ? r.global(SURFACES) + 8 * i : r.global(MODELS) + 8 * (i - DOOR_GROUPS);
            put(at + 4, told.surfaces[i][1]);
            put(at, told.surfaces[i][0]);
            walks = walks || i < DOOR_GROUPS;
            any = true;
        }
    }
    if (walks) {
        calls.paths();
    }
    return any;
}

bool fix_signs(game_reader& r, const door_states& told, const door_calls& calls)
{
    uint32_t count = 0;
    const uintptr_t table = object_table(r, &count);
    bool any = false;
    for (uint32_t i = 0; table != 0 && i < count && i < told.object_count; ++i) {
        uintptr_t object = 0;
        uint32_t sign = 0;
        if (((g_own.signs[i] ^ told.signs[i]) & SIGNS) == 0 || (told.signs[i] & g_own.signs[i] & DOOR_SIGN_TOLD) == 0 ||
            !r.ptr(table + xf::TABLE_ENTRIES + 8ull * i, &object) || !sign_of(r, object, &sign)) {
            continue;
        }
        for (uint32_t kind = 0; kind < KINDS; ++kind) {
            const uint32_t bit = 1u << kind;
            if (((sign ^ told.signs[i]) & SIGNS & bit) != 0) {
                if ((told.signs[i] & bit) != 0) {
                    calls.sign(object, kind);
                } else {
                    calls.no_sign(object, static_cast<int32_t>(kind));
                }
            }
        }
        any = true;
    }
    return any;
}

void follow_movers(const door_states& told, const door_calls& calls, bool settles)
{
    for (uint32_t i = 0; i < DOOR_MOVERS; ++i) {
        const uint8_t theirs = told.movers[i];
        const uint8_t own = g_own.movers[i];
        if (theirs == DOOR_NO_MOVER || own == DOOR_NO_MOVER || theirs == g.mover_done[i]) {
            continue;
        }
        g.mover_done[i] = theirs;
        // What played once before this friend came is over: its part stands at the end.
        if (own == DOOR_MOVER_NEVER && (theirs == DOOR_MOVER_AGAIN || (theirs == DOOR_MOVER_ONCE && !settles))) {
            calls.play(0, static_cast<int32_t>(i));
        } else if (theirs == DOOR_MOVER_NEVER && own == DOOR_MOVER_AGAIN) {
            calls.stop(static_cast<int32_t>(i));
        }
    }
}

void follow_effects(const door_states& told, const door_calls& calls, bool settles)
{
    for (uint32_t i = 0; i < DOOR_EFFECTS; ++i) {
        const int32_t effect = static_cast<int32_t>(i);
        const uint8_t theirs = told.effects[i];
        const uint8_t own = g_own.effects[i];
        const bool news = settles || theirs != g.effect_done[i];
        g.effect_done[i] = theirs;
        if (theirs == own) {
            g.effect_stays[i] = 0;
            continue;
        }
        if (((theirs ^ own) & DOOR_EFFECT_ALLOWED) != 0 && news) {
            calls.allow(effect, theirs & DOOR_EFFECT_ALLOWED);
        }
        if (((theirs ^ own) & DOOR_EFFECT_FAR) != 0 && news) {
            calls.allow_far(effect, (theirs & DOOR_EFFECT_FAR) != 0 ? 1 : 0);
        }
        if ((theirs & DOOR_EFFECT_RUNS) == 0) {
            if ((own & DOOR_EFFECT_RUNS) != 0 && ++g.effect_stays[i] >= EFFECT_STAYS) {
                g.effect_stays[i] = 0;
                calls.effect(effect, 0, 0);
            }
            continue;
        }
        g.effect_stays[i] = 0;
        if (!news) {
            continue;
        }
        if ((own & DOOR_EFFECT_RUNS) == 0) {
            calls.effect(effect, 1, 0);
        }
        if (theirs >> 4 != own >> 4 && theirs >> 4 != 0) {
            calls.send(static_cast<uint16_t>(i), theirs >> 4);
        }
    }
}

void follow_parts(const door_states& told, const door_calls& calls, bool settles)
{
    for (uint32_t i = 0; i < told.part_count; ++i) {
        const door_part& t = told.parts[i];
        const door_part& own = g_own.parts[i];
        if ((t.flags & DOOR_PART_TOLD) == 0 || (!settles && g.part_done[i] == t.told)) {
            continue;
        }
        g.part_done[i] = t.told;
        const int32_t part = static_cast<int32_t>(i);
        constexpr uint8_t HOW = DOOR_PART_ON | DOOR_PART_REPEATS;
        const bool over = settles && (t.flags & DOOR_PART_ENDED) != 0;
        if (((t.flags ^ own.flags) & HOW) != 0 || memcmp(t.v, own.v, sizeof(t.v)) != 0) {
            calls.range(part, number(t.v[DOOR_PART_FROM]), number(t.v[DOOR_PART_TO]));
            calls.repeat(part, (t.flags & DOOR_PART_REPEATS) != 0 ? 1 : 0);
            calls.rate(part, number(t.v[DOOR_PART_RATE]));
            calls.on(part, (t.flags & DOOR_PART_ON) != 0 ? 1 : 0);
            calls.time(part, number(t.v[stands_still(t) ? DOOR_PART_TIME : over ? DOOR_PART_TO : DOOR_PART_FROM]));
        } else if (over && (own.flags & DOOR_PART_ENDED) == 0) {
            calls.time(part, number(t.v[DOOR_PART_TO]));
        }
    }
}

}

door_calls door_calls_at(uintptr_t image_base)
{
    const uintptr_t slide = image_base - IMAGE_VA;
    door_calls c = {};
    c.range = reinterpret_cast<decltype(c.range)>(SET_RANGE + slide);
    c.time = reinterpret_cast<decltype(c.time)>(SET_TIME + slide);
    c.repeat = reinterpret_cast<decltype(c.repeat)>(SET_REPEAT + slide);
    c.rate = reinterpret_cast<decltype(c.rate)>(SET_RATE + slide);
    c.on = reinterpret_cast<decltype(c.on)>(SET_ON + slide);
    c.play = reinterpret_cast<decltype(c.play)>(PLAY_MOVER + slide);
    c.stop = reinterpret_cast<decltype(c.stop)>(STOP_MOVER + slide);
    c.allow = reinterpret_cast<decltype(c.allow)>(ALLOW_EFFECT + slide);
    c.allow_far = reinterpret_cast<decltype(c.allow_far)>(ALLOW_FAR + slide);
    c.effect = reinterpret_cast<decltype(c.effect)>(EFFECT + slide);
    c.send = reinterpret_cast<decltype(c.send)>(SEND_EFFECT + slide);
    c.sign = reinterpret_cast<decltype(c.sign)>(SIGN + slide);
    c.no_sign = reinterpret_cast<decltype(c.no_sign)>(NO_SIGN + slide);
    c.paths = reinterpret_cast<decltype(c.paths)>(PATHS + slide);
    return c;
}

uint32_t door_words(uint16_t id)
{
    if (id < DOOR_GROUPS + 2) {
        return 2;
    }
    if (id >= DOOR_FIRST_EFFECT && id < DOOR_FIRST_EFFECT + DOOR_EFFECTS) {
        return 0;
    }
    if (id >= DOOR_FIRST_MOVER && id < DOOR_FIRST_MOVER + DOOR_MOVERS) {
        return 0;
    }
    if (id >= DOOR_FIRST_PART && id < DOOR_FIRST_PART + DOOR_PARTS) {
        return 4;
    }
    return id >= DOOR_FIRST_SIGN && id < DOOR_FIRST_SIGN + DOOR_OBJECTS ? 1 : NO_DOOR;
}

bool door_fits(const door_entry& e)
{
    if (e.id >= DOOR_FIRST_PART && e.id < DOOR_FIRST_PART + DOOR_PARTS) {
        for (const uint32_t v : e.v) {
            if ((v & NO_NUMBER) == NO_NUMBER) {
                return false;
            }
        }
    }
    return true;
}

void doors_apply(door_states& s, const doors_record& r)
{
    if (r.fresh != 0) {
        const uint32_t changes = s.changes;
        memset(static_cast<void*>(&s), 0, sizeof(s));
        s.changes = changes;
    }
    s.told = true;
    s.part_count = r.parts;
    s.object_count = r.objects;
    ++s.changes;
    for (uint32_t i = 0; i < r.count; ++i) {
        const door_entry& e = r.changed[i];
        if (e.id < DOOR_GROUPS + 2) {
            memcpy(s.surfaces[e.id], e.v, sizeof(s.surfaces[0]));
        } else if (e.id < DOOR_FIRST_MOVER) {
            s.effects[e.id - DOOR_FIRST_EFFECT] = e.flags;
        } else if (e.id < DOOR_FIRST_PART) {
            s.movers[e.id - DOOR_FIRST_MOVER] = e.flags;
        } else if (e.id < DOOR_FIRST_SIGN) {
            door_part& p = s.parts[e.id - DOOR_FIRST_PART];
            p.flags = e.flags;
            p.told = s.changes;
            memcpy(p.v, e.v, sizeof(p.v));
        } else {
            s.signs[e.id - DOOR_FIRST_SIGN] = e.v[0];
        }
    }
}

bool doors_here(game_reader& r, door_states* out)
{
    memset(static_cast<void*>(out), 0, sizeof(*out));
    if (!read_surfaces(r, out)) {
        return false;
    }
    read_parts(r, out);
    read_movers(r, out);
    read_effects(r, out);
    read_signs(r, out);
    return true;
}

void doors_tell(const door_states& here, door_states* told, bool fresh, tell_doors_fn tell, void* self)
{
    if (!fresh && memcmp(&here, told, sizeof(here)) == 0) {
        return;
    }
    static const door_states NOTHING = {};
    static teller t;
    const door_states& old = fresh ? NOTHING : *told;
    memset(static_cast<void*>(&t.out), 0, sizeof(t.out));
    t.out.kind = REC_DOORS;
    t.out.doors.parts = here.part_count;
    t.out.doors.objects = here.object_count;
    t.out.doors.fresh = fresh ? 1 : 0;
    t.tell = tell;
    t.self = self;
    for (uint32_t i = 0; i < DOOR_GROUPS + 2; ++i) {
        if (memcmp(here.surfaces[i], old.surfaces[i], sizeof(here.surfaces[i])) != 0) {
            t.add(i, 0, here.surfaces[i], 2);
        }
    }
    for (uint32_t i = 0; i < DOOR_EFFECTS; ++i) {
        if (here.effects[i] != old.effects[i]) {
            t.add(DOOR_FIRST_EFFECT + i, here.effects[i], here.surfaces[0], 0);
        }
    }
    for (uint32_t i = 0; i < DOOR_MOVERS; ++i) {
        if (here.movers[i] != old.movers[i]) {
            t.add(DOOR_FIRST_MOVER + i, here.movers[i], here.surfaces[0], 0);
        }
    }
    for (uint32_t i = 0; i < DOOR_PARTS; ++i) {
        if (memcmp(&here.parts[i], &old.parts[i], sizeof(here.parts[i])) != 0) {
            t.add(DOOR_FIRST_PART + i, here.parts[i].flags, here.parts[i].v, 4);
        }
    }
    for (uint32_t i = 0; i < DOOR_OBJECTS; ++i) {
        if (here.signs[i] != old.signs[i]) {
            t.add(DOOR_FIRST_SIGN + i, 0, &here.signs[i], 1);
        }
    }
    if (t.out.doors.count != 0 || t.out.doors.fresh != 0) {
        t.flush();
    }
    *told = here;
}

void doors_step(game_reader& r, const scene& s, uint32_t world, const door_calls& calls, uint64_t now)
{
    const door_states& told = s.doors;
    if (g.world != world) {
        memset(static_cast<void*>(&g), 0, sizeof(g));
        g.world = world;
        g.settled_at = now + SETTLE_MS;
    }
    const bool news = g.seen != told.changes;
    if (!told.told || (!news && now < g.look_at) || !doors_here(r, &g_own)) {
        return;
    }
    g.look_at = now + LOOK_MS;
    g.fixes = news ? 0 : g.fixes;
    g.seen = told.changes;
    const bool settles = now < g.settled_at;
    if (g.fixes < FIXES) {
        bool any = fix_surfaces(r, told, calls);
        any = (g_own.object_count == told.object_count && fix_signs(r, told, calls)) || any;
        g.fixes += any ? 1 : 0;
    }
    follow_movers(told, calls, settles);
    follow_effects(told, calls, settles);
    // Another number of parts is another map.
    if (g_own.part_count == told.part_count) {
        follow_parts(told, calls, settles);
    }
}

}
