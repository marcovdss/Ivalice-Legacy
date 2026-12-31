#include "overlay/join_scene.h"

#include "overlay/font.h"
#include "overlay/hud_scene.h"
#include "overlay/theme.h"

namespace ilc::overlay {

using font::FACE_BODY;
using font::FACE_TITLE;

namespace {

constexpr float CX = 962.0f, TOP = 42.0f, NAME_EM = 31.0f, EM = 26.0f, SECOND = 44.0f;
constexpr float CROSS = 30.0f, GAP = 10.0f, APART = 54.0f, LINE_H = 4.0f;

// A D-pad with one arm lit.
void cross(batch& b, float x, float y, bool right, uint32_t lit, uint32_t rest)
{
    const float c = CROSS / 3.0f;
    solid(b, x - 2.0f, y + c - 2.0f, CROSS + 4.0f, c + 4.0f, rgba(0, 0, 0, 170), false);
    solid(b, x + c - 2.0f, y - 2.0f, c + 4.0f, CROSS + 4.0f, rgba(0, 0, 0, 170), false);
    solid(b, x + c, y, c, CROSS, rest, false);
    solid(b, x, y + c, c, c, right ? rest : lit, false);
    solid(b, x + 2.0f * c, y + c, c, c, right ? lit : rest, false);
}

void keycap(batch& b, float x, float y, const char* key)
{
    solid(b, x - 2.0f, y - 2.0f, CROSS + 4.0f, CROSS + 4.0f, rgba(0, 0, 0, 170), false);
    solid(b, x, y, CROSS, CROSS, rgba(232, 236, 246, 255), false);
    text_style st = {};
    st.core = rgba(10, 15, 30, 255);
    text(b, FACE_TITLE, x + CROSS * 0.5f, y + (CROSS - font::line_height(FACE_TITLE, 17.0f)) * 0.5f, 17.0f, key, 1, st, 0.0f, 2);
}

// `held`: 0..1 of the way there.
void answer(batch& b, float x, float y, bool yes, bool keys, float held, const char* word, const text_style& st, float w)
{
    const theme::tokens& T = theme::active();
    const float line = font::line_height(FACE_BODY, EM);
    if (keys) {
        keycap(b, x, y + (line - CROSS) * 0.5f, yes ? "Y" : "N");
    } else {
        cross(b, x, y + (line - CROSS) * 0.5f, yes, T.gold, rgba(128, 138, 164, 255));
    }
    text(b, FACE_BODY, x + CROSS + GAP, y, EM, word, 16, st);
    if (held > 0.0f) {
        solid(b, x - 1.0f, y + line + 3.0f, CROSS + GAP + w + 2.0f, LINE_H + 2.0f, rgba(0, 0, 0, 170), false);
        solid(b, x, y + line + 4.0f, (CROSS + GAP + w) * held, LINE_H, T.gold, false);
    }
}

}

void join_question(batch& b, const online::prompt_view& v, bool boss_gauge)
{
    const char* const name = reinterpret_cast<const char*>(v.name);
    const float down = boss_gauge ? hud_scene::BOSS_DY : 0.0f;
    const theme::tokens& T = theme::active();
    const text_style who = hud_scene::hud_text(T.gold), st = hud_scene::hud_text(T.core);
    constexpr const char* WANTS = " wants to join";
    const float nw = font::measure(FACE_BODY, NAME_EM, name, 32, extra_of(who, NAME_EM));
    const float ww = font::measure(FACE_BODY, NAME_EM, WANTS, 32, extra_of(st, NAME_EM));
    float x = CX - (nw + ww) * 0.5f;
    text(b, FACE_BODY, x, TOP + down, NAME_EM, name, 32, who);
    text(b, FACE_BODY, x + nw, TOP + down, NAME_EM, WANTS, 32, st);
    const float hold = font::measure(FACE_BODY, EM, "Hold", 8, extra_of(st, EM));
    const float in = font::measure(FACE_BODY, EM, "Let in", 8, extra_of(st, EM));
    const float out = font::measure(FACE_BODY, EM, "No", 8, extra_of(st, EM));
    const float all = hold + 16.0f + CROSS + GAP + in + APART + CROSS + GAP + out;
    x = CX - all * 0.5f;
    const float y = TOP + down + SECOND;
    text(b, FACE_BODY, x, y, EM, "Hold", 8, hud_scene::hud_text(rgba(176, 186, 210, 255)));
    x += hold + 16.0f;
    answer(b, x, y, true, v.keys != 0, v.yes, "Let in", st, in);
    answer(b, x + CROSS + GAP + in + APART, y, false, v.keys != 0, v.no, "No", st, out);
}

}
