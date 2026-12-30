#include "hud/battle_log.h"

#include "hud/battle_log_facts.h"
#include "hud/hud_internal.h"

namespace ilc::hud::battle_log {
namespace {

namespace f = facts;
using detail::zero_bytes;

constexpr uint16_t NO_ACTION = 0xFFFF;
// Merge keys only; real action ids stay below ACTION_LIMIT.
constexpr uint16_t SRC_POISON = 0xFFF0;
constexpr uint16_t SRC_SAP = 0xFFF1;
constexpr uint16_t SRC_REGEN = 0xFFF2;
constexpr uint16_t SRC_NONE = 0xFFF3;
constexpr uint64_t FORGET_MS = 10000;      // a unit neither sampled nor acting for this long is forgotten
constexpr uint32_t MERGE_LOOKBACK = 6;     // newest lines a merge looks at
constexpr uint64_t SPILL_MS = 400;         // an area action's victims arrive within this of each other
constexpr uint64_t REPEAT_MS = 1000;       // a combo's hits arrive within this of each other
constexpr uint64_t STEAL_MS = 2500;        // a steal or poach result and its action line arrive within this
constexpr uint64_t LEVEL_MS = 1500;        // level-ups this close together share a line

void copy_text(char* dst, uint32_t cap, const char* src)
{
    uint32_t n = 0;
    if (cap == 0) {
        return;
    }
    if (src != nullptr) {
        for (; n + 1 < cap && src[n] != '\0'; ++n) {
            dst[n] = src[n];
        }
    }
    dst[n] = '\0';
}

uint32_t length(const char* s, uint32_t cap)
{
    uint32_t n = 0;
    while (n < cap && s[n] != '\0') {
        ++n;
    }
    return n;
}

void append(char* dst, uint32_t cap, const char* src)
{
    uint32_t n = length(dst, cap);
    for (uint32_t k = 0; src[k] != '\0' && n + 1 < cap; ++k) {
        dst[n++] = src[k];
    }
    if (n < cap) {
        dst[n] = '\0';
    }
}

void append_number(char* dst, uint32_t cap, uint32_t v)
{
    char digits[12];
    uint32_t n = 0;
    do {
        digits[n++] = static_cast<char>('0' + v % 10);
        v /= 10;
    } while (v != 0 && n < sizeof(digits));
    char text[12];
    for (uint32_t k = 0; k < n; ++k) {
        text[k] = digits[n - 1 - k];
    }
    text[n] = '\0';
    append(dst, cap, text);
}

// Gil steal slots are `0xE000 | amount` (steal emitter 0x46a940); ids from 0x8000 are key items with no name table.
void unnamed_item_text(uint32_t item, char* dst, uint32_t cap)
{
    if ((item & 0xF000u) == 0xE000u) {
        copy_text(dst, cap, "");
        append_number(dst, cap, item & 0x0FFFu);
        append(dst, cap, " gil");
    } else if (item >= 0x8000u) {
        copy_text(dst, cap, "a key item");
    } else {
        copy_text(dst, cap, "?");
    }
}

uint32_t gil_amount(uint32_t item)
{
    return (item & 0xF000u) == 0xE000u ? item & 0x0FFFu : item;
}


bool same_text(const char* a, const char* b, uint32_t cap)
{
    for (uint32_t k = 0; k < cap; ++k) {
        if (a[k] != b[k]) {
            return false;
        }
        if (a[k] == '\0') {
            return true;
        }
    }
    return true;
}

tracked* track_find(model* m, uint32_t handle)
{
    if (handle == 0) {
        return nullptr;
    }
    for (tracked& t : m->units) {
        if (t.handle == handle) {
            return &t;
        }
    }
    return nullptr;
}

tracked* track_get(model* m, uint32_t handle)
{
    if (tracked* t = track_find(m, handle)) {
        return t;
    }
    if (handle == 0) {
        return nullptr;
    }
    tracked* slot = nullptr;
    uint64_t oldest = ~0ull;
    for (tracked& t : m->units) {
        if (t.handle == 0) {
            slot = &t;
            break;
        }
        const uint64_t last = t.sampled_ms > t.event_ms ? t.sampled_ms : t.event_ms;
        if (last < oldest) {
            oldest = last;
            slot = &t;
        }
    }
    zero_bytes(slot, sizeof(tracked));
    slot->handle = handle;
    slot->event_action = NO_ACTION;
    slot->action_now = NO_ACTION;
    return slot;
}

uint8_t dot_of(uint8_t side, uint8_t seat)
{
    if (side == SIDE_PARTY) {
        return seat >= 1 && seat <= 4 ? seat : static_cast<uint8_t>(DOT_GAMBIT);
    }
    return side == SIDE_FOE ? static_cast<uint8_t>(DOT_FOE) : static_cast<uint8_t>(DOT_SYSTEM);
}

uint8_t tone_of(uint8_t side, uint8_t seat)
{
    if (side == SIDE_PARTY) {
        return seat >= 1 && seat <= 4 ? seat : static_cast<uint8_t>(TONE_GAMBIT);
    }
    return side == SIDE_FOE ? static_cast<uint8_t>(TONE_FOE) : static_cast<uint8_t>(TONE_TEXT);
}

uint8_t category_of(uint8_t side)
{
    return side == SIDE_FOE ? static_cast<uint8_t>(CAT_FOE)
                            : side == SIDE_PARTY ? static_cast<uint8_t>(CAT_PARTY) : static_cast<uint8_t>(CAT_SYSTEM);
}

uint8_t seat_bit(uint8_t seat)
{
    return seat >= 1 && seat <= 4 ? static_cast<uint8_t>(1u << (seat - 1)) : 0;
}

line* new_line(model* m, uint8_t cls, uint64_t now)
{
    line* l = &m->lines[m->head];
    m->head = (m->head + 1) % HISTORY;
    if (m->count < HISTORY) {
        ++m->count;
    }
    zero_bytes(l, sizeof(line));
    if (++m->next_id == 0) {
        m->next_id = 1;
    }
    l->id = m->next_id;
    l->cls = cls;
    l->action = NO_ACTION;
    l->born_ms = now;
    l->touched_ms = now;
    return l;
}

// 0 = newest; null when absent.
line* newest(model* m, uint32_t k)
{
    if (k >= m->count) {
        return nullptr;
    }
    const uint32_t at = (m->head + HISTORY - 1 - k) % HISTORY;
    return &m->lines[at];
}


bool recent(const line& l, uint64_t now, uint64_t window)
{
    return now >= l.touched_ms ? now - l.touched_ms <= window : true;
}

void set_actor(line* l, uint32_t handle, uint8_t side, uint8_t seat, const char* name)
{
    l->actor = handle;
    l->dot = dot_of(side, seat);
    l->actor_tone = tone_of(side, seat);
    l->categories |= category_of(side);
    l->seats |= seat_bit(seat);
    copy_text(l->actor_name, NAME, name);
}

void add_target(line* l, uint32_t handle, uint8_t side, uint8_t seat, const char* name)
{
    l->seats |= seat_bit(seat);
    if (l->target_count == 0) {
        l->target = handle;
        l->target_tone = tone_of(side, seat);
        copy_text(l->target_name, NAME, name);
        l->target_count = 1;
        return;
    }
    if (l->target == handle) {
        return;
    }
    // Only the first target handle is kept, so target_count is an upper bound.
    if (l->target_count < 0xFF) {
        ++l->target_count;
    }
    l->flags &= static_cast<uint8_t>(~LF_SINGLE_TARGET);
}

void add_amount(line* l, int32_t amount)
{
    if (l->amount_count < AMOUNTS_SHOWN) {
        l->amounts[l->amount_count++] = amount;
    } else {
        l->flags2 |= F2_MORE;
    }
}

void add_mp(line* l, int32_t mp)
{
    const int32_t v = l->mp + mp;
    l->mp = static_cast<int16_t>(v > 9999 ? 9999 : v);
}

void add_icon(line* l, uint8_t icon)
{
    for (uint32_t k = 0; k < l->icon_count; ++k) {
        if (l->icons[k] == icon) {
            return;
        }
    }
    if (l->icon_count < ICONS) {
        l->icons[l->icon_count++] = icon;
    }
}

void touch(line* l, uint64_t now)
{
    if (now > l->touched_ms) {
        l->touched_ms = now;
    }
}

bool important_status(uint32_t bit)
{
    return bit == f::ST_STONE || bit == f::ST_PETRIFY || bit == f::ST_DOOM || bit == f::ST_XZONE;
}

void apply_hint(model* m, line* l, uint32_t victim, uint64_t now)
{
    if (m->hint_tags != 0 && m->hint_victim == victim &&
        (now >= m->hint_ms ? now - m->hint_ms : m->hint_ms - now) <= HINT_MS) {
        l->tags |= m->hint_tags;
        m->hint_tags = 0;
        m->hint_victim = 0;
    }
}

struct attribution {
    tracked* actor;
    uint16_t action;
    uint8_t has_event;
    uint8_t attack;
    const char* name;
};

// Prefers the actor targeting the victim with the newest action event. Damage needs the opposite side, healing the same.
attribution attribute(model* m, const tracked& victim, uint64_t now, bool same_side, bool need_action,
                      bool feed = false)
{
    attribution best = {nullptr, NO_ACTION, 0, 0, ""};
    uint64_t best_event = 0;
    for (tracked& a : m->units) {
        if (a.handle == 0 || a.target != victim.handle || (a.handle == victim.handle && !same_side)) {
            continue;
        }
        if (a.side != SIDE_NONE && victim.side != SIDE_NONE && (a.side == victim.side) != same_side) {
            continue;
        }
        const bool event = a.event_ms != 0 && now >= a.event_ms && now - a.event_ms <= ATTRIB_MS;
        const bool action_known = a.action_now != NO_ACTION && a.action_now < f::ACTION_LIMIT;
        if (!event && ((need_action && !action_known) || (feed && (!action_known || a.action_now == f::ACTION_ATTACK)))) {
            continue;   // with the hit feed an aimed attack reports itself
        }
        if (best.actor != nullptr) {
            if (best.has_event && !event) {
                continue;
            }
            if (best.has_event && event && a.event_ms <= best_event) {
                continue;
            }
            if (!best.has_event && !event) {
                continue;   // stable order
            }
        }
        best.actor = &a;
        best.has_event = event ? 1 : 0;
        best_event = a.event_ms;
        if (event) {
            best.action = a.event_action;
            best.name = a.event_name;
        } else if (action_known) {
            best.action = a.action_now;
            best.name = a.action_name;
        } else {
            best.action = f::ACTION_ATTACK;   // aiming at the victim with nothing known: an attack
            best.name = "";
        }
        best.attack = best.action == f::ACTION_ATTACK ? 1 : 0;
    }
    return best;
}

// `mask`: one bit per line_class; only lines within MERGE_MS count.
line* mergeable(model* m, uint32_t actor, uint16_t action, uint32_t mask, uint64_t now)
{
    for (uint32_t k = 0; k < MERGE_LOOKBACK; ++k) {
        line* l = newest(m, k);
        if (l == nullptr) {
            break;
        }
        if (!recent(*l, now, MERGE_MS)) {
            break;
        }
        if (l->actor == actor && l->action == action && ((mask >> l->cls) & 1u) != 0) {
            // A line with a hit takes another only from the same action: newest within REPEAT_MS (combo) or any within SPILL_MS (area).
            const bool hit = l->cls == LK_DAMAGE || l->cls == LK_HEAL;
            if (hit && !recent(*l, now, SPILL_MS) && !(k == 0 && recent(*l, now, REPEAT_MS))) {
                return nullptr;
            }
            return l;
        }
    }
    return nullptr;
}

constexpr uint32_t BIT(uint32_t cls) { return 1u << cls; }

line* spill(model* m, const tracked& v, bool damage, uint64_t now)
{
    const uint8_t cls = damage ? LK_DAMAGE : LK_HEAL;
    for (uint32_t k = 0; k < MERGE_LOOKBACK; ++k) {
        line* l = newest(m, k);
        if (l == nullptr || !recent(*l, now, SPILL_MS)) {
            break;
        }
        if (l->cls != cls || l->actor == 0 || l->actor == v.handle || l->action >= SRC_POISON ||
            l->target_count == 0 || l->target == v.handle || (l->flags & LF_ATTACK) != 0) {
            continue;   // a line that already hit this victim is its own hit, not an area spill
        }
        const tracked* a = track_find(m, l->actor);
        if (a != nullptr && a->side != SIDE_NONE && v.side != SIDE_NONE && (a->side == v.side) == !damage) {
            return l;
        }
    }
    return nullptr;
}

bool within(uint64_t now, uint64_t at, uint64_t window)
{
    return at != 0 && (now >= at ? now - at <= window : at - now <= window);
}

// Expired entries are left for model_units. A counted hit already has its line: it takes only a change that fits.
pending* pending_for(model* m, uint32_t victim, uint64_t now)
{
    pending* best = nullptr;
    for (pending& p : m->pend) {
        if (p.victim == victim && victim != 0 && p.counted == 0 && within(now, p.ms, PENDING_MS) &&
            (best == nullptr || p.ms < best->ms)) {
            best = &p;
        }
    }
    return best;
}

// Same side; a party caster's hit on a side-less unit (guest, summon) is an ally's.
bool allied(uint8_t caster, uint8_t victim)
{
    return (caster != SIDE_NONE && caster == victim) || (caster == SIDE_PARTY && victim == SIDE_NONE);
}

enum fit : uint8_t { FIT_NO, FIT_UNKNOWN, FIT_YES };

// Buffs gained and ailments lost come from the victim's side, the rest from the other; a loss never comes from a foe.
fit status_fit(uint8_t caster, const tracked& v, uint32_t bit, bool gained)
{
    if (!gained && caster == SIDE_FOE) {
        return FIT_NO;
    }
    const bool same = gained == helpful_status(bit);
    if (allied(caster, v.side)) {
        return same ? FIT_YES : FIT_NO;
    }
    if (caster != SIDE_NONE && v.side != SIDE_NONE) {
        return same ? FIT_NO : FIT_YES;
    }
    return FIT_UNKNOWN;
}

pending* status_pending(model* m, const tracked& v, uint32_t bit, bool gained, uint64_t now)
{
    pending* best = nullptr;
    fit best_fit = FIT_NO;
    for (pending& p : m->pend) {
        if (p.victim != v.handle || v.handle == 0 || p.counted != 0 || !within(now, p.ms, PENDING_MS)) {
            continue;   // a counted hit's numbers say what it did
        }
        const fit f = status_fit(p.side, v, bit, gained);
        if (f > best_fit || (f == best_fit && f != FIT_NO && p.ms < best->ms)) {
            best = &p;
            best_fit = f;
        }
    }
    return best;
}

// A change the DoT rule in hp_change would take as a tick (0 = size unknown).
bool tick_sized(const tracked& v, bool damage, uint32_t size)
{
    const bool ticking = (damage && ((v.status >> f::ST_POISON & 1u) != 0 || (v.status >> f::ST_SAP & 1u) != 0)) ||
                         (!damage && (v.status >> f::ST_REGEN & 1u) != 0);
    return ticking && size != 0 && v.hp_max != 0 && static_cast<uint64_t>(size) * TICK_SHARE <= v.hp_max;
}

// Damage comes from the other side, healing from the victim's; with none fitting, the oldest. A counted hit ranks
// after an uncounted one of equal fit and never takes a tick.
pending* hp_pending(model* m, const tracked& v, bool damage, uint64_t now, uint32_t size)
{
    pending* best = nullptr;
    fit best_fit = FIT_NO;
    const bool tick = tick_sized(v, damage, size);
    for (pending& p : m->pend) {
        if (p.victim != v.handle || v.handle == 0 || !within(now, p.ms, PENDING_MS) || (p.counted != 0 && tick)) {
            continue;
        }
        const bool ally = allied(p.side, v.side);
        const bool known = p.side != SIDE_NONE && v.side != SIDE_NONE;
        const fit f = ally ? (damage ? FIT_NO : FIT_YES) : known ? (damage ? FIT_YES : FIT_NO) : FIT_UNKNOWN;
        if (f > best_fit || (f == best_fit && f != FIT_NO &&
                             (p.counted < best->counted || (p.counted == best->counted && p.ms < best->ms)))) {
            best = &p;
            best_fit = f;
        }
    }
    if (best != nullptr) {
        return best;
    }
    return pending_for(m, v.handle, now);
}

// A steal line before its action: the thief's action within STEAL_MS joins it.
line* early_loot(model* m, uint32_t actor, uint16_t action, uint32_t victim, uint64_t now)
{
    for (uint32_t k = 0; k < MERGE_LOOKBACK; ++k) {
        line* c = newest(m, k);
        if (c == nullptr || !recent(*c, now, STEAL_MS)) {
            break;
        }
        const bool same = c->action != NO_ACTION ? c->action == action
                                                 : action != NO_ACTION && victim != 0 && victim == c->target;
        if (c->cls == LK_STEAL && (c->flags & LF_LOOT) != 0 && c->actor == actor && actor != 0 && same) {
            return c;
        }
    }
    return nullptr;
}

// The verb moves behind the action name.
void adopt_loot(line* l, uint8_t cls, uint16_t action, const char* action_name)
{
    l->cls = cls;
    l->action = action;
    copy_text(l->body, ACTION_NAME, action == f::ACTION_ATTACK ? "" : action_name);
    l->flags |= LF_SINGLE_TARGET;
    if (action == f::ACTION_ATTACK) {
        l->flags |= LF_ATTACK;
    }
    if (l->target_count > 1) {
        l->flags &= static_cast<uint8_t>(~LF_SINGLE_TARGET);
    }
}

// *fresh: created, or an action/status line took its first number.
line* caster_line(model* m, uint8_t cls, uint32_t actor, uint8_t side, uint8_t seat, const char* name,
                  uint16_t action, const char* action_name, uint32_t victim, uint64_t now, bool* fresh)
{
    line* l = mergeable(m, actor, action, BIT(cls) | BIT(LK_ACTION) | BIT(LK_STATUS), now);
    *fresh = false;
    if (l == nullptr && (l = early_loot(m, actor, action, victim, now)) != nullptr) {
        adopt_loot(l, cls, action, action_name);
        *fresh = true;
    } else if (l == nullptr) {
        l = new_line(m, cls, now);
        set_actor(l, actor, side, seat, name);
        l->action = action;
        copy_text(l->body, ACTION_NAME, action == f::ACTION_ATTACK ? "" : action_name);
        l->flags |= LF_SINGLE_TARGET;
        if (action == f::ACTION_ATTACK) {
            l->flags |= LF_ATTACK;
        }
        *fresh = true;
    } else if (l->cls == LK_ACTION || l->cls == LK_STATUS) {
        l->cls = cls;   // the count stays 1
        l->flags |= LF_SINGLE_TARGET;
        if (l->target_count > 1) {
            l->flags &= static_cast<uint8_t>(~LF_SINGLE_TARGET);
        }
        *fresh = true;
    }
    if (l->count == 0) {
        l->count = 1;
    }
    return l;
}

void count_hits(line* l, bool fresh, uint32_t hits)
{
    const uint32_t n = fresh ? hits : l->count + hits;
    l->count = static_cast<uint8_t>(n > 0xFF ? 0xFF : (n == 0 ? 1 : n));
}

// Hits a pending entry still adds to a line.
uint32_t pending_hits(const pending& p)
{
    return p.counted != 0 ? 0u : p.count;
}

line* line_by_id(model* m, uint32_t id)
{
    for (uint32_t k = 0; k < MERGE_LOOKBACK && id != 0; ++k) {
        line* l = newest(m, k);
        if (l == nullptr) {
            break;
        }
        if (l->id == id) {
            return l;
        }
    }
    return nullptr;
}

void claim(tracked& v, const line* l, uint64_t now)
{
    v.claim_id = l->id;
    v.claim_ms = now != 0 ? now : 1;
}

// The line that took this unit's HP change in this same sample.
line* claimed(model* m, const tracked& v, uint64_t now)
{
    return v.claim_id != 0 && v.claim_ms == now ? line_by_id(m, v.claim_id) : nullptr;
}

// A pending hit's line: the caster's line for the action keeps its class (an action line takes `cls`).
line* carrier(model* m, uint8_t cls, const pending& p, uint64_t now, bool* fresh)
{
    line* l = mergeable(m, p.actor, p.action, BIT(LK_DAMAGE) | BIT(LK_HEAL) | BIT(LK_ACTION) | BIT(LK_STATUS), p.ms);
    *fresh = false;
    if (l == nullptr && (l = early_loot(m, p.actor, p.action, p.victim, p.ms)) != nullptr) {
        adopt_loot(l, cls, p.action, p.action_name);
        *fresh = true;
    } else if (l == nullptr) {
        l = new_line(m, cls, now);
        set_actor(l, p.actor, p.side, p.seat, p.name);
        l->action = p.action;
        copy_text(l->body, ACTION_NAME, p.action == f::ACTION_ATTACK ? "" : p.action_name);
        l->flags |= LF_SINGLE_TARGET;
        if (p.action == f::ACTION_ATTACK) {
            l->flags |= LF_ATTACK;
        }
        *fresh = true;
    } else if (l->cls == LK_ACTION) {
        l->cls = cls;
        l->flags |= LF_SINGLE_TARGET;
        if (l->target_count > 1) {
            l->flags &= static_cast<uint8_t>(~LF_SINGLE_TARGET);
        }
        *fresh = true;
    }
    if (l->count == 0) {
        l->count = 1;
    }
    return l;
}

void pending_tags(line* l, const pending& p)
{
    l->tags |= l->cls == LK_DAMAGE ? p.tags : static_cast<uint8_t>(p.tags & ~TAG_WEAK);
    l->flags2 |= static_cast<uint8_t>(p.tags2 & F2_COUNTER);
}

bool lists_name(const char* names, const char* name)
{
    const uint32_t n = length(name, NAME);
    for (uint32_t k = 0; names[k] != '\0'; ++k) {
        if ((k == 0 || (k >= 2 && names[k - 2] == ',' && names[k - 1] == ' ')) && n != 0) {
            uint32_t j = 0;
            while (j < n && names[k + j] == name[j]) {
                ++j;
            }
            if (j == n && (names[k + j] == '\0' || names[k + j] == ',')) {
                return true;
            }
        }
    }
    return false;
}

// Another caster's hit with the same action was inside the HP change that line `l` shows.
void join_caster(line* l, const pending& p)
{
    if (!lists_name(l->actor_name, p.name)) {
        if (l->joint == 0 && length(l->actor_name, NAME) + 2 + length(p.name, NAME) < NAME) {
            append(l->actor_name, NAME, ", ");
            append(l->actor_name, NAME, p.name);
        } else if (l->joint < 0xFF) {
            ++l->joint;   // never a name cut short
        }
    }
    l->flags2 |= F2_JOINT;
    l->seats |= seat_bit(p.seat);
    l->categories |= category_of(p.side);
    count_hits(l, false, p.count);
    pending_tags(l, p);
}

// The newest trap line of the victim still waiting for its HP change.
line* trap_line(model* m, uint32_t victim, uint64_t now)
{
    for (uint32_t k = 0; k < MERGE_LOOKBACK; ++k) {
        line* l = newest(m, k);
        if (l == nullptr || !recent(*l, now, PENDING_MS)) {
            break;
        }
        if (l->id != 0 && (l->flags2 & F2_TRAP) != 0 && l->actor == victim && victim != 0 && l->amount_count == 0) {
            return l;
        }
    }
    return nullptr;
}

// The healer's own fresh hit line on another unit, for a heal on the healer nobody else explains (Drain).
line* drain_line(model* m, uint32_t caster, uint64_t now)
{
    for (uint32_t k = 0; k < MERGE_LOOKBACK; ++k) {
        line* l = newest(m, k);
        if (l == nullptr || !recent(*l, now, SPILL_MS)) {
            break;
        }
        if (l->id != 0 && l->cls == LK_DAMAGE && l->actor == caster && caster != 0 && l->action < SRC_POISON &&
            l->target_count != 0 && l->target != caster) {
            return l;
        }
    }
    return nullptr;
}

// What a pinned number may still absorb: never more than the HP the unit had room to gain or lose.
int32_t clamp_absorb(const tracked& v, int64_t total)
{
    if (v.seen == 0 || v.hp_max == 0) {
        return static_cast<int32_t>(total);
    }
    if (total > 0) {
        const int64_t room = v.hp_max > v.hp ? static_cast<int64_t>(v.hp_max - v.hp) : 0;
        return static_cast<int32_t>(total < room ? total : room);
    }
    const int64_t floor = -static_cast<int64_t>(v.hp);
    return static_cast<int32_t>(total > floor ? total : floor);
}

void absorb_into(tracked* v, int32_t total, uint64_t now)
{
    const int64_t sum = within(now, v->absorb_ms, ABSORB_MS) ? static_cast<int64_t>(v->absorb) + total : total;
    v->absorb = clamp_absorb(*v, sum);
    v->absorb_ms = now;
    if (v->sampled_ms == 0 && v->event_ms == 0) {
        v->sampled_ms = now;   // kept until it ages out
    }
}

void hp_change(model* m, tracked& v, int32_t delta, uint64_t now, element_fn element, void* ctx)
{
    // The hit's own pop-up already showed this change.
    if (v.absorb != 0 && within(now, v.absorb_ms, ABSORB_MS) && (v.absorb < 0) == (delta < 0)) {
        const int64_t left = static_cast<int64_t>(delta) - v.absorb;
        if ((delta < 0 && left >= 0) || (delta > 0 && left <= 0)) {
            v.absorb -= delta;
            return;
        }
        delta = static_cast<int32_t>(left);
        v.absorb = 0;
    } else if (v.absorb != 0 && !within(now, v.absorb_ms, ABSORB_MS)) {
        v.absorb = 0;
    }
    const bool damage = delta < 0;
    // Forge amounts come from its Lua thread, so only the diff carries them.
    const uint32_t moved = static_cast<uint32_t>(damage ? -static_cast<int64_t>(delta) : static_cast<int64_t>(delta));
    if (pending* p = hp_pending(m, v, damage, now, moved)) {
        bool fresh = false;
        line* l = caster_line(m, damage ? LK_DAMAGE : LK_HEAL, p->actor, p->side, p->seat, p->name, p->action,
                              p->action_name, v.handle, now, &fresh);
        count_hits(l, fresh, pending_hits(*p));
        add_target(l, v.handle, v.side, v.seat, v.name);
        add_amount(l, delta);
        if (damage && v.side == SIDE_PARTY) {
            l->flags |= LF_PARTY_HIT;
        }
        pending_tags(l, *p);
        touch(l, now);
        claim(v, l, now);
        zero_bytes(p, sizeof(pending));
        return;
    }
    if (line* t = trap_line(m, v.handle, now)) {
        add_amount(t, delta);
        if (damage && v.side == SIDE_PARTY) {
            t->flags |= LF_PARTY_HIT;
        }
        touch(t, now);
        return;
    }
    const attribution a = attribute(m, v, now, !damage, !damage, damage && m->hits != 0);
    line* l = nullptr;
    if (a.actor != nullptr) {
        const uint8_t cls = damage ? LK_DAMAGE : LK_HEAL;
        l = mergeable(m, a.actor->handle, a.action, BIT(cls) | BIT(LK_ACTION) | BIT(LK_STATUS), now);
        if (l == nullptr && (l = early_loot(m, a.actor->handle, a.action, v.handle, now)) != nullptr) {
            adopt_loot(l, cls, a.action, a.name);
            if (a.attack) {
                l->flags |= LF_ATTACK;
            }
        } else if (l == nullptr) {
            l = new_line(m, cls, now);
            set_actor(l, a.actor->handle, a.actor->side, a.actor->seat, a.actor->name);
            l->action = a.action;
            copy_text(l->body, ACTION_NAME, a.name);
            l->flags |= LF_SINGLE_TARGET;
            if (a.attack) {
                l->flags |= LF_ATTACK;
            }
        } else if (l->cls == LK_ACTION || l->cls == LK_STATUS) {
            l->cls = cls;   // the count stays 1
            l->flags |= LF_SINGLE_TARGET;
            if (l->target_count > 1) {
                l->flags &= static_cast<uint8_t>(~LF_SINGLE_TARGET);
            }
        } else if (l->count < 0xFF) {
            ++l->count;
        }
        if (l->count == 0) {
            l->count = 1;
        }
    } else if (m->hits == 0 && (l = spill(m, v, damage, now)) != nullptr) {   // with the feed every victim reports
        if (l->count < 0xFF) {
            ++l->count;
        }
    } else {
        // DoT ticks make no line; only changes up to 1/8 of max HP count as ticks.
        const uint64_t size = delta < 0 ? static_cast<uint64_t>(-static_cast<int64_t>(delta)) : static_cast<uint64_t>(delta);
        const bool ticking = (damage && ((v.status >> f::ST_POISON & 1u) != 0 || (v.status >> f::ST_SAP & 1u) != 0)) ||
                             (!damage && (v.status >> f::ST_REGEN & 1u) != 0);
        if (ticking && v.hp_max != 0 && size * TICK_SHARE <= v.hp_max) {
            return;
        }
        if (!damage) {
            if (line* d = drain_line(m, v.handle, now)) {
                d->caster_hp += delta;
                touch(d, now);
                return;
            }
        }
        const uint16_t src = SRC_NONE;
        const char* name = "";
        const uint8_t cls = damage ? LK_DAMAGE : LK_HEAL;
        l = mergeable(m, v.handle, src, BIT(cls), now);
        if (l == nullptr) {
            l = new_line(m, cls, now);
            set_actor(l, v.handle, v.side, v.seat, v.name);
            l->action = src;
            copy_text(l->body, ACTION_NAME, name);
            l->flags |= LF_SINGLE_TARGET;
            l->count = 1;
        } else if (l->count < 0xFF) {
            ++l->count;
        }
    }
    const bool attributed = a.actor != nullptr || (l->actor != v.handle && l->action < SRC_POISON);
    if (attributed) {
        add_target(l, v.handle, v.side, v.seat, v.name);
    } else {
        l->seats |= seat_bit(v.seat);
    }
    add_amount(l, delta);
    if (damage && v.side == SIDE_PARTY) {
        l->flags |= LF_PARTY_HIT;
    }
    if (damage && attributed && element != nullptr && v.weakness != 0) {
        const uint8_t e = element(ctx, l->action);
        if (e != ELEMENT_UNKNOWN && (e & v.weakness) != 0) {
            l->tags |= TAG_WEAK;
        }
    }
    if (damage) {
        apply_hint(m, l, v.handle, now);
    }
    touch(l, now);
}

// The victim's KO or kill line, which already says stone or void.
line* ko_line(model* m, uint32_t handle, uint64_t now)
{
    for (uint32_t k = 0; k < MERGE_LOOKBACK; ++k) {
        line* l = newest(m, k);
        if (l == nullptr || !recent(*l, now, KO_MERGE_MS)) {
            break;
        }
        if ((l->cls == LK_KO || l->cls == LK_KILL) && l->actor == handle && handle != 0) {
            return l;
        }
    }
    return nullptr;
}

const char* ko_extra(uint32_t bit)
{
    return bit == f::ST_XZONE ? "void" : "stone";
}

// A wear-off right after an ally's cure aimed at the victim belongs to it (Remedy, Esuna).
line* curer_line(model* m, const tracked& v, uint64_t now)
{
    for (uint32_t k = 0; k < MERGE_LOOKBACK; ++k) {
        line* l = newest(m, k);
        if (l == nullptr || !recent(*l, now, MERGE_MS)) {
            break;
        }
        if (l->id == 0 || l->actor == v.handle || l->actor == 0 || l->action >= SRC_POISON ||
            !(l->cls == LK_ACTION || l->cls == LK_STATUS || (l->cls == LK_HEAL && recent(*l, now, SPILL_MS)))) {
            continue;
        }
        const tracked* a = track_find(m, l->actor);
        if (a == nullptr || a->side == SIDE_NONE || a->side != v.side) {
            continue;
        }
        if (l->target == v.handle || (l->target_count == 0 && a->target == v.handle)) {
            return l;
        }
    }
    return nullptr;
}

void status_change(model* m, tracked& v, uint32_t bit, bool gained, uint64_t now)
{
    if (!gained && v.side == SIDE_FOE && !helpful_status(bit)) {
        return;   // a foe's ailment wearing off is not news; a foe losing a buff (Dispel) is
    }
    if (gained && (bit == f::ST_STONE || bit == f::ST_XZONE)) {
        if (line* k = ko_line(m, v.handle, now)) {
            if (k->cls == LK_KILL && k->extra[0] == '\0') {
                copy_text(k->extra, NAME, ko_extra(bit));
            }
            touch(k, now);
            return;
        }
    }
    const uint8_t icon = static_cast<uint8_t>(bit | (gained ? 0u : ICON_OFF));
    line* l = nullptr;
    if (pending* p = status_pending(m, v, bit, gained, now)) {
        bool fresh = false;
        l = carrier(m, LK_STATUS, *p, now, &fresh);
        count_hits(l, fresh, pending_hits(*p));
        add_target(l, v.handle, v.side, v.seat, v.name);
        pending_tags(l, *p);
        claim(v, l, now);
        zero_bytes(p, sizeof(pending));
    } else if (gained && (l = claimed(m, v, now)) != nullptr) {
        const tracked* a = track_find(m, l->actor);
        if (a != nullptr && status_fit(a->side, v, bit, gained) == FIT_NO) {
            l = nullptr;
        } else {
            add_target(l, v.handle, v.side, v.seat, v.name);
        }
    }
    if (l == nullptr && gained) {
        attribution a = attribute(m, v, now, true, true);
        if (a.actor == nullptr || !a.has_event) {
            a = attribute(m, v, now, false, true);
        }
        if (a.actor != nullptr && a.has_event) {
            l = mergeable(m, a.actor->handle, a.action, BIT(LK_DAMAGE) | BIT(LK_HEAL) | BIT(LK_ACTION) | BIT(LK_STATUS),
                          now);
            if (l == nullptr && (l = early_loot(m, a.actor->handle, a.action, v.handle, now)) != nullptr) {
                adopt_loot(l, LK_STATUS, a.action, a.name);
            } else if (l == nullptr) {
                l = new_line(m, LK_STATUS, now);
                set_actor(l, a.actor->handle, a.actor->side, a.actor->seat, a.actor->name);
                l->action = a.action;
                copy_text(l->body, ACTION_NAME, a.name);
                l->count = 1;
                l->flags |= LF_SINGLE_TARGET;
            } else if (l->cls == LK_ACTION) {
                l->cls = LK_STATUS;
            }
            add_target(l, v.handle, v.side, v.seat, v.name);
        }
    }
    if (l == nullptr && !gained && !helpful_status(bit) && (l = curer_line(m, v, now)) != nullptr) {
        if (l->cls == LK_ACTION) {
            l->cls = LK_STATUS;
        }
        add_target(l, v.handle, v.side, v.seat, v.name);
    }
    if (l == nullptr) {
        l = mergeable(m, v.handle, NO_ACTION, BIT(LK_STATUS), now);
        if (l == nullptr) {
            l = new_line(m, LK_STATUS, now);
            set_actor(l, v.handle, v.side, v.seat, v.name);
            l->count = 1;
        }
    }
    add_icon(l, icon);
    l->categories |= CAT_STATUS;
    if (gained && bit == f::ST_LURE && v.side == SIDE_PARTY) {
        l->tags |= TAG_HOLDING;
    }
    if (gained && important_status(bit)) {
        l->flags |= LF_IMPORTANT;
    }
    touch(l, now);
}

// A self status line saying what the KO line says goes (Stone, X-Zone); true if one did.
bool fold_status(model* m, uint32_t handle, uint32_t bit, uint64_t now)
{
    for (uint32_t k = 0; k < MERGE_LOOKBACK; ++k) {
        line* l = newest(m, k);
        if (l == nullptr || !recent(*l, now, KO_MERGE_MS)) {
            break;
        }
        if (l->id == 0 || l->cls != LK_STATUS || l->actor != handle || handle == 0 || l->action != NO_ACTION) {
            continue;
        }
        for (uint32_t i = 0; i < l->icon_count; ++i) {
            if (l->icons[i] == bit) {
                for (uint32_t j = i + 1; j < l->icon_count; ++j) {
                    l->icons[j - 1] = l->icons[j];
                }
                if (--l->icon_count == 0) {
                    l->id = 0;
                    l->cls = LK_NONE;
                }
                return true;
            }
        }
    }
    return false;
}

// The feed's message and one unit's diff make one line.
line* knock_out(model* m, uint32_t handle, uint8_t side, uint8_t seat, const char* name, const char* how,
                uint64_t now)
{
    const uint8_t cls = side == SIDE_FOE ? LK_KILL : LK_KO;
    for (uint32_t k = 0; k < MERGE_LOOKBACK; ++k) {
        line* l = newest(m, k);
        if (l == nullptr || !recent(*l, now, KO_MERGE_MS)) {
            break;
        }
        if (l->cls == cls && l->actor == handle && handle != 0) {
            if (how != nullptr && how[0] != '\0') {
                copy_text(l->body, ACTION_NAME, how);
            }
            touch(l, now);
            return l;
        }
    }
    line* l = new_line(m, cls, now);
    set_actor(l, handle, side, seat, name);
    l->count = 1;
    if (cls == LK_KILL) {
        l->dot = DOT_REWARD;
        l->actor_tone = TONE_FOE;
        l->categories = CAT_REWARD | CAT_FOE;
        copy_text(l->body, ACTION_NAME, "defeated");
        m->last_kill_ms = now;
        m->last_kill_id = l->id;
    } else {
        l->flags |= LF_IMPORTANT;
        l->categories |= CAT_STATUS;
        copy_text(l->body, ACTION_NAME, how != nullptr && how[0] != '\0' ? how : "is KO");
        l->icons[0] = static_cast<uint8_t>(f::ST_KO);
        l->icon_count = 1;
    }
    return l;
}

line* revive_line(model* m, uint32_t victim, uint64_t now)
{
    for (uint32_t k = 0; k < MERGE_LOOKBACK; ++k) {
        line* l = newest(m, k);
        if (l == nullptr || !recent(*l, now, KO_MERGE_MS)) {
            break;
        }
        if (l->id != 0 && l->cls == LK_REVIVE && l->actor == victim && victim != 0) {
            return l;
        }
    }
    return nullptr;
}

// The reviver's line says "revived"; the victim's own revive line goes, its amount kept when the taker has none.
void take_revive(model* m, line* taker, uint32_t victim, int32_t amount, uint64_t now)
{
    taker->flags |= LF_REVIVE;
    if (line* own = revive_line(m, victim, now)) {
        if (own != taker) {
            if (amount <= 0 && own->amount_count != 0) {
                amount = own->amounts[0];
            }
            own->id = 0;
            own->cls = LK_NONE;
        }
    }
    if (amount > 0 && taker->amount_count == 0) {
        add_amount(taker, amount);
    }
    touch(taker, now);
}

line* revive(model* m, tracked& v, int32_t amount, uint64_t now)
{
    // The hit that revived: its pending entry, or a heal on the victim already written.
    pending* p = hp_pending(m, v, false, now, 0);
    if (p != nullptr && p->actor != v.handle && (p->side == v.side || v.side == SIDE_NONE)) {
        bool fresh = false;
        line* l = caster_line(m, LK_HEAL, p->actor, p->side, p->seat, p->name, p->action, p->action_name, v.handle,
                              now, &fresh);
        count_hits(l, fresh, pending_hits(*p));
        add_target(l, v.handle, v.side, v.seat, v.name);
        l->tags |= static_cast<uint8_t>(p->tags & ~TAG_WEAK);
        zero_bytes(p, sizeof(pending));
        take_revive(m, l, v.handle, amount, now);
        return l;
    }
    for (uint32_t k = 0; k < MERGE_LOOKBACK; ++k) {
        line* l = newest(m, k);
        if (l == nullptr || !recent(*l, now, KO_MERGE_MS)) {
            break;
        }
        if ((l->cls == LK_KO || l->cls == LK_KILL) && l->actor == v.handle) {
            break;   // a heal before the KO did not revive
        }
        if (l->cls == LK_HEAL && l->target == v.handle && l->actor != v.handle && l->target_count == 1) {
            take_revive(m, l, v.handle, amount, now);
            return l;
        }
    }
    for (uint32_t k = 0; k < MERGE_LOOKBACK; ++k) {
        line* l = newest(m, k);
        if (l == nullptr || !recent(*l, now, KO_MERGE_MS)) {
            break;
        }
        if (l->id != 0 && l->cls == LK_REVIVE && l->actor == v.handle) {
            if (amount > 0 && l->amount_count == 0) {
                add_amount(l, amount);
            }
            touch(l, now);
            return l;
        }
    }
    line* l = new_line(m, LK_REVIVE, now);
    set_actor(l, v.handle, v.side, v.seat, v.name);
    copy_text(l->body, ACTION_NAME, "is revived");
    l->categories |= CAT_STATUS;
    l->count = 1;
    if (amount > 0) {
        add_amount(l, amount);
    }
    return l;
}

// One line per reward, so a chest or later pickup never reads as part of a kill.
line* reward(model* m, const char* text, uint64_t now)
{
    line* l = new_line(m, LK_REWARD, now);
    l->dot = DOT_REWARD;
    l->categories = CAT_REWARD;
    l->count = 1;
    copy_text(l->body, ACTION_NAME, "Obtained");
    copy_text(l->extra, NAME, text);
    touch(l, now);
    return l;
}

line* simple(model* m, uint8_t cls, const who* actor, const char* body, const char* extra, uint64_t now,
             bool important)
{
    line* l = new_line(m, cls, now);
    if (actor != nullptr && (actor->handle != 0 || actor->name[0] != '\0')) {
        set_actor(l, actor->handle, actor->side, actor->seat, actor->name);
    } else {
        l->dot = DOT_SYSTEM;
        l->categories = CAT_SYSTEM;
    }
    if (cls == LK_SYSTEM) {
        l->categories |= CAT_SYSTEM;
    }
    copy_text(l->body, ACTION_NAME, body);
    copy_text(l->extra, NAME, extra);
    l->count = 1;
    if (important) {
        l->flags |= LF_IMPORTANT;
    }
    return l;
}

line* simple_trap(model* m, const message& msg, uint64_t now)
{
    line* l = simple(m, LK_SYSTEM, &msg.b, "triggered", msg.action_name, now, true);
    l->flags2 |= F2_TRAP;
    return l;
}

// A steal or poach result takes over its own "Steal on X" action line.
line* steal_result(model* m, const message& msg, const char* verb, const char* extra, bool poach, uint64_t now)
{
    line* l = nullptr;
    for (uint32_t k = 0; k < MERGE_LOOKBACK && l == nullptr; ++k) {
        line* c = newest(m, k);
        if (c == nullptr || !recent(*c, now, STEAL_MS)) {
            break;
        }
        // Self lines (wear-offs, unattributed changes) carry no action of the thief's.
        const bool carrier = c->cls == LK_ACTION || ((c->cls == LK_DAMAGE || c->cls == LK_HEAL || c->cls == LK_STATUS) &&
                                                      c->action < SRC_POISON);
        if (carrier && (c->flags & LF_LOOT) == 0 && c->actor == msg.a.handle && msg.a.handle != 0 &&
            (c->target_count == 0 || c->target == msg.b.handle)) {
            l = c;
        }
    }
    if (l == nullptr) {
        l = simple(m, LK_STEAL, &msg.a, verb, extra, now, false);
        if (const tracked* t = track_find(m, msg.a.handle)) {
            l->action = t->action_now;   // its message and hit join this line
        }
    } else {
        if (l->cls == LK_ACTION) {
            l->cls = LK_STEAL;
            copy_text(l->body, ACTION_NAME, verb);
        }
        copy_text(l->extra, NAME, extra);
        touch(l, now);
    }
    l->flags |= static_cast<uint8_t>(LF_LOOT | (poach ? LF_POACH : 0));
    add_target(l, msg.b.handle, msg.b.side, msg.b.seat, msg.b.name);
    return l;
}

const char* cancel_reason(uint16_t msg)
{
    switch (msg) {
    case f::MSG_CANCEL_TIME: return "out of time";
    case f::MSG_CANCEL_INTERRUPT: return "interrupted";
    default: return "out of range";
    }
}

constexpr const char* unit_note(uint16_t msg)
{
    switch (msg) {
    case f::MSG_SHIFT: return "weakness changed";
    case f::MSG_PALING_UP: return "Paling: physical immune";
    case f::MSG_PALING_DOWN: return "Paling falls";
    case f::MSG_SHIELD_UP: return "Shield: magick immune";
    case f::MSG_SHIELD_DOWN: return "Magick Shield fades";
    case f::MSG_WHITE_WIND_UP: return "White Wind: no ailments";
    case f::MSG_WHITE_WIND_DOWN: return "White Wind dies";
    case f::MSG_CALLS_HELP: return "calls for help";
    case f::MSG_SPLITS: return "splits in two";
    case f::MSG_SUMMONS_UNDEAD: return "summons the undead";
    case f::MSG_FEEDS: return "feeds on the conduit";
    case f::MSG_STEALS_LOOT: return "steals your loot";
    default: return "";
    }
}

constexpr const char* field_note(uint16_t msg)
{
    // Fields 79..96: drain/seal fields fall and lift in pairs; the rest are single notes.
    if (msg >= 79 && msg <= 90) {   // NOTADDR: message ids
        return (msg - 79) % 2 == 0 ? "A magick field falls" : "The magick field lifts";
    }
    // Every note must fit ACTION_NAME (23 characters).
    switch (msg) {
    case 91: return "Magnetic field falls";    // NOTADDR: message id
    case 92: return "Magnetic field lifts";    // NOTADDR: message id
    // The vanilla log is blocked, so every note it shows needs a home here.
    case 93: return "Magick Pot wants elixir"; // NOTADDR: message id
    case 94: return "Magick Pot rejoices";     // NOTADDR: message id
    case 95: return "Zalera braces itself";    // NOTADDR: message id
    case 96: return "Magick Pot is dismayed";  // NOTADDR: message id
    default: return "";
    }
}

constexpr bool fits(const char* note)
{
    uint32_t n = 0;
    while (note[n] != '\0') {
        ++n;
    }
    return n < ACTION_NAME;
}

constexpr bool notes_fit()
{
    for (uint16_t msg = 0; msg < f::MSG_TEMPLATES; ++msg) {
        if (!fits(unit_note(msg)) || !fits(field_note(msg))) {
            return false;
        }
    }
    return true;
}
static_assert(notes_fit(), "every unit and field note fits a line's body");

bool is_action_message(uint16_t msg)
{
    return msg == f::MSG_BEGINS_CASTING || msg == f::MSG_READIES || msg == f::MSG_USES ||
           (msg >= f::MSG_USES_EFFECT_FIRST && msg <= f::MSG_USES_EFFECT_LAST) || msg == 53 || msg == 54 ||
           msg == 57 || msg == 58 || msg == f::MSG_LIBRA_INFO || msg == 60 ||
           (msg >= 68 && msg <= 73);   // NOTADDR: message ids (59 is the Libra line)
}

// The newest kill line, for a foe message whose actor is already gone.
line* last_kill(model* m, uint64_t now, const char* name = nullptr)
{
    line* l = line_by_id(m, m->last_kill_id);
    if (l == nullptr || l->cls != LK_KILL || !recent(*l, now, KO_MERGE_MS)) {
        return nullptr;
    }
    const bool named = name != nullptr && name[0] != '\0' && !(name[0] == '?' && name[1] == '\0');
    return !named || same_text(l->actor_name, name, NAME) ? l : nullptr;
}

line* level_line(model* m, uint64_t now)
{
    for (uint32_t k = 0; k < MERGE_LOOKBACK; ++k) {
        line* l = newest(m, k);
        if (l == nullptr || !recent(*l, now, LEVEL_MS)) {
            break;
        }
        if (l->id != 0 && (l->flags2 & F2_LEVEL) != 0) {
            return l;
        }
    }
    return nullptr;
}

// "Vaan, Fran +2 reach level 12"; members reaching different levels: "Vaan, Fran +2 level up".
void join_level(line* l, const who& a, const char* text, uint64_t now)
{
    const bool again = a.handle != 0 && (a.handle == l->actor || (l->target_count != 0 && a.handle == l->target));
    const bool alone = l->target_count == 0;
    if (!again) {
        add_target(l, a.handle, a.side, a.seat, a.name);
    }
    if (same_text(l->body, "level up", ACTION_NAME)) {
        // already mixed
    } else if (again && alone) {
        copy_text(l->extra, NAME, text);   // one member, several levels at once
    } else if (same_text(l->extra, text, NAME)) {
        copy_text(l->body, ACTION_NAME, "reach");
    } else {
        copy_text(l->body, ACTION_NAME, "level up");
        l->extra[0] = '\0';
    }
    touch(l, now);
}

// "Fran triggered Fire Mine"; the victim's next HP change joins it, or one it just had.
line* trap(model* m, const message& msg, uint64_t now)
{
    line* l = nullptr;
    for (uint32_t k = 0; k < MERGE_LOOKBACK && l == nullptr; ++k) {
        line* c = newest(m, k);
        if (c == nullptr || !recent(*c, now, PENDING_MS)) {
            break;
        }
        if (c->id != 0 && c->cls == LK_DAMAGE && c->actor == msg.b.handle && msg.b.handle != 0 &&
            c->action == SRC_NONE) {
            l = c;
        }
    }
    if (l == nullptr) {
        return simple_trap(m, msg, now);
    }
    l->cls = LK_SYSTEM;
    l->action = NO_ACTION;
    l->flags |= LF_IMPORTANT;
    l->flags2 |= F2_TRAP;
    l->categories |= CAT_SYSTEM;
    copy_text(l->body, ACTION_NAME, "triggered");
    copy_text(l->extra, NAME, msg.action_name);
    touch(l, now);
    return l;
}

void expire(model* m, const pending& p, uint64_t now)
{
    line* own = revive_line(m, p.victim, now);
    if (own != nullptr && (p.actor == p.victim || (p.side != p.victim_side && p.victim_side != SIDE_NONE) ||
                           p.ms > own->born_ms + PENDING_MS)) {
        own = nullptr;   // only an ally's hit from around the revive revived
    }
    tracked* v = track_find(m, p.victim);
    if (own == nullptr && v != nullptr && v->claim_ms >= p.ms) {
        // The victim's HP change since this hit went to another caster: one change, both hits.
        line* c = line_by_id(m, v->claim_id);
        if (c != nullptr && c->actor != p.actor && c->action == p.action && c->action < SRC_POISON &&
            (c->cls == LK_DAMAGE || c->cls == LK_HEAL)) {
            join_caster(c, p);
            return;
        }
    }
    const bool ally = allied(p.side, p.victim_side);
    bool fresh = false;
    line* l = carrier(m, own != nullptr || ally ? LK_HEAL : LK_DAMAGE, p, now, &fresh);
    count_hits(l, fresh, p.count);
    add_target(l, p.victim, p.victim_side, p.victim_seat, p.victim_name);
    pending_tags(l, p);
    touch(l, p.ms);
    if (own != nullptr && l->cls == LK_HEAL) {
        take_revive(m, l, p.victim, 0, now);
    }
}

}

void model_reset(model* m)
{
    zero_bytes(m, sizeof(model));
}

uint32_t model_message(model* m, const message& msg)
{
    const uint64_t now = msg.time_ms;
    const uint16_t id = msg.msg;
    line* l = nullptr;
    if (is_action_message(id)) {
        if (tracked* t = track_get(m, msg.a.handle)) {
            if (t->side == SIDE_NONE) {
                t->side = msg.a.side;
                t->seat = msg.a.seat;
                copy_text(t->name, NAME, msg.a.name);
            }
            t->event_action = msg.action;
            t->event_ms = now;
            t->event_kind = static_cast<uint8_t>(id);
            copy_text(t->event_name, ACTION_NAME, msg.action_name);
        }
        if (line* early = early_loot(m, msg.a.handle, msg.action, msg.b.handle, now)) {
            early->action = msg.action;
            return early->id;
        }
        const bool foe = msg.a.side == SIDE_FOE;
        // Foes' casts and readies are the tells; party casts wait for their effect, as in the native log.
        if (foe || id == f::MSG_USES || (id >= f::MSG_USES_EFFECT_FIRST && id != f::MSG_BEGINS_CASTING &&
                                         id != f::MSG_READIES)) {
            l = new_line(m, LK_ACTION, now);
            set_actor(l, msg.a.handle, msg.a.side, msg.a.seat, msg.a.name);
            l->action = msg.action;
            copy_text(l->body, ACTION_NAME, msg.action_name);
            copy_text(l->extra, NAME,
                      id == f::MSG_READIES ? "readies" : id == f::MSG_BEGINS_CASTING ? "begins casting" : "uses");
            l->count = 1;
            l->flags |= LF_SINGLE_TARGET;
            if (id == f::MSG_READIES && foe) {
                l->flags |= LF_IMPORTANT;
            }
        }
        return l != nullptr ? l->id : 0;
    }
    switch (id) {
    case f::MSG_FALLEN:
    case f::MSG_VOID:
    case f::MSG_STONE: {
        const char* how = id == f::MSG_FALLEN ? "has fallen" : id == f::MSG_VOID ? "is cast into the void"
                                                                                 : "turns to stone";
        const uint32_t bit = id == f::MSG_VOID ? f::ST_XZONE : f::ST_STONE;
        if (msg.b.side == SIDE_FOE) {
            l = msg.b.handle == 0 ? last_kill(m, now, msg.b.name) : nullptr;   // the record outlived its actor
            if (l == nullptr) {
                l = knock_out(m, msg.b.handle, msg.b.side, msg.b.seat, msg.b.name, nullptr, now);
            }
            if (id != f::MSG_FALLEN) {
                copy_text(l->extra, NAME, ko_extra(bit));
                fold_status(m, msg.b.handle, bit, now);
            }
        } else {
            l = knock_out(m, msg.b.handle, msg.b.side, msg.b.seat, msg.b.name, how, now);
            if (id != f::MSG_FALLEN) {
                l->icons[0] = static_cast<uint8_t>(bit);
                fold_status(m, msg.b.handle, bit, now);
            }
        }
        break;
    }
    case f::MSG_CURED_OF:
    case f::MSG_FADES_FROM: {
        const tracked* t = track_find(m, msg.b.handle);
        if ((t != nullptr && t->seen != 0) ||
            (msg.b.side == SIDE_FOE && !(msg.status >= 0 && msg.status < 32 && helpful_status(static_cast<uint32_t>(msg.status))))) {
            break;   // the unit's own status diff shows it
        }
        if (msg.status >= 0 && msg.status < 32) {
            l = mergeable(m, msg.b.handle, NO_ACTION, BIT(LK_STATUS), now);
            if (l == nullptr) {
                l = simple(m, LK_STATUS, &msg.b, "", "", now, false);
            }
            add_icon(l, static_cast<uint8_t>(msg.status | ICON_OFF));
            l->categories |= CAT_STATUS;
            touch(l, now);
        }
        break;
    }
    case f::MSG_REVIVED: {
        tracked* t = track_get(m, msg.b.handle);
        if (t != nullptr) {
            if (t->side == SIDE_NONE) {
                t->side = msg.b.side;
                t->seat = msg.b.seat;
                copy_text(t->name, NAME, msg.b.name);
            }
            l = revive(m, *t, 0, now);
        }
        break;
    }
    case f::MSG_NO_EFFECT:
        l = simple(m, LK_SYSTEM, nullptr, msg.action_name, "no effect", now, false);
        break;
    case f::MSG_LEVEL_UP: {
        char text[NAME] = "level ";
        append_number(text, NAME, msg.level > 0 ? static_cast<uint32_t>(msg.level) : 0);
        if ((l = level_line(m, now)) != nullptr) {
            join_level(l, msg.a, text, now);
            break;
        }
        l = simple(m, LK_REWARD, &msg.a, "is now", text, now, true);
        l->dot = DOT_REWARD;
        l->categories |= CAT_REWARD;
        l->flags2 |= F2_LEVEL;
        break;
    }
    case f::MSG_OBTAIN_GIL: {
        char text[NAME] = "";
        append_number(text, NAME, msg.value > 0 ? static_cast<uint32_t>(msg.value) : 0);
        append(text, NAME, " gil");
        l = reward(m, text, now);
        break;
    }
    case f::MSG_POACHED:
    case f::MSG_POACH_FAILED:
    case f::MSG_STEAL_FAILED_FIRST:
    case f::MSG_STEAL_FAILED_LAST: {
        char body[NAME];
        copy_text(body, NAME, msg.item_name);
        if (id == f::MSG_POACHED && body[0] == '\0') {
            unnamed_item_text(msg.item, body, NAME);   // gil-marked slots and key items name themselves
        }
        l = steal_result(m, msg,
                         id == f::MSG_POACHED ? "poached" : id == f::MSG_POACH_FAILED ? "poach failed" : "steal failed",
                         id == f::MSG_POACHED ? body : "", id == f::MSG_POACHED || id == f::MSG_POACH_FAILED, now);
        l->categories |= CAT_REWARD;
        break;
    }
    case f::MSG_BACK_ATTACK:
        l = simple(m, LK_SYSTEM, nullptr, "Back attack!", "", now, true);
        break;
    default:
        if ((id >= f::MSG_OBTAIN_FIRST && id <= f::MSG_OBTAIN_LAST) ||
            (id >= f::MSG_ADDED_FIRST && id <= f::MSG_ADDED_LAST)) {
            char text[NAME] = "";
            // Name tables hold consumables, equipment and loot only.
            if (msg.item_name[0] == '\0') {
                unnamed_item_text(msg.item, text, NAME);
            } else {
                copy_text(text, NAME, msg.item_name);
            }
            if (msg.count > 1) {
                append(text, NAME, " x");
                append_number(text, NAME, static_cast<uint32_t>(msg.count));
            }
            l = reward(m, text, now);
        } else if (id >= f::MSG_STOLE_FIRST && id <= f::MSG_STOLE_GIL_LAST) {
            char text[NAME] = "";
            if (id >= f::MSG_STOLE_GIL_FIRST) {
                // Raw slot from steal emitter 0x46a940: 0xE000 | amount.
                append_number(text, NAME, gil_amount(msg.item > 0 ? static_cast<uint32_t>(msg.item) : 0));
                append(text, NAME, " gil");
            } else if (msg.item_name[0] != '\0') {
                copy_text(text, NAME, msg.item_name);
            } else {
                unnamed_item_text(msg.item, text, NAME);
            }
            l = steal_result(m, msg, "stole", text, false, now);
            l->categories |= CAT_REWARD;
        } else if (id == f::MSG_CANCEL_INTERRUPT) {
            // Only an interruption is news; "out of time" / "out of range" cancels are gambit churn.
            l = simple(m, LK_SYSTEM, &msg.a, msg.action_name, cancel_reason(id), now, false);
            l->action = msg.action;
        } else if (id >= f::MSG_SHIFT && id <= f::MSG_WHITE_WIND_DOWN) {
            l = simple(m, LK_SYSTEM, &msg.b, unit_note(id), "", now,
                       id == f::MSG_PALING_UP || id == f::MSG_SHIELD_UP || id == f::MSG_WHITE_WIND_UP);
        } else if (id >= f::MSG_CALLS_HELP && id <= f::MSG_STEALS_LOOT) {
            l = simple(m, LK_SYSTEM, &msg.a, unit_note(id), "", now, id != f::MSG_FEEDS);
        } else if (id >= f::MSG_FIELD_FIRST && id <= f::MSG_FIELD_LAST && field_note(id)[0] != '\0') {
            l = simple(m, LK_SYSTEM, nullptr, field_note(id), "", now, false);
        } else if (id <= f::MSG_TRAP_LAST) {
            l = trap(m, msg, now);
        }
        // Reserve restores (30..35) and "target too far" / "cannot reach" (8..10) repeat constantly.
        break;
    }
    return l != nullptr ? l->id : 0;
}

void model_units(model* m, uint64_t now, const unit_obs* units, uint32_t n, element_fn element, void* ctx)
{
    // New state first so attribution sees this sample's targets.
    struct before {
        tracked* t;
        uint32_t hp;
        uint32_t status;
        uint8_t seen;
    };
    before prev[TRACKED];
    uint32_t used = 0;
    for (uint32_t k = 0; k < n && used < TRACKED; ++k) {
        const unit_obs& o = units[k];
        if (o.handle == 0 || (o.flags & OBS_PRESENT) == 0) {
            continue;
        }
        tracked* t = track_get(m, o.handle);
        bool dup = false;
        for (uint32_t j = 0; j < used; ++j) {
            dup = dup || prev[j].t == t;
        }
        if (dup) {
            continue;
        }
        prev[used++] = {t, t->hp, t->status, t->seen};
        t->side = o.side;
        t->seat = o.seat;
        t->weakness = o.weakness;
        t->hp_max = o.hp_max;
        t->hp = o.hp;
        t->status = o.status;
        if ((o.flags & OBS_TARGET) != 0) {
            t->target = o.target;
            t->action_now = o.action_now;
            copy_text(t->action_name, ACTION_NAME, o.action_name);
        }
        const bool named = o.name[0] != '\0' && !(o.name[0] == '?' && o.name[1] == '\0');
        if (named && !same_text(t->name, o.name, NAME)) {
            copy_text(t->name, NAME, o.name);
        }
        t->sampled_ms = now;
    }
    // Targeted units first, so an area action's line exists before its other victims look for it.
    uint32_t order[TRACKED];
    uint32_t ordered = 0;
    for (uint32_t pass = 0; pass < 2; ++pass) {
        for (uint32_t k = 0; k < used; ++k) {
            bool aimed = false;
            for (const tracked& a : m->units) {
                aimed = aimed || (a.handle != 0 && a.handle != prev[k].t->handle && a.target == prev[k].t->handle);
            }
            if (aimed == (pass == 0)) {
                order[ordered++] = k;
            }
        }
    }
    for (uint32_t i = 0; i < ordered; ++i) {
        const uint32_t k = order[i];
        tracked& t = *prev[k].t;
        if (prev[k].seen == 0) {
            t.seen = 1;   // the first sample is a baseline
            t.absorb = 0;
            continue;
        }
        const uint32_t was_hp = prev[k].hp;
        const uint32_t was = prev[k].status;
        const bool ko_was = was_hp == 0 || (was >> f::ST_KO & 1u) != 0;
        const bool ko_now = t.hp == 0 || (t.status >> f::ST_KO & 1u) != 0;
        if (t.hp < was_hp) {
            hp_change(m, t, -static_cast<int32_t>(was_hp - t.hp), now, element, ctx);
        } else if (t.hp > was_hp && !ko_was) {
            hp_change(m, t, static_cast<int32_t>(t.hp - was_hp), now, element, ctx);
        }
        if (ko_now != ko_was) {
            t.absorb = 0;   // a number from before the KO or the revive explains nothing after it
        }
        if (ko_now && !ko_was) {
            knock_out(m, t.handle, t.side, t.seat, t.name, nullptr, now);
        } else if (ko_was && !ko_now) {
            revive(m, t, t.hp > was_hp ? static_cast<int32_t>(t.hp - was_hp) : 0, now);
        }
        const uint32_t changed = (was ^ t.status) & ~((1u << f::ST_KO) | (1u << f::ST_HP_CRITICAL));
        for (uint32_t bit = 0; bit < 32; ++bit) {
            if ((changed >> bit & 1u) != 0 && !(ko_now && bit != f::ST_KO && (t.status >> bit & 1u) == 0)) {
                status_change(m, t, bit, (t.status >> bit & 1u) != 0, now);
            }
        }
    }
    // Unclaimed hits still name the hit and its tags on the caster's line.
    for (pending& p : m->pend) {
        if (p.victim != 0 && !within(now, p.ms, PENDING_MS)) {
            if (p.counted == 0) {
                expire(m, p, now);   // a counted hit already has its line
            }
            zero_bytes(&p, sizeof(pending));
        }
    }
    for (tracked& t : m->units) {
        const uint64_t last = t.sampled_ms > t.event_ms ? t.sampled_ms : t.event_ms;
        if (t.handle != 0 && now > last && now - last > FORGET_MS) {
            zero_bytes(&t, sizeof(tracked));
        }
    }
}

void model_hold(model* m, uint32_t handle, uint64_t now)
{
    tracked* t = track_find(m, handle);
    if (t != nullptr && t->absorb != 0 && within(now, t->absorb_ms, ABSORB_MS)) {
        t->absorb_ms = now;
    }
    for (pending& p : m->pend) {
        if (p.victim == handle && handle != 0 && within(now, p.ms, PENDING_MS)) {
            p.ms = now;
        }
    }
}

void model_hint(model* m, uint32_t victim, uint8_t tags, uint64_t now)
{
    for (uint32_t k = 0; k < MERGE_LOOKBACK; ++k) {
        line* l = newest(m, k);
        if (l == nullptr) {
            break;
        }
        const uint64_t age = now >= l->touched_ms ? now - l->touched_ms : 0;
        if (age > HINT_MS) {
            break;
        }
        if (l->cls == LK_DAMAGE && (l->target == victim || (l->target_count == 0 && l->actor == victim))) {
            l->tags |= tags;
            return;
        }
    }
    m->hint_victim = victim;
    m->hint_tags = tags;
    m->hint_ms = now;
}

uint8_t outcome_tags(uint8_t outcome)
{
    switch (outcome) {
    case f::OUT_MISS: return TAG_MISS;
    case f::OUT_PARRY: return TAG_PARRY;
    case f::OUT_EVADE:
    case f::OUT_SHIELD:
    case f::OUT_EVADE_COUNTER:
    case f::OUT_SHIELD_COUNTER:
    case f::OUT_MAGICK_EVADE: return TAG_BLOCK;
    case f::OUT_IMMUNE:
    case f::OUT_SAFETY: return TAG_IMMUNE;
    case f::OUT_REFLECTED: return TAG_REFLECT;
    default: return 0;   // a hit, skipped, unknown
    }
}

uint32_t model_hit(model* m, const hit& h)
{
    const uint64_t now = h.time_ms;
    // A late delivery (a held unit, a stale bracket) must still meet the diff it explains.
    const uint64_t clock = h.delivered_ms > now ? h.delivered_ms : now;
    if (h.outcome == f::OUT_SKIPPED || h.caster.handle == 0 || h.target.handle == 0) {
        return 0;
    }
    const bool ally = allied(h.caster.side, h.target.side);
    const uint8_t no_damage = outcome_tags(h.outcome);
    const uint8_t crit = (h.flags & f::HIT_CRIT) != 0 ? static_cast<uint8_t>(TAG_CRIT) : 0;
    const uint8_t counter = (h.flags & f::HIT_COUNTER) != 0 ? static_cast<uint8_t>(F2_COUNTER) : 0;
    const int32_t mp = h.mp > 0 ? h.mp : (h.caster_mp > 0 ? h.caster_mp : 0);
    const int32_t caster_hp = h.caster.handle != h.target.handle && h.caster_hp > 0 ? h.caster_hp : 0;
    // Reflected: the amount lands on someone else, so nothing waits for the target's HP.
    if (no_damage != 0) {
        bool fresh = false;
        line* l = caster_line(m, h.outcome == f::OUT_REFLECTED && ally ? LK_HEAL : LK_DAMAGE, h.caster.handle,
                              h.caster.side, h.caster.seat, h.caster.name, h.action, h.action_name, h.target.handle,
                              now, &fresh);
        count_hits(l, fresh, 1);
        add_target(l, h.target.handle, h.target.side, h.target.seat, h.target.name);
        l->tags |= no_damage;
        l->flags2 |= counter;
        touch(l, now);
        return l->id;
    }
    const uint8_t weak = h.weak != 0 ? static_cast<uint8_t>(TAG_WEAK) : 0;
    const bool numbered = h.pinned != 0 && h.amount_count != 0;
    uint32_t line_id = 0;
    if (numbered || mp != 0 || caster_hp != 0) {
        bool heal = numbered || ally;
        for (uint32_t k = 0; k < h.amount_count && k < AMOUNTS_SHOWN && numbered; ++k) {
            heal = heal && h.amounts[k] > 0;
        }
        bool fresh = false;
        line* l = caster_line(m, heal ? LK_HEAL : LK_DAMAGE, h.caster.handle, h.caster.side, h.caster.seat,
                              h.caster.name, h.action, h.action_name, h.target.handle, now, &fresh);
        count_hits(l, fresh, 1);
        add_target(l, h.target.handle, h.target.side, h.target.seat, h.target.name);
        for (uint32_t k = 0; k < h.amount_count && k < AMOUNTS_SHOWN && numbered; ++k) {
            add_amount(l, h.amounts[k]);
        }
        if (numbered && h.more != 0) {
            l->flags2 |= F2_MORE;
        }
        if (!heal && h.target.side == SIDE_PARTY && numbered) {
            l->flags |= LF_PARTY_HIT;
        }
        l->tags |= static_cast<uint8_t>(crit | (heal ? 0 : weak));
        l->flags2 |= counter;
        if (h.mp > 0) {
            l->flags2 &= static_cast<uint8_t>(~F2_CASTER_MP);
        } else if (mp > 0 && l->mp == 0 && h.caster.handle != h.target.handle) {
            l->flags2 |= F2_CASTER_MP;
        }
        add_mp(l, mp);
        l->caster_hp += caster_hp;
        touch(l, now);
        bool revived = false;
        if (heal && numbered && h.caster.handle != h.target.handle && h.caster.side == h.target.side) {
            const line* own = revive_line(m, h.target.handle, now);
            if (own != nullptr && own != l && (own->amount_count == 0 || own->amounts[0] == h.total)) {
                take_revive(m, l, h.target.handle, 0, now);
                revived = true;   // the revive's diff is already gone
            }
        }
        if (tracked* v = track_get(m, h.target.handle)) {
            if (v->side == SIDE_NONE) {
                v->side = h.target.side;
                v->seat = h.target.seat;
                copy_text(v->name, NAME, h.target.name);
            }
            if (numbered && !revived) {
                absorb_into(v, h.total, clock);
            }
        }
        if (caster_hp != 0) {
            if (tracked* c = track_find(m, h.caster.handle)) {
                absorb_into(c, caster_hp, clock);
            }
        }
        if (numbered) {
            return l->id;
        }
        // No HP number on the target (Forge 324 shows none for a set HP): its HP change still names this hit.
        line_id = l->id;
    }
    const uint8_t counted = line_id != 0 ? 1 : 0;
    pending* slot = nullptr;
    for (pending& p : m->pend) {
        if (p.victim == h.target.handle && p.actor == h.caster.handle && p.action == h.action &&
            within(clock, p.ms, PENDING_MS)) {
            if (counted == 0 && p.counted != 0) {
                p.counted = 0;
                p.count = 1;   // the counted hits are on the line; this one is not
            } else if (counted == 0 && p.count < 0xFF) {
                ++p.count;
            }
            p.tags |= static_cast<uint8_t>(crit | weak);
            p.tags2 |= counter;
            return line_id;
        }
    }
    for (pending& p : m->pend) {
        if (p.victim == 0) {
            slot = &p;
            break;
        }
        if (slot == nullptr || p.ms < slot->ms) {
            slot = &p;   // full: the oldest goes
        }
    }
    zero_bytes(slot, sizeof(pending));
    slot->victim = h.target.handle;
    slot->actor = h.caster.handle;
    slot->side = h.caster.side;
    slot->seat = h.caster.seat;
    slot->tags = static_cast<uint8_t>(crit | weak);
    slot->tags2 = counter;
    slot->count = 1;
    slot->action = h.action;
    slot->victim_side = h.target.side;
    slot->victim_seat = h.target.seat;
    slot->counted = counted;
    slot->ms = clock != 0 ? clock : 1;
    copy_text(slot->name, NAME, h.caster.name);
    copy_text(slot->action_name, ACTION_NAME, h.action_name);
    copy_text(slot->victim_name, NAME, h.target.name);
    return line_id;
}

uint32_t model_kill(model* m, const kill& k)
{
    if (k.victim.handle == 0 || k.victim.side == SIDE_PARTY) {
        return 0;   // the reward pop-up only ever names a foe
    }
    line* l = knock_out(m, k.victim.handle, SIDE_FOE, 0, k.victim.name, nullptr, k.time_ms);
    const uint32_t ends[] = {f::ST_STONE, f::ST_XZONE};
    for (const uint32_t bit : ends) {
        if (fold_status(m, k.victim.handle, bit, k.time_ms) && l->extra[0] == 0) {
            copy_text(l->extra, NAME, ko_extra(bit));
        }
    }
    l->exp = k.exp;
    l->lp = static_cast<uint16_t>(k.lp > 0xFFFF ? 0xFFFF : k.lp);
    l->reward |= REWARD_EXP;
    if (k.chain_known != 0) {
        l->chain = k.chain;
        l->chain_level = k.chain_level;
        l->reward |= REWARD_CHAIN;
    }
    touch(l, k.time_ms);
    return l->id;
}

namespace {

line* notice(model* m, const char* name, const char* what, uint64_t now)
{
    line* l = simple(m, LK_NOTICE, nullptr, "", what, now, true);
    copy_text(l->actor_name, NAME, name);
    // Online names have one character more than actor_name holds.
    copy_text(l->body, ACTION_NAME, length(name, NAME) == NAME ? name + NAME - 1 : "");
    return l;
}

}

void model_join(model* m, const char* name, uint64_t now)
{
    notice(m, name, "", now);
    notice(m, "", "", now);
}

void model_state(model* m, uint32_t key, const char* name, const char* what, uint64_t now)
{
    line* l = nullptr;
    for (uint32_t k = 0; k < m->count && l == nullptr; ++k) {
        line* const c = newest(m, k);
        l = c->cls == LK_NOTICE && c->exp == key && recent(*c, now, LINGER_MS) ? c : nullptr;
    }
    if (what[0] == '\0') {
        if (l != nullptr) {
            l->touched_ms = 0;
        }
        return;
    }
    if (l == nullptr) {
        l = notice(m, name, what, now);
        l->exp = key;
    }
    copy_text(l->extra, NAME, what);
    touch(l, now);
}

uint32_t model_lines(const model& m, line* out, uint32_t cap)
{
    // Ring order is creation order, which is born order.
    uint32_t n = 0;
    const uint32_t first = (m.head + HISTORY - m.count) % HISTORY;
    for (uint32_t k = 0; k < m.count && n < cap; ++k) {
        const line& l = m.lines[(first + k) % HISTORY];
        if (l.id != 0) {
            out[n++] = l;
        }
    }
    return n;
}

}
