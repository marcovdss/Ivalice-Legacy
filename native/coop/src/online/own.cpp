// See own.h.
#include "online/own.h"

#include "online/mirror.h"
#include "online/roster.h"
#include "online/units_here.h"
#include "party/party.h"

namespace ilc::online {
namespace {

uint64_t g_leader_at = 0;
uint64_t g_told_at = 0;
bool g_moved = false;
uint16_t g_mine = NO_MEMBER;     // was the leader here while the host agreed
uint32_t g_seats = 0;
uint32_t g_refused = 0;
uint8_t g_gambits = 0;

void wish(const scene& s, wish_kind kind, uint16_t what, send_fn send, void* self)
{
    record out = {};
    out.kind = REC_WISH;
    out.wish = {s.area.visit, kind, what, 0, NO_MEMBER};
    send(self, out);
}

void keep_leader(session::game_reader& r, const scene& s, uint16_t leader, uint64_t now, send_fn send, void* self)
{
    if (leader == s.seat.member) {
        g_mine = leader;
        g_leader_at = 0;
    } else if (g_mine == s.seat.member) {
        g_mine = NO_MEMBER;
        g_leader_at = now + LEADER_AGAIN_MS;
        wish(s, WISH_CHARACTER, leader, send, self);
    } else if (now >= g_leader_at) {
        g_leader_at = now + LEADER_AGAIN_MS;
        if (member_stands(r, s.seat.member) || !member_stands(r, leader)) {
            party::request_change(0, s.seat.member);
        } else {
            wish(s, WISH_CHARACTER, leader, send, self);
        }
    }
}

void keep_gambits(session::game_reader& r, const scene& s, const own_calls& calls, bool hosts, send_fn send, void* self)
{
    uint8_t on = 0;
    if (!gambits_here(r, s.seat.member, &on)) {
        return;
    }
    if (hosts) {
        g_gambits = s.seat.gambits;
        if (on != g_gambits) {
            calls.gambits(static_cast<uint8_t>(s.seat.member), g_gambits);
        }
    } else if (on != g_gambits) {
        g_gambits = on;
        wish(s, WISH_GAMBITS, on, send, self);
    }
}

void steer(session::game_reader& r, const scene& s, uint64_t now, send_fn send, void* self)
{
    const uintptr_t actor = mirror_own();
    move_entry at = {};
    if (actor == 0 || !read_place(r, actor, &at)) {
        return;
    }
    const bool moves = at.speed > 0;
    if (now - g_told_at < (moves || g_moved ? STEER_MS : STEER_STANDING_MS)) {
        return;
    }
    g_told_at = now;
    g_moved = moves;
    record out = {};
    out.kind = REC_STEER;
    out.steer = {s.area.visit, static_cast<uint32_t>(now), {at.at[0], at.at[1], at.at[2]}, at.heading, at.facing, at.speed};
    send(self, out);
}

}

void own_clear()
{
    g_leader_at = 0;
    g_told_at = 0;
    g_moved = false;
    g_mine = NO_MEMBER;
    g_seats = 0;
    g_refused = 0;
    g_gambits = 0;
}

uint16_t own_member(session::game_reader& r, const scene& s)
{
    uint16_t leader = NO_MEMBER;
    const bool mine = s.seat.seat != NO_SEAT && s.seat.member != NO_MEMBER && leader_here(r, &leader) && leader == s.seat.member;
    return mine ? leader : NO_MEMBER;
}

bool own_order(session::game_reader& r, const scene& s, uint32_t source, uint32_t target, uint8_t reserve, uint16_t action, record* out)
{
    const uint16_t member = own_member(r, s);
    const scene_unit* const me = scene_find(s, mirror_number(source));
    const uint32_t at = mirror_number(target);
    if (member == NO_MEMBER || me == nullptr || me->who.member != member || (target != 0 && at == 0)) {
        return false;
    }
    *out = {};
    out->kind = REC_WISH;
    out->wish = {s.area.visit, WISH_ORDER, action, at, target != 0 ? NO_MEMBER : uint16_t{reserve}};
    return true;
}

bool own_use(session::game_reader& r, const scene& s, record* out)
{
    *out = {};
    out->kind = REC_WISH;
    out->wish = {s.area.visit, WISH_USE, 0, 0, NO_MEMBER};
    return own_member(r, s) != NO_MEMBER;
}

void own_step(session::game_reader& r, const scene& s, const own_calls& calls, uint64_t now, send_fn send, void* self)
{
    uint16_t leader = NO_MEMBER;
    const bool given = g_seats != s.seats;
    const bool refused = g_refused != s.refused;
    g_seats = s.seats;
    g_refused = s.refused;
    if (refused) {
        mirror_refused();
    }
    if (refused && s.seat.member != NO_MEMBER && !member_stands(r, s.seat.member)) {
        g_leader_at = now + DOWN_AGAIN_MS;
    } else if (refused) {
        g_leader_at = 0;
        calls.sound(SOUND_NO);
    }
    if (s.seat.seat == NO_SEAT || s.seat.member == NO_MEMBER || !leader_here(r, &leader)) {
        return;
    }
    if (given) {
        g_leader_at = 0;
    }
    keep_leader(r, s, leader, now, send, self);
    keep_gambits(r, s, calls, given || refused, send, self);
    if (leader == s.seat.member) {
        steer(r, s, now, send, self);
    }
}

}
