// See film.h.
#include "online/film.h"

namespace ilc::online {
namespace {

constexpr uintptr_t IMAGE_VA = 0x120000;       // VA
constexpr uintptr_t PLAYER = 0x1F81218;        // VA: pointer
constexpr uint32_t PLAYER_NUMBER = 0;          // u32
constexpr uint32_t PLAYER_STATE = 4;           // u32, film_state

constexpr uintptr_t STATE = 0x184860;          // VA: () -> film_state
constexpr uintptr_t LOAD = 0x1848A0;           // VA: (number)
constexpr uintptr_t LOADED = 0x184880;         // VA: ()
constexpr uintptr_t START = 0x1848C0;          // VA: ()
constexpr uintptr_t STOP = 0x1848E0;           // VA: (fade)
constexpr uintptr_t HUD = 0x2E1C40;            // VA: (show, group)
constexpr uintptr_t MUSIC_SETTING = 0x2DDC70;  // VA: () -> 0 to 100
constexpr uintptr_t VOLUME = 0x1DBA60;         // VA: (float 0 to 1, kind)
constexpr uintptr_t FADE = 0x2EFA70;           // VA: (slot, frames, in, white)

constexpr uint32_t HUD_ALL = 4;
constexpr int32_t MUSIC = 1;
constexpr int32_t SCREEN = 0;
constexpr int32_t FADE_FRAMES = 15;
constexpr uint64_t LOADS_MOST_MS = 10000;
constexpr uint64_t RUNS_OUT_MS = 3000;         // the host's film has ended by itself
constexpr uint64_t LATE_MOST_MS = 10000;       // it began while this friend's area still loaded

enum film_state : int32_t { FILM_NONE = 0, FILM_LOADS = 1, FILM_READY = 2, FILM_RUNS = 3, FILM_NEARLY_OVER = 4, FILM_FADES = 6 };
enum film_place : uint8_t { NOTHING, LOADS, RUNS, ENDS };

struct {
    film_place place;
    uint8_t number;            // the one loaded here
    uint32_t seen;
    uint32_t heard;
    uint64_t heard_at;
    uint64_t late;             // how long after the host's this one began
    uint64_t since;
    uint64_t over_at;          // 0 the host still watches
} g;

film_record g_told = {NO_FILM, FILM_OVER};

void end(const film_calls& calls, bool loads)
{
    calls.volume(static_cast<float>(calls.music_setting()) / 100.0f, MUSIC);
    calls.hud(1, HUD_ALL);
    // A film fades to black by itself. An area that loads fades in on its own.
    if (!loads) {
        calls.fade(SCREEN, FADE_FRAMES, 1, 0);
    }
    g.place = NOTHING;
}

}

film_calls film_calls_at(uintptr_t image_base)
{
    const uintptr_t slide = image_base - IMAGE_VA;
    film_calls c = {};
    c.state = reinterpret_cast<decltype(c.state)>(STATE + slide);
    c.load = reinterpret_cast<decltype(c.load)>(LOAD + slide);
    c.loaded = reinterpret_cast<decltype(c.loaded)>(LOADED + slide);
    c.start = reinterpret_cast<decltype(c.start)>(START + slide);
    c.stop = reinterpret_cast<decltype(c.stop)>(STOP + slide);
    c.hud = reinterpret_cast<decltype(c.hud)>(HUD + slide);
    c.music_setting = reinterpret_cast<decltype(c.music_setting)>(MUSIC_SETTING + slide);
    c.volume = reinterpret_cast<decltype(c.volume)>(VOLUME + slide);
    c.fade = reinterpret_cast<decltype(c.fade)>(FADE + slide);
    return c;
}

bool film_here(session::game_reader& r, bool at_title, film_record* out)
{
    uintptr_t player = 0;
    uint32_t number = NO_FILM;
    uint32_t state = FILM_NONE;
    if (!at_title && r.ptr(r.global(PLAYER), &player) && player != 0) {
        r.u32(player + PLAYER_NUMBER, &number);
        r.u32(player + PLAYER_STATE, &state);
    }
    film_record here = {g_told.number, g_told.how == FILM_PLAYS ? FILM_OVER : g_told.how};
    if ((state == FILM_RUNS || state == FILM_NEARLY_OVER) && number < NO_FILM) {
        here = {static_cast<uint8_t>(number), FILM_PLAYS};
    } else if (g_told.how == FILM_PLAYS && (state == FILM_FADES || at_title)) {
        here.how = FILM_CUT;
    }
    if (here.number == g_told.number && here.how == g_told.how) {
        return false;
    }
    g_told = here;
    *out = here;
    return true;
}

bool film_told() { return g_told.how == FILM_PLAYS; }

void film_step(const scene& s, bool shown, bool loads, const film_calls& calls, uint64_t now)
{
    const bool other = s.film.number != g.number;
    const bool plays = shown && s.film.how == FILM_PLAYS && !other;
    if (s.films != g.heard) {
        g.heard = s.films;
        g.heard_at = now;
    }
    // One film can follow another at once: its news waits until this one is off the screen.
    if (g.place == NOTHING) {
        const uint64_t late = now - g.heard_at;
        const bool wanted = s.films != g.seen && s.film.how == FILM_PLAYS && late < LATE_MOST_MS;
        if (wanted && !shown) {
            return;
        }
        g.seen = s.films;
        // A film this game plays for itself is left alone.
        if (wanted && calls.state() == FILM_NONE) {
            calls.load(s.film.number);
            g.number = s.film.number;
            g.place = LOADS;
            g.late = late;
            g.since = now;
            g.over_at = 0;
        }
        return;
    }
    const int32_t state = calls.state();
    if (state == FILM_NONE) {
        if (g.place == LOADS) {
            g.place = NOTHING;
        } else {
            end(calls, loads);
        }
        return;
    }
    if (g.place == LOADS) {
        if (state == FILM_LOADS && now - g.since < LOADS_MOST_MS) {
            calls.loaded();
        } else if (!plays || state != FILM_READY) {
            calls.stop(1);
            g.place = ENDS;
        } else {
            calls.hud(0, HUD_ALL);
            calls.volume(0.0f, MUSIC);
            calls.start();
            g.place = RUNS;
        }
        return;
    }
    if (g.place == RUNS && !plays) {
        g.over_at = g.over_at != 0 ? g.over_at : now;
        if (!shown || other || s.film.how == FILM_CUT || now - g.over_at >= RUNS_OUT_MS + g.late) {
            calls.stop(1);
            g.place = ENDS;
        }
    }
}

bool film_busy()
{
    return g.place != NOTHING;
}

}
