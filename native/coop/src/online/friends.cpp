// See friends.h.
#include "online/friends.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <math.h>
#include <string.h>

#include "hud/snapshot_facts.h"
#include "input/input_service.h"
#include "online/gear.h"
#include "online/member.h"
#include "online/sheets.h"
#include "online/unit_facts.h"
#include "online/units_here.h"
#include "online/watch.h"
#include "runtime/probe.h"
#include "session/session.h"

namespace ilc::online {
namespace {

constexpr uint32_t SEATS = ILC_ACTIVE_SEATS_MAX;
constexpr float TOO_LATE = 4.0f;         // metres: less is walked
constexpr float TOO_LATE_STANDING = 2.5f;
constexpr uint64_t TOO_LATE_MS = 600;    // sooner than their own game gives up, mirror.cpp
constexpr uint64_t AT_ONCE_MS = 200;     // an order that starts later waited for the action before it, in both games
constexpr uint64_t OWED_MOST_MS = 300;

// Their gauge started when they chose. What the order lost on the line is given back, so both games strike together.
struct line_debt {
    uint64_t ms;            // 0 none
    uint64_t came_at;
    uint16_t action;
    bool seen;              // `before` is valid
    action_here before;
    uint64_t charged_at;    // 0 until it charges
    int32_t charged;
};

struct one_friend {
    uint32_t peer;          // 0 none
    bool away;
    bool told;              // `last` has reached them
    bool talks;
    uint8_t seat;           // NO_SEAT while they watch
    seat_record last;
    uint64_t late_at;       // since when their character is too far off, 0 it is not
    line_debt debt;
};

// What the co-op thread walks by. `who` changes with every friend who gets the seat.
struct place {
    uint32_t who;
    uint64_t heard_ms;
    uint32_t ms;
    uint32_t late_ms;       // how old it was when it came
    uint32_t rate;          // game steps per frame
    move_entry at;
};

one_friend g_friends[ILC_ONLINE_FRIENDS];
friend_counts g_counts;
place g_places[SEATS];      // game thread
bool g_places_changed = false;
uint32_t g_givings = 0;
uint64_t g_seat_at = 0;
input::snapshot g_input;    // game thread; too large for its stack

SRWLOCK g_lock = SRWLOCK_INIT;
place g_board[SEATS];

// One of each kind: a later wish takes the place of one that still waits.
struct waiting_wish {
    bool open;
    uint64_t at_ms;
    wish_record what;
};
constexpr uint32_t WISHES = WISH_USE;
waiting_wish g_wishes[SEATS][WISHES];   // under g_lock
uint64_t g_wishes_until = 0;            // game thread: none waits any more after this

volatile uint32_t g_seats = 0;
volatile uint32_t g_talking = 0;        // bit s
volatile uint32_t g_refused = 0;        // bit s

place g_seen[SEATS];        // co-op thread
walk_state g_walks[SEATS];

struct late_ones {
    session::game_reader& r;
    place_fn put;
    uint64_t now;
    bool at_once;
    uint16_t layout[PARTY_LAYOUT];
};

void put_late(void* self, const unit_here& u)
{
    const late_ones& l = *static_cast<const late_ones*>(self);
    unit_in_record who = {};
    if (!who_is(l.r, u, l.layout, &who) || who.member == NO_MEMBER) {
        return;
    }
    for (one_friend& f : g_friends) {
        if (f.peer == 0 || f.away || f.seat == NO_SEAT || !f.told || f.last.member != who.member) {
            continue;
        }
        const place& p = g_places[f.seat];
        const uint64_t since = f.late_at;
        uint32_t hp = 0;
        f.late_at = 0;
        move_entry here = {};
        if (p.heard_ms == 0 || l.now - p.heard_ms > STEER_STALE_MS || !read_place(l.r, u.actor, &here)) {
            continue;
        }
        const float x = p.at.at[0] - here.at[0];
        const float z = p.at.at[2] - here.at[2];
        const float most = l.at_once ? TOO_LATE : p.at.speed > 0 ? TOO_LATE * static_cast<float>(p.rate) : TOO_LATE_STANDING;
        if (sqrtf(x * x + z * z) <= most && fabsf(p.at.at[1] - here.at[1]) <= TOO_LATE) {
            continue;
        }
        if (!l.at_once && (since == 0 || l.now - since < TOO_LATE_MS || !l.r.u32(u.battle + hud::snapfacts::REC_HP, &hp) || hp == 0)) {
            f.late_at = since != 0 ? since : l.now;
        } else {
            alignas(16) const float at[4] = {p.at.at[0], p.at.at[1], p.at.at[2], 1};
            l.put(u.actor, at, 0, 1);
            ++g_counts.put;
        }
    }
}

void pay_line(session::game_reader& r, line_debt& d, uintptr_t actor, uint64_t now)
{
    using namespace unit_facts;
    action_here a = {};
    int32_t clock[2] = {};   // charged, charge
    if (d.ms == 0) {
        return;
    }
    if (actor == 0 || !read_action(r, actor, &a) || !r.read(actor + ACTOR_CHARGED, clock, sizeof(clock))) {
        d = {};
        return;
    }
    if (d.charged_at == 0) {
        const bool starts = d.seen && a.action == d.action && a.phase == PHASE_CHARGE &&
                            (d.before.action != a.action || d.before.target != a.target || d.before.phase > a.phase);
        d.before = a;
        d.seen = true;
        if (starts) {
            d.ms += now - d.came_at;
            d.ms = d.ms < OWED_MOST_MS ? d.ms : OWED_MOST_MS;
            d.charged_at = now;
            d.charged = clock[0];
        } else if (now - d.came_at >= AT_ONCE_MS) {
            d = {};
        }
        return;
    }
    if (a.action != d.action || a.phase != PHASE_CHARGE) {
        d = {};
    } else if (clock[0] <= d.charged || now == d.charged_at) {
        d.charged_at = now;   // the world stood
        d.charged = clock[0];
    } else {
        const int64_t owed = int64_t{clock[0] - d.charged} * static_cast<int64_t>(d.ms) / static_cast<int64_t>(now - d.charged_at);
        const int32_t full = clock[0] + owed < clock[1] ? static_cast<int32_t>(clock[0] + owed) : clock[1];
        store_game(reinterpret_cast<void*>(actor + ACTOR_CHARGED), &full, sizeof(full));
        ++g_counts.paid;
        g_counts.paid_ms += static_cast<uint32_t>(d.ms);
        d = {};
    }
}

one_friend* find(uint32_t peer)
{
    for (one_friend& f : g_friends) {
        if (peer != 0 && f.peer == peer) {
            return &f;
        }
    }
    return nullptr;
}

void clear_place(uint8_t seat)
{
    AcquireSRWLockExclusive(&g_lock);
    memset(static_cast<void*>(g_wishes[seat]), 0, sizeof(g_wishes[seat]));
    ReleaseSRWLockExclusive(&g_lock);
    __atomic_fetch_and(&g_refused, ~(1u << seat), __ATOMIC_RELAXED);
    g_places[seat] = {};
    g_places[seat].who = ++g_givings;
    g_places_changed = true;
}

void use_seats()
{
    uint32_t seats = 0;
    uint32_t talking = 0;
    for (const one_friend& f : g_friends) {
        const uint32_t seat = f.peer != 0 && !f.away && f.seat != NO_SEAT ? 1u << f.seat : 0;
        seats |= seat;
        talking |= f.talks ? seat : 0;
    }
    __atomic_store_n(&g_talking, talking, __ATOMIC_RELEASE);
    __atomic_store_n(&g_seats, seats, __ATOMIC_RELEASE);
    session::set_online_seats(seats, false);
    input::set_remote_seats(seats);
}

void give_seats(uint64_t now)
{
    uint32_t taken = 0;
    bool wanted = false;
    for (const one_friend& f : g_friends) {
        taken |= f.peer != 0 && f.seat != NO_SEAT ? 1u << f.seat : 0;
        wanted = wanted || (f.peer != 0 && !f.away && f.seat == NO_SEAT);
    }
    if (!wanted || now < g_seat_at) {
        return;
    }
    g_seat_at = now + SEAT_AGAIN_MS;
    uint32_t in_use = 0;
    if (input::snapshot_read(&g_input) && g_input.state == input::RUN_RUNNING) {
        for (uint32_t s = 1; s < SEATS; ++s) {
            const bool keyboard = (g_input.actions[s].flags & ILC_ACTF_KBM) != 0;
            in_use |= keyboard || (g_input.frames[s].flags & ILC_FRAMEF_CONNECTED) != 0 ? 1u << s : 0;
        }
    }
    for (one_friend& f : g_friends) {
        if (f.peer != 0 && !f.away && f.seat == NO_SEAT) {
            f.seat = free_seat(taken, session::seats_with_pad(), in_use);
            if (f.seat != NO_SEAT) {
                taken |= 1u << f.seat;
                clear_place(f.seat);
            }
        }
    }
    use_seats();
}

void drop_old_wishes(uint64_t now)
{
    if (g_wishes_until == 0 || now < g_wishes_until) {
        return;
    }
    g_wishes_until = 0;
    uint32_t late = 0;
    AcquireSRWLockExclusive(&g_lock);
    for (uint32_t s = 0; s < SEATS; ++s) {
        for (waiting_wish& w : g_wishes[s]) {
            late |= w.open ? 1u << s : 0;
            w.open = false;
        }
    }
    ReleaseSRWLockExclusive(&g_lock);
    __atomic_fetch_or(&g_refused, late, __ATOMIC_RELAXED);
}

void tell_refused(tell_peer_fn tell, void* self)
{
    if (__atomic_load_n(&g_refused, __ATOMIC_ACQUIRE) == 0) {
        return;
    }
    const uint32_t seats = __atomic_exchange_n(&g_refused, 0u, __ATOMIC_ACQ_REL);
    for (const one_friend& f : g_friends) {
        if (f.peer != 0 && !f.away && f.seat != NO_SEAT && (seats >> f.seat & 1) != 0) {
            record r = {};
            r.kind = REC_REFUSED;
            tell(self, f.peer, r);
        }
    }
}

void show_places()
{
    if (g_places_changed && TryAcquireSRWLockExclusive(&g_lock)) {
        memcpy(g_board, g_places, sizeof(g_board));
        ReleaseSRWLockExclusive(&g_lock);
        g_places_changed = false;
    }
}

}

uint32_t friend_seats() { return __atomic_load_n(&g_seats, __ATOMIC_ACQUIRE); }

uint32_t talking_seats() { return __atomic_load_n(&g_talking, __ATOMIC_ACQUIRE); }

void refuse_wish(uint32_t seat)
{
    if (seat < SEATS) {
        __atomic_fetch_or(&g_refused, 1u << seat, __ATOMIC_RELEASE);
    }
}

bool take_wish(uint32_t seat, wish_record* out)
{
    bool taken = false;
    AcquireSRWLockExclusive(&g_lock);
    for (uint32_t k = 0; k < WISH_ORDER && seat < SEATS && !taken; ++k) {
        waiting_wish& w = g_wishes[seat][k];
        taken = w.open;
        if (taken) {
            w.open = false;
            *out = w.what;
        }
    }
    ReleaseSRWLockExclusive(&g_lock);
    return taken;
}

uint32_t take_uses()
{
    uint32_t seats = 0;
    if (friend_seats() == 0) {
        return 0;
    }
    AcquireSRWLockExclusive(&g_lock);
    for (uint32_t s = 1; s < SEATS; ++s) {
        waiting_wish& w = g_wishes[s][WISH_USE - 1];
        seats |= w.open ? 1u << s : 0;
        w.open = false;
    }
    ReleaseSRWLockExclusive(&g_lock);
    return seats;
}

uint8_t free_seat(uint32_t taken, uint32_t with_pad, uint32_t in_use)
{
    const uint32_t rounds[] = {taken | with_pad, taken | in_use};
    for (const uint32_t not_these : rounds) {
        for (uint8_t s = 1; s < SEATS; ++s) {
            if ((not_these & (1u << s)) == 0) {
                return s;
            }
        }
    }
    return NO_SEAT;
}

void friends_clear()
{
    memset(static_cast<void*>(g_friends), 0, sizeof(g_friends));
    for (uint8_t s = 1; s < SEATS; ++s) {
        clear_place(s);
    }
    g_seat_at = 0;
    use_seats();
    show_places();
}

void friend_in(uint32_t peer)
{
    one_friend* f = find(peer);
    for (uint32_t i = 0; f == nullptr && i < ILC_ONLINE_FRIENDS; ++i) {
        f = g_friends[i].peer == 0 ? &g_friends[i] : nullptr;
    }
    if (f == nullptr) {
        return;
    }
    const uint8_t seat = f->peer == peer ? f->seat : NO_SEAT;
    *f = {peer, false, false, f->peer == peer && f->talks, seat, {}, 0, {}};
    g_seat_at = 0;
    if (seat != NO_SEAT) {
        clear_place(seat);
    }
    use_seats();
}

void friend_away(uint32_t peer)
{
    if (one_friend* const f = find(peer)) {
        f->away = true;
        use_seats();
    }
}

void friend_out(uint32_t peer)
{
    if (one_friend* const f = find(peer)) {
        *f = {};
        g_seat_at = 0;
        use_seats();
    }
}

void friend_may(uint32_t peer, bool talk)
{
    one_friend* const f = find(peer);
    if (f != nullptr && f->talks != talk) {
        f->talks = talk;
        use_seats();
    }
}

void friend_steers(uint32_t peer, const steer_record& r, uint8_t visit, uint32_t late_ms, uint32_t rate, uint64_t now)
{
    const one_friend* const f = find(peer);
    if (f == nullptr || f->away || f->seat == NO_SEAT || r.visit != visit) {
        return;
    }
    place& p = g_places[f->seat];
    if (p.heard_ms != 0 && static_cast<int32_t>(r.ms - p.ms) <= 0) {
        return;   // overtaken by a later one
    }
    p.heard_ms = now;
    p.ms = r.ms;
    p.late_ms = late_ms;
    p.rate = rate;
    p.at = {0, {r.at[0], r.at[1], r.at[2]}, r.heading, r.facing, r.speed};
    g_places_changed = true;
}

void friend_wishes(uint32_t peer, const wish_record& r, uint8_t visit, uint32_t late_ms, uint64_t now)
{
    one_friend* const f = find(peer);
    if (f == nullptr || f->away || f->seat == NO_SEAT) {
        return;
    }
    if (r.visit != visit) {
        refuse_wish(f->seat);
        return;
    }
    AcquireSRWLockExclusive(&g_lock);
    g_wishes[f->seat][r.kind - 1] = {true, now, r};
    ReleaseSRWLockExclusive(&g_lock);
    g_wishes_until = now + WISH_KEPT_MS;
    if (r.kind == WISH_ORDER) {
        f->debt = {2 * uint64_t{late_ms} + 1, now, r.what, false, {}, 0, 0};
    }
}

// NO_SEAT: not theirs to decide, and they hear of it. The extra right leaves out whom somebody else plays.
uint8_t who_decides(uint32_t peer, uint16_t member)
{
    const one_friend* const f = find(peer);
    if (f == nullptr || f->seat == NO_SEAT) {
        return NO_SEAT;
    }
    const bool own = f->told && f->last.member == member;
    const bool free = member >= ILC_CHARACTERS || (session::human_members() >> member & 1) == 0;
    if (!f->away && (own || (f->talks && free))) {
        return f->seat;
    }
    refuse_wish(f->seat);
    return NO_SEAT;
}

void friend_dresses(uint32_t peer, const gear_record& r)
{
    const uint8_t seat = who_decides(peer, r.member);
    if (seat != NO_SEAT) {
        gear_wished(seat, r);
    } else {
        watch_gear_again(r.member);
    }
}

void friend_buys(uint32_t peer, const licences_record& r)
{
    const uint8_t seat = who_decides(peer, r.member);
    if (seat != NO_SEAT) {
        licences_wished(seat, r);
    } else {
        watch_member_again(r.member);
    }
}

void friend_sets_gambits(uint32_t peer, const sheet_record& r)
{
    const uint8_t seat = who_decides(peer, r.member);
    if (seat != NO_SEAT) {
        sheet_wished(seat, r);
    } else {
        watch_sheet_again(r.member);
    }
}

void friends_catch_up(session::game_reader& r, place_fn put, uint64_t now, bool at_once)
{
    late_ones l = {r, put, now, at_once, {}};
    if (layout_here(r, l.layout)) {
        each_unit(r, put_late, &l);
    }
}

friend_counts friends_counts()
{
    const friend_counts n = g_counts;
    g_counts = {};
    return n;
}

void friends_step(session::game_reader& reader, uint64_t now, tell_peer_fn tell, void* self)
{
    give_seats(now);
    show_places();
    drop_old_wishes(now);
    tell_refused(tell, self);
    session::session_record s;
    if (!session::read(&s)) {
        return;
    }
    for (one_friend& f : g_friends) {
        if (f.peer == 0 || f.away) {
            continue;
        }
        const session::seat_entry& e = s.seat[f.seat];
        const bool theirs = f.seat != NO_SEAT && (e.flags & session::SEATF_REMOTE) != 0;
        pay_line(reader, f.debt, theirs ? e.actor : 0, now);
        seat_record now_theirs = {f.seat, theirs ? e.member : NO_MEMBER, 0};
        if (now_theirs.member != NO_MEMBER && !gambits_here(reader, now_theirs.member, &now_theirs.gambits)) {
            continue;
        }
        if (f.told && f.last.seat == now_theirs.seat && f.last.member == now_theirs.member && f.last.gambits == now_theirs.gambits) {
            continue;
        }
        record r = {};
        r.kind = REC_SEAT;
        r.seat = now_theirs;
        f.told = tell(self, f.peer, r);
        f.last = now_theirs;
    }
}

uint32_t test_friends(uint32_t seats, uint32_t talking, uint32_t uses)
{
    __atomic_store_n(&g_seats, seats, __ATOMIC_RELEASE);
    __atomic_store_n(&g_talking, talking, __ATOMIC_RELEASE);
    AcquireSRWLockExclusive(&g_lock);
    for (uint32_t s = 1; s < SEATS; ++s) {
        g_wishes[s][WISH_USE - 1].open = (uses >> s & 1) != 0;
    }
    ReleaseSRWLockExclusive(&g_lock);
    return __atomic_exchange_n(&g_refused, 0u, __ATOMIC_ACQ_REL);
}

bool friend_way(uint32_t seat, const float* here, uint64_t now, walk_order* out)
{
    if (seat == NO_SEAT || seat >= SEATS) {
        return false;
    }
    AcquireSRWLockExclusive(&g_lock);
    const place p = g_board[seat];
    ReleaseSRWLockExclusive(&g_lock);
    if (p.who != g_seen[seat].who) {
        g_walks[seat] = {};
    }
    g_seen[seat] = p;
    if (p.heard_ms == 0) {
        return false;
    }
    move_entry at = p.at;
    if (now > p.heard_ms + STEER_STALE_MS) {
        at.speed = 0;
    }
    *out = follow(g_walks[seat], at, here, gone_since(at, static_cast<int64_t>(now - p.heard_ms) + p.late_ms, p.rate), p.rate);
    return true;
}

}
