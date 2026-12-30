// See walk.h.
#include "online/walk.h"

#include <math.h>

#include "movement/steering.h"

namespace ilc::online {
namespace {

constexpr float AHEAD = 1.0f;            // metres in front of a moving unit's last known place
constexpr float HASTE_MOST = 1.6f;       // times the host's speed
constexpr float START_AT = 0.5f;         // a unit that stands is corrected from here
constexpr float STOP_AT = 0.15f;
constexpr float JUMP_STANDING = 3.0f;
constexpr float JUMP_MOVING = 6.0f;      // one second of running
constexpr float OTHER_FLOOR = 4.0f;      // height is only compared, walking follows the ground
constexpr double SAME_WAY = 0.35;        // radians: the body looks where it walks

bool same_way(float a, float b)
{
    return fabs(movement::wrap(static_cast<double>(a) - b)) < SAME_WAY;
}

}

walk_order walk(walk_state& w, const move_entry& host, const float* here)
{
    const bool moving = host.speed > 0;
    float x = host.at[0] - here[0];
    float z = host.at[2] - here[2];
    const float off = sqrtf(x * x + z * z);
    walk_order out = {false, {host.at[0], host.at[1], host.at[2]}, host.heading, host.facing, 0};
    w.pace = moving ? host.speed : w.pace;
    const float most = moving ? JUMP_MOVING : w.pace > 0 ? JUMP_STANDING : START_AT;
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
    x += AHEAD * sinf(host.heading);
    z += AHEAD * cosf(host.heading);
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

}
