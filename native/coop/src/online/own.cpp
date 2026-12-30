// See own.h.
#include "online/own.h"

#include "online/mirror.h"
#include "online/units_here.h"
#include "party/party.h"

namespace ilc::online {
namespace {

uint64_t g_leader_at = 0;
uint64_t g_told_at = 0;
bool g_moved = false;

}

void own_clear()
{
    g_leader_at = 0;
    g_told_at = 0;
    g_moved = false;
}

uint16_t own_member(session::game_reader& r, const scene& s)
{
    uint16_t leader = NO_MEMBER;
    const bool mine = s.seat.seat != NO_SEAT && s.seat.member != NO_MEMBER && leader_here(r, &leader) && leader == s.seat.member;
    return mine ? leader : NO_MEMBER;
}

void own_step(session::game_reader& r, const scene& s, uint64_t now, send_fn send, void* self)
{
    uint16_t leader = NO_MEMBER;
    if (s.seat.seat == NO_SEAT || s.seat.member == NO_MEMBER || !leader_here(r, &leader)) {
        return;
    }
    if (leader != s.seat.member) {
        if (now >= g_leader_at) {
            g_leader_at = now + LEADER_AGAIN_MS;
            party::request_change(0, s.seat.member);
        }
        return;
    }
    g_leader_at = 0;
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
