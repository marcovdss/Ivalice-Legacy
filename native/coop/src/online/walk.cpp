// See walk.h.
#include "online/walk.h"

#include <math.h>
#include <string.h>

#include "movement/steering.h"

namespace ilc::online {
namespace {

constexpr float AHEAD = 1.0f;            // metres in front of a moving unit's last known place
constexpr float HASTE_MOST = 2.5f;       // times the host's speed
constexpr float FOLLOW_HASTE = 1.6f;
constexpr int64_t GUESSED_MOST_MS = 150; // further ahead a turn or a stop costs more than the guess gains
constexpr int64_t GUESSED_LESS_MS = 30;
constexpr float STEPS_PER_MS = 0.06f;
constexpr float START_AT = 0.5f;         // a unit that stands is corrected from here
constexpr float STOP_AT = 0.15f;
constexpr float JUMP_STANDING = 3.0f;
constexpr float JUMP_MOVING = 6.0f;      // one second of running
constexpr float OTHER_FLOOR = 4.0f;      // height is only compared, walking follows the ground
constexpr double SAME_WAY = 0.35;        // radians: the body looks where it walks
constexpr float FOLLOW_MOST = static_cast<float>(movement::RUN_STEP) * FOLLOW_HASTE;
constexpr float ASTRAY = 3.0f;
constexpr uint64_t ASTRAY_MS = 1000;

bool same_way(float a, float b)
{
    return fabs(movement::wrap(static_cast<double>(a) - b)) < SAME_WAY;
}

}

float gone_since(const move_entry& host, int64_t age_ms, uint32_t rate)
{
    const int64_t ms = age_ms - GUESSED_LESS_MS;
    const int64_t counted = ms < 0 ? 0 : ms < GUESSED_MOST_MS ? ms : GUESSED_MOST_MS;
    return host.speed * STEPS_PER_MS * static_cast<float>(counted) * static_cast<float>(rate);
}

walk_order walk(walk_state& w, const move_entry& host, const float* here, float ahead, uint32_t rate)
{
    const bool moving = host.speed > 0;
    float x = host.at[0] - here[0];
    float z = host.at[2] - here[2];
    const float off = sqrtf(x * x + z * z);
    walk_order out = {false, false, {host.at[0], host.at[1], host.at[2]}, host.heading, host.facing, 0};
    w.pace = moving ? host.speed : w.pace;
    const float most = moving ? JUMP_MOVING * static_cast<float>(rate) : w.pace > 0 ? JUMP_STANDING * static_cast<float>(rate) : START_AT;
    if (off > (w.placed ? most : STOP_AT) || fabsf(host.at[1] - here[1]) > OTHER_FLOOR) {
        w.placed = true;
        w.coming = false;
        out.jump = true;
        out.speed = host.speed;
        return out;
    }
    w.placed = true;
    if (!moving) {
        w.coming = off > (w.coming ? STOP_AT : START_AT);
        if (w.coming) {
            out.heading = out.facing = atan2f(x, z);
            out.speed = w.pace;
        }
        return out;
    }
    w.coming = false;
    x += (ahead + AHEAD) * sinf(host.heading);
    z += (ahead + AHEAD) * cosf(host.heading);
    const float left = sqrtf(x * x + z * z);
    if (left < STOP_AT) {
        return out;
    }
    out.heading = atan2f(x, z);
    out.facing = same_way(host.heading, host.facing) ? out.heading : host.facing;
    const float haste = left / AHEAD;
    out.speed = host.speed * (haste < HASTE_MOST ? haste : HASTE_MOST);
    return out;
}

walk_order follow(walk_state& w, const move_entry& theirs, const float* here, float ahead, uint32_t rate)
{
    w.placed = true;
    walk_order out = walk(w, theirs, here, ahead, rate);
    if (out.jump) {
        const float x = theirs.at[0] - here[0];
        const float z = theirs.at[2] - here[2];
        const bool under = sqrtf(x * x + z * z) < STOP_AT;   // another floor: only the way there helps, and nobody knows it here
        out.jump = false;
        out.heading = out.facing = under ? theirs.heading : atan2f(x, z);
        out.speed = under ? 0 : FOLLOW_MOST;
    }
    out.speed = out.speed < FOLLOW_MOST ? out.speed : FOLLOW_MOST;
    return out;
}

bool astray(trail& t, const move_entry& host, const float* here, uint64_t now)
{
    if (t.count == 0 || now - t.taken_ms >= TRAIL_MS) {
        memcpy(t.at[t.next], here, sizeof(t.at[0]));
        t.next = (t.next + 1) % TRAIL;
        t.count += t.count < TRAIL ? 1 : 0;
        t.taken_ms = now;
    }
    for (uint32_t i = 0; i < t.count; ++i) {
        const float x = host.at[0] - t.at[i][0];
        const float z = host.at[2] - t.at[i][2];
        if (x * x + z * z <= ASTRAY * ASTRAY && fabsf(host.at[1] - t.at[i][1]) <= OTHER_FLOOR) {
            t.astray_ms = 0;
            return false;
        }
    }
    t.astray_ms = t.astray_ms != 0 ? t.astray_ms : now;
    if (now - t.astray_ms < ASTRAY_MS) {
        return false;
    }
    t = {};
    return true;
}

}
