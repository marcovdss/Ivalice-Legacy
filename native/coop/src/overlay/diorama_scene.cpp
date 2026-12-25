// Main menu diorama (see diorama_scene.h). Pure: no game memory, no CRT call.
#include "overlay/diorama_scene.h"

#include "hud/party_rows.h"
#include "overlay/diorama_input.h"
#include "overlay/font.h"
#include "overlay/hud_scene.h"
#include "overlay/marks.h"
#include "overlay/theme.h"

namespace ilc::overlay::diorama_scene {
namespace {

namespace dm = diorama;
using font::FACE_BODY;
using font::FACE_NUMERALS;
using font::FACE_TITLE;

constexpr float SLANT_LIST = 0.325f;      // tan 18 deg: the list's bar and band
constexpr float SLANT_CARD = 0.249f;      // tan 14 deg: the cluster edges and seat blocks
constexpr uint32_t INK = rgba(6, 8, 15, 255);
constexpr uint32_t OFF_ROW = rgba(214, 220, 238, 255);
constexpr uint32_t SOFT = rgba(205, 213, 234, 255);
constexpr uint32_t MAX_TEXT = rgba(195, 203, 224, 255);
constexpr uint32_t LEVEL_TEXT = rgba(240, 226, 191, 255);
constexpr uint32_t BADGE_TOP = rgba(26, 36, 68, 255);
constexpr uint32_t BADGE_BOTTOM = rgba(10, 16, 34, 255);
constexpr uint32_t RESERVE_TEXT = rgba(170, 179, 201, 255);
constexpr uint32_t SHADE = rgba(4, 6, 12, 255);
constexpr uint32_t FOOT_TEXT = rgba(227, 232, 244, 255);
constexpr uint32_t META_LABEL = rgba(170, 179, 201, 255);
constexpr uint32_t RULE = rgba(255, 255, 255, 56);
constexpr uint32_t KEYCAP = rgba(232, 236, 246, 255);
constexpr uint32_t KEYCAP_TEXT = rgba(10, 15, 30, 255);
constexpr uint32_t TAG_TEXT = rgba(26, 20, 8, 255);
constexpr uint32_t BADGE_STRIPS = 22;

#include "overlay/job_names.inc"

constexpr uint32_t JOB_CHARS = 24;

// The card's job: the hybrid of two different jobs, else the one job; false when the member has none.
bool job_of(uint8_t jobs, char out[JOB_CHARS])
{
    uint32_t a = jobs & 0xFu;
    uint32_t b = jobs >> 4;
    a = a <= dm::JOB_COUNT ? a : 0u;
    b = b <= dm::JOB_COUNT ? b : 0u;
    const char* name = nullptr;
    if (a != 0 && b != 0 && a != b) {
        const uint32_t lo = (a < b ? a : b) - 1u;
        const uint32_t hi = (a < b ? b : a) - 1u;
        name = HYBRID_NAMES[lo * (23u - lo) / 2u + hi - lo - 1u];
    } else if (a != 0 || b != 0) {
        name = JOB_NAMES[(a != 0 ? a : b) - 1u];
    }
    if (name == nullptr) {
        out[0] = '\0';
        return false;
    }
    uint32_t k = 0;
    for (; k + 1 < JOB_CHARS && name[k] != '\0'; ++k) {
        out[k] = name[k];
    }
    out[k] = '\0';
    return true;
}

struct line {
    char s[64];
    uint32_t n = 0;
    line() { s[0] = '\0'; }
    line& t(const char* text)
    {
        for (uint32_t k = 0; text != nullptr && text[k] != '\0' && n + 1 < sizeof(s); ++k) {
            s[n++] = text[k];
        }
        s[n] = '\0';
        return *this;
    }
    line& u(uint64_t v)
    {
        char d[24];
        uint32_t k = 0;
        do {
            d[k++] = static_cast<char>('0' + v % 10);
            v /= 10;
        } while (v != 0 && k < sizeof(d));
        while (k > 0 && n + 1 < sizeof(s)) {
            s[n++] = d[--k];
        }
        s[n] = '\0';
        return *this;
    }
};

// The left band's alpha at x: 184 at the edge, 64 at 500, 0 at 768.
uint32_t left_alpha(float x)
{
    if (x <= 500.0f) {
        return static_cast<uint32_t>(184.0f - 120.0f * x / 500.0f);
    }
    return x >= 768.0f ? 0u : static_cast<uint32_t>(64.0f - 64.0f * (x - 500.0f) / 268.0f);
}

void left_band(batch& b, float y, float h, float x1)
{
    const float a = x1 < 500.0f ? x1 : 500.0f;
    gradient_h(b, 0.0f, y, a, h, set_alpha(SHADE, 184), set_alpha(SHADE, left_alpha(a)));
    if (x1 > 500.0f) {
        gradient_h(b, 500.0f, y, x1 - 500.0f, h, set_alpha(SHADE, 64), set_alpha(SHADE, left_alpha(x1)));
    }
}

// The world darkened toward the left and the bottom, where the text sits, out to the window's edges.
void shade(batch& b, const margins& edge)
{
    const float top = 0.0f - edge.y;
    const float tall = AUTHOR_H + 2.0f * edge.y;
    const float left = 0.0f - edge.x;
    const float wide = AUTHOR_W + 2.0f * edge.x;
    if (edge.x > 0.0f) {
        gradient_h(b, left, top, edge.x, tall, set_alpha(SHADE, 184), set_alpha(SHADE, 184));
    }
    left_band(b, top, tall, 768.0f);
    gradient_v(b, left, 626.0f, wide, 216.0f, set_alpha(SHADE, 0), set_alpha(SHADE, 115));
    gradient_v(b, left, 842.0f, wide, AUTHOR_H - 842.0f, set_alpha(SHADE, 115), set_alpha(SHADE, 209));
    if (edge.y > 0.0f) {
        gradient_v(b, left, AUTHOR_H, wide, edge.y, set_alpha(SHADE, 209), set_alpha(SHADE, 209));
    }
}

void command_list(batch& b, const input& in, output* out)
{
    const theme::tokens& T = theme::active();
    const dm::menu_state& st = *in.state;
    const dm::labels_record& l = *in.labels;
    text(b, FACE_TITLE, LIST_X, LIST_HEADER_Y, 44.0f, "MAIN MENU", 16, hud_scene::hud_text(T.core));
    const uint32_t n = st.count < l.count ? st.count : l.count;
    const float a0 = b.alpha;
    for (uint32_t k = 0; k < n; ++k) {
        const float y = list_row_top(k);
        const bool on = k == st.cursor;
        if (on) {
            b.alpha = a0 * (st.focus == dm::FOCUS_PARTY ? 0.45f : 1.0f);
            const float bh = LIST_PITCH - 16.0f;
            skewed(b, LIST_X, y + 8.0f, 9.0f, bh, T.gold, T.gold, bh * SLANT_LIST);
            const float hh = LIST_PITCH - 4.0f;
            skewed(b, LIST_X + 14.0f, y + 2.0f, LIST_BAND_W, hh, set_alpha(T.gold, 97), set_alpha(T.gold, 0),
                   hh * SLANT_LIST);
            b.alpha = a0;
            out->highlight = static_cast<uint8_t>(k);
            out->highlight_y = y;
        }
        char label[dm::LABEL_CHARS];
        upper(l.text[k], label, sizeof(label));
        text(b, FACE_TITLE, LIST_X + 28.0f, y + (LIST_PITCH - font::line_height(FACE_TITLE, LIST_EM)) * 0.5f, LIST_EM,
             label, sizeof(label), hud_scene::hud_text(on ? T.core : OFF_ROW), LIST_BAND_W - 28.0f);
        ++out->rows;
    }
}

// A cut-corner hexagon (corners at 22% / 78% of the width) as thin strips, its fill a vertical gradient.
void hex(batch& b, float x, float y, float w, float h, uint32_t top, uint32_t bottom)
{
    const float sh = h / static_cast<float>(BADGE_STRIPS);
    for (uint32_t i = 0; i < BADGE_STRIPS; ++i) {
        const float mid = (static_cast<float>(i) + 0.5f) * sh;
        const float t = mid < h * 0.5f ? 1.0f - mid / (h * 0.5f) : (mid - h * 0.5f) / (h * 0.5f);
        const float inset = 0.22f * w * t;
        const float k = static_cast<float>(i) / static_cast<float>(BADGE_STRIPS - 1);
        solid(b, x + inset, y + static_cast<float>(i) * sh, w - 2.0f * inset, sh + 0.35f, mix(top, bottom, k), false);
    }
}

void level_badge(batch& b, float x, float y, uint32_t colour, uint32_t level)
{
    constexpr float W = 76.0f;
    constexpr float H = 66.0f;
    hex(b, x, y, W, H, colour, colour);
    hex(b, x + 3.0f, y + 3.0f, W - 6.0f, H - 6.0f, BADGE_TOP, BADGE_BOTTOM);
    text(b, FACE_TITLE, x + W * 0.5f, y + 9.0f, 12.0f, "LV", 2, hud_scene::hud_label(SOFT), 0.0f, 2);
    line v;
    v.u(level);
    text(b, FACE_NUMERALS, x + W * 0.5f, y + 22.0f, 34.0f, v.s, sizeof(v.s), hud_scene::hud_text(LEVEL_TEXT), 0.0f, 2);
}

void value_row(batch& b, float x, float y, const char* name, uint32_t value, uint32_t max, const uint32_t fill[2],
               uint32_t core = 0)
{
    const theme::tokens& T = theme::active();
    text(b, FACE_TITLE, x, y + 6.0f, 16.0f, name, 2, hud_scene::hud_label(SOFT));
    const float vx = x + 32.0f;
    const float w = hud_scene::grouped_number(b, vx, y, 24.0f, value, hud_scene::hud_text(core != 0 ? core : T.core), 0);
    line m;
    m.t(" / ").u(max);
    text(b, FACE_NUMERALS, vx + w, y + 7.0f, 16.0f, m.s, sizeof(m.s), hud_scene::hud_text(MAX_TEXT));
    const float gh = T.gauge_h < 6.0f ? T.gauge_h : 6.0f;
    marks::gauge(b, vx, y + 27.0f, 150.0f, gh > 2.0f ? gh : 2.0f, value, value, max != 0 ? max : 1, fill, T.g_trail);
}

void seat_block(batch& b, float x, float y, uint32_t colour, const char* glyph)
{
    constexpr float W = 40.0f;
    constexpr float H = 34.0f;
    skewed(b, x - 2.0f, y - 2.0f, W + 4.0f, H + 4.0f, INK, INK, (H + 4.0f) * SLANT_CARD);
    skewed(b, x, y, W, H, colour, colour, H * SLANT_CARD);
    text_style st = hud_scene::hud_text(INK);
    st.edge = set_alpha(st.edge, 0);
    st.shadow = set_alpha(st.shadow, 0);
    text(b, FACE_TITLE, x + W * 0.5f + H * SLANT_CARD * 0.5f,
         y + (H - font::line_height(FACE_TITLE, 23.0f)) * 0.5f, 23.0f, glyph, 2, st, 0.0f, 2);
}

constexpr float LOCK_ROOM = 34.0f;   // the name's width given up for the lock after it
constexpr float KO_ROOM = 40.0f;     // ... and for the KO tag

// The small "KO" tag after a KO member's name, outlined text in the critical colour; returns its width.
float ko_tag(batch& b, float x, float y, float em)
{
    const theme::tokens& T = theme::active();
    return text(b, FACE_TITLE, x, y, em, "KO", 3, hud_scene::hud_label(T.hp_critical));
}

// A padlock in the box (x, y, s, s): ink outline, then the shackle and the body in `c`, an ink keyhole.
void lock(batch& b, float x, float y, float s, uint32_t c)
{
    const float t = s * 0.14f;
    const float o = 1.5f;
    const float bx = x + s * 0.1f;
    const float by = y + s * 0.45f;
    const float bw = s * 0.8f;
    const float bh = s * 0.55f;
    const float sx0 = x + s * 0.24f;
    const float sx1 = x + s * 0.76f - t;
    const float sy = y + s * 0.08f;
    for (uint32_t pass = 0; pass < 2; ++pass) {
        const float g = pass == 0 ? o : 0.0f;
        const uint32_t k = pass == 0 ? INK : c;
        solid(b, sx0 - g, sy - g, sx1 + t - sx0 + 2.0f * g, t + 2.0f * g, k, false);
        solid(b, sx0 - g, sy - g, t + 2.0f * g, by - sy + 2.0f * g, k, false);
        solid(b, sx1 - g, sy - g, t + 2.0f * g, by - sy + 2.0f * g, k, false);
        solid(b, bx - g, by - g, bw + 2.0f * g, bh + 2.0f * g, k, false);
    }
    solid(b, x + s * 0.44f, by + bh * 0.28f, s * 0.12f, bh * 0.42f, INK, false);
}

uint32_t colour_of(const dm::member_card& m)
{
    return m.seat != 0 && m.colour != 0 ? m.colour : theme::active().gambit_ally;
}

bool selected(const input& in, const dm::member_card& m)
{
    return in.state->focus == dm::FOCUS_PARTY && in.state->member_cursor >= 0 &&
           static_cast<uint8_t>(in.state->member_cursor) == m.slot;
}

bool marked(const input& in, const dm::member_card& m)
{
    return in.state->page == diorama_input::PAGE_PARTY && in.state->marked >= 0 &&
           static_cast<uint8_t>(in.state->marked) == m.slot;
}

void cluster(batch& b, const input& in, uint32_t k, output* out)
{
    const theme::tokens& T = theme::active();
    const dm::active_card& a = in.party->active[k];
    const dm::member_card& m = a.m;
    const float x0 = cluster_x(k);
    const float y0 = CLUSTER_TOP;
    const uint32_t c = colour_of(m);
    uint8_t parts = 0;
    const bool sel = selected(in, m);
    const bool mark = marked(in, m);
    if (sel || mark) {
        skewed(b, x0 + 6.0f, y0, CLUSTER_W + 20.0f, CLUSTER_H, set_alpha(c, mark ? 150 : 107), set_alpha(c, 0),
               CLUSTER_H * SLANT_CARD);
        parts |= sel ? PART_SELECTED : 0;
    }
    if (mark) {
        skewed(b, x0 + 6.0f, y0 + CLUSTER_H + 2.0f, CLUSTER_W, 4.0f, c, set_alpha(c, 0), 4.0f * SLANT_CARD);
        out->marked |= static_cast<uint16_t>(1u << k);
    }
    const float eh = CLUSTER_H - 8.0f;
    skewed(b, x0 - 1.5f, y0 + 2.5f, (sel ? 11.0f : 4.0f) + 3.0f, eh + 3.0f, INK, INK, (eh + 3.0f) * SLANT_CARD);
    skewed(b, x0, y0 + 4.0f, sel ? 11.0f : 4.0f, eh, c, c, eh * SLANT_CARD);
    char glyph[2] = {m.seat != 0 ? static_cast<char>('0' + m.seat) : 'G', '\0'};
    seat_block(b, x0 + 20.0f, y0 + 5.0f, c, glyph);
    parts |= PART_SEAT;
    const bool targeted = (m.flags & dm::MF_TARGETED) != 0;
    const bool ko = card_ko(m);
    char job[JOB_CHARS];
    const bool has_job = job_of(m.jobs, job);
    const float top = has_job ? 32.0f : 40.0f;
    const float name_y = has_job ? y0 - 1.0f : y0 + 2.0f;
    const float lock_y = has_job ? y0 + 4.0f : y0 + 12.0f;
    if (m.name[0] != '\0') {
        char name[dm::NAME_CHARS];
        upper(m.name, name, sizeof(name));
        const float room = CLUSTER_W - 74.0f - (targeted ? LOCK_ROOM : 0.0f) - (ko ? KO_ROOM : 0.0f);
        const text_style st = hud_scene::hud_text(targeted || ko ? T.hp_critical : T.core);
        // A long name shrinks to fit (`top` at most, 22 at least). Its width is linear in em plus a fixed per-glyph gap,
        // so two measures give the em that fits exactly; half a unit under it absorbs rounding.
        float em = top;
        const float wt = font::measure(FACE_TITLE, top, name, sizeof(name), extra_of(st, top));
        if (wt > room) {
            const float w20 = font::measure(FACE_TITLE, 20.0f, name, sizeof(name), extra_of(st, 20.0f));
            const float slope = (wt - w20) / (top - 20.0f);
            em = slope > 0.0f ? (room - (wt - top * slope)) / slope - 0.5f : 22.0f;
            em = em < 22.0f ? 22.0f : (em > top ? top : em);
            while (em > 22.0f && font::measure(FACE_TITLE, em, name, sizeof(name), extra_of(st, em)) > room) {
                em -= 0.5f;   // small-text tracking below its pixel threshold is not linear
            }
        }
        const float w = text(b, FACE_TITLE, x0 + 74.0f, name_y + (top - em) * 0.5f, em, name, sizeof(name), st, room);
        parts |= PART_NAME;
        float after = x0 + 74.0f + w + 10.0f;
        if (ko) {
            after += ko_tag(b, after, lock_y + 2.0f, 18.0f) + 8.0f;
        }
        if (targeted) {
            lock(b, after, lock_y, 24.0f, T.hp_critical);
            parts |= PART_TARGETED;
        }
    } else if (targeted) {
        lock(b, x0 + 74.0f, lock_y, 24.0f, T.hp_critical);
        parts |= PART_TARGETED;
    }
    if (has_job) {
        text(b, FACE_BODY, x0 + 76.0f, y0 + 31.0f, 16.0f, job, sizeof(job), hud_scene::hud_text(LEVEL_TEXT),
             CLUSTER_W - 76.0f);
    }
    level_badge(b, x0 + 20.0f, y0 + 52.0f, c, m.level);
    parts |= PART_LEVEL;
    const float vx = x0 + 108.0f;
    const uint32_t max = hud_scene::effective_max(m.hp_max, m.status);
    const uint8_t step = hud_scene::hp_step_of(m.hp, m.hp_max, m.status);
    uint32_t hp_fill[2] = {T.g_hp[0], T.g_hp[1]};
    if (step >= hud_scene::HP_CRIT) {
        hp_fill[0] = T.g_low[0];
        hp_fill[1] = T.g_low[1];
    } else if (step == hud_scene::HP_WARNING) {
        hp_fill[0] = mix(T.hp_warn, rgba(255, 255, 255, 255), 0.25f);
        hp_fill[1] = T.hp_warn;
    }
    value_row(b, vx, y0 + 52.0f, "HP", m.hp, max, hp_fill, ko ? T.hp_critical : 0u);
    parts |= PART_HP;
    if ((m.flags & dm::MF_MP) != 0) {
        value_row(b, vx, y0 + 88.0f, "MP", m.mp > 0 ? static_cast<uint32_t>(m.mp) : 0u,
                  m.mp_max > 0 ? static_cast<uint32_t>(m.mp_max) : 0u, T.g_mp);
        parts |= PART_MP;
    }
    if ((m.flags & dm::MF_LP) != 0) {
        const float ly = y0 + 122.0f;
        text(b, FACE_TITLE, vx, ly + 5.0f, 16.0f, "LP", 2, hud_scene::hud_label(SOFT));
        hud_scene::grouped_number(b, vx + 32.0f, ly, 22.0f, m.lp, hud_scene::hud_text(T.core), 0);
        parts |= PART_LP;
    }
    const float by = y0 + 150.0f;
    float sx = x0 + 20.0f;
    hud::party_rows::status_pick picks[dm::PICKS];
    const uint32_t have = m.pick_count < dm::PICKS ? m.pick_count : dm::PICKS;
    for (uint32_t i = 0; i < have; ++i) {
        picks[i] = hud::party_rows::status_pick{a.picks[i].id, a.picks[i].group, {0, 0}, a.picks[i].seconds};
    }
    const uint32_t shown = hud::party_rows::cycle_overflow(picks, have, CLUSTER_STATUSES, in.now);
    constexpr float BOX = 22.0f;
    uint8_t drawn = 0;
    for (uint32_t i = 0; i < shown; ++i) {
        if (sx + BOX > x0 + CLUSTER_W) {
            break;
        }
        sx += hud_scene::status_mark(b, in.icon_set, in.theme_icons, sx, by + 2.0f, picks[i].id, picks[i].seconds, BOX) +
              8.0f;
        ++drawn;
    }
    out->parts[k] = parts;
    out->statuses[k] = drawn;
}

void reserve_card(batch& b, const input& in, uint32_t k, output* out)
{
    const theme::tokens& T = theme::active();
    const dm::member_card& m = in.party->reserve[k];
    const float x = CARD_X;
    const float y = card_top(k);
    uint8_t parts = 0;
    const bool sel = selected(in, m);
    const bool mark = marked(in, m);
    if (sel || mark) {
        skewed(b, x + 4.0f, y - 4.0f, CARD_W, 92.0f, set_alpha(T.gold, mark ? 140 : 90), set_alpha(T.gold, 0),
               92.0f * SLANT_CARD);
        parts |= sel ? PART_SELECTED : 0;
    }
    if (mark) {
        skewed(b, x + 4.0f, y + 88.0f, CARD_W, 3.0f, T.gold, set_alpha(T.gold, 0), 3.0f * SLANT_CARD);
        out->marked |= static_cast<uint16_t>(1u << (dm::ACTIVE_MAX + k));
    }
    skewed(b, x, y, 3.0f, 84.0f, sel ? T.gold : T.gambit_ally, sel ? T.gold : T.gambit_ally, 84.0f * SLANT_CARD);
    const bool targeted = (m.flags & dm::MF_TARGETED) != 0;
    const bool ko = card_ko(m);
    if (m.name[0] != '\0') {
        char name[dm::NAME_CHARS];
        upper(m.name, name, sizeof(name));
        const uint32_t core = targeted || ko ? T.hp_critical : (sel ? T.gold : T.core);
        const float w = text(b, FACE_TITLE, x + 26.0f, y, 26.0f, name, sizeof(name), hud_scene::hud_text(core),
                             CARD_W - 26.0f - (targeted ? LOCK_ROOM : 0.0f) - (ko ? KO_ROOM : 0.0f));
        parts |= PART_NAME;
        float after = x + 26.0f + w + 8.0f;
        if (ko) {
            after += ko_tag(b, after, y + 6.0f, 15.0f) + 6.0f;
        }
        if (targeted) {
            lock(b, after, y + 5.0f, 18.0f, T.hp_critical);
            parts |= PART_TARGETED;
        }
    } else if (targeted) {
        lock(b, x + 26.0f, y + 5.0f, 18.0f, T.hp_critical);
        parts |= PART_TARGETED;
    }
    char job[JOB_CHARS];
    line lv;
    if (job_of(m.jobs, job)) {
        lv.t("Lv ").u(m.level).t("  ").t(job);
    } else {
        lv.t("Reserve  Lv ").u(m.level);
    }
    text(b, FACE_BODY, x + 26.0f, y + 30.0f, 16.0f, lv.s, sizeof(lv.s), hud_scene::hud_text(RESERVE_TEXT));
    parts |= PART_LEVEL;
    // The numerals face has digits and '/' only: the labels use the body face.
    text(b, FACE_BODY, x + 26.0f, y + 56.0f, 14.0f, "HP", 3, hud_scene::hud_text(RESERVE_TEXT));
    line hp;
    hp.u(m.hp).t(" / ").u(hud_scene::effective_max(m.hp_max, m.status));
    text(b, FACE_NUMERALS, x + 50.0f, y + 54.0f, 18.0f, hp.s, sizeof(hp.s), hud_scene::hud_text(ko ? T.hp_critical : SOFT));
    parts |= PART_HP;
    if ((m.flags & dm::MF_MP) != 0) {
        text(b, FACE_BODY, x + 176.0f, y + 56.0f, 14.0f, "MP", 3, hud_scene::hud_text(RESERVE_TEXT));
        line mp;
        mp.u(m.mp > 0 ? static_cast<uint32_t>(m.mp) : 0u);
        text(b, FACE_NUMERALS, x + 200.0f, y + 54.0f, 18.0f, mp.s, sizeof(mp.s), hud_scene::hud_text(SOFT));
        parts |= PART_MP;
    }
    out->card_parts[k] = parts;
}

text_style flat(uint32_t core)
{
    text_style st = hud_scene::hud_text(core);
    st.edge = set_alpha(st.edge, 0);
    st.shadow = set_alpha(st.shadow, 0);
    return st;
}

const char* key_text(uint8_t key)
{
    switch (key) {
    case KEY_A: return "A";
    case KEY_B: return "B";
    case KEY_Y: return "Y";
    case KEY_X: return "X";
    default: return "";
    }
}

const char* label_text(uint8_t label)
{
    switch (label) {
    case HL_SELECT: return "Select";
    case HL_BACK: return "Back";
    case HL_CLOSE: return "Close";
    case HL_TOGGLE: return "Toggle";
    case HL_SWAP: return "Swap";
    case HL_CANCEL: return "Cancel";
    case HL_REMOVE: return "Remove";
    default: return "";
    }
}

constexpr float KEY_EM = 17.0f;
constexpr float CAP_MIN = 34.0f;
constexpr float CAP_ARROWS = 56.0f;

float cap_width(uint8_t key)
{
    if (key == KEY_LEFT_RIGHT) {
        return CAP_ARROWS;
    }
    const char* k = key_text(key);
    const float w = font::measure(FACE_TITLE, KEY_EM, k, 4, extra_of(flat(KEYCAP_TEXT), KEY_EM)) + 16.0f;
    return w > CAP_MIN ? w : CAP_MIN;
}

float hint_width(const hint& h)
{
    const char* l = label_text(h.label);
    return cap_width(h.key) + 8.0f + font::measure(FACE_BODY, HINT_EM, l, 8, extra_of(hud_scene::hud_text(FOOT_TEXT), HINT_EM));
}

void draw_hint(batch& b, float x, const hint& h)
{
    const float cw = cap_width(h.key);
    solid(b, x, HINTS_Y, cw, HINT_H, KEYCAP, false);
    if (h.key == KEY_LEFT_RIGHT) {
        const text_style st = flat(KEYCAP_TEXT);
        const float s = 20.0f;
        const float y = HINTS_Y + (HINT_H - s) * 0.5f;
        if (!icon(b, font::ICON_CHEVRON_LEFT, x + 6.0f, y, s, st) || !icon(b, font::ICON_CHEVRON_RIGHT, x + cw - 6.0f - s, y, s, st)) {
            text(b, FACE_TITLE, x + cw * 0.5f, HINTS_Y + (HINT_H - font::line_height(FACE_TITLE, KEY_EM)) * 0.5f,
                 KEY_EM, "< >", 4, st, 0.0f, 2);
        }
    } else {
        text(b, FACE_TITLE, x + cw * 0.5f, HINTS_Y + (HINT_H - font::line_height(FACE_TITLE, KEY_EM)) * 0.5f, KEY_EM,
             key_text(h.key), 2, flat(KEYCAP_TEXT), 0.0f, 2);
    }
    text(b, FACE_BODY, x + cw + 8.0f, HINTS_Y + (HINT_H - font::line_height(FACE_BODY, HINT_EM)) * 0.5f, HINT_EM,
         label_text(h.label), 8, hud_scene::hud_text(FOOT_TEXT));
}

// A label in the small grey title face, bottom-aligned with the numbers' line; returns the width.
float meta_label(batch& b, float x, const char* s)
{
    const float y = META_Y + font::line_height(FACE_NUMERALS, META_EM) - font::line_height(FACE_TITLE, META_LABEL_EM) - 2.0f;
    return text(b, FACE_TITLE, x, y, META_LABEL_EM, s, 8, hud_scene::hud_label(META_LABEL));
}

float meta_number(batch& b, float x, uint32_t v, const text_style& st)
{
    char d[12];
    const uint32_t n = hud_scene::format_u(v, d, sizeof(d));
    return text(b, FACE_NUMERALS, x, META_Y, META_EM, d, n, st);
}

// h:mm:ss with the digits in the numerals face and the colons in the body face (the numerals face may lack ':').
float meta_time(batch& b, float x, const dm::footer_record& f, const text_style& st)
{
    char t[16];
    const uint32_t n = play_time(f.hours, f.minutes, f.seconds, t, sizeof(t));
    float w = 0.0f;
    uint32_t k = 0;
    while (k < n) {
        uint32_t e = k;
        const bool colon = t[k] == ':';
        while (e < n && (t[e] == ':') == colon) {
            ++e;
        }
        w += text(b, colon ? FACE_BODY : FACE_NUMERALS, x + w, META_Y, META_EM, t + k, e - k, st);
        k = e;
    }
    return w;
}

const dm::member_card* active_at(const dm::party_record& p, int8_t slot)
{
    for (uint32_t k = 0; slot >= 0 && k < p.active_count && k < dm::ACTIVE_MAX; ++k) {
        if (p.active[k].m.slot == static_cast<uint8_t>(slot)) {
            return &p.active[k].m;
        }
    }
    return nullptr;
}

void footer(batch& b, const input& in, output* out)
{
    const theme::tokens& T = theme::active();
    const dm::footer_record* f = in.footer;
    const dm::menu_state& st = *in.state;
    const char* help = nullptr;
    const bool party_page = st.page == diorama_input::PAGE_PARTY;
    char ask[PROMPT_CHARS];
    const bool pending = party_page && swap_prompt(*in.party, st.marked, ask, sizeof(ask)) != 0;
    const dm::member_card* under = party_page ? active_at(*in.party, st.member_cursor) : nullptr;
    if (pending) {
        help = ask;   // over the game's help: it names the member the next A pairs with
        out->footer |= FB_HELP_OURS;
    } else if (under != nullptr && (under->flags & dm::MF_TARGETED) != 0) {
        help = TARGETED_HELP;   // why A and X buzz on this member
        out->footer |= FB_HELP_OURS;
    } else if (f != nullptr && (f->flags & dm::FT_HELP) != 0 && f->help[0] != '\0') {
        help = f->help;
        out->footer |= FB_HELP_GAME;
    } else if (party_page) {
        help = PARTY_HELP;
        out->footer |= FB_HELP_OURS;
    } else if (st.focus == dm::FOCUS_LIST && in.labels != nullptr && st.cursor < in.labels->count) {
        help = command_help(in.labels->text_id[st.cursor]);
        out->footer |= help != nullptr ? FB_HELP_OURS : 0;
    }
    float help_w = 0.0f;
    if (help != nullptr) {
        solid(b, FOOT_X, HELP_Y, HELP_TAG, HELP_TAG, T.gold, false);
        text(b, FACE_TITLE, FOOT_X + HELP_TAG * 0.5f, HELP_Y + (HELP_TAG - font::line_height(FACE_TITLE, 22.0f)) * 0.5f,
             22.0f, "?", 2, flat(TAG_TEXT), 0.0f, 2);
        out->help_x = FOOT_X + HELP_TAG + 12.0f;
        help_w = HELP_TAG + 12.0f +
                 text(b, FACE_BODY, out->help_x, HELP_Y + (HELP_TAG - font::line_height(FACE_BODY, HELP_EM)) * 0.5f,
                      HELP_EM, help, dm::HELP_CHARS, hud_scene::hud_text(FOOT_TEXT), HELP_W);
    }
    if (f != nullptr && (f->flags & (dm::FT_GIL | dm::FT_STEPS | dm::FT_TIME)) != 0) {
        const text_style num = hud_scene::hud_text(T.core);
        float x = FOOT_X;
        bool first = true;
        const auto gap = [&]() {
            x += first ? 0.0f : META_GAP;
            first = false;
        };
        if ((f->flags & dm::FT_GIL) != 0) {
            gap();
            x += meta_label(b, x, "GIL") + 8.0f;
            x += meta_number(b, x, f->gil, num);
            out->footer |= FB_GIL;
        }
        if ((f->flags & dm::FT_STEPS) != 0) {
            gap();
            x += meta_label(b, x, "STEPS") + 8.0f;
            x += meta_number(b, x, f->steps, num);
            out->footer |= FB_STEPS;
        }
        if ((f->flags & dm::FT_TIME) != 0) {
            gap();
            x += meta_label(b, x, "TIME") + 8.0f;
            x += meta_time(b, x, *f, num);
            out->footer |= FB_TIME;
        }
        out->meta_right = x;
        const float rule_w = x - FOOT_X > help_w ? x - FOOT_X : help_w;
        solid(b, FOOT_X, RULE_Y, rule_w, 2.0f, RULE, false);
        out->footer |= FB_RULE;
    }
    hint hs[HINTS_MAX];
    const uint32_t n = hints_of(st.page, st.focus, pending, hs, !party_page || under != nullptr);
    float total = 0.0f;
    for (uint32_t k = 0; k < n; ++k) {
        total += hint_width(hs[k]) + (k != 0 ? HINT_GAP : 0.0f);
    }
    float x = HINTS_RIGHT - total;
    out->hints_left = n != 0 ? x : 0.0f;
    for (uint32_t k = 0; k < n; ++k) {
        draw_hint(b, x, hs[k]);
        x += hint_width(hs[k]) + HINT_GAP;
    }
    out->hints = static_cast<uint8_t>(n);
    out->footer |= n != 0 ? FB_HINTS : 0;
}

}  // namespace

bool card_ko(const diorama::member_card& m)
{
    return m.hp == 0 && m.hp_max != 0;
}

float list_row_top(uint32_t row)
{
    return LIST_TOP + static_cast<float>(row) * LIST_PITCH + (row >= LIST_GAP_AFTER ? LIST_GAP : 0.0f);
}

float cluster_x(uint32_t index)
{
    return CLUSTER_LEFT + static_cast<float>(index) * CLUSTER_PITCH;
}

float card_top(uint32_t index)
{
    return CARD_TOP + static_cast<float>(index) * CARD_PITCH;
}

uint32_t upper(const char* in, char* out, uint32_t cap)
{
    if (cap == 0) {
        return 0;
    }
    uint32_t n = 0;
    for (; in != nullptr && in[n] != '\0' && n + 1 < cap; ++n) {
        const char ch = in[n];
        out[n] = ch >= 'a' && ch <= 'z' ? static_cast<char>(ch - 'a' + 'A') : ch;
    }
    out[n] = '\0';
    return n;
}

uint32_t hints_of(uint8_t page, uint8_t focus, bool marked, hint out[HINTS_MAX], bool remove_ok)
{
    uint32_t n = 0;
    if (page == diorama_input::PAGE_PARTY) {
        out[n++] = hint{KEY_A, marked ? HL_SWAP : HL_SELECT};
        if (!marked && remove_ok) {
            out[n++] = hint{KEY_X, HL_REMOVE};
        }
        out[n++] = hint{KEY_B, marked ? HL_CANCEL : HL_BACK};
        return n;
    }
    out[n++] = hint{KEY_A, HL_SELECT};
    out[n++] = hint{KEY_B, HL_BACK};
    if (page == diorama_input::PAGE_TOP && focus == dm::FOCUS_LIST) {
        out[n++] = hint{KEY_Y, HL_CLOSE};   // the top page's close shortcut; in the Licenses member pick it backs out
    }
    return n;
}

uint32_t play_time(uint32_t hours, uint32_t minutes, uint32_t seconds, char* out, uint32_t cap)
{
    if (cap == 0) {
        return 0;
    }
    hours = hours > dm::facts::PLAY_HOURS_MAX ? dm::facts::PLAY_HOURS_MAX : hours;
    minutes = minutes > 59 ? 59 : minutes;
    seconds = seconds > 59 ? 59 : seconds;
    char t[12];
    uint32_t n = 0;
    char d[4];
    uint32_t k = 0;
    do {
        d[k++] = static_cast<char>('0' + hours % 10);
        hours /= 10;
    } while (hours != 0 && k < sizeof(d));
    while (k > 0) {
        t[n++] = d[--k];
    }
    t[n++] = ':';
    t[n++] = static_cast<char>('0' + minutes / 10);
    t[n++] = static_cast<char>('0' + minutes % 10);
    t[n++] = ':';
    t[n++] = static_cast<char>('0' + seconds / 10);
    t[n++] = static_cast<char>('0' + seconds % 10);
    const uint32_t m = n < cap - 1 ? n : cap - 1;
    for (uint32_t i = 0; i < m; ++i) {
        out[i] = t[i];
    }
    out[m] = '\0';
    return m;
}

uint32_t swap_prompt(const dm::party_record& p, int8_t marked, char* out, uint32_t cap)
{
    if (cap == 0) {
        return 0;
    }
    out[0] = '\0';
    const dm::member_card* m = nullptr;
    bool active = false;
    for (uint32_t k = 0; marked >= 0 && k < p.active_count && k < dm::ACTIVE_MAX && m == nullptr; ++k) {
        if (p.active[k].m.slot == static_cast<uint8_t>(marked)) {
            m = &p.active[k].m;
            active = true;
        }
    }
    for (uint32_t k = 0; marked >= 0 && k < p.reserve_count && k < dm::RESERVE_MAX && m == nullptr; ++k) {
        if (p.reserve[k].slot == static_cast<uint8_t>(marked)) {
            m = &p.reserve[k];
        }
    }
    if (m == nullptr) {
        return 0;
    }
    line l;
    l.t(active ? "Choose a reserve member to swap with " : "Choose an active member to swap with ")
        .t(m->name[0] != '\0' ? m->name : "this member")
        .t(".");
    const uint32_t n = l.n < cap - 1 ? l.n : cap - 1;
    for (uint32_t k = 0; k < n; ++k) {
        out[k] = l.s[k];
    }
    out[n] = '\0';
    return n;
}

const char* command_help(uint16_t text_id)
{
    switch (text_id) {
    case 0x4B3: return "Choose who joins the active party.";
    case 0x4B4: return "View a party member's status.";
    case 0x4B5: return "Spend LP on a party member's License Board.";
    case 0x4B6: return "Change a party member's equipment.";
    case 0x4B9: return "Set up a party member's gambits.";
    default: return nullptr;
    }
}

float fade(uint64_t opened_ms, uint64_t now_ms)
{
    if (opened_ms == 0 || now_ms <= opened_ms) {
        return opened_ms == 0 ? 1.0f : 0.0f;
    }
    const uint64_t age = now_ms - opened_ms;
    return age >= dm::FADE_MS ? 1.0f : static_cast<float>(age) / static_cast<float>(dm::FADE_MS);
}

bool compose(batch& b, const input& in, output* out)
{
    output o = {};
    o.highlight = 0xFF;
    if (in.state == nullptr || in.labels == nullptr || in.party == nullptr) {
        if (out != nullptr) {
            *out = o;
        }
        return false;
    }
    const uint32_t start = b.count();
    const uint32_t refused = b.refused();
    const float a0 = b.alpha;
    b.alpha = a0 * fade(in.state->opened_ms, in.now);
    shade(b, in.edge);
    command_list(b, in, &o);
    const uint32_t actives = in.party->active_count < dm::ACTIVE_MAX ? in.party->active_count : dm::ACTIVE_MAX;
    for (uint32_t k = 0; k < actives; ++k) {
        cluster(b, in, k, &o);
        ++o.clusters;
    }
    const uint32_t reserves = in.party->reserve_count < dm::RESERVE_MAX ? in.party->reserve_count : dm::RESERVE_MAX;
    if (reserves != 0) {
        text(b, FACE_TITLE, CARD_X, CARD_TOP - 40.0f, 18.0f, "RESERVE", 8, hud_scene::hud_label(RESERVE_TEXT));
    }
    for (uint32_t k = 0; k < reserves; ++k) {
        reserve_card(b, in, k, &o);
        ++o.cards;
    }
    footer(b, in, &o);
    b.alpha = a0;
    o.quads = b.count() - start;
    o.refused = b.refused() != refused ? 1 : 0;
    if (out != nullptr) {
        *out = o;
    }
    return o.quads != 0;
}

}  // namespace ilc::overlay::diorama_scene
