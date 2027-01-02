// See music.h.
#include "online/music.h"

#include "session/game_facts.h"

namespace ilc::online {
namespace {

namespace gf = session::facts;

constexpr uintptr_t TRACK = 0x215EF44;         // VA: s32, -1 none
constexpr uintptr_t CHANGES = 0x22CBA58;       // VA: pointer, set while a change runs
constexpr uintptr_t SLOTS = 0x22CB9F0;         // VA: u8 state, u8 track
constexpr uint32_t SLOT_BYTES = 0x18;
constexpr uint32_t SLOT_COUNT = 4;
constexpr uint8_t SLOT_FREE = 0;
constexpr uint8_t SLOT_READY = 5;

constexpr uintptr_t CHANGE = 0x3614E0;         // VA
constexpr uintptr_t FADE_OUT = 0x2DEE50;       // VA
constexpr uintptr_t FREE_LATER = 0x361170;     // VA
constexpr uintptr_t FREE = 0x360E50;           // VA
constexpr int32_t FADE_FRAMES = 45;
constexpr int32_t VOLUME = 0x7F;

uint32_t g_word = 0;      // the host's last one that was looked at
uint32_t g_tries = 0;
uint64_t g_next = 0;

bool track_here(session::game_reader& r, int32_t* out)
{
    uint32_t track = 0;
    if (!r.u32(r.global(TRACK), &track)) {
        return false;
    }
    *out = static_cast<int32_t>(track);
    return *out >= NO_MUSIC && *out <= MUSIC_LAST;
}

// The change waits without end for a slot, and the game keeps its areas locked meanwhile.
bool has_room(session::game_reader& r, const music_calls& c, int32_t want, int32_t here)
{
    int32_t spare = NO_MUSIC;
    for (uint32_t i = 0; i < SLOT_COUNT; ++i) {
        uint8_t slot[2] = {};
        if (!r.read(r.global(SLOTS) + i * SLOT_BYTES, slot, sizeof(slot))) {
            return false;
        }
        if (slot[0] == SLOT_FREE || slot[1] == want) {
            return true;
        }
        if (slot[0] == SLOT_READY && slot[1] != here) {
            spare = slot[1];
        }
    }
    if (spare != NO_MUSIC) {
        c.free(spare);
        return true;
    }
    return false;
}

}

music_calls music_calls_at(uintptr_t image)
{
    const uintptr_t slide = image - gf::IMAGE_VA;
    return {reinterpret_cast<decltype(music_calls::change)>(CHANGE + slide), reinterpret_cast<decltype(music_calls::fade_out)>(FADE_OUT + slide),
            reinterpret_cast<decltype(music_calls::free_later)>(FREE_LATER + slide), reinterpret_cast<decltype(music_calls::free)>(FREE + slide)};
}

bool music_tell(session::game_reader& r, music_told& t, int16_t* out)
{
    int32_t here = 0;
    if (!track_here(r, &here)) {
        return false;
    }
    t.looks = t.looks != 0 && t.seen == here ? t.looks + 1 : 1;
    t.seen = static_cast<int16_t>(here);
    if (t.looks < (here == NO_MUSIC ? SILENCE_SURE : MUSIC_SURE) || (t.told && t.track == here)) {
        return false;
    }
    t.told = true;
    *out = t.track = t.seen;
    return true;
}

void music_follow(session::game_reader& r, const scene& s, const music_calls& c, uint64_t now)
{
    if (g_word != s.musics) {
        g_word = s.musics;
        g_tries = s.musics != 0 ? MUSIC_TRIES : 0;
        g_next = now;
    }
    int32_t here = 0;
    uintptr_t changes = 0;
    if (g_tries == 0 || now < g_next || !track_here(r, &here) || here == s.music || !r.ptr(r.global(CHANGES), &changes) || changes != 0) {
        return;
    }
    g_next = now + MUSIC_AGAIN_MS;
    --g_tries;
    if (s.music == NO_MUSIC) {
        c.fade_out(here, FADE_FRAMES, 0);
        c.free_later(here, FADE_FRAMES, 1);
    } else if (has_room(r, c, s.music, here)) {
        c.change(s.music, FADE_FRAMES, 1, VOLUME, 0);
    }
}

void music_skip()
{
    g_word = 0;
}

}
