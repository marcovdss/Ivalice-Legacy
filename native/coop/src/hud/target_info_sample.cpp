// Co-op thread. Reads are fault-safe and only for the shown target; no game writes or calls.
#include "bridge/bridge_internal.h"
#include "control/control.h"
#include "frontend/frontend.h"
#include "hud/hud_internal.h"
#include "hud/party_rows.h"
#include "hud/target_info.h"
#include "hud/target_info_facts.h"
#include "hud/target_info_internal.h"
#include "hud/target_info_native.h"
#include "ilc/bridge_abi.h"
#include "input/edge_history.h"
#include "menu/model.h"
#include "online/join_prompt.h"
#include "patch/patch_engine.h"
#include "session/reader.h"
#include "submit/submit.h"
#include "submit/submit_facts.h"
#include "targets/live.h"

namespace ilc::hud::target_info {

using namespace detail_ti;
using hud::detail::copy_bytes;
using hud::detail::zero_bytes;
using session::game_reader;

namespace {

namespace tf = tifacts;

static_assert(ACTION_ATTACK == submit::facts::ACTION_ATTACK, "Attack's action id");

constexpr uint64_t HI_RESCAN_MS = 5000;
constexpr uint64_t ANTI_LIBRA_RECHECK_MS = 1000;
constexpr uint32_t SETTINGS_EVERY = 25;     // beats between seat colour checks
constexpr uint32_t NAME_CACHE = 64;
constexpr uint32_t NAME_READ = 48;

// ilc_colour order; restates canvas.cpp's palette.
constexpr rgba scaled(uint8_t r, uint8_t g, uint8_t b)
{
    return {static_cast<uint8_t>((r + 1) / 2), static_cast<uint8_t>((g + 1) / 2), static_cast<uint8_t>((b + 1) / 2),
            0x80};
}
const rgba SEAT_RGB[ILC_ENUM_COUNT(ILC_COLOURS)] = {
    scaled(70, 130, 240),   // sapphire
    scaled(230, 60, 70),    // ruby
    scaled(245, 120, 190),  // pink
    scaled(60, 210, 110),   // emerald
    scaled(240, 190, 50),   // gold
    scaled(170, 100, 235),  // amethyst
    scaled(205, 127, 50),   // bronze
};

uintptr_t g_base = 0;                       // 0 = the pinned base
uint32_t g_published = 0;
uint64_t g_generation = 0;
uint32_t g_beat = 0;
uint8_t g_seat_colour[ILC_SEATS] = {ILC_COLOUR_GOLD, ILC_COLOUR_SAPPHIRE, ILC_COLOUR_EMERALD, ILC_COLOUR_AMETHYST};
hud_snapshot g_snap;
view g_next;
view g_last;                                // held while the target is gone
uint64_t g_gone_since = 0;
uint32_t g_epoch = 0;
edges::edge_cursor g_cursor = {};
want_state g_want_state[SNAP_SEATS];
want g_wants[SNAP_SEATS];
uint32_t g_want_epoch = 0;
hud_snapshot g_pick;                        // seats' targets replaced by their wants
volatile int32_t g_force_seats = -1;
ghost_state g_ghost = {};
uint32_t g_ko_handle = 0;
uint64_t g_ko_since = 0;

struct hi_link {
    uint8_t state;
    uint8_t has_settings;
    uint8_t reserved[6];
    uint64_t save;
    uint64_t settings;
    uint64_t scanned_ms;
};
hi_link g_hi = {};
uint8_t g_cave[tf::HI_CAVE_SCAN];

uint8_t g_anti_stock = 1;
uint64_t g_anti_read_ms = 0;
uint8_t g_text_ready = 0;

struct name_entry {
    uint16_t item;
    uint8_t used;
    uint8_t reserved;
    char text[ITEM_TEXT];
};
name_entry g_names[NAME_CACHE];
uint32_t g_name_next = 0;
uint64_t g_text_signature = 0;

uintptr_t image_base() { return g_base != 0 ? g_base : static_cast<uintptr_t>(tf::PINNED_BASE); }

uint64_t since(uint64_t now, uint64_t then) { return now >= then ? now - then : 0; }

void refresh_colours()
{
    if (g_beat++ % SETTINGS_EVERY != 0) {
        return;
    }
    static ilc_settings applied;
    bridge_copy_applied(&applied);
    for (uint32_t k = 0; k < ILC_SEATS; ++k) {
        const uint8_t c = applied.seats[k].colour;
        g_seat_colour[k] = c < ILC_ENUM_COUNT(ILC_COLOURS) ? c : static_cast<uint8_t>(ILC_COLOUR_GOLD);
    }
}

bool anti_libra_stock(game_reader& r, uint64_t now)
{
    if (g_anti_read_ms != 0 && since(now, g_anti_read_ms) < ANTI_LIBRA_RECHECK_MS) {
        return g_anti_stock != 0;
    }
    // Unreadable counts as stock.
    uint8_t bytes[sizeof(tf::ANTI_LIBRA_STOCK)];
    bool stock = true;
    if (r.read(r.global(tf::ANTI_LIBRA_TEST), bytes, sizeof(bytes))) {
        for (uint32_t k = 0; k < sizeof(bytes); ++k) {
            stock = stock && bytes[k] == tf::ANTI_LIBRA_STOCK[k];
        }
    }
    g_anti_stock = stock ? 1 : 0;
    g_anti_read_ms = now != 0 ? now : 1;
    return stock;
}

uint64_t le(const uint8_t* p, uint32_t n)
{
    uint64_t v = 0;
    for (uint32_t k = 0; k < n; ++k) {
        v |= static_cast<uint64_t>(p[k]) << (8 * k);
    }
    return v;
}

uint32_t read_cave(game_reader& r, uintptr_t cave)
{
    uint32_t n = 0;
    while (n < sizeof(g_cave)) {
        const uintptr_t at = cave + n;
        uint32_t chunk = static_cast<uint32_t>(((at | 0xFFFu) + 1) - at);
        if (chunk > sizeof(g_cave) - n) {
            chunk = static_cast<uint32_t>(sizeof(g_cave) - n);
        }
        if (!r.read(at, g_cave + n, chunk)) {
            break;
        }
        n += chunk;
    }
    return n;
}

// HI's bestiary bounds check (9 bytes from b; b[3] is a branch distance), preceded by the block address load into rax:
// imm64 10 bytes back, simm32 7 back, or imm32 into eax 5 back. Returns the form (1..3, 0 none); needs b-10.
uint32_t save_check_at(const uint8_t* b, uint64_t* address)
{
    const bool check = b[0] == 0x3B && b[1] == 0x10 && b[2] == 0x73 && b[4] == 0x48 && b[5] == 0x8D &&
                       b[6] == 0x44 && b[7] == 0x90 && b[8] == 0x04;
    if (!check) {
        return 0;
    }
    if (b[-10] == 0x48 && b[-9] == 0xB8) {
        *address = le(b - 8, 8);
        return 1;
    }
    if (b[-7] == 0x48 && b[-6] == 0xC7 && b[-5] == 0xC0) {
        *address = static_cast<uint64_t>(static_cast<int64_t>(static_cast<int32_t>(le(b - 4, 4))));
        return 2;
    }
    if (b[-5] == 0xB8) {
        *address = le(b - 4, 4);
        return 3;
    }
    return 0;
}

// HI's page-flag reader prologue: push rbx, shadow space, page index in ebx, cmp alwaysShowItems with 0. The word is
// RIP-relative (disp32 at +9, next instruction at +14) or abs32 at +10. Returns its address, or 0.
uint64_t flag_reader_at(const uint8_t* b, uintptr_t here)
{
    const bool opening = b[0] == 0x53 && b[1] == 0x48 && b[2] == 0x83 && b[3] == 0xEC && b[4] == 0x20 &&
                         b[5] == 0x8B && b[6] == 0xDA && b[7] == 0x83;
    if (!opening) {
        return 0;
    }
    if (b[8] == 0x3D && b[13] == 0x00 && b[14] == 0x75) {
        const int32_t disp = static_cast<int32_t>(static_cast<uint32_t>(le(b + 9, 4)));
        return static_cast<uint64_t>(here + 14 + static_cast<intptr_t>(disp));
    }
    if (b[8] == 0x3C && b[9] == 0x25 && b[14] == 0x00 && b[15] == 0x75) {
        return le(b + 10, 4);
    }
    return 0;
}

void find_hi(game_reader& r, uint64_t now)
{
    bump(g_counters.hi_scans);
    zero_bytes(&g_hi, sizeof(g_hi));
    g_hi.scanned_ms = now != 0 ? now : 1;
    uint8_t hook[5];
    const uintptr_t site = r.global(tf::HI_HOOK);
    if (!r.read(site, hook, sizeof(hook))) {
        g_hi.state = HI_FOREIGN;
        return;
    }
    bool stock = true;
    for (uint32_t k = 0; k < sizeof(hook); ++k) {
        stock = stock && hook[k] == tf::HI_HOOK_STOCK[k];
    }
    if (stock) {
        g_hi.state = HI_ABSENT;
        return;
    }
    g_hi.state = HI_FOREIGN;
    if (hook[0] != 0xE9) {
        return;
    }
    const int32_t rel = static_cast<int32_t>(static_cast<uint32_t>(le(hook + 1, 4)));
    const uintptr_t cave = site + 5 + static_cast<intptr_t>(rel);
    const uint32_t n = read_cave(r, cave);
    for (uint32_t i = 10; i + 9 <= n && g_hi.save == 0; ++i) {
        uint64_t candidate = 0;
        if (save_check_at(g_cave + i, &candidate) != 0) {
            uint32_t count = 0;
            if (candidate != 0 && r.u32(static_cast<uintptr_t>(candidate), &count) && count == tf::HI_SAVE_COUNT) {
                g_hi.save = candidate;
            }
        }
    }
    if (g_hi.save == 0) {
        return;
    }
    for (uint32_t i = 0; i + 16 <= n && g_hi.has_settings == 0; ++i) {
        const uint64_t asi = flag_reader_at(g_cave + i, cave + i);
        uint32_t pair[2] = {0, 0};
        if (asi >= 4 && r.read(static_cast<uintptr_t>(asi - 4), pair, sizeof(pair)) && pair[0] > 0 &&
            pair[0] < 100000 && pair[1] <= 1) {
            g_hi.settings = asi - 4;
            g_hi.has_settings = 1;
        }
    }
    g_hi.state = HI_FOUND;
}

// Pages 0..3; false without a knowledge source.
bool hi_knowledge(game_reader& r, uint16_t bestiary, uint64_t now, uint8_t known[4])
{
    if (g_hi.state == HI_UNKNOWN || (g_hi.state != HI_FOUND && since(now, g_hi.scanned_ms) >= HI_RESCAN_MS)) {
        find_hi(r, now);
    }
    if (g_hi.state != HI_FOUND) {
        return false;
    }
    uint32_t count = 0;
    if (!r.u32(static_cast<uintptr_t>(g_hi.save), &count) || count != tf::HI_SAVE_COUNT) {
        find_hi(r, now);   // reloaded or gone: look again
        if (g_hi.state != HI_FOUND) {
            return false;
        }
    }
    uint32_t pair[2] = {0, 0};
    const bool always = g_hi.has_settings != 0 && r.read(static_cast<uintptr_t>(g_hi.settings), pair, sizeof(pair)) &&
                        pair[1] == 1;
    if (always || bestiary >= tf::HI_SAVE_COUNT) {
        known[0] = known[1] = known[2] = known[3] = 0xFF;   // HI shows every item then
        return true;
    }
    return r.read(static_cast<uintptr_t>(g_hi.save + 4 + 4ull * bestiary), known, 4);
}

uint64_t text_signature(game_reader& r)
{
    uint64_t base = 1;
    uint32_t text = 0;
    if (!r.u64(r.global(tf::RESOURCE_BASE_PTR), &base) || !r.u32(r.global(tf::NAME_TEXT), &text)) {
        return 0;
    }
    uint64_t sig = 0xCBF29CE484222325ull ^ base;   // NOTADDR: FNV-1a offset basis
    sig = (sig ^ text) * 0x100000001B3ull;          // NOTADDR: FNV-1a prime
    for (const tf::item_table& t : tf::ITEM_TABLES) {
        uintptr_t table = 0;
        r.ptr(r.global(t.global), &table);
        sig = (sig ^ table) * 0x100000001B3ull;     // NOTADDR
    }
    return base == 0 ? sig : 0;   // a non-zero resource base means addresses are not absolute
}

// Diagnostics only.
uint8_t t_name_miss = NM_OK;

bool name_missed(uint8_t why)
{
    t_name_miss = why;
    return false;
}

// Validated by its own group and entry only: Legacy replaces groups 1, 3, 6, 10 and 12 via the file loader, so a span
// check against a neighbour would fail the consumable (0) and loot (11) names.
bool lookup_text(game_reader& r, uint32_t link, char* out, uint32_t cap)
{
    const uint32_t group = link >> 11;
    const uint32_t entry = link & (tf::TEXT_STRINGS_MAX - 1);
    uint32_t section = 0;
    uint16_t groups = 0;
    if (!r.u32(r.global(tf::NAME_TEXT), &section) || section == 0 || !r.u16(section, &groups) || groups == 0 ||
        groups > tf::TEXT_GROUPS_MAX || group >= groups) {
        return name_missed(NM_SECTION);
    }
    uint32_t blob = 0;
    uint16_t strings = 0;
    if (!r.u32(section + 4 + 4 * group, &blob) || blob == 0 || !r.u16(blob, &strings)) {
        return name_missed(NM_GROUP);
    }
    uint32_t at = 0;
    if (entry >= strings || !r.u32(blob + 4 + 4 * entry, &at) || at == 0) {
        return name_missed(NM_ENTRY);
    }
    // Two zero prefix bytes, then the name up to its zero.
    uint8_t raw[NAME_READ];
    uint32_t got = 0;
    if (r.read(at, raw, sizeof(raw))) {
        got = sizeof(raw);
    } else {
        for (; got < sizeof(raw) && r.u8(at + got, &raw[got]); ++got) {
        }
    }
    const uint32_t skip = got >= 2 && raw[0] == 0 && raw[1] == 0 ? tf::TEXT_PREFIX : 0;
    if (got <= skip || decode_text(raw + skip, got - skip, out, cap) == 0) {
        return name_missed(NM_TEXT);
    }
    return true;
}

bool lookup_item(game_reader& r, uint16_t item, char* out, uint32_t cap)
{
    const tf::item_table* t = nullptr;
    for (const tf::item_table& candidate : tf::ITEM_TABLES) {
        if (item >= candidate.first && item < candidate.first + 0x1000) {
            t = &candidate;
        }
    }
    if (t == nullptr) {
        return name_missed(NM_NO_TABLE);
    }
    uintptr_t table = 0;
    uint32_t count = 0;
    uint16_t stride = 0;
    uint32_t rows = 0;
    if (!r.ptr(r.global(t->global), &table) || table == 0 || !r.u32(table + tf::TABLE_COUNT, &count) ||
        !r.u16(table + tf::TABLE_STRIDE, &stride) || !r.u32(table + tf::TABLE_ROWS, &rows) || rows == 0 ||
        stride != t->stride) {
        return name_missed(NM_TABLE);
    }
    const uint32_t index = static_cast<uint32_t>(item - t->first);
    uint16_t link = 0;
    if (index >= count || !r.u16(static_cast<uintptr_t>(rows) + static_cast<uintptr_t>(index) * stride + t->link,
                                 &link)) {
        return name_missed(NM_ROW);
    }
    t_name_miss = NM_OK;
    return lookup_text(r, link, out, cap);
}

struct name_ctx {
    game_reader* r;
};

bool item_name(void* ctx, uint16_t item, char* out, uint32_t cap)
{
    game_reader& r = *static_cast<name_ctx*>(ctx)->r;
    for (const name_entry& e : g_names) {
        if (e.used != 0 && e.item == item) {
            uint32_t k = 0;
            for (; k + 1 < cap && e.text[k] != '\0'; ++k) {
                out[k] = e.text[k];
            }
            out[k] = '\0';
            return true;
        }
    }
    if (g_text_ready == 0 || !lookup_item(r, item, out, cap)) {
        bump(g_counters.name_misses);
        return false;
    }
    name_entry& e = g_names[g_name_next++ % NAME_CACHE];
    e.item = item;
    e.used = 1;
    uint32_t k = 0;
    for (; k + 1 < ITEM_TEXT && out[k] != '\0'; ++k) {
        e.text[k] = out[k];
    }
    e.text[k] = '\0';
    return true;
}

uint8_t party_level(const hud_snapshot& snap)
{
    uint8_t best = 0;
    for (uint32_t k = 0; k < snap.member_count && k < SNAP_MEMBERS; ++k) {
        if ((snap.members[k].flags & UNIT_PRESENT) != 0 && snap.members[k].level > best) {
            best = snap.members[k].level;
        }
    }
    return best;
}

void read_name(game_reader& r, uintptr_t actor, view* v)
{
    uintptr_t unit = 0;
    uintptr_t name = 0;
    if (!r.ptr(actor + tf::ACTOR_UNIT, &unit) || unit == 0 || !r.ptr(unit + tf::UNIT_NAME, &name) || name == 0) {
        return;
    }
    uint8_t raw[NAME_READ];
    uint32_t len = NAME_READ;
    while (len >= 8 && !r.read(name, raw, len)) {
        len /= 2;   // may end close to an unreadable page
    }
    if (len >= 8 && decode_text(raw, len, v->name, NAME_MAX) != 0) {
        v->head.flags |= VIEW_NAME;
        uint32_t instance = 0;
        if (r.u32(unit + tf::UNIT_INSTANCE, &instance)) {
            add_letter(v->name, NAME_MAX, instance);
        }
    }
}

void read_drops(game_reader& r, uintptr_t actor, uint64_t now, view* v)
{
    uintptr_t loot_at = 0;
    uint8_t loot[tf::LOOT_SIZE];
    if (!r.ptr(actor + tf::ACTOR_LOOT, &loot_at) || loot_at == 0 || !r.read(loot_at, loot, sizeof(loot))) {
        return;
    }
    uint16_t bestiary = tf::NO_ITEM;
    uintptr_t cls = 0;
    if (r.ptr(actor + tf::ACTOR_CLASS, &cls) && cls != 0) {
        r.u16(cls + tf::CLASS_BESTIARY, &bestiary);
    }
    uint16_t steal_left = 0x07;   // no extended block: every steal available (HI's default)
    uintptr_t ext = 0;
    if (r.ptr(actor + tf::ACTOR_EXT, &ext) && ext != 0) {
        r.u16(ext + tf::EXT_STEAL_LEFT, &steal_left);
    }
    uint8_t known[4];
    if (!hi_knowledge(r, bestiary, now, known)) {
        return;
    }
    const uint64_t sig = text_signature(r);
    if (sig != g_text_signature) {
        zero_bytes(g_names, sizeof(g_names));
        g_name_next = 0;
        g_text_signature = sig;
    }
    g_text_ready = sig != 0 ? 1 : 0;
    name_ctx ctx = {&r};
    v->drop_count = static_cast<uint8_t>(build_drops(loot, known, steal_left, item_name, &ctx, v->drops, DROP_LINES));
    v->head.flags |= VIEW_DROPS;
}

void fill(game_reader& r, const hud_snapshot& snap, uint32_t seat, const hud_unit& u, uint64_t now, view* v)
{
    v->head.flags = VIEW_SHOWN;
    v->handle = u.handle;
    v->seat = static_cast<uint8_t>(seat + 1);
    v->seat_colour = pack(SEAT_RGB[g_seat_colour[seat]]);
    v->level = u.level;
    v->weakness = u.weakness;
    v->hp = u.hp;
    v->hp_max = party_rows::effective_max(u.hp_max, u.status_timed | u.status_lasting);
    if (u.hp_max != 0) {
        v->head.flags |= VIEW_HP;
    }
    v->ghost = ghost_step(&g_ghost, u.handle, u.hp, now);
    const bool party = (u.flags & UNIT_PARTY) != 0;
    if (party) {
        v->head.flags |= VIEW_PARTY;
    }
    if ((u.hp == 0 && u.hp_max != 0) || (u.status_lasting & 1u) != 0 || (u.status_timed & 1u) != 0) {
        if (g_ko_handle != u.handle) {
            g_ko_handle = u.handle;
            g_ko_since = now != 0 ? now : 1;
        }
        v->head.flags |= VIEW_KO;
        v->fade_from_ms = g_ko_since;
    } else if (g_ko_handle == u.handle) {
        g_ko_handle = 0;
    }
    if ((snap.head.flags & SNAP_TICKS) != 0 && snap.tick_scale != 0) {
        v->head.flags |= VIEW_TIMERS;
    }
    gate_in g = {};
    g.party = party ? 1 : 0;
    g.libra_known = (snap.head.flags & SNAP_LIBRA_KNOWN) != 0 ? 1 : 0;
    g.libra = (snap.head.flags & SNAP_LIBRA) != 0 ? 1 : 0;
    g.anti_libra = (u.flags & UNIT_ANTI_LIBRA) != 0 ? 1 : 0;
    g.anti_libra_stock = g.anti_libra != 0 && anti_libra_stock(r, now) ? 1 : 0;
    v->head.flags |= gate(g);
    const uint8_t top = party_level(snap);
    if (!party && top != 0 && u.level >= static_cast<uint32_t>(top) + DANGER_LEVELS) {
        v->head.flags |= VIEW_DANGER;
    }
    const uintptr_t actor = (u.flags & UNIT_ACTOR) != 0 ? targets::live_actor(r, u.handle, false) : 0;
    uint32_t block = 0;
    if (actor != 0) {
        read_name(r, actor, v);
        uintptr_t battle = 0;
        if (r.ptr(actor + tf::ACTOR_BATTLE, &battle) && battle != 0 && r.u32(battle + tf::REC_STATUS_BLOCK, &block)) {
            v->head.flags |= VIEW_IMMUNE;
        }
        if (!party) {
            read_drops(r, actor, now, v);
        }
    }
    const bool show_immune = (v->head.flags & VIEW_REVEAL) != 0 && (v->head.flags & VIEW_IMMUNE) != 0;
    v->status_count = static_cast<uint8_t>(build_statuses(u, block, show_immune, snap.tick_scale, v->status_id,
                                                          v->status_flags, v->status_secs));
}

bool cut_by(const want* wants, uint32_t handle)
{
    for (uint32_t k = 0; wants != nullptr && k < SNAP_SEATS; ++k) {
        if (handle != 0 && wants[k].cut == handle) {
            return true;
        }
    }
    return false;
}

// wants null: the snapshot's seats select (host tests).
bool build(const hud_snapshot& snap, uint64_t now, const want* wants, view* v)
{
    zero_bytes(v, sizeof(*v));
    v->head.epoch = snap.head.epoch;
    v->head.generation = ++g_generation;
    v->built_ms = now;
    if (snap.head.epoch != g_epoch) {
        g_epoch = snap.head.epoch;
        zero_bytes(&g_last, sizeof(g_last));
        zero_bytes(&g_ghost, sizeof(g_ghost));
        g_gone_since = 0;
        g_ko_handle = 0;
    }
    refresh_colours();
    const hud_snapshot* pick = &snap;
    if (wants != nullptr) {
        copy_bytes(&g_pick, &snap, sizeof(g_pick));
        apply_wants(&g_pick, wants);
        pick = &g_pick;
    }
    int32_t index = -1;
    const int32_t seat = select_seat(*pick, &index);
    if (seat >= 0 && index >= 0) {
        game_reader r(image_base());
        fill(r, snap, static_cast<uint32_t>(seat), snap.targets[index], now, v);
        copy_bytes(&g_last, v, sizeof(view));
        g_gone_since = 0;
        return true;
    }
    // The last target stays GONE_HOLD_MS, then fades, unless its seat let it go.
    if (cut_by(wants, g_last.handle)) {
        zero_bytes(&g_last, sizeof(g_last));
        g_gone_since = 0;
    }
    if ((g_last.head.flags & VIEW_SHOWN) != 0) {
        if (g_gone_since == 0) {
            g_gone_since = now != 0 ? now : 1;
        }
        if (since(now, g_gone_since) < GONE_HOLD_MS + KO_FADE_MS) {
            const uint64_t generation = v->head.generation;
            copy_bytes(v, &g_last, sizeof(view));
            v->head.generation = generation;
            v->built_ms = now;
            if ((v->head.flags & VIEW_KO) == 0) {
                v->head.flags |= VIEW_GONE;
                v->fade_from_ms = g_gone_since;
            }
            return true;
        }
        zero_bytes(&g_last, sizeof(g_last));
    }
    return true;   // an empty view: the pass is live, nothing shown
}

void reset_wants()
{
    zero_bytes(g_want_state, sizeof(g_want_state));
    zero_bytes(g_wants, sizeof(g_wants));
    const uint32_t none[SNAP_SEATS] = {};
    snapshot::pin_targets(none);
}

void reset_state()
{
    zero_bytes(&g_last, sizeof(g_last));
    zero_bytes(&g_ghost, sizeof(g_ghost));
    g_gone_since = 0;
    g_ko_handle = 0;
    g_epoch = 0;
    reset_wants();
    g_want_epoch = 0;
}

// 1 open, 0 none, -1 unreadable.
int32_t stock_frontend(game_reader& r)
{
    uint32_t active = 0;
    if (!r.u32(r.global(giveback::facts::FRONTEND_ACTIVE), &active)) {
        return -1;
    }
    return active == 1 ? 1 : 0;
}

// Every beat, so a press made while nothing is composed is dropped, not replayed.
void read_presses(uint8_t press[SNAP_SEATS])
{
    for (uint32_t k = 0; k < SNAP_SEATS; ++k) {
        press[k] = 0;
        edges::edge_delta d;
        if (!edges::since(g_cursor, k + 1, &d) || d.overrun != 0 || d.reseeded != 0) {
            continue;
        }
        const uint32_t left = k == 0 ? d.pad_pressed & ilc_pad_bit(ILC_PAD_DPAD_LEFT)
                                     : d.act_pressed & (1u << ILC_ACTION_MENU_LEFT);
        if (left == 0 || (k == 0 && online::prompt_owns_dpad())) {
            continue;
        }
        frontend::seat_view sv;
        frontend::read_seat(k, &sv);
        const bool closed = sv.mode == menu::MODE_CLOSED && sv.selector_kind == frontend::SEL_NONE;
        bool stock = false;
        if (k == 0) {
            game_reader r(image_base());
            stock = stock_frontend(r) != 0;   // unreadable: no toggle
        }
        press[k] = left_press(k, d.act_pressed, d.pad_pressed, closed, stock) ? 1 : 0;
    }
}

void step_wants(const hud_snapshot& snap, const uint8_t press[SNAP_SEATS], uint64_t now)
{
    if (snap.head.epoch != g_want_epoch) {
        g_want_epoch = snap.head.epoch;
        reset_wants();
    }
    uint32_t pins[SNAP_SEATS];
    for (uint32_t k = 0; k < SNAP_SEATS; ++k) {
        want_in in = {};
        in.press = press[k];
        if (k == 0 && snap.seats[0].native_aim != 0) {
            in.native = 1;
            in.native_aim = snap.seats[0].handle;
        }
        for (uint32_t m = 0; m < snap.member_count && m < SNAP_MEMBERS; ++m) {
            const hud_unit& u = snap.members[m];
            if (u.seat == k + 1 && (u.flags & UNIT_ACTOR) != 0) {
                in.current = u.target;
            }
        }
        submit::aim_view a;
        submit::read_aim(k, now, &a);
        in.hovered = a.hovered;
        in.confirmed_action = a.confirmed_action;
        in.confirmed_target = a.confirmed_target;
        in.confirmed_ms = a.confirmed_ms;
        submit::slot_view sl;
        submit::read_slot(k, &sl);
        in.pending = sl.state == submit::SLOT_QUEUED ? 1 : 0;
        g_wants[k] = want_step(&g_want_state[k], in, snap, now);
        pins[k] = g_wants[k].handle;
    }
    snapshot::pin_targets(pins);
}

}

void sample_attach(uintptr_t image_base_)
{
    g_base = image_base_;
}

void step(uint64_t now_ms)
{
    giveback::sample(now_ms);   // the give-back needs the TI-V rows whatever the element and co-op state
    const bool wanted = enabled() && patch::subsystem_live(ILC_SUBSYS_RENDER) &&
                        control::current_state() == control::STATE_ON;
    uint8_t press[SNAP_SEATS];
    read_presses(press);
    if (wanted && (snapshot::read(g_snap) || snapshot::read(g_snap)) && (g_snap.head.flags & SNAP_WORLD) != 0 &&
        g_snap.head.epoch != 0) {
        step_wants(g_snap, press, now_ms);
        build(g_snap, now_ms, g_wants, &g_next);
        publish(g_next);
        bump((g_next.head.flags & VIEW_SHOWN) != 0 ? g_counters.built : g_counters.empty);
        g_published = 1;
        return;
    }
    if (g_published != 0) {
        withdraw();
        bump(g_counters.withdrawn);
        g_published = 0;
        reset_state();
    }
}

void stop()
{
    withdraw();
    g_published = 0;
    reset_state();
    g_cursor = edges::edge_cursor{};
}

status_view status()
{
    status_view s = {};
    s.attached = __atomic_load_n(&g_attached, __ATOMIC_ACQUIRE) != 0 ? 1 : 0;
    s.enabled = enabled() ? 1 : 0;
    s.hi = g_hi.state;
    s.text_ready = g_text_ready;
    s.anti_libra_stock = g_anti_stock;
    return s;
}

void test_reset()
{
    withdraw();
    g_published = 0;
    reset_state();
    zero_bytes(const_cast<counters*>(&g_counters), sizeof(counters));
    zero_bytes(&g_hi, sizeof(g_hi));
    zero_bytes(g_names, sizeof(g_names));
    g_name_next = 0;
    g_text_signature = 0;
    g_text_ready = 0;
    g_anti_stock = 1;
    g_anti_read_ms = 0;
    g_base = 0;
    g_beat = 1;   // seat colours keep their defaults until a test asks
    g_generation = 0;
    __atomic_store_n(&g_enabled, 1u, __ATOMIC_RELEASE);
    __atomic_store_n(&g_last_drawn, uint64_t{0}, __ATOMIC_RELEASE);
    __atomic_store_n(&g_test_stamp, uint64_t{0}, __ATOMIC_RELEASE);
    test_set_p1_owned(-1);
    g_cursor = edges::edge_cursor{};
    // The visibility tests pass wants themselves.
    __atomic_store_n(&g_force_seats, 1, __ATOMIC_RELEASE);
}

void test_force_seats(int32_t on)
{
    __atomic_store_n(&g_force_seats, on, __ATOMIC_RELEASE);
}

void test_step_wants(const hud_snapshot& snap, uint64_t now_ms, want out[SNAP_SEATS])
{
    const uint8_t press[SNAP_SEATS] = {};
    step_wants(snap, press, now_ms);
    copy_bytes(out, g_wants, sizeof(g_wants));
}

int32_t test_stock_frontend()
{
    game_reader r(image_base());
    return stock_frontend(r);
}

void test_set_image_base(uintptr_t image_base_)
{
    g_base = image_base_;
}

bool test_build(const hud_snapshot& snap, uint64_t now_ms, view* out)
{
    const bool seats = __atomic_load_n(&g_force_seats, __ATOMIC_ACQUIRE) > 0;
    return build(snap, now_ms, seats ? nullptr : g_wants, out);
}

bool test_build_wants(const hud_snapshot& snap, uint64_t now_ms, const want wants[SNAP_SEATS], view* out)
{
    return build(snap, now_ms, wants, out);
}

bool item_name_now(uint16_t item, char* out, uint32_t cap, uint8_t* why)
{
    game_reader r(image_base());
    const bool ok = text_signature(r) != 0 ? lookup_item(r, item, out, cap) : name_missed(NM_RESOURCE);
    if (why != nullptr) {
        *why = ok ? static_cast<uint8_t>(NM_OK) : t_name_miss;
    }
    return ok;
}

bool test_item_name(uint16_t item, char* out, uint32_t cap)
{
    game_reader r(image_base());
    const uint64_t sig = text_signature(r);
    if (sig == 0) {
        return false;
    }
    return lookup_item(r, item, out, cap);
}

uint32_t test_find_hi(uint64_t* save_out, uint64_t* settings_out)
{
    game_reader r(image_base());
    find_hi(r, patch::now_ms());
    *save_out = g_hi.save;
    *settings_out = g_hi.has_settings != 0 ? g_hi.settings : 0;
    return g_hi.state;
}


// Save-block load and check at TEST_HI_SAVE_AT, flag reader at TEST_HI_FLAGS_AT (`flag_disp` from +14). The rest is int3.
uint32_t test_hi_code(uint8_t* out, uint32_t cap, uint64_t save, int32_t flag_disp)
{
    if (cap < TEST_HI_FLAGS_AT + 16) {
        return 0;
    }
    for (uint32_t k = 0; k < cap; ++k) {
        out[k] = 0xCC;
    }
    uint8_t* load = out + TEST_HI_SAVE_AT - 10;
    load[0] = 0x48;
    load[1] = 0xB8;
    for (uint32_t k = 0; k < 8; ++k) {
        load[2 + k] = static_cast<uint8_t>(save >> (8 * k));
    }
    uint8_t* b = out + TEST_HI_SAVE_AT;
    b[0] = 0x3B;
    b[1] = 0x10;
    b[2] = 0x73;
    b[3] = 0x0E;
    b[4] = 0x48;
    b[5] = 0x8D;
    b[6] = 0x44;
    b[7] = 0x90;
    b[8] = 0x04;
    uint8_t* f = out + TEST_HI_FLAGS_AT;
    f[0] = 0x53;
    f[1] = 0x48;
    f[2] = 0x83;
    f[3] = 0xEC;
    f[4] = 0x20;
    f[5] = 0x8B;
    f[6] = 0xDA;
    f[7] = 0x83;
    f[8] = 0x3D;
    for (uint32_t k = 0; k < 4; ++k) {
        f[9 + k] = static_cast<uint8_t>(static_cast<uint32_t>(flag_disp) >> (8 * k));
    }
    f[13] = 0x00;
    f[14] = 0x75;
    f[15] = 0x05;
    uint64_t found = 0;
    return save_check_at(b, &found) == 1 && found == save && flag_reader_at(f, 0) == static_cast<uint64_t>(14 + flag_disp)
               ? 1
               : 0;
}

}
