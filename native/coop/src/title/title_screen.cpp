// See title_screen.h.
#include "title/title_screen.h"

#include "control/control.h"
#include "focus/focus.h"
#include "ilc/version.h"
#include "overlay/diorama_input.h"
#include "overlay/font.h"
#include "overlay/hud_scene.h"
#include "overlay/overlay.h"
#include "overlay/theme.h"
#include "patch/patch_engine.h"
#include "runtime/log.h"
#include "title/title_facts.h"
#include "title/title_link.h"
#include "title/title_menu.h"

namespace ilc::title::screen {
namespace {

using namespace overlay;
namespace di = overlay::diorama_input;

enum row_id : uint32_t { ROW_NEW = 0, ROW_LOAD, ROW_HOST, ROW_JOIN, ROW_TRIAL, ROW_EXIT };

struct row {
    const char* name;
    choice what;
    bool needs_save;
};
constexpr row LIST[] = {{"NEW GAME", NEW_GAME, false}, {"LOAD GAME", LOAD_GAME, true}, {"HOST GAME", LOAD_GAME, true},
                        {"JOIN GAME", STAY, false}, {"TRIAL MODE", TRIAL_MODE, false}, {"EXIT", EXIT, false}};
static_assert(sizeof(LIST) / sizeof(LIST[0]) == ROWS);

constexpr uint64_t INTRO_MS = 600;
constexpr uint64_t LIST_MS = 200;
constexpr uint64_t PROMPT_MS = 8000;     // the script reads no button before its menu; one that waits longer gets the line
constexpr uint64_t DRAWN_MS = 1000;      // no frame of ours for this long: the game's menu comes back
constexpr uint64_t STATE_MS = 1000;      // the game thread's word is this fresh, or nothing is drawn
constexpr uint64_t STILL_MS = 500;       // no tick for this long: the game stood still
constexpr uint64_t AWAY_MS = 3000;       // a page is never covered longer than this
constexpr uint64_t DEAF_MS = 3000;       // no controller and no keyboard read for this long: the game's menu comes back

constexpr uint32_t SOUND_CURSOR = 1;     // NOTADDR
constexpr uint32_t SOUND_CONFIRM = 2;    // NOTADDR
constexpr uint32_t SOUND_BACK = 3;       // NOTADDR

enum mode : uint32_t { OFF = 0, WARM = 1, COVER = 2 };

// One word for the render thread: mode 2 bits, shown and list 10 bits each (of 1000), cursor 4, gone 8, prompt 10.
volatile uint64_t g_word = 0;
volatile uint64_t g_word_ms = 0;
volatile uint64_t g_drawn_ms = 0;
uintptr_t g_base = 0;        // 0: not attached

struct state {
    uint64_t since;          // the title's pictures came up
    uint64_t list_since;
    uint64_t first_list;
    uint64_t away_since;     // a choice was made; 0 none
    uint64_t heard_ms;
    uint32_t cursor, gone;
    uint32_t held;           // the id of the fade that keeps the title black under the new game's settings; 0 none
    bool list, uncovered, leaving;
};
state g_s = {};
bool g_stock = false;        // the game's own menu ran on this title: its pages are not ours to cover
uint64_t g_step_ms = 0;
uint64_t g_woke_ms = 0;      // the game stood still until then

enum said : uint32_t { SAID_TAKEN = 1, SAID_BACK_DRAW = 2, SAID_BACK_INPUT = 4, SAID_STOCK = 8, SAID_LEFT = 16, SAID_BACK_OFF = 32, SAID_WAITS = 64 };
volatile uint32_t g_said = 0;
volatile uint32_t g_choice = 0;          // the row last chosen + 1
uint32_t g_told = 0;
bool g_told_art = false;

template <typename T>
T global(uintptr_t va)
{
    return *reinterpret_cast<const volatile T*>(g_base + (va - facts::IMAGE_VA));
}

bool at_title()
{
    if (g_base == 0 || global<uint64_t>(facts::LOGO) == 0) {
        return false;
    }
    const uint32_t location = global<uint32_t>(facts::LOCATION_ID);
    return location == facts::TITLE || location == facts::TITLE_AGAIN;
}

bool pictures_up()
{
    return global<uint16_t>(facts::PICTURE_PAINTING) == facts::PICTURE_PLAYS || global<uint16_t>(facts::PICTURE_LOGO) == facts::PICTURE_PLAYS;
}

void say(uint32_t bit)
{
    __atomic_or_fetch(&g_said, bit, __ATOMIC_RELAXED);
}

bool recent(uint64_t stamp, uint64_t now, uint64_t limit)
{
    return stamp != 0 && (now <= stamp || now - stamp <= limit);
}

float ramp(uint64_t from, uint64_t now, uint64_t length)
{
    return from == 0 || now <= from ? 0.0f : now - from >= length ? 1.0f : static_cast<float>(now - from) / static_cast<float>(length);
}

void publish(mode m, float shown, float list, uint64_t now, float prompt = 0.0f)
{
    const uint32_t gone = link::joining() ? ~(1u << ROW_JOIN) : g_s.gone;
    const uint64_t w = m | static_cast<uint64_t>(shown * 1000.0f + 0.5f) << 2 | static_cast<uint64_t>(list * 1000.0f + 0.5f) << 12 |
                       static_cast<uint64_t>(g_s.cursor & 0xFu) << 22 | static_cast<uint64_t>(gone & 0xFFu) << 26 |
                       static_cast<uint64_t>(prompt * 1000.0f + 0.5f) << 34;
    __atomic_store_n(&g_word, w, __ATOMIC_RELEASE);
    __atomic_store_n(&g_word_ms, now, __ATOMIC_RELEASE);
}

bool usable()
{
    return art::ready() != nullptr && menu_ready() && overlay::usable() && patch::current_mode() == patch::MODE_LIVE &&
           control::current_state() == control::STATE_ON;
}

uint32_t row_of(uint32_t games_row, uint32_t gone)
{
    const uint32_t row = games_row == 1 ? ROW_LOAD : games_row == 2 ? ROW_TRIAL : ROW_NEW;
    return (gone >> row & 1u) != 0 ? static_cast<uint32_t>(ROW_NEW) : row;
}

void open_list(uint64_t now)
{
    g_s.gone = 0;
    for (uint32_t k = 0; k < ROWS; ++k) {
        g_s.gone |= LIST[k].needs_save && !menu_has_saves() ? 1u << k : 0u;
    }
    g_s.cursor = link::forget_host() ? static_cast<uint32_t>(ROW_HOST) : link::join_said() ? static_cast<uint32_t>(ROW_JOIN)
                                                                                           : row_of(menu_first_row(), g_s.gone);
    g_s.list = true;
    g_s.list_since = now;
    g_s.first_list = g_s.first_list == 0 ? now : g_s.first_list;
    g_s.heard_ms = now;
    g_s.away_since = 0;
    g_s.uncovered = false;
    if (g_s.held != 0) {
        fade(true);
        g_s.held = 0;
    }
    say(SAID_TAKEN);
}

void choose(uint64_t now)
{
    const choice c = LIST[g_s.cursor].what;
    sound(SOUND_CONFIRM);
    link::clear_join();
    if (c == STAY) {
        link::join();
        __atomic_store_n(&g_choice, g_s.cursor + 1u, __ATOMIC_RELEASE);
        return;
    }
    if (!menu_choose(c)) {
        return;
    }
    if (g_s.cursor == ROW_HOST) {
        link::host_after_load();
    }
    __atomic_store_n(&g_choice, g_s.cursor + 1u, __ATOMIC_RELEASE);
    g_s.list = false;
    g_s.away_since = now;
    g_s.leaving = c == EXIT;
    if (c == NEW_GAME) {
        fade(false);      // the script fades for the other pages itself
        g_s.held = fade_id();
    }
}

void input(uint64_t now)
{
    uint8_t cmds[3];
    const uint32_t n = di::player_commands(now, cmds);
    for (uint32_t k = 0; k < n && g_s.list; ++k) {
        const uint8_t what = cmds[k] & di::CMD_MASK;
        if (link::joining()) {
            if (what == di::CMD_BACK) {
                sound(SOUND_BACK);
                link::stop_joining();
            }
        } else if (what == di::CMD_UP || what == di::CMD_DOWN) {
            const uint32_t to = next_row(g_s.cursor, g_s.gone, what == di::CMD_DOWN, (cmds[k] & di::CMD_REPEAT) != 0);
            if (to != g_s.cursor) {
                g_s.cursor = to;
                link::clear_join();
                sound(SOUND_CURSOR);
            }
        } else if (what == di::CMD_CONFIRM) {
            choose(now);
        }
    }
}

void left()
{
    if (g_s.held != 0 && g_s.held == fade_id()) {
        drop_fade();
    }
    if (g_s.since != 0) {
        say(SAID_LEFT);
    }
    g_s = state{};
    g_stock = false;
    menu_leave();   // the logo outlives the title by some frames
    link::clear_join();
}

}

bool up()
{
    return at_title();
}

bool waits_for_world()
{
    return at_title() && !g_stock && g_s.list && menu_open() && link::joining();
}

void attach(uintptr_t image_base, const wchar_t* x64_dir)
{
    g_base = image_base;
    menu_attach(image_base);
    art::attach(x64_dir);
}

void test_base(uintptr_t image_base)
{
    g_base = image_base;
    menu_attach(image_base);
}

void step(uint64_t now)
{
    menu_step();
    if (!at_title()) {
        if (__atomic_load_n(&g_word, __ATOMIC_RELAXED) != 0 || g_stock) {
            left();
            publish(OFF, 0.0f, 0.0f, now);
            __atomic_store_n(&g_word, uint64_t{0}, __ATOMIC_RELEASE);
        }
        return;
    }
    if (!recent(g_step_ms, now, STILL_MS)) {
        g_woke_ms = now;
    }
    g_step_ms = now;
    const bool woke = recent(g_woke_ms, now, DRAWN_MS);
    const bool comes_back = g_s.first_list != 0 && (!g_s.list || recent(g_s.list_since, now, DRAWN_MS));   // from a page, where nothing of ours is drawn
    const bool shown = recent(__atomic_load_n(&g_drawn_ms, __ATOMIC_ACQUIRE), now, DRAWN_MS) || (woke && menu_open()) || comes_back;
    const bool hears = woke || !menu_open() || di::player_connected(now) || focus::running_unfocused();
    g_s.heard_ms = hears ? now : g_s.heard_ms;
    const bool deaf = menu_open() && g_s.list && !recent(g_s.heard_ms, now, DEAF_MS);
    if (menu_foreign() && !g_stock) {
        link::forget_host();
        say(SAID_STOCK);
        g_stock = true;
    }
    if (g_stock || !usable() || !shown || deaf) {
        if (menu_open()) {
            say(!usable() ? SAID_BACK_OFF : deaf ? SAID_BACK_INPUT : SAID_BACK_DRAW);
            g_stock = true;
        }
        if (g_stock) {
            link::stop_joining();
            if (g_s.held != 0 && g_s.held == fade_id()) {
                drop_fade();
            }
            g_s = state{};
        }
        menu_own(false);
        publish(usable() && !g_stock ? WARM : OFF, 0.0f, 0.0f, now);
        return;
    }
    menu_own(true);
    if (g_s.since == 0) {
        if (!menu_open() && !pictures_up()) {
            publish(WARM, 0.0f, 0.0f, now);
            return;
        }
        g_s.since = now;
    }
    if (menu_open() && !g_s.list) {
        open_list(now);
    }
    if (g_s.list) {
        input(now);
    }
    const float dark = g_s.leaving ? black(facts::EXIT_FADE_SLOT) : black(0);
    if (g_s.away_since != 0 && !g_s.leaving && (dark >= 1.0f || !recent(g_s.away_since, now, AWAY_MS))) {
        g_s.uncovered = true;
    }
    if (g_s.uncovered && g_s.held == 0 && dark > 0.0f && fading_in()) {
        g_s.uncovered = false;
        g_s.away_since = 0;
    }
    if (g_s.uncovered) {
        publish(WARM, 0.0f, 0.0f, now);
        return;
    }
    const float list = g_s.list || g_s.away_since != 0 ? ramp(g_s.list_since, now, LIST_MS) : 0.0f;
    const float prompt = ramp(g_s.since + PROMPT_MS, g_s.first_list != 0 ? g_s.first_list : now, LIST_MS) *
                         (1.0f - ramp(g_s.first_list, now, LIST_MS));
    if (prompt > 0.0f) {
        say(SAID_WAITS);
    }
    publish(COVER, ramp(g_s.since, now, INTRO_MS) * (1.0f - dark), list, now, prompt);
}

void log_step()
{
    const uint32_t art_state = art::state();
    if (!g_told_art && art_state != art::READING) {
        g_told_art = true;
        log::line l;
        switch (art_state) {
        case art::READY: l.s("title: pictures read in ").u(art::took_ms()).s(" ms"); break;
        case art::NO_FILE: l.s("title: no title picture file, the game keeps its own title"); break;
        case art::BAD_FILE: l.s("title: the title picture file is damaged, the game keeps its own title"); break;
        case art::NO_LOGO: l.s("title: the game's logo was not found in its archive, the game keeps its own title"); break;
        default: l.s("title: the pictures could not be read (").u(art_state).s("), the game keeps its own title"); break;
        }
        log::post(art_state == art::READY ? log::INFO : log::WARNING, l);
    }
    const uint32_t now_said = __atomic_load_n(&g_said, __ATOMIC_RELAXED);
    const uint32_t fresh = now_said & ~g_told;
    g_told = now_said;
    if ((fresh & SAID_TAKEN) != 0) {
        log::post(log::INFO, "title: our menu is open in place of the game's");
    }
    if ((fresh & SAID_WAITS) != 0) {
        log::post(log::INFO, "title: no menu 8 seconds after the picture, asking for a button");
    }
    if ((fresh & SAID_STOCK) != 0) {
        log::post(log::INFO, "title: the game opened its own menu, ours was not ready");
    }
    if ((fresh & SAID_BACK_DRAW) != 0) {
        log::post(log::WARNING, "title: our screen stopped being drawn, the game's own menu is back");
    }
    if ((fresh & SAID_BACK_OFF) != 0) {
        log::post(log::WARNING, "title: co-op or its drawing was switched off, the game's own menu is back");
    }
    if ((fresh & SAID_BACK_INPUT) != 0) {
        log::post(log::WARNING, "title: no controller or keyboard was read, the game's own menu is back");
    }
    const uint32_t made = __atomic_exchange_n(&g_choice, 0u, __ATOMIC_ACQ_REL);
    if (made != 0) {
        log::line l;
        log::post(log::INFO, l.s("title: chosen ").s(LIST[made - 1].name));
    }
    if ((fresh & SAID_LEFT) != 0) {
        log::post(log::INFO, "title: left");
        __atomic_and_fetch(&g_said, ~now_said, __ATOMIC_RELAXED);
        g_told = 0;
    }
}

bool begin(uint64_t now, look* out, bool* empty)
{
    const uint64_t w = __atomic_load_n(&g_word, __ATOMIC_ACQUIRE);
    uint32_t m = static_cast<uint32_t>(w & 3u);
    if (m == OFF || !recent(__atomic_load_n(&g_word_ms, __ATOMIC_ACQUIRE), now, STATE_MS) || art::ready() == nullptr) {
        return false;
    }
    *out = {static_cast<float>(w >> 2 & 0x3FFu) / 1000.0f, static_cast<float>(w >> 12 & 0x3FFu) / 1000.0f,
            static_cast<uint32_t>(w >> 22 & 0xFu), static_cast<uint32_t>(w >> 26 & 0xFFu),
            static_cast<float>(w >> 34 & 0x3FFu) / 1000.0f, {}};
    link::sentence(out->status);
    *empty = m == WARM;
    return true;
}

void drawn(bool ok, uint64_t now)
{
    if (ok) {
        __atomic_store_n(&g_drawn_ms, now, __ATOMIC_RELEASE);
    }
}

uint32_t next_row(uint32_t cursor, uint32_t gone, bool down, bool repeat)
{
    uint32_t at = cursor;
    for (uint32_t k = 0; k < ROWS; ++k) {
        if (repeat && at == (down ? ROWS - 1 : 0)) {
            return cursor;
        }
        at = (at + (down ? 1u : ROWS - 1u)) % ROWS;
        if ((gone >> at & 1u) == 0) {
            return at;
        }
    }
    return cursor;
}

void compose(batch& b, const look& l, const art::sheet& s, const margins& edge)
{
    constexpr uint32_t BLACK = rgba(0, 0, 0, 255);
    constexpr uint32_t REST = rgba(214, 220, 238, 255);
    constexpr uint32_t GONE = rgba(118, 124, 142, 255);
    constexpr uint32_t QUIET = rgba(150, 158, 180, 255);
    constexpr float SLANT = 0.325f;
    constexpr float LOGO_X = 96.0f, LOGO_Y = 110.0f, LOGO_SCALE = 0.54f, NAME_EM = 45.0f;
    constexpr float LIST_X = 124.0f, LIST_Y = 560.0f, PITCH = 52.0f, EM = 38.0f, BAND = 330.0f, STATUS_EM = 26.0f;
    const theme::tokens& T = theme::active();
    b.alpha = 1.0f;
    solid(b, -edge.x - 1.0f, -edge.y - 1.0f, AUTHOR_W + 2.0f * edge.x + 2.0f, AUTHOR_H + 2.0f * edge.y + 2.0f, BLACK, false);
    b.alpha = l.shown;
    const auto place = [&](const art::part& p, float x, float y, float w) {
        const float uv[4] = {static_cast<float>(p.x) / static_cast<float>(s.w), static_cast<float>(p.y) / static_cast<float>(s.h),
                             static_cast<float>(p.x + p.w) / static_cast<float>(s.w), static_cast<float>(p.y + p.h) / static_cast<float>(s.h)};
        sprite(b, x, y, w, w * static_cast<float>(p.h) / static_cast<float>(p.w), uv, rgba(255, 255, 255, 255));
    };
    place(s.painting, s.x + edge.x, s.y, s.width);
    const float logo_w = static_cast<float>(s.logo.w) * LOGO_SCALE;
    place(s.logo, LOGO_X, LOGO_Y, logo_w);
    text_style name = hud_scene::hud_text(T.gold);
    name.tracking = 0.13f;
    text(b, font::FACE_TITLE, LOGO_X + logo_w * 0.5f, LOGO_Y + static_cast<float>(s.logo.h) * LOGO_SCALE + 6.0f, NAME_EM, "IVALICE LEGACY", 32,
         name, 0.0f, 2);
    text(b, font::FACE_BODY, 70.0f, 1014.0f, 20.0f, ILC_MOD_VERSION, 48, hud_scene::hud_text(QUIET));
    const float text_at = (PITCH - font::line_height(font::FACE_TITLE, EM)) * 0.5f;
    b.alpha = l.shown * l.prompt;
    if (b.alpha > 0.0f) {
        text(b, font::FACE_TITLE, LIST_X, LIST_Y + text_at, EM, "PRESS ANY BUTTON", 32, hud_scene::hud_text(REST));
    }
    b.alpha = l.shown * l.list;
    for (uint32_t k = 0; k < ROWS && b.alpha > 0.0f; ++k) {
        const float y = LIST_Y + static_cast<float>(k) * PITCH;
        const bool gone = (l.gone >> k & 1u) != 0;
        if (k == l.cursor) {
            skewed(b, LIST_X - 28.0f, y + 8.0f, 9.0f, PITCH - 16.0f, T.gold, T.gold, (PITCH - 16.0f) * SLANT);
            skewed(b, LIST_X - 14.0f, y + 2.0f, BAND, PITCH - 4.0f, set_alpha(T.gold, 97), set_alpha(T.gold, 0), (PITCH - 4.0f) * SLANT);
        }
        text(b, font::FACE_TITLE, LIST_X, y + text_at, EM, LIST[k].name, 32,
             hud_scene::hud_text(gone ? GONE : k == l.cursor ? T.core : REST));
    }
    if (l.status[0] != '\0' && b.alpha > 0.0f) {
        text(b, font::FACE_BODY, LIST_X, LIST_Y + static_cast<float>(ROWS) * PITCH + 16.0f, STATUS_EM, l.status, STATUS_MAX, hud_scene::hud_text(REST));
    }
    b.alpha = 1.0f;
}

}
