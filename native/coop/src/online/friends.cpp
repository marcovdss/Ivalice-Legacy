// See friends.h.
#include "online/friends.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <string.h>

#include "input/input_service.h"
#include "session/session.h"

namespace ilc::online {
namespace {

constexpr uint32_t SEATS = ILC_ACTIVE_SEATS_MAX;

struct one_friend {
    uint32_t peer;          // 0 none
    bool away;
    bool told;              // `last` has reached them
    uint8_t seat;           // NO_SEAT while they watch
    seat_record last;
};

// What the co-op thread walks by. `who` changes with every friend who gets the seat.
struct place {
    uint32_t who;
    uint64_t heard_ms;
    uint32_t ms;
    move_entry at;
};

one_friend g_friends[ILC_ONLINE_FRIENDS];
place g_places[SEATS];      // game thread
bool g_places_changed = false;
uint32_t g_givings = 0;
uint64_t g_seat_at = 0;
input::snapshot g_input;    // game thread; too large for its stack

SRWLOCK g_lock = SRWLOCK_INIT;
place g_board[SEATS];

place g_seen[SEATS];        // co-op thread
walk_state g_walks[SEATS];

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
    g_places[seat] = {};
    g_places[seat].who = ++g_givings;
    g_places_changed = true;
}

void use_seats()
{
    uint32_t seats = 0;
    for (const one_friend& f : g_friends) {
        seats |= f.peer != 0 && !f.away && f.seat != NO_SEAT ? 1u << f.seat : 0;
    }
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

void show_places()
{
    if (g_places_changed && TryAcquireSRWLockExclusive(&g_lock)) {
        memcpy(g_board, g_places, sizeof(g_board));
        ReleaseSRWLockExclusive(&g_lock);
        g_places_changed = false;
    }
}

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
    *f = {peer, false, false, seat, {}};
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

void friend_steers(uint32_t peer, const steer_record& r, uint8_t visit, uint64_t now)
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
    p.at = {0, {r.at[0], r.at[1], r.at[2]}, r.heading, r.facing, r.speed};
    g_places_changed = true;
}

void friends_step(uint64_t now, tell_peer_fn tell, void* self)
{
    give_seats(now);
    show_places();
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
        const seat_record now_theirs = {f.seat, theirs ? e.member : NO_MEMBER};
        if (f.told && f.last.seat == now_theirs.seat && f.last.member == now_theirs.member) {
            continue;
        }
        record r = {};
        r.kind = REC_SEAT;
        r.seat = now_theirs;
        f.told = tell(self, f.peer, r);
        f.last = now_theirs;
    }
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
    *out = follow(g_walks[seat], at, here);
    return true;
}

}
