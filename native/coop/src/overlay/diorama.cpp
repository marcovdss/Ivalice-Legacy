// Main menu diorama (see diorama.h).
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include "overlay/diorama.h"

#include "control/control.h"
#include "hud/menus_draw.h"
#include "hud/party_rows.h"
#include "hud/snapshot.h"
#include "hud/snapshot_facts.h"
#include "menu/help.h"
#include "online/page_world.h"
#include "overlay/batch.h"
#include "overlay/diorama_input.h"
#include "overlay/hide.h"
#include "overlay/never_draw.h"
#include "overlay/overlay.h"
#include "patch/patch_engine.h"
#include "runtime/guard.h"
#include "runtime/log.h"
#include "runtime/probe.h"
#include "session/reader.h"
#include "session/session.h"

namespace ilc::overlay::diorama {
namespace {

namespace df = facts;
namespace nf = diorama_input::facts;
namespace sf = hud::snapfacts;

static_assert(df::UI_MANAGER_PTR == hide::facts::UI_MANAGER_PTR && df::UI_HUD == hide::facts::UI_HUD &&
                  df::HUD_HANDLER == hide::facts::HUD_HANDLER && df::WINDOW_FLAGS == hide::facts::WINDOW_FLAGS &&
                  df::FLAG_DRAWN == hide::facts::FLAG_DRAWN && df::FRONTEND_ID == hide::facts::COMMAND_ACTOR &&
                  df::FRONTEND_FLAG == hide::facts::COMMAND_FLAG,
              "the HUD window, the draw bit and the frontend words are the HUD blocker's");
static_assert(df::FLAG_DYING == never_draw::facts::FLAG_DYING && df::WINDOW_FLAGS == never_draw::facts::WINDOW_FLAGS,
              "the destroyed bit and the flags word are the never-draw switch's");
static_assert(uint32_t{PIECE_COUNT} + uint32_t{FOOT_COUNT} <= never_draw::SLOTS_PER_OWNER, "every piece has a never-draw slot");
static_assert(df::MENU_MANAGER_PTR == diorama_input::facts::MANAGER_PTR &&
                  df::MGR_INFO == diorama_input::facts::MGR_INFO &&
                  df::INFO_MEMBER == diorama_input::facts::INFO_MEMBER &&
                  df::INFO_TARGETED == diorama_input::facts::INFO_TARGETED,
              "the menu manager and its member info are the input driver's");
static_assert(df::HUD_HELP0 == hide::facts::HUD_HELP0 && df::HUD_HELP1 == hide::facts::HUD_HELP1 &&
                  df::HELP_HANDLER == hide::facts::HELP_HANDLER,
              "the help line slots are the HUD blocker's");
static_assert(df::REC_LP + 4 == 0x194, "LP sits right before the licence bits (menu_facts REC_LICENCES)");
static_assert(sizeof(pick) == 4, "pick layout");

constexpr uint32_t NK_MEMBER = 2;         // menus_draw::live_name kinds
constexpr uint32_t NK_TEXT = 3;

constexpr uint64_t HANDLER_OF[PIECE_COUNT] = {df::LIST_HANDLER, df::PANEL_HANDLER, df::SHADE_HANDLER};
constexpr uint64_t FOOT_HANDLER_OF[FOOT_COUNT] = {df::TIME_HANDLER, df::GIL_HANDLER, df::HELP_HANDLER, df::HELP_HANDLER};
constexpr uint32_t SET_COUNT = uint32_t{PIECE_COUNT} + uint32_t{FOOT_COUNT};  // the core pieces, then the footer pieces

uintptr_t g_base = 0x120000;   // NOTADDR: the pinned image base until attach
counters g_counters = {};
volatile uint32_t g_enabled = 1;
volatile int32_t g_force_gate = -1;
volatile int32_t g_force_pins = -1;
volatile uint32_t g_owner = 0;
volatile uint32_t g_exiting = 0;
volatile uint32_t g_held_mask = 0;
volatile uint64_t g_begin_ms = 0;    // the last begin() (the co-op thread's watch)
volatile uint64_t g_drawn_ms = 0;    // the last diorama frame the GPU took
never_draw::entry g_set[SET_COUNT] = {};   // the published set by piece (window 0: none); owned with g_owner
volatile uint32_t g_entries_n = 0;

// Render thread (begin owns them).
labels_record g_labels = {};
party_record g_party = {};
uint64_t g_focus_ms = 0;
uint64_t g_opened_ms = 0;
uint64_t g_draw_since_ms = 0;   // the first frame of the current presentable stretch (0: not presentable)

// Published for status() and the co-op thread's lines.
volatile uint32_t g_why = WHY_GATE;
volatile uint32_t g_open = 0;
volatile uint32_t g_drawing = 0;
volatile uint32_t g_focus = FOCUS_NONE;

// Co-op thread.
patch::record_slot<labels_record> g_labels_slot = {};
patch::record_slot<party_record> g_party_slot = {};
patch::record_slot<footer_record> g_footer_slot = {};
bool g_published = false;
uint64_t g_generation = 0;
uint32_t g_logged_open = 0;
uint32_t g_logged_drawing = 0;
uint32_t g_logged_why = 0xFFFFFFFFu;
uint32_t g_logged_once = 0;
uint64_t g_settle_ms = 0;
uint32_t g_settle_key = 0;
uint32_t g_logged_held = 0;
uint64_t g_held_since_ms = 0;
uint32_t g_held_seen = 0;

void bump(volatile uint64_t& c) { __atomic_add_fetch(&c, 1, __ATOMIC_RELAXED); }

uint64_t game(uint64_t va) { return g_base + (va - df::PINNED_BASE); }

template <typename T>
bool load(uint64_t address, T* out)
{
    *out = 0;
    return address != 0 && load_game(out, reinterpret_cast<const void*>(address), sizeof(T));
}

bool fresh(uint64_t stamp, uint64_t now, uint64_t limit)
{
    return stamp != 0 && (now >= stamp ? now - stamp <= limit : stamp - now <= limit);
}

void zero(void* p, uint32_t n)
{
    auto* b = static_cast<volatile uint8_t*>(p);
    for (uint32_t k = 0; k < n; ++k) {
        b[k] = 0;
    }
}

void copy(void* dst, const void* src, uint32_t n)
{
    auto* d = static_cast<volatile uint8_t*>(dst);
    const auto* s = static_cast<const uint8_t*>(src);
    for (uint32_t k = 0; k < n; ++k) {
        d[k] = s[k];
    }
}

bool coop_now()
{
    const int32_t forced = __atomic_load_n(&g_force_gate, __ATOMIC_ACQUIRE);
    if (forced >= 0) {
        return forced != 0;
    }
    return control::current_state() == control::STATE_ON && patch::subsystem_live(ILC_SUBSYS_RENDER);
}

bool pins_now()
{
    const int32_t forced = __atomic_load_n(&g_force_pins, __ATOMIC_ACQUIRE);
    if (forced >= 0) {
        return forced != 0;
    }
    return hide::pins_ok() && hide::own_pin_ok() && never_draw::ready();
}

bool own_try()
{
    uint32_t expected = 0;
    return __atomic_compare_exchange_n(&g_owner, &expected, 1u, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED);
}
void own_release() { __atomic_store_n(&g_owner, 0u, __ATOMIC_RELEASE); }

// ---- the window tree ----
// The first child of `parent` with `handler` (0 none); *readable false when a link could not be read.
uint64_t child_with(uint64_t parent, uint64_t handler, uint32_t max, bool* readable)
{
    *readable = false;
    uint64_t w = 0;
    if (!load(parent + df::WINDOW_CHILD, &w)) {
        return 0;
    }
    for (uint32_t k = 0; k < max && w != 0; ++k) {
        uint64_t h = 0;
        if (!load(w, &h)) {
            return 0;
        }
        if (h == handler) {
            *readable = true;
            return w;
        }
        if (!load(w + df::WINDOW_NEXT, &w)) {
            return 0;
        }
    }
    *readable = true;
    return 0;
}

// The UI root: the HUD window's parent (0 when the HUD window is not the expected one).
uint64_t ui_root(bool* readable)
{
    *readable = false;
    uint64_t ui = 0;
    if (!load(game(df::UI_MANAGER_PTR), &ui)) {
        return 0;
    }
    *readable = true;
    if (ui == 0) {
        return 0;
    }
    uint64_t handler = 0;
    uint64_t root = 0;
    if (!load(ui + df::UI_HUD, &handler) || !load(ui + df::UI_HUD + df::WINDOW_PARENT, &root)) {
        *readable = false;
        return 0;
    }
    return handler == game(df::HUD_HANDLER) ? root : 0;
}

uint64_t list_now(bool* readable)
{
    *readable = false;
    uint64_t list = 0;
    uint64_t handler = 0;
    if (!load(game(df::LIST_PTR), &list)) {
        return 0;
    }
    *readable = true;
    if (list == 0) {
        return 0;
    }
    if (!load(list, &handler)) {
        *readable = false;
        return 0;
    }
    return handler == game(df::LIST_HANDLER) ? list : 0;
}

uint64_t window_of(uint32_t piece, bool* readable)
{
    if (piece == PIECE_LIST) {
        return list_now(readable);
    }
    const uint64_t root = ui_root(readable);
    if (!*readable || root == 0) {
        return 0;
    }
    return child_with(root, game(HANDLER_OF[piece]), df::ROOT_CHILDREN_MAX, readable);
}

// ---- the never-draw set ----
// The piece's window now, exact pointer and handler (0: not found or unreadable). A window being destroyed stays in
// the set until it leaves the tree; meanwhile the draw gate 0x245E88 skips it.
uint64_t piece_window(uint32_t piece, uint64_t* handler)
{
    *handler = 0;
    bool readable = false;
    const uint64_t w = window_of(piece, &readable);
    if (!readable || w == 0 || !load(w, handler) || *handler != game(HANDLER_OF[piece])) {
        *handler = 0;
        return 0;
    }
    return w;
}

// A footer piece's window now (0: none or unreadable): the time and gil boxes by their pointers, the help slots
// embedded in the HUD window.
uint64_t foot_window(uint32_t foot, uint64_t* handler)
{
    *handler = 0;
    uint64_t w = 0;
    if (foot == FOOT_TIME) {
        uint64_t mgr = 0;
        if (!load(game(df::MENU_MANAGER_PTR), &mgr) || mgr == 0 || !load(mgr + df::MGR_TIME_BOX, &w)) {
            return 0;
        }
    } else if (foot == FOOT_GIL) {
        if (!load(game(df::GIL_BOX_PTR), &w)) {
            return 0;
        }
    } else if (foot == FOOT_HELP0 || foot == FOOT_HELP1) {
        uint64_t ui = 0;
        uint64_t hud_handler = 0;
        if (!load(game(df::UI_MANAGER_PTR), &ui) || ui == 0 || !load(ui + df::UI_HUD, &hud_handler) ||
            hud_handler != game(df::HUD_HANDLER)) {
            return 0;
        }
        w = ui + df::UI_HUD + (foot == FOOT_HELP0 ? df::HUD_HELP0 : df::HUD_HELP1);
    } else {
        return 0;
    }
    if (w == 0 || !load(w, handler) || *handler != game(FOOT_HANDLER_OF[foot])) {
        *handler = 0;
        return 0;
    }
    return w;
}

uint64_t set_window(uint32_t k, uint64_t* handler)
{
    return k < PIECE_COUNT ? piece_window(k, handler) : foot_window(k - PIECE_COUNT, handler);
}

void publish(const never_draw::entry* next)
{
    never_draw::entry list[SET_COUNT];
    uint32_t n = 0;
    uint32_t mask = 0;
    for (uint32_t p = 0; p < SET_COUNT; ++p) {
        const bool was = g_set[p].window != 0;
        const bool now = next[p].window != 0;
        const bool core = p < PIECE_COUNT;
        volatile uint64_t& hides = core ? g_counters.hides[p] : g_counters.footer_hides[p - PIECE_COUNT];
        volatile uint64_t& backs = core ? g_counters.give_backs[p] : g_counters.footer_give_backs[p - PIECE_COUNT];
        if (now && (!was || g_set[p].window != next[p].window || g_set[p].handler != next[p].handler)) {
            bump(hides);
        } else if (was && !now) {
            bump(backs);
        }
        g_set[p] = next[p];
        if (now) {
            list[n++] = next[p];
            mask |= 1u << p;
        }
    }
    if (!never_draw::set(never_draw::OWNER_DIORAMA, list, n)) {
        n = 0;      // refused: the set is cleared, nothing is held
        mask = 0;
    }
    __atomic_store_n(&g_entries_n, n, __ATOMIC_RELEASE);
    __atomic_store_n(&g_held_mask, mask, __ATOMIC_RELEASE);
}

// Every piece's current window in the set (SUBTREE: its own draw, its children and message 5 skipped). The gil and
// time boxes only while a fresh footer record lets the diorama draw their values.
void apply_set(bool footer_fresh)
{
    never_draw::entry next[SET_COUNT] = {};
    uint32_t feet = footer_pieces(hide::status().held);
    if (!footer_fresh) {
        feet &= ~((1u << FOOT_TIME) | (1u << FOOT_GIL));
    }
    for (uint32_t p = 0; p < SET_COUNT; ++p) {
        if (p >= PIECE_COUNT && (feet & (1u << (p - PIECE_COUNT))) == 0) {
            continue;
        }
        uint64_t handler = 0;
        const uint64_t w = set_window(p, &handler);
        if (w != 0) {
            next[p] = never_draw::entry{w, handler, never_draw::MODE_SUBTREE, 0};
        }
    }
    publish(next);
}

// Only the windows already in the set that are still the pieces' own (a sub-screen, the close); nothing new. A window
// gone from its pointer or from the root's children leaves the set with no write. The footer pieces stay only while
// the main menu's frontend is open: the gil box is the shops' too.
void track_set(bool main_frontend)
{
    never_draw::entry next[SET_COUNT] = {};
    for (uint32_t p = 0; p < SET_COUNT; ++p) {
        if (g_set[p].window == 0 || (p >= PIECE_COUNT && !main_frontend)) {
            continue;
        }
        uint64_t handler = 0;
        const uint64_t w = set_window(p, &handler);
        if (w != 0 && w == g_set[p].window && handler == g_set[p].handler) {
            next[p] = g_set[p];
        }
    }
    publish(next);
}

void give_back_all()
{
    const never_draw::entry none[SET_COUNT] = {};
    publish(none);
}

// ---- the gate and the cursors (render thread) ----
struct menu_read {
    uint8_t gate;
    uint8_t framed_ok;
    uint8_t focus;
    uint8_t other_focus;
    uint8_t main_frontend;            // mode 3 with frontend 2 open, the list window or not
    uint8_t reserved;
    uint16_t cursor_member;           // the member the panel cursor's row holds, read as 0x284C90 does, 0xFFFF none
    uint32_t count;
    uint32_t cursor;
    uint64_t list;
};

menu_read read_menu()
{
    menu_read m = {};
    m.cursor_member = 0xFFFF;
    uint8_t mode = 0;
    uint32_t id = 0;
    uint32_t flag = 0;
    bool readable = false;
    const uint64_t list = list_now(&readable);
    uint64_t list_handler = 0;
    if (!load(game(df::GAME_MODE), &mode) || !load(game(df::FRONTEND_ID), &id) || !load(game(df::FRONTEND_FLAG), &flag) ||
        !readable) {
        return m;
    }
    mode = online::mode_shown(mode);
    m.main_frontend = mode == df::MODE_FULLMENU && flag == 1 && (id & df::FRONTEND_ID_MASK) == df::FRONTEND_MAIN_MENU;
    if (list == 0 || !load(list, &list_handler)) {
        return m;
    }
    m.gate = menu_gate(mode, id, flag, list, list_handler, game(df::LIST_HANDLER)) ? 1 : 0;
    if (m.gate == 0) {
        return m;
    }
    m.list = list;
    const uint64_t framed = child_with(list, game(df::FRAMED_HANDLER), df::LIST_CHILDREN_MAX, &readable);
    uint16_t count = 0;
    int16_t scroll = 0;
    int16_t row_on_screen = 0;
    if (framed != 0 && load(framed + df::FRAMED_COUNT, &count) && load(framed + df::FRAMED_SCROLL, &scroll) &&
        load(framed + df::FRAMED_CURSOR, &row_on_screen) && scroll + row_on_screen >= 0) {
        m.count = count;
        m.cursor = static_cast<uint32_t>(scroll + row_on_screen);
        m.framed_ok = m.count != 0 && m.count <= LABELS_MAX && m.cursor < m.count ? 1 : 0;
    }
    uint32_t list_flags = 0;
    uint32_t panel_flags = 0;
    int16_t row = -1;
    const uint64_t root = ui_root(&readable);
    const uint64_t panel = root != 0 ? child_with(root, game(df::PANEL_HANDLER), df::ROOT_CHILDREN_MAX, &readable) : 0;
    const bool panel_ok = panel != 0 && load(panel + df::WINDOW_FLAGS, &panel_flags);
    uint64_t mgr = 0;
    uint64_t row_window = 0;
    int32_t index = -1;
    uint64_t info = 0;
    int16_t member = -1;
    if (panel_ok && load(panel + df::PANEL_CURSOR, &row) && row >= 0 && row < static_cast<int16_t>(df::INFO_ROWS) &&
        load(panel + nf::PANEL_ROWS + 8u * static_cast<uint32_t>(row), &row_window) && row_window != 0 &&
        load(row_window + nf::ROW_INDEX, &index) && index >= 0 && index < static_cast<int32_t>(df::INFO_ROWS) &&
        load(game(df::MENU_MANAGER_PTR), &mgr) && mgr != 0 &&
        load(mgr + df::MGR_INFO + 8u * static_cast<uint32_t>(index), &info) && info != 0 &&
        load(info + df::INFO_MEMBER, &member) && member >= 0) {
        m.cursor_member = static_cast<uint16_t>(member);
    }
    load(list + df::WINDOW_FLAGS, &list_flags);
    m.focus = focus_of(list_flags, panel_flags, panel_ok);
    if (m.focus == FOCUS_NONE && root != 0) {
        uint64_t w = 0;
        load(root + df::WINDOW_CHILD, &w);
        for (uint32_t k = 0; k < df::ROOT_CHILDREN_MAX && w != 0; ++k) {
            uint32_t flags = 0;
            if (w != list && w != panel && load(w + df::WINDOW_FLAGS, &flags) && (flags & df::FLAG_FOCUS) != 0) {
                m.other_focus = 1;
                break;
            }
            if (!load(w + df::WINDOW_NEXT, &w)) {
                break;
            }
        }
    }
    return m;
}

bool labels_fit(const labels_record& l, const menu_read& m, uint64_t now)
{
    return fresh(l.built_ms, now, FRESH_MS) && l.list == m.list && l.count == m.count && m.framed_ok != 0;
}

int8_t slot_of(const party_record& p, uint16_t member)
{
    if (member == 0xFFFF) {
        return -1;
    }
    for (uint32_t k = 0; k < p.active_count && k < ACTIVE_MAX; ++k) {
        if (p.active[k].m.member == member) {
            return p.active[k].m.slot < 0x80 ? static_cast<int8_t>(p.active[k].m.slot) : -1;
        }
    }
    for (uint32_t k = 0; k < p.reserve_count && k < RESERVE_MAX; ++k) {
        if (p.reserve[k].member == member) {
            return p.reserve[k].slot < 0x80 ? static_cast<int8_t>(p.reserve[k].slot) : -1;
        }
    }
    return -1;
}

bool party_fits(const party_record& p, uint64_t now)
{
    return fresh(p.built_ms, now, FRESH_MS) && p.active_count != 0 && p.active_count <= ACTIVE_MAX &&
           p.reserve_count <= RESERVE_MAX;
}

// ---- the co-op thread's samples ----
bool printable(const char* s)
{
    if (s[0] == '\0') {
        return false;
    }
    for (uint32_t k = 0; s[k] != '\0'; ++k) {
        if (static_cast<uint8_t>(s[k]) < 0x20 || static_cast<uint8_t>(s[k]) > 0x7E || s[k] == '?') {
            return false;
        }
    }
    return true;
}

bool sample_gate(session::game_reader& r, uint64_t* list_out)
{
    uint8_t mode = 0;
    uint32_t id = 0;
    uint32_t flag = 0;
    uintptr_t list = 0;
    uint64_t handler = 0;
    if (!r.u8(r.global(df::GAME_MODE), &mode) || !r.u32(r.global(df::FRONTEND_ID), &id) ||
        !r.u32(r.global(df::FRONTEND_FLAG), &flag) || !r.ptr(r.global(df::LIST_PTR), &list) || list == 0 ||
        !r.u64(list, &handler)) {
        return false;
    }
    *list_out = list;
    return menu_gate(online::mode_shown(mode), id, flag, list, handler, r.global(df::LIST_HANDLER));
}

bool sample_labels(session::game_reader& r, uint64_t list, uint64_t now, labels_record* out)
{
    zero(out, sizeof(*out));
    uint16_t count = 0;
    uintptr_t records = 0;
    if (!r.u16(list + df::LIST_COUNT, &count) || count == 0 || count > LABELS_MAX ||
        !r.ptr(list + df::LIST_RECORDS, &records) || records == 0) {
        return false;
    }
    for (uint32_t k = 0; k < count; ++k) {
        const uintptr_t rec = records + static_cast<uintptr_t>(k) * df::RECORD_STRIDE;
        uint32_t id = 0;
        uintptr_t text = 0;
        if (!r.u32(rec + df::RECORD_TEXT_ID, &id) || !r.ptr(rec + df::RECORD_TEXT, &text) || text == 0 ||
            !hud::menus_draw::live_name(NK_TEXT, 0, text, out->text[k], LABEL_CHARS) || !printable(out->text[k])) {
            bump(g_counters.label_misses);
            zero(out, sizeof(*out));
            return false;
        }
        out->text_id[k] = static_cast<uint16_t>(id);
    }
    out->head.epoch = session::epoch();
    out->head.generation = ++g_generation;
    out->built_ms = now != 0 ? now : 1;
    out->list = list;
    out->count = static_cast<uint8_t>(count);
    return true;
}

uint8_t seat_of(const session::session_record* rec, uint16_t member)
{
    if (rec == nullptr) {
        return 0;
    }
    for (uint32_t s = 0; s < hud::SNAP_SEATS && s < session::SEATS; ++s) {
        const session::seat_entry& e = rec->seat[s];
        if ((e.flags & session::SEATF_IN_SESSION) != 0 && e.member == member) {
            return static_cast<uint8_t>(s + 1);
        }
    }
    return 0;
}

bool in_layout(const uint16_t* layout, uint32_t n, uint16_t member)
{
    for (uint32_t k = 0; k < n; ++k) {
        if (layout[k] == member) {
            return true;
        }
    }
    return false;
}

// The members the main menu's info rows mark as targeted (0: none or unreadable).
uint64_t sample_targeted(session::game_reader& r)
{
    uintptr_t mgr = 0;
    if (!r.ptr(r.global(df::MENU_MANAGER_PTR), &mgr) || mgr == 0) {
        return 0;
    }
    int16_t member[df::INFO_ROWS];
    uint32_t flags[df::INFO_ROWS];
    for (uint32_t k = 0; k < df::INFO_ROWS; ++k) {
        member[k] = -1;
        flags[k] = 0;
        uintptr_t info = 0;
        uint16_t m = 0;
        if (r.ptr(mgr + df::MGR_INFO + k * 8u, &info) && info != 0 && r.u16(info + df::INFO_MEMBER, &m) &&
            r.u32(info, &flags[k])) {
            member[k] = static_cast<int16_t>(m);
        }
    }
    return targeted_mask(member, flags);
}

// Gil, steps, play time and the help line's text (FT_* says what was read).
bool sample_footer(session::game_reader& r, uint64_t now, footer_record* out)
{
    zero(out, sizeof(*out));
    if (r.u32(r.global(df::GIL), &out->gil)) {
        out->flags |= FT_GIL;
    }
    if (r.u32(r.global(df::STEPS), &out->steps)) {
        out->flags |= FT_STEPS;
    }
    uint16_t hours = 0;
    uint8_t minutes = 0;
    uint8_t seconds = 0;
    if (r.u16(r.global(df::PLAY_HOURS), &hours) && r.u8(r.global(df::PLAY_MINUTES), &minutes) &&
        r.u8(r.global(df::PLAY_SECONDS), &seconds)) {
        out->hours = hours > df::PLAY_HOURS_MAX ? static_cast<uint16_t>(df::PLAY_HOURS_MAX) : hours;
        out->minutes = minutes > 59 ? 59 : minutes;
        out->seconds = seconds > 59 ? 59 : seconds;
        out->flags |= FT_TIME;
    }
    uintptr_t ui = 0;
    uint64_t hud_handler = 0;
    if (r.ptr(r.global(df::UI_MANAGER_PTR), &ui) && ui != 0 && r.u64(ui + df::UI_HUD, &hud_handler) &&
        hud_handler == r.global(df::HUD_HANDLER)) {
        const uintptr_t hud = ui + df::UI_HUD;
        uint64_t pending = 0;
        uintptr_t shown = 0;
        uint64_t shown_handler = 0;
        uint32_t shown_flags = 0;
        uint64_t shown_text = 0;
        if (!r.u64(hud + df::HUD_HELP_PENDING, &pending)) {
            pending = 0;
        }
        if (r.ptr(hud + df::HUD_HELP_SHOWN, &shown) && shown != 0 && r.u64(shown, &shown_handler) &&
            (!r.u32(shown + df::WINDOW_FLAGS, &shown_flags) || !r.u64(shown + df::HELP_TEXT, &shown_text))) {
            shown_handler = 0;
        }
        const uint64_t at = help_text_of(pending, shown_handler, r.global(df::HELP_HANDLER), shown_flags, shown_text);
        uint8_t raw[menu::HELP_RAW_CAP];
        const uint32_t n = at != 0 ? menu::read_help(r, static_cast<uintptr_t>(at), raw, sizeof(raw)) : 0;
        if (n != 0 && hud::menus_draw::decode_game_text(raw, n, out->help, HELP_CHARS) != 0 && printable(out->help)) {
            out->help_at = at;
            out->flags |= FT_HELP;
        } else {
            zero(out->help, sizeof(out->help));
        }
    }
    out->head.epoch = session::epoch();
    out->head.generation = ++g_generation;
    out->built_ms = now != 0 ? now : 1;
    return out->flags != 0;
}

// One member's card from its record; picks only when `picks` is given (active members).
bool read_card(session::game_reader& r, uintptr_t state, uint16_t member, uint8_t slot, uint32_t leader,
               const session::session_record* srec, uint32_t tick_scale, uint64_t targeted, member_card* c,
               pick* picks)
{
    zero(c, sizeof(*c));
    const uintptr_t rec = state + sf::MEMBER_RECORDS + static_cast<uintptr_t>(member) * sf::MEMBER_RECORD_SIZE;
    uint32_t hp = 0;
    uint32_t hp_max = 0;
    uint32_t timed = 0;
    uint32_t lasting = 0;
    uint8_t level = 0;
    if (!r.u32(rec + sf::REC_HP, &hp) || !r.u32(rec + sf::REC_HP_MAX, &hp_max) || !r.u8(rec + sf::REC_LEVEL, &level) ||
        !r.u32(rec + sf::REC_STATUS_TIMED, &timed) || !r.u32(rec + sf::REC_STATUS_LASTING, &lasting)) {
        return false;
    }
    c->member = member;
    c->flags = MF_PRESENT;
    c->slot = slot;
    c->hp = hp;
    c->hp_max = hp_max;
    c->level = level;
    c->status = timed | lasting;
    uint16_t mp = 0;
    uint16_t mp_max = 0;
    if (r.u16(rec + df::REC_MP, &mp) && r.u16(rec + df::REC_MP_MAX, &mp_max)) {
        c->mp = static_cast<int16_t>(mp);
        c->mp_max = static_cast<int16_t>(mp_max);
        c->flags |= MF_MP;
    }
    uint8_t jobs[2] = {0xFF, 0xFF};
    if (!r.read(rec + df::REC_JOBS, jobs, sizeof(jobs))) {
        jobs[0] = jobs[1] = 0xFF;
    }
    const uint32_t j1 = jobs[0] < JOB_COUNT ? jobs[0] + 1u : 0u;
    const uint32_t j2 = jobs[1] < JOB_COUNT ? jobs[1] + 1u : 0u;
    c->jobs = static_cast<uint8_t>(j1 | j2 << 4);
    if (r.u32(rec + df::REC_LP, &c->lp)) {
        c->flags |= MF_LP;
    }
    uint8_t rec_state = 0;
    if (r.u8(rec + df::REC_STATE, &rec_state) && (rec_state & df::REC_GAMBITS_ON) != 0) {
        c->flags |= MF_GAMBITS;
    }
    if (leader == member) {
        c->flags |= MF_LEADER;
    }
    if (member < 64 && (targeted >> member & 1u) != 0) {
        c->flags |= MF_TARGETED;
    }
    c->seat = seat_of(srec, member);
    if (c->seat != 0) {
        c->colour = from_ps2(hud::menus_draw::seat_colour(c->seat - 1u, member, nullptr));
    }
    if (!hud::menus_draw::live_name(NK_MEMBER, member, 0, c->name, NAME_CHARS)) {
        c->name[0] = '\0';
    }
    if (picks != nullptr) {
        hud::hud_unit u = {};
        u.member = member;
        u.status_timed = timed;
        u.status_lasting = lasting;
        if (!r.read(rec + sf::REC_DURATIONS, u.duration, sizeof(u.duration))) {
            zero(u.duration, sizeof(u.duration));
        }
        hud::party_rows::status_pick all[hud::SNAP_STATUS_IDS];
        const uint32_t n = hud::party_rows::pick_statuses(u, tick_scale, all, hud::SNAP_STATUS_IDS);
        const uint32_t take = n < PICKS ? n : PICKS;
        for (uint32_t k = 0; k < take; ++k) {
            picks[k].id = all[k].id;
            picks[k].group = all[k].group;
            picks[k].seconds = static_cast<int16_t>(all[k].seconds < -1 ? -1 : (all[k].seconds > 32767 ? 32767 : all[k].seconds));
        }
        c->pick_count = static_cast<uint8_t>(take);
    }
    return true;
}

bool sample_party(session::game_reader& r, uint64_t now, party_record* out)
{
    zero(out, sizeof(*out));
    uintptr_t state = 0;
    uint16_t all[df::LAYOUT_ENTRIES];
    uint16_t active[df::LAYOUT_ENTRIES];
    uint32_t leader = 0;
    if (!r.ptr(r.global(sf::BATTLE_STATE_PTR), &state) || state == 0 ||
        !r.read(state + sf::LAYOUT_TABLE + df::LAYOUT_ALL * sf::LAYOUT_STRIDE, all, sizeof(all)) ||
        !r.read(state + sf::LAYOUT_TABLE + df::LAYOUT_ACTIVE * sf::LAYOUT_STRIDE, active, sizeof(active)) ||
        !r.u32(state + sf::LEADER_MEMBER, &leader)) {
        return false;
    }
    uint32_t tick_scale = 0;
    r.u32(r.global(sf::TICK_SCALE), &tick_scale);
    session::session_record srec;
    const session::session_record* sp = session::read(&srec) ? &srec : nullptr;
    const uint64_t targeted = sample_targeted(r);
    uint16_t heads[ACTIVE_MAX];
    uint32_t heads_n = 0;
    for (uint32_t k = 0; k < df::LAYOUT_ENTRIES && heads_n < ACTIVE_MAX; ++k) {
        if (active[k] != sf::MEMBER_NONE && active[k] < sf::MEMBER_IDS) {
            heads[heads_n++] = active[k];
        }
    }
    uint16_t slots[df::SLOTS];
    uint32_t slots_n = 0;
    for (uint32_t k = 0; k < df::SLOTS; ++k) {
        uint8_t slot = 0xFF;
        if (r.u8(state + df::SLOT_MEMBERS + k * 2, &slot) && slot < sf::MEMBER_IDS && !in_layout(slots, slots_n, slot)) {
            slots[slots_n++] = slot;
        }
    }
    for (uint32_t k = 0; k < slots_n && heads_n < ACTIVE_MAX; ++k) {
        if (!in_layout(heads, heads_n, slots[k])) {
            heads[heads_n++] = slots[k];
        }
    }
    // The cards in the 3D copies' order: slot members first (+0x5A90, slot k), then any other head; reserves follow
    // the party panel (layout 0).
    uint16_t order[ACTIVE_MAX];
    uint32_t order_n = 0;
    for (uint32_t k = 0; k < slots_n && order_n < ACTIVE_MAX; ++k) {
        if (in_layout(heads, heads_n, slots[k]) && !in_layout(order, order_n, slots[k])) {
            order[order_n++] = slots[k];
        }
    }
    for (uint32_t h = 0; h < heads_n && order_n < ACTIVE_MAX; ++h) {
        if (!in_layout(order, order_n, heads[h])) {
            order[order_n++] = heads[h];
        }
    }
    for (uint32_t h = 0; h < order_n && out->active_count < ACTIVE_MAX; ++h) {
        uint8_t row = 0xFF;
        for (uint32_t k = 0; k < df::LAYOUT_ENTRIES; ++k) {
            if (all[k] == order[h]) {
                row = static_cast<uint8_t>(k);
                break;
            }
        }
        active_card& a = out->active[out->active_count];
        if (read_card(r, state, order[h], row, leader, sp, tick_scale, targeted, &a.m, a.picks)) {
            ++out->active_count;
        }
    }
    for (uint32_t k = 0; k < df::LAYOUT_ENTRIES; ++k) {
        const uint16_t m = all[k];
        if (m == sf::MEMBER_NONE || m >= sf::MEMBER_IDS || in_layout(heads, heads_n, m)) {
            continue;
        }
        if (out->reserve_count < RESERVE_MAX &&
            read_card(r, state, m, static_cast<uint8_t>(k), leader, sp, tick_scale, targeted,
                      &out->reserve[out->reserve_count], nullptr)) {
            ++out->reserve_count;
        }
    }
    if (out->active_count == 0) {
        return false;
    }
    out->head.epoch = session::epoch();
    out->head.generation = ++g_generation;
    out->built_ms = now != 0 ? now : 1;
    return true;
}

void withdraw_records()
{
    if (g_published) {
        g_labels_slot.withdraw();
        g_party_slot.withdraw();
        g_footer_slot.withdraw();
        g_published = false;
    }
}

void watch(uint64_t now)
{
    if (__atomic_load_n(&g_held_mask, __ATOMIC_ACQUIRE) == 0) {
        return;
    }
    const uint64_t last = __atomic_load_n(&g_begin_ms, __ATOMIC_ACQUIRE);
    if (fresh(last, now, SILENT_MS) || !own_try()) {
        return;
    }
    give_back_all();
    own_release();
    bump(g_counters.silent_restores);
}

const char* why_text(uint32_t why)
{
    constexpr struct {
        uint32_t bit;
        const char* text;
    } WHY[] = {
        {WHY_OPTION, "the option is Vanilla"},           {WHY_COOP, "co-op or RENDER is off"},
        {WHY_PINS, "an HH-V row differs or DN-01 is not armed"},              {WHY_FRAMED, "the list's cursor window was not found"},
        {WHY_GPU, "the GPU took no frame"},
        {WHY_LABELS, "the command labels could not be read"}, {WHY_PARTY, "the party could not be read"},
        {WHY_FOCUS, "another screen has the input"},       {WHY_GATE, "the main menu is not up"},
    };
    for (const auto& w : WHY) {
        if ((why & w.bit) != 0) {
            return w.text;
        }
    }
    return "unknown";
}

// The native windows changed now, logged once the set held HELD_SETTLE_MS (a menu opens piece by piece).
void log_held(uint64_t now)
{
    constexpr uint64_t HELD_SETTLE_MS = 300;
    const uint32_t held = __atomic_load_n(&g_held_mask, __ATOMIC_ACQUIRE);
    if (held == g_logged_held) {
        g_held_since_ms = 0;
        return;
    }
    if (g_held_since_ms == 0 || held != g_held_seen) {
        g_held_seen = held;
        g_held_since_ms = now != 0 ? now : 1;
        return;
    }
    if (now - g_held_since_ms < HELD_SETTLE_MS) {
        return;
    }
    g_held_since_ms = 0;
    g_logged_held = held;
    log::line l;
    if (held == 0) {
        l.s("main menu: every native window drawn again");
    } else {
        constexpr const char* NAME[SET_COUNT] = {"command list", "party panel", "layer", "time box", "gil box",
                                                 "help slot 0", "help slot 1"};
        l.s("main menu: never drawn: ");
        bool first = true;
        for (uint32_t p = 0; p < SET_COUNT; ++p) {
            if ((held & (1u << p)) != 0) {
                l.s(first ? "" : ", ").s(NAME[p]);
                first = false;
            }
        }
        l.s(" (their whole subtrees)");
    }
    log::post(log::INFO, l);
}

// A vanilla menu is logged only once its reason held LOG_SETTLE_MS: the first frames of every open wait for the
// records.
void log_changes(uint64_t now)
{
    log_held(now);
    constexpr uint64_t LOG_SETTLE_MS = 500;
    const uint32_t open = __atomic_load_n(&g_open, __ATOMIC_ACQUIRE);
    const uint32_t drawing = __atomic_load_n(&g_drawing, __ATOMIC_ACQUIRE);
    const uint32_t why = __atomic_load_n(&g_why, __ATOMIC_ACQUIRE);
    if (open == g_logged_open && drawing == g_logged_drawing && (drawing != 0 || open == 0 || why == g_logged_why)) {
        g_settle_ms = 0;
        return;
    }
    if (open != 0 && drawing == 0) {
        const uint32_t key = why | 0x80000000u;
        if (g_settle_ms == 0 || g_settle_key != key) {
            g_settle_key = key;
            g_settle_ms = now != 0 ? now : 1;
            return;
        }
        if (now - g_settle_ms < LOG_SETTLE_MS) {
            return;
        }
    }
    g_settle_ms = 0;
    if (open != 0 && drawing != 0) {
        log::post(log::INFO, "main menu: diorama drawn");
    } else if (open != 0) {
        log::line l;
        l.s("main menu: vanilla (").s(why_text(why)).s(")");
        log::post(log::INFO, l);
    } else if (g_logged_open != 0) {
        log::post(log::INFO, "main menu: closed");
    }
    g_logged_open = open;
    g_logged_drawing = drawing;
    g_logged_why = why;
}

}  // namespace

// ---- the rules ----
bool menu_gate(uint8_t mode, uint32_t frontend_id, uint32_t frontend_flag, uint64_t list, uint64_t list_handler,
               uint64_t expected_handler)
{
    return mode == df::MODE_FULLMENU && frontend_flag == 1 && (frontend_id & df::FRONTEND_ID_MASK) == df::FRONTEND_MAIN_MENU &&
           list != 0 && list_handler != 0 && list_handler == expected_handler;
}

uint8_t focus_of(uint32_t list_flags, uint32_t panel_flags, bool panel_found)
{
    if (panel_found && (panel_flags & df::FLAG_FOCUS) != 0 && (list_flags & df::FLAG_FOCUS) == 0) {
        return FOCUS_PARTY;
    }
    if ((list_flags & df::FLAG_FOCUS) != 0 && (!panel_found || (panel_flags & df::FLAG_FOCUS) == 0)) {
        return FOCUS_LIST;
    }
    return FOCUS_NONE;
}

bool presentable(const want_in& in)
{
    return in.option_on != 0 && in.coop_on != 0 && in.render_live != 0 && in.pins_ok != 0 && in.gate != 0 &&
           in.records != 0 && in.other_focus == 0 && fresh(in.focus_ms, in.now, FOCUS_HOLD_MS);
}

uint32_t wanted(const want_in& in)
{
    return presentable(in) && (fresh(in.drawn_ms, in.now, FRESH_MS) || fresh(in.opened_ms, in.now, FRESH_MS))
               ? PIECES_ALL
               : 0u;
}

uint32_t footer_pieces(uint32_t hud_held)
{
    const uint32_t helps = (1u << hide::PIECE_HELP0) | (1u << hide::PIECE_HELP1);
    return (hud_held & helps) != 0 ? FOOT_ALL & ~FOOT_HELPS : FOOT_ALL;
}

uint64_t help_text_of(uint64_t pending, uint64_t shown_handler, uint64_t expected_handler, uint32_t shown_flags,
                      uint64_t shown_text)
{
    if (pending != 0) {
        return pending;
    }
    return shown_handler != 0 && shown_handler == expected_handler && (shown_flags & df::FLAG_DYING) == 0 ? shown_text
                                                                                                           : 0;
}

uint64_t targeted_mask(const int16_t member[df::INFO_ROWS], const uint32_t info_flags[df::INFO_ROWS])
{
    uint64_t mask = 0;
    for (uint32_t k = 0; k < df::INFO_ROWS; ++k) {
        if (member[k] >= 0 && member[k] < 64 && (info_flags[k] & df::INFO_TARGETED) != 0) {
            mask |= uint64_t{1} << member[k];
        }
    }
    return mask;
}

// ---- module ----
void attach(uintptr_t image_base)
{
    g_base = image_base;
}

void configure_from_settings(const ilc_settings& s)
{
    __atomic_store_n(&g_enabled, s.main_menu == ILC_MAIN_MENU_VANILLA ? 0u : 1u, __ATOMIC_RELEASE);
}

bool enabled()
{
    return __atomic_load_n(&g_enabled, __ATOMIC_ACQUIRE) != 0;
}

void step(uint64_t now_ms)
{
    watch(now_ms);
    log_changes(now_ms);
    if (!enabled() || !coop_now()) {
        withdraw_records();
        return;
    }
    session::game_reader r(g_base);
    uint64_t list = 0;
    if (!sample_gate(r, &list)) {
        withdraw_records();
        return;
    }
    labels_record labels;
    party_record party;
    const bool have_labels = sample_labels(r, list, now_ms, &labels);
    const bool have_party = sample_party(r, now_ms, &party);
    footer_record footer;
    if (sample_footer(r, now_ms, &footer)) {
        g_footer_slot.publish(footer);
        bump(g_counters.footer_built);
    } else {
        g_footer_slot.withdraw();
    }
    if (have_labels) {
        g_labels_slot.publish(labels);
        bump(g_counters.labels_built);
    } else {
        g_labels_slot.withdraw();
    }
    if (have_party) {
        g_party_slot.publish(party);
        bump(g_counters.party_built);
    } else {
        g_party_slot.withdraw();
    }
    g_published = true;
    if (g_logged_once == 0 && have_labels && have_party) {
        g_logged_once = 1;
        log::line l;
        l.s("main menu: ").u(labels.count).s(" commands, ").u(party.active_count).s(" active and ")
            .u(party.reserve_count).s(" reserve members read");
        log::post(log::INFO, l);
    }
}

void stop()
{
    withdraw_records();
}

bool begin(uint64_t now_ms, menu_state* state, labels_record* labels, party_record* party)
{
    __atomic_store_n(&g_begin_ms, now_ms != 0 ? now_ms : uint64_t{1}, __ATOMIC_RELEASE);
    if (__atomic_load_n(&g_exiting, __ATOMIC_ACQUIRE) != 0 || !own_try()) {
        return false;
    }
    want_in in = {};
    in.now = now_ms;
    in.option_on = enabled() ? 1 : 0;
    const bool coop = coop_now();
    in.coop_on = coop ? 1 : 0;
    in.render_live = coop ? 1 : 0;
    in.pins_ok = pins_now() ? 1 : 0;
    const bool hard_off = in.option_on == 0 || in.coop_on == 0 || in.pins_ok == 0;
    if (hard_off) {
        if (__atomic_load_n(&g_held_mask, __ATOMIC_ACQUIRE) != 0) {
            give_back_all();
        }
        __atomic_store_n(&g_why, in.option_on == 0 ? WHY_OPTION : (in.coop_on == 0 ? WHY_COOP : WHY_PINS),
                         __ATOMIC_RELEASE);
        __atomic_store_n(&g_drawing, 0u, __ATOMIC_RELEASE);
        __atomic_store_n(&g_open, 0u, __ATOMIC_RELEASE);
        g_opened_ms = 0;
        g_draw_since_ms = 0;
        own_release();
        return false;
    }
    const menu_read m = read_menu();
    in.gate = m.gate;
    if (m.gate != 0) {
        if (m.focus != FOCUS_NONE) {
            g_focus_ms = now_ms != 0 ? now_ms : 1;
        }
        labels_record l;
        if (g_labels_slot.read(l)) {
            copy(&g_labels, &l, sizeof(l));
        }
        party_record p;
        if (g_party_slot.read(p)) {
            copy(&g_party, &p, sizeof(p));
        }
    } else {
        g_focus_ms = 0;
    }
    const bool labels_ok = m.gate != 0 && labels_fit(g_labels, m, now_ms);
    const bool party_ok = m.gate != 0 && party_fits(g_party, now_ms);
    in.records = labels_ok && party_ok ? 1 : 0;
    in.other_focus = m.other_focus;
    in.focus_ms = g_focus_ms;
    in.drawn_ms = __atomic_load_n(&g_drawn_ms, __ATOMIC_ACQUIRE);
    const bool draw = presentable(in);
    if (draw && g_opened_ms == 0) {
        g_opened_ms = now_ms != 0 ? now_ms : 1;
    }
    if (!draw) {
        g_draw_since_ms = 0;
    } else if (g_draw_since_ms == 0) {
        g_draw_since_ms = now_ms != 0 ? now_ms : 1;
    }
    in.opened_ms = g_draw_since_ms;
    const bool ours = wanted(in) != 0;
    if (ours) {
        footer_record f;
        apply_set(read_footer(now_ms, &f));
    } else if (__atomic_load_n(&g_held_mask, __ATOMIC_ACQUIRE) != 0) {
        if (draw) {
            give_back_all();   // presentable, but no diorama frame reached the GPU for FRESH_MS
        } else if (m.gate == 0 || in.records != 0) {
            track_set(m.main_frontend != 0);   // closing, or a sub-screen has the input: kept out of sight
        } else {
            give_back_all();   // the menu is up but the diorama cannot draw it
        }
    }
    uint32_t why = 0;
    if (m.gate == 0) {
        why = WHY_GATE;
    } else {
        why |= m.framed_ok == 0 ? WHY_FRAMED : 0u;
        why |= !labels_ok ? WHY_LABELS : 0u;
        why |= !party_ok ? WHY_PARTY : 0u;
        why |= m.other_focus != 0 || !fresh(g_focus_ms, now_ms, FOCUS_HOLD_MS) ? WHY_FOCUS : 0u;
    }
    __atomic_store_n(&g_why, ours ? 0u : (draw ? WHY_GPU : why), __ATOMIC_RELEASE);
    __atomic_store_n(&g_open, m.gate != 0 ? 1u : 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&g_drawing, ours ? 1u : 0u, __ATOMIC_RELEASE);   // the pad and the native pieces change together
    __atomic_store_n(&g_focus, static_cast<uint32_t>(m.focus), __ATOMIC_RELEASE);
    if (!draw) {
        if (m.gate == 0) {
            g_opened_ms = 0;
        }
        own_release();
        return false;
    }
    state->count = static_cast<uint8_t>(m.count);
    state->cursor = static_cast<uint8_t>(m.cursor);
    state->focus = m.focus != FOCUS_NONE ? m.focus : static_cast<uint8_t>(FOCUS_LIST);
    state->member_cursor = slot_of(g_party, m.cursor_member);
    state->page = diorama_input::PAGE_BUSY;
    state->marked = -1;
    diorama_input::cursor_view own = {};
    if (diorama_input::cursor(now_ms, &own)) {
        state->cursor = own.top < m.count ? own.top : state->cursor;
        state->focus = own.focus;
        state->member_cursor = slot_of(g_party, own.member);
        state->marked = slot_of(g_party, own.mark);
        state->page = own.page;
    }
    zero(state->reserved, sizeof(state->reserved));
    state->opened_ms = g_opened_ms;
    copy(labels, &g_labels, sizeof(g_labels));
    copy(party, &g_party, sizeof(g_party));
    bump(g_counters.frames);
    own_release();
    return true;
}

void note_drawn(uint64_t now_ms)
{
    __atomic_store_n(&g_drawn_ms, now_ms != 0 ? now_ms : uint64_t{1}, __ATOMIC_RELEASE);
}

bool drawing_now(uint64_t now_ms, uint64_t limit_ms)
{
    return __atomic_load_n(&g_drawing, __ATOMIC_ACQUIRE) != 0 &&
           fresh(__atomic_load_n(&g_begin_ms, __ATOMIC_ACQUIRE), now_ms, limit_ms);
}

bool read_party(party_record* out)
{
    party_record p;
    if (!g_party_slot.read(p)) {
        return false;
    }
    copy(out, &p, sizeof(p));
    return true;
}

bool read_footer(uint64_t now_ms, footer_record* out)
{
    footer_record f;
    if (!g_footer_slot.read(f) || !fresh(f.built_ms, now_ms, FRESH_MS)) {
        return false;
    }
    copy(out, &f, sizeof(f));
    return true;
}

void restore_at_exit()
{
    __atomic_store_n(&g_exiting, 1u, __ATOMIC_RELEASE);
    bool owned = own_try();
    for (uint32_t k = 0; k < 200 && !owned; ++k) {
        Sleep(1);
        owned = own_try();
    }
    if (!owned) {
        return;
    }
    if (__atomic_load_n(&g_held_mask, __ATOMIC_ACQUIRE) != 0) {
        give_back_all();
        bump(g_counters.exit_restores);
    }
    own_release();
}

const counters* stats()
{
    return &g_counters;
}

status_view status()
{
    status_view v = {};
    v.held = __atomic_load_n(&g_held_mask, __ATOMIC_ACQUIRE);
    v.why = __atomic_load_n(&g_why, __ATOMIC_ACQUIRE);
    v.open = static_cast<uint8_t>(__atomic_load_n(&g_open, __ATOMIC_ACQUIRE));
    v.drawing = static_cast<uint8_t>(__atomic_load_n(&g_drawing, __ATOMIC_ACQUIRE));
    v.focus = static_cast<uint8_t>(__atomic_load_n(&g_focus, __ATOMIC_ACQUIRE));
    v.entries = static_cast<uint8_t>(__atomic_load_n(&g_entries_n, __ATOMIC_ACQUIRE));
    return v;
}

// ---- host tests ----
void test_reset()
{
    volatile uint64_t* field = &g_counters.frames;
    for (uint32_t k = 0; k < sizeof(counters) / sizeof(uint64_t); ++k) {
        field[k] = 0;
    }
    for (uint32_t p = 0; p < SET_COUNT; ++p) {
        g_set[p] = never_draw::entry{};
    }
    never_draw::clear(never_draw::OWNER_DIORAMA);
    g_entries_n = 0;
    g_logged_held = 0;
    g_held_since_ms = 0;
    g_held_seen = 0;
    g_enabled = 1;
    g_force_gate = -1;
    g_force_pins = -1;
    g_owner = 0;
    g_exiting = 0;
    g_held_mask = 0;
    g_begin_ms = 0;
    g_drawn_ms = 0;
    zero(&g_labels, sizeof(g_labels));
    zero(&g_party, sizeof(g_party));
    g_focus_ms = 0;
    g_opened_ms = 0;
    g_draw_since_ms = 0;
    g_why = WHY_GATE;
    g_open = 0;
    g_drawing = 0;
    g_focus = FOCUS_NONE;
    g_labels_slot.withdraw();
    g_party_slot.withdraw();
    g_footer_slot.withdraw();
    g_published = false;
    g_logged_open = 0;
    g_logged_drawing = 0;
    g_logged_why = 0xFFFFFFFFu;
    g_logged_once = 0;
    g_settle_ms = 0;
    g_settle_key = 0;
}

void test_set_image_base(uintptr_t image_base)
{
    g_base = image_base;
}

void test_force_gate(int32_t coop_and_render)
{
    __atomic_store_n(&g_force_gate, coop_and_render, __ATOMIC_RELEASE);
}

void test_force_pins(int32_t ok)
{
    __atomic_store_n(&g_force_pins, ok, __ATOMIC_RELEASE);
}

void test_set_enabled(bool on)
{
    __atomic_store_n(&g_enabled, on ? 1u : 0u, __ATOMIC_RELEASE);
}

void test_publish(const labels_record* labels, const party_record* party)
{
    if (labels != nullptr) {
        g_labels_slot.publish(*labels);
    } else {
        g_labels_slot.withdraw();
    }
    if (party != nullptr) {
        g_party_slot.publish(*party);
    } else {
        g_party_slot.withdraw();
    }
}

bool test_sample(uint64_t now_ms, labels_record* labels, party_record* party)
{
    session::game_reader r(g_base);
    uint64_t list = 0;
    if (!sample_gate(r, &list)) {
        return false;
    }
    const bool a = sample_labels(r, list, now_ms, labels);
    const bool b = sample_party(r, now_ms, party);
    return a && b;
}

bool test_sample_footer(uint64_t now_ms, footer_record* footer)
{
    session::game_reader r(g_base);
    return sample_footer(r, now_ms, footer);
}

void test_publish_footer(const footer_record* footer)
{
    if (footer != nullptr) {
        g_footer_slot.publish(*footer);
    } else {
        g_footer_slot.withdraw();
    }
}

void test_watch(uint64_t now_ms)
{
    watch(now_ms);
}

}  // namespace ilc::overlay::diorama
