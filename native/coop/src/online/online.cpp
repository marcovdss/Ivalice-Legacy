#include "online/online.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <string.h>

#include "control/control.h"
#include "hud/battle_log.h"
#include "ilc/version.h"
#include "online/area_start.h"
#include "online/bag.h"
#include "online/chests.h"
#include "online/doors.h"
#include "online/foes.h"
#include "online/film.h"
#include "online/friends.h"
#include "online/gear.h"
#include "online/hits.h"
#include "online/lines.h"
#include "online/leave.h"
#include "online/looks.h"
#include "online/net_module.h"
#include "online/password_file.h"
#include "online/mirror.h"
#include "online/marks.h"
#include "online/member.h"
#include "online/mod_check.h"
#include "online/moments.h"
#include "online/music.h"
#include "online/rules.h"
#include "online/own.h"
#include "online/pace.h"
#include "online/page_world.h"
#include "online/talk_world.h"
#include "online/roster.h"
#include "online/puppets.h"
#include "online/quiet_areas.h"
#include "online/save_lock.h"
#include "online/sheets.h"
#include "online/show.h"
#include "online/still.h"
#include "online/scene.h"
#include "online/unit_facts.h"
#include "online/text.h"
#include "online/units_here.h"
#include "online/traps.h"
#include "online/visit.h"
#include "online/vote.h"
#include "online/watch.h"
#include "online/world_hold.h"
#include "online/world_image.h"
#include "online/world_runs.h"
#include "online/world_start.h"
#include "menu/menu_facts.h"
#include "patch/patch_engine.h"
#include "runtime/log.h"
#include "session/reader.h"
#include "session/session.h"
#include "skills/skills_facts.h"
#include "title/title_link.h"
#include "title/title_screen.h"
#include "wait/wait.h"

namespace ilc::online {

volatile uint32_t g_awake = 0;

namespace {

constexpr uint32_t REQUESTS = 4;
constexpr uint32_t EVENTS = 128;
constexpr uint64_t LOOP_FRESH_MS = 100;   // UT-01 stays out while FP-01 ran this recently
constexpr uint64_t PEERS_MS = 250;
constexpr uint64_t WORLD_AGAIN_MS = 500;   // a friend could not be given the world
constexpr uint64_t WORLD_READ_MS = 50;      // it could not be read now
constexpr uint64_t WORLD_SETTLE_MS = 1000;
constexpr uint32_t TITLE_LOCATION = 12;
constexpr uint32_t NO_NUMBER = 0xFFFFFFFFu; // NOTADDR
constexpr uint64_t WAIT_TOLD_MS = 1000;
constexpr uint64_t NO_CHARACTER_MS = 2000;   // an area change of the host leaves the seats empty for a moment
constexpr uint64_t MISSING_MS = 10000;   // foes that wait for their bodies are here by then
constexpr uint32_t MISSING_TOLD = 12;
constexpr uint64_t FOES_TOLD_MS = 30000;
constexpr uint64_t SETTLE_MS = 600;
constexpr uint64_t LATE_LOOK_MS = 200;
constexpr uint64_t SCENE_MOVED_MS = 7000;   // a scene may have moved the party: by then the friends' games have followed
constexpr uint64_t CATCH_UP_MS = 1000;   // after a menu the party may be built anew first
constexpr uint64_t BACK_MS = 1000;       // behind a menu of their own nobody sees the units of a friend's game, and none moves
constexpr uint64_t FOES_WORSE_MS = 3000;
constexpr uint32_t OUTBOX_BYTES = 16384;
constexpr uint32_t ALL_RIGHTS = ILC_ONLINE_RIGHT_PLAY | ILC_ONLINE_RIGHT_EXTRA;
constexpr char LET_IN[] = "Waiting for the host to let you in.";
constexpr char OPENING_AGAIN[] = "The way in for new friends is being opened again.";
constexpr char WAIT_FOR_HOST[] = "Waiting for the host's world.";
constexpr char WAIT_FOR_FIELD[] = "You go in as soon as no menu or scene is open.";
constexpr char WAIT_LEFT_BEHIND[] = "The host went on. Close the menu.";
constexpr char WAIT_FOR_OWN[] = "Your own game cannot be left here. Go to another area or load another save.";
constexpr char LOADED_OWN[] = "You loaded another save, so you left the host's game.";
constexpr char WENT_TO_TITLE[] = "You went back to the title, so you left the host's game.";
constexpr char OTHER_MODS[] = " has other mods: read " ILC_MODS_FILE " in the game folder.";
constexpr char OTHER_MOD_SETTINGS[] = " has other mod settings: ";
constexpr char OTHER_VERSION[] = " has another version.";   // the network module's own words after the name

static_assert(static_cast<uint32_t>(ILC_ONLINE_ROUTE_LAN) == ILN_ROUTE_LAN && static_cast<uint32_t>(ILC_ONLINE_ROUTE_STEAM) == ILN_ROUTE_STEAM &&
                  static_cast<uint32_t>(ILC_ONLINE_ROUTE_LOCAL) == ILN_ROUTE_LOCAL,
              "routes are the network module's");
static_assert(static_cast<uint32_t>(ILC_ONLINE_STATE_OFF) == ILN_IDLE && static_cast<uint32_t>(ILC_ONLINE_STATE_OPENING) == ILN_OPENING &&
                  static_cast<uint32_t>(ILC_ONLINE_STATE_HOSTING) == ILN_HOSTING && static_cast<uint32_t>(ILC_ONLINE_STATE_FINDING) == ILN_FINDING &&
                  static_cast<uint32_t>(ILC_ONLINE_STATE_PROVING) == ILN_PROVING && static_cast<uint32_t>(ILC_ONLINE_STATE_ASKING) == ILN_ASKING &&
                  static_cast<uint32_t>(ILC_ONLINE_STATE_JOINED) == ILN_JOINED,
              "states are the network module's");
static_assert(static_cast<uint32_t>(ILC_ONLINE_REASON_LEFT) == ILN_LEFT && static_cast<uint32_t>(ILC_ONLINE_REASON_LOST) == ILN_LOST &&
                  static_cast<uint32_t>(ILC_ONLINE_REASON_KICKED) == ILN_KICKED && static_cast<uint32_t>(ILC_ONLINE_REASON_VERSION) == ILN_VERSION &&
                  static_cast<uint32_t>(ILC_ONLINE_REASON_NOT_FOUND) == ILN_NOT_FOUND && static_cast<uint32_t>(ILC_ONLINE_REASON_CRYPTO) == ILN_CRYPTO,
              "reasons up to 16 are the network module's");
static_assert(ILC_ONLINE_FRIENDS == ILN_FRIENDS);
static_assert(static_cast<uint32_t>(STREAM_IMAGE) == ILN_STREAM_BULK);

struct build_text {
    char text[ILN_NAME_MAX];
};

constexpr build_text make_build_id()
{
    build_text b = {};
    uint32_t n = 0;
    for (const char* v = ILC_MOD_VERSION; *v != '\0'; ++v) {
        b.text[n++] = *v;
    }
    b.text[n++] = '-';
    for (uint32_t i = 0; i < 12; ++i) {
        b.text[n++] = "0123456789abcdef"[ILC_SOURCE_ID0 >> (60 - 4 * i) & 15];
    }
    return b;
}
constexpr build_text BUILD_ID = make_build_id();

// code and address: host tests only. A player's password comes from the file.
struct waiting_request {
    ilc_online_command command;
    bool local_route;
    char code[ILN_NAME_MAX];
    char address[32];
};

struct asker {
    uint32_t peer;   // 0 = free
    uint8_t name[ILC_ONLINE_NAME_MAX];
};

// Guards the mailbox, g_shown and g_questions. The game thread only tries it.
SRWLOCK g_lock = SRWLOCK_INIT;
waiting_request g_queue[REQUESTS];
uint32_t g_queued = 0;
ilc_online g_shown;
asker g_questions[ILC_ONLINE_FRIENDS];

volatile uint32_t g_busy = 0;    // held while the module is being called
volatile uint32_t g_closed = 0;  // never undone
volatile int32_t g_forced = -1;  // host tests only
volatile int32_t g_forced_world = -1;
volatile int32_t g_forced_field = -1;

// Under g_busy.
const net_calls* g_net = nullptr;
bool g_open = false;
bool g_hosting = false;
bool g_dirty = false;
ilc_online g_view;
asker g_askers[ILC_ONLINE_FRIENDS];
uint64_t g_peers_at = 0;
uint32_t g_steps = 0;
uint32_t g_polls = 0;
bool g_opening_again = false;    // the text on the page is OPENING_AGAIN
uintptr_t g_image = session::facts::IMAGE_VA;
bool g_showing = false;          // the last step showed the host's world
mirror_counts g_mirrored;
scene g_scene;                   // a friend's: what the host told
uint32_t g_told_world = NO_NUMBER;   // host: the number of the world everybody was told to go into
struct {
    bool any;
    uint32_t location;
    uint32_t world;
} g_came;                        // a friend's: the last world of this session
uint32_t g_number = 0;           // of that world, another one for every world to go into
const char* g_wait = nullptr;    // what the way in waits for
bool g_waits_here = false;       // the next area has loaded and waits for the host
uint64_t g_wait_at = 0;
bool g_wait_told = false;
const visit_calls* g_test_calls = nullptr;
bool g_listens = false;          // to what the host's game shows
bool g_damaged = false;          // the host sent bytes that make no sense
uint32_t g_nonsense_from = 0;    // the friend who did, until the module says they are out
int32_t g_told_still = -1;       // host: still_why the friends know, -1 = tell them
uint8_t g_told_pace = 0;
vote_state g_vote;                // host
vote_record g_told_vote;
bool g_voting = false;
uint8_t g_still = STILL_NO;      // a friend's: why the host's world stands
uint64_t g_catch_up = 0;         // the host's: until then the friends who walked on are put where they are
uint64_t g_late_look = 0;
uint64_t g_still_at = 0;
bool g_still_told = false;
bool g_stands = false;            // a friend's: this world is held

leave_record g_leave;            // both sides: what the players read about it

// Lines that stand in the battle log for as long as they are true. The host's name is another computer's.
struct state_lines {
    uint8_t name[ILC_ONLINE_NAME_MAX];
    uint8_t why;                 // STILL_NO = no line
    leave_record leave;
    bool lost;
    bool watches;
    bool seated;                 // a seat is theirs, only no character yet
};
state_lines g_lines;             // under g_lock

// Who came and went, each a line of its own.
constexpr uint32_t NEWS_KEPT = 4;
struct news {
    uint8_t name[ILC_ONLINE_NAME_MAX];
    char what[24];
};
news g_news[NEWS_KEPT];          // under g_busy; news n is in place n % NEWS_KEPT
uint32_t g_news_count = 0;
news g_news_shown[NEWS_KEPT];    // under g_lock
uint32_t g_news_shown_count = 0;

enum sharing : uint32_t { SHARES_NOTHING = 0, HOSTS_FRIENDS = 1, IS_AWAY = 2 };
volatile uint32_t g_shared = SHARES_NOTHING;
volatile uint64_t g_bodies = 0;
volatile uint32_t g_watches = 0;
uint64_t g_idle_since = 0;       // 0 = a character is theirs, or nobody can tell now

// Reliable records of one step, sent together.
struct outbox {
    uint8_t bytes[OUTBOX_BYTES];
    uint32_t used;
};
outbox g_outbox;

// What the log says about the picture a friend has.
struct picture {
    uint32_t location;
    uint32_t units;
    uint32_t checks_ok;
    uint32_t checks_bad;
    uint32_t world_bytes;        // of the last world that came, packed
    uint32_t world_location;
    uint32_t worlds;
    mirror_counts here;          // the host's units in this game
    bool shows;                  // `here` counts
    bool follows;                // this game lets in the host's foes only
    uint8_t visit;
    uint8_t where;               // visit_place
    uint32_t mods_compared;
    uint32_t mods_differ;        // in the last comparison
};
picture g_picture;               // under g_lock

uint32_t g_mods_compared = 0;
uint32_t g_mods_differ = 0;

uint32_t g_owed[ILC_ONLINE_FRIENDS];   // host: friends the world still has to go to
uint64_t g_owed_at = 0;
uint64_t g_settled_at = 0;   // not before this: a world has just started
bool g_loads = false;        // host: an area loads

// Host: an area change has begun, and its image is not sent yet.
struct {
    bool any;
    uint32_t location;
    uint32_t world;
} g_leaves;
uint32_t g_has_early[ILC_ONLINE_FRIENDS];   // friends who got the last early image

// Where the host stood in this session, and at which point of the story: no scene opens it again at the same one.
struct stood {
    uint32_t location;
    int32_t story;
};
constexpr uint32_t STOOD_KEPT = 64;
stood g_stood[STOOD_KEPT];
uint32_t g_stood_count = 0;
uint32_t g_starts = 0;

volatile uint64_t g_loop_at = 0;

bool ready()
{
    if (__atomic_load_n(&g_closed, __ATOMIC_ACQUIRE) != 0) {
        return false;
    }
    const int32_t forced = __atomic_load_n(&g_forced, __ATOMIC_RELAXED);
    if (forced >= 0) {
        return forced != 0;
    }
    return patch::liveness_record()->armed == 1 && control::current_state() == control::STATE_ON;
}

bool in_a_world()
{
    const int32_t forced = __atomic_load_n(&g_forced_world, __ATOMIC_RELAXED);
    if (forced >= 0) {
        return forced != 0;
    }
    session::session_record s;
    return session::epoch() != 0 && (!session::read(&s) || s.phase > session::PHASE_NO_WORLD);
}

void say(uint32_t reason, const char* a, const char* b = "")
{
    g_view.reason = static_cast<uint8_t>(reason);
    set_text(g_view.text, a, b);
    ++g_view.notice;
    g_opening_again = false;
    g_dirty = true;
}

// `what` goes after the name. A line of the battle log has room for its first words, without a full stop.
void say_about(uint32_t reason, const char* name, const char* what)
{
    say(reason, name, what);
    news& n = g_news[g_news_count % NEWS_KEPT];
    size_t len = 0;
    while (what[len] != '\0' && what[len] != ':' && what[len] != '.') {
        ++len;
    }
    if (len < sizeof(n.what)) {
        n = {};
        memcpy(n.name, name, strnlen(name, sizeof(n.name) - 1));
        memcpy(n.what, what, len);
        ++g_news_count;
    }
}

void say_reason(uint32_t reason)
{
    say(reason, sentence(reason));
}

void forget_asker(uint32_t peer)
{
    uint32_t n = 0;
    for (const asker& a : g_askers) {
        if (a.peer != 0 && a.peer != peer) {
            g_askers[n++] = a;
        }
    }
    for (; n < ILC_ONLINE_FRIENDS; ++n) {
        g_askers[n] = {};
    }
}

void owe_world(uint32_t peer, bool owed)
{
    for (uint32_t& p : g_owed) {
        if (p == peer) {
            p = 0;
        }
    }
    for (uint32_t& p : g_owed) {
        if (owed && p == 0) {
            p = peer;
            g_owed_at = 0;
            return;
        }
    }
}

bool stood_before(uint32_t location, int32_t story)
{
    for (uint32_t i = 0; i < g_stood_count && i < STOOD_KEPT; ++i) {
        if (g_stood[i].location == location && g_stood[i].story == story) {
            return true;
        }
    }
    return false;
}

// A friend who waits for the host sees nothing, so never for as long as a scene lasts.
bool opens_quietly(uint32_t location, int32_t story)
{
    for (const uint16_t quiet : QUIET_AREAS) {
        if (quiet == location) {
            return true;
        }
    }
    return stood_before(location, story);
}

bool has_early(uint32_t peer, bool forget)
{
    for (uint32_t& p : g_has_early) {
        if (p == peer && peer != 0) {
            p = forget ? 0 : p;
            return true;
        }
    }
    return false;
}

void early_is_old()
{
    g_leaves = {};
    memset(g_has_early, 0, sizeof(g_has_early));
}

bool order_to_host(uint32_t source, uint32_t target, uint8_t reserve, uint16_t action);
void use_at_host();

void listen(bool on)
{
    if (g_listens != on) {
        g_listens = on;
        hits_listen(on);
        lines_listen(on);
    }
}

// Back to nothing, with the last sentence kept.
void close_session()
{
    if (g_open) {
        g_net->close();
    }
    g_open = false;
    g_showing = false;
    g_opening_again = false;
    const uint32_t notice = g_view.notice;
    const uint8_t reason = g_view.reason;
    uint8_t text[ILC_ONLINE_TEXT_MAX];
    memcpy(text, g_view.text, sizeof(text));
    g_view = {};
    g_view.notice = notice;
    g_view.reason = reason;
    memcpy(g_view.text, text, sizeof(text));
    memset(g_askers, 0, sizeof(g_askers));
    memset(g_owed, 0, sizeof(g_owed));
    early_is_old();
    g_stood_count = 0;
    watch_exits(nullptr);
    scene_clear(g_scene);
    puppets_walk(false);
    mirror_clear();
    foes_clear();
    foes_free(false);
    show_skip(g_scene);
    lines_skip(g_scene);
    friends_clear();
    own_clear();
    roster_clear();
    gear_clear();
    sheets_clear();
    licences_clear();
    looks_want(false);
    looks_skip();
    rules_want(false);
    if (!visit_busy()) {
        rules_skip();
    }
    music_skip();
    member_skip();
    bag_skip();
    mods_clear();
    listen(false);
    g_mirrored = {};
    forget_world();
    g_came = {};
    g_wait = nullptr;
    if (!visit_busy()) {
        world_start_watch(false);
    }
    g_damaged = false;
    g_nonsense_from = 0;
    g_told_still = -1;
    g_told_vote = {};
    g_still = STILL_NO;
    g_still_told = false;
    g_stands = false;
    g_leave = {};
    leave_clear();
    wait::hold_for_host(false);
    clock_waits(false);
    talk_world_frame(false);
    page_world_frame(false);
    battle_menus_frame(false);
    g_catch_up = 0;
    g_dirty = true;
}

void clear_text()
{
    g_view.reason = ILC_ONLINE_REASON_NONE;
    memset(g_view.text, 0, sizeof(g_view.text));
    g_dirty = true;
}

// True when the session opened.
bool opened(int32_t result, uint32_t route)
{
    if (result == ILN_OK) {
        g_open = true;
        read_mods();
        session::set_online_seats(0, !g_hosting);
        world_hold_orders(order_to_host);
        world_hold_presses(use_at_host);
        world_hold_foes(foe_updated);
        world_hold_chests([](uintptr_t row, uintptr_t thread) {
            return visit_where() == VISIT_GOING_HOME ? CHEST_OWN_ROLL : chest_comes(g_scene, visit_worlds(), row, thread) ? CHEST_STANDS : CHEST_GONE;
        });
        world_hold_contacts([](uintptr_t caster, uintptr_t target) { show_blow(caster, target, patch::now_ms()); });
        g_view.route = static_cast<uint8_t>(route);
        g_view.rights = g_hosting ? ALL_RIGHTS : 0;
        clear_text();
        return true;
    }
    iln_status_info info = {};
    if (result == ILN_E_START) {
        g_net->status(&info);
    }
    say_reason(result == ILN_E_START ? info.last_error : static_cast<uint32_t>(ILC_ONLINE_REASON_MISSING));
    close_session();
    return false;
}

// Room for ONLINE_NAME_CHARS characters of four bytes, the most UTF-8 needs.
struct own_name {
    uint8_t shown[ILC_ONLINE_NAME_MAX];

    own_name()
    {
        char raw[4 * ILC_ONLINE_NAME_CHARS + 1] = {};
        g_net->own_name(raw, sizeof(raw));
        clean_name(raw, sizeof(raw), shown);
        wipe(raw, sizeof(raw));
    }

    const char* text() const
    {
        return reinterpret_cast<const char*>(shown);
    }
};

void host(uint32_t route, const char* password)
{
    g_hosting = true;
    g_starts = world_starts();
    g_told_world = NO_NUMBER;
    world_start_watch(true);
    opened(g_net->host(route, password, own_name().text(), BUILD_ID.text), route);
}

void join(uint32_t route, const char* password, const char* address)
{
    g_hosting = false;
    world_start_watch(true);
    opened(g_net->connect(route, password, own_name().text(), BUILD_ID.text, address), route);
}

void start(const waiting_request& r)
{
    const ilc_online_command& c = r.command;
    if (g_open) {
        return say_reason(ILC_ONLINE_REASON_IN_SESSION);
    }
    if (c.action == ILC_ONLINE_CONNECT && !in_a_world() && !title::link::joining()) {
        return say_reason(ILC_ONLINE_REASON_NO_WORLD);
    }
    if (c.action == ILC_ONLINE_HOST && visit_busy()) {
        return say_reason(ILC_ONLINE_REASON_NOT_HOME);
    }
    if (c.route == ILC_ONLINE_ROUTE_LOCAL && !r.local_route) {
        return say_reason(ILC_ONLINE_REASON_LOCAL_OFF);
    }
    g_net = find_net();
    if (g_net == nullptr) {
        return say_reason(ILC_ONLINE_REASON_MISSING);
    }
    char written[ILN_NAME_MAX] = {};
    if (r.code[0] == '\0') {
        const uint32_t reason = read_password(written);
        if (reason != ILC_ONLINE_REASON_NONE) {
            return say_reason(reason);
        }
    }
    const char* const password = r.code[0] != '\0' ? r.code : written;
    if (c.action == ILC_ONLINE_HOST) {
        host(c.route, password);
    } else {
        join(c.route, password, r.address[0] != '\0' ? r.address : nullptr);
    }
    wipe(written, sizeof(written));
}

void run(const waiting_request& r)
{
    const ilc_online_command& c = r.command;
    if (!ready()) {
        return say_reason(ILC_ONLINE_REASON_COOP_OFF);
    }
    const uint32_t rights = (c.rights & ALL_RIGHTS) | ILC_ONLINE_RIGHT_PLAY;
    int32_t result = ILN_E_PEER;
    switch (c.action) {
    case ILC_ONLINE_HOST:
    case ILC_ONLINE_CONNECT:
        return start(r);
    case ILC_ONLINE_CLOSE:
        clear_text();
        return close_session();
    case ILC_ONLINE_ANSWER:
        result = g_open ? g_net->answer(c.peer, c.accept, rights) : result;
        break;
    case ILC_ONLINE_RIGHTS:
        result = g_open ? g_net->rights(c.peer, rights) : result;
        g_peers_at = 0;
        break;
    case ILC_ONLINE_KICK:
        result = g_open ? g_net->kick(c.peer) : result;
        break;
    default:
        break;
    }
    if (result != ILN_OK) {
        say_reason(ILC_ONLINE_REASON_NO_PLAYER);
    }
}

void on_state(const iln_event& e)
{
    const bool was_open = g_hosting && g_view.state == ILC_ONLINE_STATE_HOSTING;
    const bool lost = e.state == ILN_FINDING && e.reason == ILN_LOST;
    g_view.state = static_cast<uint8_t>(e.state);
    g_view.returning = lost || (g_view.returning != 0 && e.state != ILN_JOINED && e.state != ILN_IDLE) ? 1 : 0;
    g_dirty = true;
    if (lost) {
        g_view.rights = 0;
        scene_clear(g_scene);
        say(ILC_ONLINE_REASON_LOST, "The connection was lost. Trying to get back in.");
    } else if (e.state == ILN_ASKING) {
        say(ILC_ONLINE_REASON_NONE, LET_IN);
    } else if (e.state == ILN_OPENING && was_open) {
        say(ILC_ONLINE_REASON_NONE, OPENING_AGAIN);
        g_opening_again = true;
    } else if (e.state == ILN_HOSTING && g_opening_again) {
        g_opening_again = false;
        clear_text();
    } else if (e.state == ILN_JOINED) {
        mods_with(ILN_PEER_HOST);
        clear_text();
    } else if (e.state == ILN_IDLE) {
        say_reason(e.reason);
    }
}

// The names in these events come from other computers.
void on_friend(const iln_event& e)
{
    uint8_t name[ILC_ONLINE_NAME_MAX];
    size_t len = strnlen(e.text, sizeof(e.text));
    if (e.kind == ILN_EV_ERROR) {
        const size_t tail = sizeof(OTHER_VERSION) - 1;
        if (e.reason != ILN_VERSION || len < tail || memcmp(e.text + len - tail, OTHER_VERSION, tail) != 0) {
            return;
        }
        len -= tail;
    }
    clean_name(e.text, len, name);
    const char* const shown = reinterpret_cast<const char*>(name);
    if (e.kind == ILN_EV_ASKS) {
        for (asker& a : g_askers) {
            if (a.peer == 0) {
                a.peer = e.peer;
                memcpy(a.name, name, sizeof(name));
                break;
            }
        }
        g_dirty = true;
        return;
    }
    forget_asker(e.peer);
    owe_world(e.peer, e.kind == ILN_EV_PEER_IN);
    has_early(e.peer, true);
    if (e.kind == ILN_EV_PEER_IN) {
        friend_in(e.peer);
        mods_with(e.peer);
    } else if (e.kind == ILN_EV_PEER_OUT && e.reason == ILN_LOST) {
        friend_away(e.peer);
        mods_forget(e.peer);
    } else {
        friend_out(e.peer);
        mods_forget(e.peer);
    }
    if (e.kind == ILN_EV_PEER_IN) {
        watch_restart();
        g_told_still = -1;
        g_told_vote.needed = PLAYERS_MOST + 1;   // tell them
        g_leave = {};
        say_about(ILC_ONLINE_REASON_NONE, shown, e.returned != 0 ? " is back." : " joined.");
    } else if (e.kind == ILN_EV_PLACE_FREE) {
        say_about(ILC_ONLINE_REASON_LOST, shown, " did not come back.");
    } else {
        const bool nonsense = e.reason == ILN_KICKED && e.peer == g_nonsense_from;
        const uint32_t reason = nonsense ? static_cast<uint32_t>(ILN_BAD_DATA) : e.reason;
        g_nonsense_from = nonsense ? 0 : g_nonsense_from;
        if (reason == ILC_ONLINE_REASON_REFUSED) {   // the host's own answer is no news
            say(reason, shown, about_friend(reason));
        } else if (about_friend(reason) != nullptr) {
            say_about(reason, shown, about_friend(reason));
        }
    }
}

void on_records(const iln_event& e)
{
    uint32_t at = 0;
    uint32_t areas = 0;
    uint32_t checks = 0;
    // A host sends neither more bytes nor more of these two at once. They are the costly ones.
    g_damaged = g_damaged || e.len > OUTBOX_BYTES;
    while (at < e.len && !g_damaged) {
        static record r;
        const uint32_t n = read_record(e.data + at, e.len - at, &r);
        areas += r.kind == REC_AREA ? 1 : 0;
        checks += r.kind == REC_CHECK ? 1 : 0;
        g_damaged = n == 0 || areas > 1 || checks > 1 || (r.kind == REC_MOVE) != (e.stream == STREAM_MOVE) || !scene_apply(g_scene, r);
        at += n;
    }
    g_dirty = g_dirty || e.stream == STREAM_WORLD;
}

uint32_t one_way_ms(uint32_t peer)
{
    for (uint32_t i = 0; i < g_view.peer_count; ++i) {
        if (g_view.peers[i].peer == peer) {
            return g_view.peers[i].round_trip_ms / 2;
        }
    }
    return 0;
}

// The host is 1.
uint32_t voter(uint32_t peer) { return peer + 1; }

uint32_t players_here(uint32_t* who)
{
    uint32_t n = 1;
    if (who != nullptr) {
        who[0] = 1;
    }
    for (uint32_t i = 0; i < g_view.peer_count && n < VOTERS; ++i) {
        if (g_view.peers[i].present != 0) {
            if (who != nullptr) {
                who[n] = voter(g_view.peers[i].peer);
            }
            ++n;
        }
    }
    return n;
}

void remove_for_nonsense(uint32_t peer)
{
    g_nonsense_from = peer;
    g_net->kick(peer);
}

// One thing at a time. Anything else is damage, and that friend has to go.
void on_friend_record(const iln_event& e, uint64_t now)
{
    static record r;
    const bool whole = read_record(e.data, e.len, &r) == e.len;
    if (whole && r.kind == REC_STEER && e.stream == STREAM_MOVE) {
        session::game_reader here(g_image);
        friend_steers(e.peer, r.steer, watch_visit(), one_way_ms(e.peer), pace_rate(pace_here(here)), now);
    } else if (whole && r.kind == REC_WISH && r.wish.kind == WISH_PACE && e.stream == STREAM_WORLD) {
        session::game_reader here(g_image);
        vote_press(g_vote, voter(e.peer), static_cast<uint8_t>(r.wish.what), pace_setting(here), players_here(nullptr), now);
    } else if (whole && r.kind == REC_WISH && r.wish.kind == WISH_PARTY && e.stream == STREAM_WORLD) {
        if (r.wish.visit == watch_visit()) {
            session::game_reader here(g_image);
            party_wished(here, r.wish, now);
        }
    } else if (whole && r.kind == REC_WISH && e.stream == STREAM_WORLD) {
        friend_wishes(e.peer, r.wish, watch_visit(), one_way_ms(e.peer), now);
    } else if (whole && r.kind == REC_GEAR && e.stream == STREAM_WORLD) {
        friend_dresses(e.peer, r.gear);
    } else if (whole && r.kind == REC_LICENCES && e.stream == STREAM_WORLD) {
        friend_buys(e.peer, r.licences);
    } else if (whole && r.kind == REC_SHEET && e.stream == STREAM_WORLD) {
        friend_sets_gambits(e.peer, r.sheet);
    } else {
        remove_for_nonsense(e.peer);
    }
}

void on_mods(const iln_event& e)
{
    if (!mods_came(e.peer, e.data, e.len)) {
        if (g_hosting) {
            remove_for_nonsense(e.peer);
        } else {
            g_damaged = true;
        }
    }
}

// The same world comes again after a lost connection. Whoever stands in it stays.
void on_world(const iln_event& e, uint64_t now)
{
    g_dirty = true;
    if (!take_world(e.data, e.len)) {
        g_damaged = true;
        return;
    }
    const world_here w = world_taken();
    if (!g_came.any || g_came.location != w.location || g_came.world != w.world) {
        ++g_number;
    }
    g_came = {true, w.location, w.world};
    note_moment(WORLD_CAME, w.location, w.world, e.len, now);
}

void on_event(const iln_event& e, uint64_t now)
{
    switch (e.kind) {
    case ILN_EV_MESSAGE:
        if (e.stream == STREAM_MODS) {
            on_mods(e);
        } else if (!g_hosting && e.stream == STREAM_IMAGE) {
            on_world(e, now);
        } else if (!g_hosting) {
            on_records(e);
        } else {
            on_friend_record(e, now);
        }
        break;
    case ILN_EV_STATE:
        on_state(e);
        break;
    case ILN_EV_ASKS:
    case ILN_EV_PEER_IN:
    case ILN_EV_PEER_OUT:
    case ILN_EV_PLACE_FREE:
    case ILN_EV_ERROR:
        if (g_hosting) {
            on_friend(e);
        }
        break;
    default:
        break;
    }
}

void read_peers(uint64_t now)
{
    static iln_status_info info;
    g_peers_at = now;
    g_net->status(&info);
    memset(g_view.peers, 0, sizeof(g_view.peers));
    g_view.peer_count = static_cast<uint8_t>(info.peers <= ILC_ONLINE_FRIENDS ? info.peers : ILC_ONLINE_FRIENDS);
    for (uint32_t i = 0; i < g_view.peer_count; ++i) {
        const iln_peer_status& from = info.peer[i];
        ilc_online_peer& to = g_view.peers[i];
        to.peer = from.peer;
        to.round_trip_ms = from.round_trip_ms;
        to.silent_ms = from.silent_ms;
        to.present = from.present != 0 ? 1 : 0;
        to.rights = static_cast<uint8_t>(from.rights & ALL_RIGHTS);
        clean_name(from.name, sizeof(from.name), to.name);
        if (!g_hosting) {
            g_view.rights = to.rights;
        } else {
            friend_may(from.peer, (from.rights & ILC_ONLINE_RIGHT_EXTRA) != 0);
        }
    }
    g_view.asks_count = 0;
    for (const asker& a : g_askers) {
        g_view.asks_count = static_cast<uint8_t>(g_view.asks_count + (a.peer != 0 ? 1 : 0));
    }
    g_view.asks_peer = g_askers[0].peer;
    memcpy(g_view.asks_name, g_askers[0].name, sizeof(g_view.asks_name));
    g_dirty = true;
}

void send_outbox()
{
    if (g_outbox.used != 0) {
        g_net->send(ILN_PEER_ALL, STREAM_WORLD, g_outbox.bytes, g_outbox.used, 1);
        g_outbox.used = 0;
    }
}

void tell_friends(void*, const record& r)
{
    if (r.kind == REC_MOVE) {
        uint8_t bytes[RECORD_MAX];
        const uint32_t n = write_record(r, bytes, sizeof(bytes));
        if (n != 0) {
            g_net->send(ILN_PEER_ALL, STREAM_MOVE, bytes, n, 0);
        }
        return;
    }
    if (sizeof(g_outbox.bytes) - g_outbox.used < RECORD_MAX) {
        send_outbox();
    }
    g_outbox.used += write_record(r, g_outbox.bytes + g_outbox.used, sizeof(g_outbox.bytes) - g_outbox.used);
}

bool tell_friend(void*, uint32_t peer, const record& r)
{
    uint8_t bytes[RECORD_MAX];
    const uint32_t n = write_record(r, bytes, sizeof(bytes));
    return n != 0 && g_net->send(peer, STREAM_WORLD, bytes, n, 1) != ILN_E_BUSY;
}

void tell_host(void*, const record& r)
{
    uint8_t bytes[RECORD_MAX];
    const uint32_t n = write_record(r, bytes, sizeof(bytes));
    const bool lossy = r.kind == REC_STEER;
    if (n != 0) {
        g_net->send(ILN_PEER_ALL, lossy ? STREAM_MOVE : STREAM_WORLD, bytes, n, lossy ? 0 : 1);
    }
}

perform_calls act_calls()
{
    const uintptr_t slide = g_image - session::facts::IMAGE_VA;
    return {reinterpret_cast<order_fn>(unit_facts::GIVE_ORDER + slide), reinterpret_cast<start_fn>(unit_facts::START_ACTION + slide), unit_facts::WAIT_COMMAND + slide};
}

// Class skills and summons stop the battle, and only the host's game does that.
bool starts_here(uint32_t target, uint16_t action)
{
    namespace mf = menu::facts;
    return target != 0 && action <= skills::facts::ACTION_LAST && (action < mf::QUICKENING_FIRST || action > mf::QUICKENING_LAST) &&
           (action < mf::ESPER_FIRST || action > mf::ESPER_LAST) && g_scene.still == STILL_NO && !g_stands;
}

// The menus run between two steps, on the same thread.
bool order_to_host(uint32_t source, uint32_t target, uint8_t reserve, uint16_t action)
{
    static record out;
    if (__atomic_exchange_n(&g_busy, 1u, __ATOMIC_ACQUIRE) != 0) {
        return false;
    }
    session::game_reader r(g_image);
    const bool taken = g_open && g_showing && own_order(r, g_scene, source, target, reserve, action, &out);
    if (taken) {
        tell_host(nullptr, out);
        if (starts_here(target, action)) {
            mirror_begin(r, source, target, action, act_calls());
        }
    }
    __atomic_store_n(&g_busy, 0u, __ATOMIC_RELEASE);
    return taken;
}

void use_at_host()
{
    static record out;
    if (__atomic_exchange_n(&g_busy, 1u, __ATOMIC_ACQUIRE) != 0) {
        return;
    }
    session::game_reader r(g_image);
    if (g_open && g_showing && own_use(r, g_scene, &out)) {
        tell_host(nullptr, out);
    }
    __atomic_store_n(&g_busy, 0u, __ATOMIC_RELEASE);
}

bool world_stands()
{
    const int32_t forced = __atomic_load_n(&g_forced_world, __ATOMIC_RELAXED);
    if (forced >= 0) {
        return forced != 0;
    }
    session::session_record s;
    return session::read(&s) && (s.head.flags & session::GATE_WORLD) != 0;
}

visit_calls calls_now() { return g_test_calls != nullptr ? *g_test_calls : visit_calls_at(g_image); }

uint8_t phase_now()
{
    const int32_t forced = __atomic_load_n(&g_forced_field, __ATOMIC_RELAXED);
    if (forced >= 0) {
        return static_cast<uint8_t>(forced == 2 ? session::PHASE_CUTSCENE : forced != 0 ? session::PHASE_FIELD : session::PHASE_MENU);
    }
    session::session_record s;
    return session::read(&s) ? s.phase : static_cast<uint8_t>(session::PHASE_STOPPED);
}

// The battle log is hidden in menus and gone while an area loads.
bool in_the_field()
{
    return phase_now() == session::PHASE_FIELD;
}

// The game itself saves from a menu. A shop and a talk are part of a script that is halfway.
bool world_can_be_read(session::game_reader& r)
{
    const uint8_t phase = phase_now();
    const still_why why = phase == session::PHASE_MENU && !film_told() ? why_still(r, phase) : STILL_TALK;
    return phase == session::PHASE_FIELD || why == STILL_NO || why == STILL_MENU;
}

void stood_here(uint32_t location, int32_t story)
{
    if (!stood_before(location, story)) {
        g_stood[g_stood_count++ % STOOD_KEPT] = {location, story};
    }
}

// `change`: to the friends who have the early one, and the whole world to everybody else.
void send_world(uint32_t location, uint32_t world, bool change, uint64_t now)
{
    packed_world p = {};
    for (uint32_t& peer : g_owed) {
        if (peer == 0 || has_early(peer, false) != change) {
            continue;
        }
        p = p.len != 0 ? p : change ? pack_change() : pack_whole();
        if (p.len == 0) {
            has_early(peer, true);
        } else if (g_net->send(peer, STREAM_IMAGE, p.bytes, p.len, 1) != ILN_E_BUSY) {
            has_early(peer, true);
            peer = 0;
            note_moment(WORLD_SENT, location, world, p.len, now);
        }
    }
}

// After the watch, so the AREA the world belongs to is already on its way.
void send_worlds(session::game_reader& r, uint64_t now)
{
    uint32_t location = 0;
    uint32_t world = 0;
    bool owed = false;
    for (const uint32_t peer : g_owed) {
        owed = owed || peer != 0;
    }
    if (!owed || now < g_owed_at || now < g_settled_at || !world_can_be_read(r) || !watch_area(&location, &world)) {
        return;
    }
    keep_explored(r, calls_now());
    if (read_world(r, location, world) != WORLD_OK) {
        g_owed_at = now + WORLD_READ_MS;
        return;
    }
    g_owed_at = now + WORLD_AGAIN_MS;
    stood_here(location, world_story());
    send_world(location, world, true, now);
    send_world(location, world, false, now);
}

void host_leaves(uint32_t location)
{
    early_is_old();
    if (location == 0 || location == TITLE_LOCATION) {
        return;
    }
    session::game_reader r(g_image);
    const uint32_t world = watch_next_world();
    if (read_early(r, location, world) == WORLD_OK) {
        g_leaves = {true, location, world};
    }
}

// In the same frame: the next ones are long while the area loads.
void send_early(uint64_t now)
{
    if (!g_leaves.any) {
        return;
    }
    g_leaves.any = false;
    const packed_world p = opens_quietly(g_leaves.location, early_story()) ? pack_early() : packed_world{};
    for (uint32_t i = 0; i < g_view.peer_count && i < ILC_ONLINE_FRIENDS && p.len != 0; ++i) {
        const uint32_t peer = g_view.peers[i].peer;
        if (g_view.peers[i].present != 0 && g_net->send(peer, STREAM_IMAGE, p.bytes, p.len, 1) == ILN_OK) {
            g_has_early[i] = peer;
            note_moment(WORLD_SENT, g_leaves.location, g_leaves.world, p.len, now);
        }
    }
}

// Friends come along into every area.
void owe_new_world(uint64_t now)
{
    uint32_t location = 0;
    uint32_t world = 0;
    if (!watch_area(&location, &world) || world == g_told_world) {
        return;
    }
    g_told_world = world;
    note_moment(HOST_STANDS, location, world, 0, now);
    for (uint32_t i = 0; i < g_view.peer_count; ++i) {
        if (g_view.peers[i].present != 0) {
            owe_world(g_view.peers[i].peer, true);
        }
    }
}

bool same(const mirror_counts& a, const mirror_counts& b)
{
    return a.matched == b.matched && a.foes == b.foes && a.foes_missing == b.foes_missing && a.foes_extra == b.foes_extra;
}

bool same(const leave_record& a, const leave_record& b)
{
    return a.here == b.here && a.of == b.of && a.seconds == b.seconds;
}

void tell_leave(const leave_record& l)
{
    static record out;
    if (!same(g_leave, l)) {
        g_leave = l;
        g_dirty = true;
        out.kind = REC_LEAVE;
        out.leave = l;
        tell_friends(nullptr, out);
        send_outbox();
    }
}

bool somebody_here()
{
    for (uint32_t i = 0; i < g_view.peer_count; ++i) {
        if (g_view.peers[i].present != 0) {
            return true;
        }
    }
    return false;
}

void tell_still(still_why why, uint8_t pace)
{
    static record out;
    if (g_told_still != why || g_told_pace != pace) {
        out.kind = REC_STILL;
        out.still.why = why;
        out.still.pace = pace;
        tell_friends(nullptr, out);
        send_outbox();
        g_told_still = why;
        g_told_pace = pace;
    }
}

// The speed of everybody here is the one they agreed on. A scene or a load may end it, as in the game.
void vote_on_pace(session::game_reader& r, bool somebody, uint64_t now)
{
    static record out;
    if (somebody && !g_voting) {
        g_vote = {};
        pace_set(r, 0);
    }
    g_voting = somebody;
    if (!somebody) {
        return;
    }
    uint32_t who[VOTERS] = {};
    const uint32_t players = players_here(who);
    const uint8_t press = vote_button();
    const uint8_t setting = pace_setting(r);
    const bool yes = is_a_yes(press, g_vote.agreed);
    vote_press(g_vote, who[0], press, setting, players, now);
    vote_step(g_vote, who, players, now);
    const uint8_t here = pace_here(r);
    const uint8_t pace = vote_pace(g_vote, here);
    if (here != pace) {
        pace_set(r, pace);
        pace_notice(pace);
    }
    const vote_record told = vote_told(g_vote, players);
    vote_show(told, yes, now);
    if (memcmp(&told, &g_told_vote, sizeof(told)) != 0) {
        g_told_vote = told;
        out.kind = REC_VOTE;
        out.vote = told;
        tell_friends(nullptr, out);
        send_outbox();
    }
}

void tell_film(session::game_reader& r, bool at_title)
{
    static record out;
    if (film_here(r, at_title, &out.film)) {
        out.kind = REC_FILM;
        tell_friends(nullptr, out);
        send_outbox();
    }
}

void tell_world(uint64_t now)
{
    const uint32_t starts = world_starts();
    const bool another = g_hosting && starts != g_starts;
    if (another) {
        g_starts = starts;
        g_settled_at = now + WORLD_SETTLE_MS;
        early_is_old();
        g_stood_count = 0;   // another save: its scenes may be still to come
        watch_new_world();
    }
    const bool somebody = somebody_here();
    session::game_reader r(g_image);
    if (g_hosting) {
        const bool loads = watch_jumps(r);
        uint32_t location = 0;
        uint32_t world = 0;
        if (loads && !g_loads && somebody && watch_area(&location, &world)) {
            note_moment(HOST_LEAVES, location, world, 0, now);
        }
        g_loads = loads;
        watch_exits(somebody ? host_leaves : nullptr);
        send_early(now);
        friends_step(r, now, tell_friend, nullptr);
    }
    const bool watched = g_hosting && somebody && world_stands();
    listen(watched);
    looks_want(watched);
    rules_want(watched);
    if (watched) {
        gear_grant(r, gear_calls_at(g_image));
        sheets_grant(r, set_sheet_at(g_image));
        licences_grant(r, licence_calls_at(g_image));
        party_wish_step(r, reinterpret_cast<set_party_fn>(SET_PARTY + g_image - session::facts::IMAGE_VA), now);
        watch_step(r, now, tell_friends, nullptr);
        send_outbox();
        owe_new_world(now);
        send_worlds(r, now);
    }
    if (g_hosting) {
        vote_on_pace(r, somebody, now);
    }
    if (g_hosting && somebody) {
        const still_why why = page_world_runs() || talk_goes_on() ? STILL_NO : why_still(r, phase_now());
        if (why == STILL_NO && g_told_still > STILL_NO && !still_holds(static_cast<uint8_t>(g_told_still))) {
            g_catch_up = now + CATCH_UP_MS;
        }
        if (why != STILL_NO && still_holds(why)) {
            g_late_look = now + SCENE_MOVED_MS;
        }
        if ((now < g_catch_up || now >= g_late_look) && why == STILL_NO && !party_loads(r)) {
            friends_catch_up(r, calls_now().put_there, now, now < g_catch_up);
            g_catch_up = 0;
            g_late_look = now > g_late_look ? now + LATE_LOOK_MS : g_late_look;
        }
        tell_still(why, pace_here(r));
        tell_film(r, why == STILL_TITLE);
        tell_leave(leaving());
    } else if (g_hosting && g_leave.of != 0) {
        leave_clear();
        g_leave = {};
        g_dirty = true;
    }
}

// The world that came is the one the host is in now.
bool world_fits()
{
    const world_here w = world_taken();
    return g_scene.entered && w.image != nullptr && w.location == g_scene.area.location && w.world == g_scene.area.world;
}

// The host is on the way into it.
bool world_comes_next()
{
    const world_here w = world_taken();
    return g_scene.entered && w.image != nullptr && w.early && w.world == static_cast<uint8_t>(g_scene.area.world + 1);
}

// Neither there nor on the way there any more.
bool host_passed_by()
{
    const auto came = static_cast<uint8_t>(g_came.world);
    return g_scene.entered && g_came.any && static_cast<uint8_t>(g_scene.area.world) != came && static_cast<uint8_t>(g_scene.area.world + 1) != came;
}

const char* what_waits()
{
    switch (visit_waits()) {
    case VISIT_WAITS_FOR_FIELD: return WAIT_FOR_FIELD;
    case VISIT_WAITS_FOR_OWN: return WAIT_FOR_OWN;
    default: return WAIT_FOR_HOST;
    }
}

// Something this player opened keeps the next world from starting. A scene or a load ends by itself.
bool left_behind()
{
    session::game_reader r(g_image);
    const still_why own = visit_where() == VISIT_THERE && visit_waits() == VISIT_WAITS_FOR_FIELD ? why_still(r, phase_now()) : STILL_NO;
    return own == STILL_MENU || own == STILL_SHOP || own == STILL_PAUSED;
}

// Tells once what keeps the way in closed, or the way on.
void tell_wait(bool joined, uint64_t now)
{
    const char* const why = !joined ? nullptr : visit_where() == VISIT_HOME ? what_waits() : left_behind() ? WAIT_LEFT_BEHIND : nullptr;
    if (why != g_wait) {
        if (g_wait == WAIT_LEFT_BEHIND && strcmp(reinterpret_cast<const char*>(g_view.text), WAIT_LEFT_BEHIND) == 0) {
            clear_text();
        }
        g_wait = why;
        g_wait_at = now;
        g_wait_told = false;
    } else if (why != nullptr && !g_wait_told && now - g_wait_at >= WAIT_TOLD_MS) {
        g_wait_told = true;
        say(ILC_ONLINE_REASON_NONE, why);
    }
}

// Also in the area the host has just left: a new one is sent once the host stands in its field, after the scene it opens with.
bool stands_with_host()
{
    return g_open && visit_where() == VISIT_THERE && world_stands();
}

// Goes on after the session too, until this player is home.
void go_along(uint64_t now)
{
    if (g_hosting || (!g_open && !visit_busy())) {
        return;
    }
    const bool joined = g_open && g_view.state == ILC_ONLINE_STATE_JOINED;
    const visit_place before = visit_where();
    const uint8_t phase = phase_now();
    foes_free(phase == session::PHASE_CUTSCENE || before == VISIT_GOING_HOME);
    session::game_reader r(g_image);
    visit_wish w = {};
    w.stay = joined || (g_open && g_view.returning != 0);
    const world_here world = world_taken();
    w.image = w.stay && (world_fits() || world_comes_next()) ? world.image : nullptr;
    w.location = world.location;
    w.early = world.early;
    w.passed_by = host_passed_by();
    w.number = g_number;
    // No area loads under a film.
    w.in_field = phase == session::PHASE_FIELD && !film_busy();
    w.party_down = phase == session::PHASE_PARTY_DOWN && !film_busy();
    w.from_title = title::screen::waits_for_world();
    w.at_title = title::screen::up();
    w.now = now;
    const uint32_t worlds = visit_worlds();
    const visit_event end = visit_step(r, w, calls_now());
    if (visit_away()) {
        rules_show(g_scene);
    } else {
        rules_skip();
    }
    if (w.stay && visit_worlds() != worlds) {
        note_moment(FRIEND_STARTS, w.location, g_came.world, 0, now);
    }
    const bool waits = start_held() == START_WAITS;
    if (waits != g_waits_here) {
        g_waits_here = waits;
        note_moment(waits ? FRIEND_WAITS : FRIEND_GOES_ON, g_came.location, g_came.world, 0, now);
    }
    if (visit_where() == VISIT_THERE && before != VISIT_THERE) {
        note_moment(FRIEND_STANDS, g_came.location, g_came.world, 0, now);
    }
    if (end == VISIT_BEGAN) {
        clear_text();
    } else if (end == VISIT_CANNOT) {
        say_reason(ILC_ONLINE_REASON_BLOCKED);
        close_session();
    } else if (end == VISIT_LEFT && g_open) {
        say(ILC_ONLINE_REASON_NONE, w.at_title ? WENT_TO_TITLE : LOADED_OWN);
        close_session();
    }
    tell_wait(joined && g_open, now);
    if (!g_open && !visit_busy()) {
        world_start_watch(false);
    }
    g_dirty = g_dirty || visit_where() != before;
}

// In a scene or a load this world stands with the host's, once everybody has had SETTLE_MS for their last steps. Otherwise only the foes do.
void wait_with_host(bool shown, uint64_t now)
{
    const uint8_t stop = stands_with_host() ? g_scene.still : static_cast<uint8_t>(STILL_NO);
    const uint8_t why = (stop == STILL_TALK || stop == STILL_SCENE) && !world_fits() ? static_cast<uint8_t>(STILL_AHEAD) : stop;
    const leave_record leave = shown ? g_scene.leave : leave_record{};
    g_dirty = g_dirty || !same(g_leave, leave);
    g_leave = leave;
    if (why != g_still) {
        g_still = why;
        g_still_at = now;
        g_still_told = false;
        g_dirty = true;
    } else if (!g_still_told && about_still(why) != nullptr && now - g_still_at >= STILL_TOLD_MS) {
        g_still_told = true;
        g_dirty = true;
    }
    g_stands = still_holds(stop) && (g_stands || g_mirrored.astray == 0 || now - g_still_at >= SETTLE_MS);
    wait::hold_for_host(g_stands);
    clock_waits(why != STILL_NO && !g_stands);
}

volatile uint32_t g_furthest = 0;   // both since the last line in the log
volatile uint32_t g_jumps = 0;
volatile uint32_t g_furthest_pace = 0;
volatile uint32_t g_furthest_who = 0;
volatile uint32_t g_furthest_what = 0;

bool area_is_shown(session::game_reader& r)
{
    uint32_t location = 0;
    return area_here(r, &location) && location == g_scene.area.location;
}

// Twice a minute, when there is something to say.
void log_orders(uint64_t now)
{
    static uint64_t next = 0;
    if (now < next) {
        return;
    }
    next = now + FOES_TOLD_MS;
    const own_orders own = perform_counts();
    const friend_counts theirs = friends_counts();
    log::line l;
    if (own.begun + own.refused + own.alone != 0) {
        l.s("online: own orders ").u(own.begun).s(", the host began them after ").u(own.begun != 0 ? own.after_ms / own.begun : 0).s(" ms, refused ")
         .u(own.refused).s(", no word on ").u(own.alone);
        log::post(log::INFO, l);
    } else if (theirs.put + theirs.paid != 0) {
        l.s("online: friends' orders ").u(theirs.paid).s(", given back ").u(theirs.paid != 0 ? theirs.paid_ms / theirs.paid : 0)
         .s(" ms each, put where the friend is ").u(theirs.put);
        log::post(log::INFO, l);
    }
}

// Once in an area: each unit of the host's that this game does not have.
void log_missing(bool shown, uint64_t now)
{
    static uint32_t told = 0;
    static uint32_t world = 0;
    static uint64_t since = 0;
    if (!shown || g_mirrored.missing == 0 || visit_worlds() != world) {
        world = visit_worlds();
        since = now;
        return;
    }
    if (told == world || now - since < MISSING_MS) {
        return;
    }
    since = now;
    uint32_t lines = 0;
    for (const scene_unit& u : g_scene.units) {
        uint32_t ours = 0;
        const bool fallen = u.who.member == NO_MEMBER && u.told != 0 && u.values.hp == 0;
        if (!u.taken || fallen || mirror_actor(u.who.number, &ours) != 0 || ++lines > MISSING_TOLD) {
            continue;
        }
        log::line l;
        l.s("online: not here: unit ").x(u.who.number).s(", slot ").u(u.who.slot).s(", bestiary ").u(u.who.foe).s(", type ").u(u.who.type)
         .s(", copy ").u(u.who.copy).s(", member ").u(u.who.member).s(", HP ").u(u.values.hp).s(" of ").u(u.values.hp_max)
         .s(", at ").i(static_cast<int64_t>(u.who.at[0])).s(" ").i(static_cast<int64_t>(u.who.at[1])).s(" ").i(static_cast<int64_t>(u.who.at[2]));
        log::post(log::INFO, l);
    }
    told = lines != 0 ? world : told;
    if (lines > MISSING_TOLD) {
        log::line l;
        log::post(log::INFO, l.s("online: not here: ").u(lines - MISSING_TOLD).s(" more"));
    }
}

// A friend's game takes the host's values only while it decides nothing itself and cannot save.
void show_world(uint64_t now)
{
    const mirror_counts before = g_mirrored;
    g_mirrored = {};
    bool shown = false;
    if (!g_hosting && world_fits() && visit_stands(g_number) && world_held() && save_locked() && world_stands()) {
        session::game_reader r(g_image);
        const uintptr_t slide = g_image - session::facts::IMAGE_VA;
        const mirror_calls calls = {reinterpret_cast<status_fn>(STATUS_CHANGE + slide), reinterpret_cast<motion_fn>(PLAY_MOTION + slide), act_calls(),
                                    one_way_ms(ILN_PEER_HOST), reinterpret_cast<put_fn>(unit_facts::PUT_THERE + slide),
                                    stands_with_host() && g_scene.still != STILL_NO, g_stands};
        const bool follow = foes_held();
        if (area_is_shown(r)) {
            member_follow(r, g_scene, member_calls_at(g_image), tell_host, nullptr);
        }
        shown = mirror_step(r, g_scene, calls, now, follow, &g_mirrored);
        static uint64_t away_at = 0;
        away_at = phase_now() == session::PHASE_FIELD ? away_at : now;
        if (now - away_at >= BACK_MS) {
            if (g_mirrored.furthest > __atomic_load_n(&g_furthest, __ATOMIC_RELAXED)) {
                __atomic_store_n(&g_furthest, g_mirrored.furthest, __ATOMIC_RELAXED);
                __atomic_store_n(&g_furthest_pace, g_scene.pace, __ATOMIC_RELAXED);
                __atomic_store_n(&g_furthest_who, g_mirrored.furthest_who, __ATOMIC_RELAXED);
                __atomic_store_n(&g_furthest_what, g_mirrored.furthest_what, __ATOMIC_RELAXED);
            }
            __atomic_add_fetch(&g_jumps, g_mirrored.jumps, __ATOMIC_RELAXED);
        }
        if (shown) {
            if (follow) {
                foes_step(r, g_scene, foe_calls_at(g_image), now);
            }
            chests_step(g_scene, visit_worlds(), chest_calls_at(g_image));
            doors_step(r, g_scene, visit_worlds(), door_calls_at(g_image), now);
            traps_step(r, g_scene, trap_calls_at(g_image));
            const own_calls own = {reinterpret_cast<decltype(own_calls::gambits)>(SET_GAMBITS + slide), reinterpret_cast<decltype(own_calls::sound)>(UI_SOUND + slide)};
            own_step(r, g_scene, own, now, tell_host, nullptr);
            static record ask;
            ask = {};
            ask.kind = REC_WISH;
            if (roster_step(r, g_scene, reinterpret_cast<set_party_fn>(SET_PARTY + slide), now, &ask.wish)) {
                ask.wish.visit = g_scene.area.visit;
                ask.wish.reserve = NO_MEMBER;
                tell_host(nullptr, ask);
            }
            gear_follow(r, g_scene, gear_calls_at(g_image), now, tell_host, nullptr);
            sheets_follow(r, g_scene, set_sheet_at(g_image), now, tell_host, nullptr);
            bag_follow(r, g_scene, gear_calls_at(g_image).add, now);
            looks_show(g_scene);
            music_follow(r, g_scene, music_calls_at(g_image), now);
            show_step(r, g_scene, show_calls_at(g_image), now);
            lines_show(r, g_scene, post_at(g_image));
            marks_show(g_scene, now);
        }
    }
    if (!shown) {
        show_skip(g_scene);
        lines_skip(g_scene);
        marks_skip(g_scene);
        gear_skip();
        sheets_skip();
        looks_skip();
        music_skip();
        member_skip();
        bag_skip();
    }
    g_showing = shown;
    g_dirty = g_dirty || !same(before, g_mirrored);
    log_missing(shown, now);
    puppets_walk(shown);
    if (!g_hosting) {
        wait_with_host(shown, now);
    }
}

struct leader_find {
    uint16_t member;
    uint16_t layout[PARTY_LAYOUT];
    uintptr_t actor;
};

void find_leader(void* self, const unit_here& u)
{
    auto& f = *static_cast<leader_find*>(self);
    f.actor = u.slot < 4 && f.layout[u.slot] == f.member ? u.actor : f.actor;
}

// Between two worlds nothing of the host's moves the one the pad would move. A scene may still walk them.
void hold_leader()
{
    leader_find f = {};
    session::game_reader r(g_image);
    if (only_watches() && !g_showing && phase_now() == session::PHASE_FIELD && leader_here(r, &f.member) && layout_here(r, f.layout)) {
        each_unit(r, find_leader, &f);
    }
    puppets_stand(f.actor);
}

void look_for_a_character(uint64_t now)
{
    const bool none = g_open && !g_hosting && visit_away() && g_scene.seats != 0 && g_scene.seat.member == NO_MEMBER;
    const bool settled = g_showing && g_scene.still == STILL_NO;
    const bool before = only_watches();
    if (!none || (!before && !settled)) {
        g_idle_since = 0;
    } else if (g_idle_since == 0) {
        g_idle_since = now;
    }
    const bool watches = none && (before || (g_idle_since != 0 && now - g_idle_since >= NO_CHARACTER_MS));
    if (watches != before) {
        __atomic_store_n(&g_watches, watches ? 1u : 0u, __ATOMIC_RELEASE);
        g_dirty = true;
    }
}

// A friend reads about it in the host's world, where the battle log is.
void compare_mods()
{
    mods_send([](uint32_t peer, const uint8_t* bytes, uint32_t len) { return g_net->send(peer, STREAM_MODS, bytes, len, 1) != ILN_E_BUSY; });
    if (!g_hosting && !visit_stands(g_number)) {
        return;
    }
    for (uint32_t i = 0; i < g_view.peer_count; ++i) {
        const char* const name = reinterpret_cast<const char*>(g_view.peers[i].name);
        const int32_t differ = mods_compare(g_view.peers[i].peer, name);
        if (differ != NOT_COMPARED) {
            ++g_mods_compared;
            g_mods_differ = static_cast<uint32_t>(differ);
            g_dirty = true;
        }
        if (differ > 0) {
            char what[ILC_ONLINE_TEXT_MAX] = {};
            const char* const settings = mods_settings();
            set_text(reinterpret_cast<uint8_t(&)[ILC_ONLINE_TEXT_MAX]>(what), OTHER_MOD_SETTINGS, settings);
            say_about(ILC_ONLINE_REASON_NONE, name, settings[0] != '\0' ? what : OTHER_MODS);
        }
    }
}

// One poll per frame: it sends what waits, reads what came and keeps to its own time limit.
void pump(uint64_t now)
{
    static iln_event events[EVENTS];
    const int32_t n = g_net->poll(events, EVENTS);
    ++g_polls;
    for (int32_t i = 0; i < n; ++i) {
        on_event(events[i], now);
    }
    if (g_view.state == ILC_ONLINE_STATE_OFF) {
        close_session();
    } else if (g_damaged) {
        say_reason(ILC_ONLINE_REASON_BAD_DATA);
        close_session();
    } else if (n > 0 || now - g_peers_at >= PEERS_MS) {
        read_peers(now);
    }
}

bool take(waiting_request* out)
{
    if (!TryAcquireSRWLockExclusive(&g_lock)) {
        return false;
    }
    const bool any = g_queued != 0;
    if (any) {
        memcpy(out, &g_queue[0], sizeof(*out));
        --g_queued;
        memmove(&g_queue[0], &g_queue[1], g_queued * sizeof(g_queue[0]));
        wipe(&g_queue[g_queued], sizeof(g_queue[0]));
    }
    ReleaseSRWLockExclusive(&g_lock);
    return any;
}

void publish()
{
    if ((!g_dirty && g_open) || !TryAcquireSRWLockExclusive(&g_lock)) {
        return;
    }
    g_shown = g_view;
    memcpy(g_questions, g_askers, sizeof(g_questions));
    const world_here world = world_taken();
    g_picture = {g_scene.area.location, g_scene.count, g_scene.checks_ok, g_scene.checks_bad, world.packed, world.location,
                 world.count, g_mirrored, g_showing, foes_held(), g_scene.area.visit, static_cast<uint8_t>(visit_where()),
                 g_mods_compared, g_mods_differ};
    memcpy(g_lines.name, g_view.peers[0].name, sizeof(g_lines.name));
    g_lines.why = g_still_told ? g_still : static_cast<uint8_t>(STILL_NO);
    g_lines.leave = g_leave;
    g_lines.lost = g_view.returning != 0;
    g_lines.watches = only_watches();
    g_lines.seated = g_scene.seat.seat != NO_SEAT;
    memcpy(g_news_shown, g_news, sizeof(g_news));
    g_news_shown_count = g_news_count;
    g_dirty = false;
    if (!g_open && g_queued == 0 && !visit_busy() && !film_busy()) {
        __atomic_store_n(&g_awake, 0u, __ATOMIC_RELEASE);
    }
    ReleaseSRWLockExclusive(&g_lock);
}

}

void wipe(void* bytes, uint32_t n)
{
    volatile uint8_t* p = static_cast<volatile uint8_t*>(bytes);
    while (n-- != 0) {
        *p++ = 0;
    }
}

void step_awake(source from)
{
    const uint64_t now = patch::now_ms();
    if (from == MAIN_LOOP) {
        g_loop_at = now;
    } else if (now - g_loop_at < LOOP_FRESH_MS) {
        return;
    }
    if (__atomic_exchange_n(&g_busy, 1u, __ATOMIC_ACQUIRE) != 0) {
        return;
    }
    if (__atomic_load_n(&g_closed, __ATOMIC_ACQUIRE) == 0) {
        ++g_steps;
        if (g_open && !ready()) {
            say_reason(ILC_ONLINE_REASON_COOP_OFF);
            close_session();
        }
        waiting_request r;
        while (take(&r)) {
            run(r);
            wipe(&r, sizeof(r));
        }
        if (g_open) {
            tell_world(now);
            pump(now);
        }
        talk_world_frame(g_open && g_hosting && somebody_here());
        page_world_frame(g_open && g_hosting && somebody_here());
        battle_menus_frame(g_open && (g_hosting ? somebody_here() : g_showing));
        go_along(now);
        if (g_open) {
            show_world(now);
            log_orders(now);
            compare_mods();
        }
        look_for_a_character(now);
        hold_leader();
        session::game_reader here(g_image);
        const bool in_hosts = g_open && !g_hosting && g_showing;
        const uint8_t pace = pace_here(here);
        pace_follow(here, g_scene.pace, in_hosts);
        if (in_hosts) {
            const uint8_t press = vote_button();
            if (press != NO_PRESS) {
                static record ask;
                ask.kind = REC_WISH;
                ask.wish = {g_scene.area.visit, WISH_PACE, press, 0, NO_MEMBER};
                tell_host(nullptr, ask);
            }
            if (g_scene.pace != pace) {
                pace_notice(g_scene.pace);
            }
            vote_show(g_scene.vote, is_a_yes(press, pace), now);
        } else if (!g_open || !g_hosting || !somebody_here()) {
            g_voting = false;
            vote_show({}, false, now);
        }
        vote_listen(in_hosts || (g_open && g_hosting && somebody_here()));
        const uint8_t phase = phase_now();
        film_step(g_scene, stands_with_host(), phase == session::PHASE_LOADING || phase == session::PHASE_NO_WORLD, film_calls_at(g_image), now);
        __atomic_store_n(&g_shared, visit_away() ? IS_AWAY : g_open && g_hosting && somebody_here() ? HOSTS_FRIENDS : SHARES_NOTHING, __ATOMIC_RELEASE);
        const uint64_t bodies = visit_away() ? roster_bodies(g_scene) : 0;
        if (bodies != 0 || !visit_away()) {
            __atomic_store_n(&g_bodies, bodies, __ATOMIC_RELEASE);
        }
        publish();
    }
    __atomic_store_n(&g_busy, 0u, __ATOMIC_RELEASE);
}

namespace {

int32_t post(const waiting_request& r)
{
    if (!ready()) {
        return ILC_E_NOT_READY;
    }
    int32_t result = ILC_E_BUSY;
    AcquireSRWLockExclusive(&g_lock);
    if (__atomic_load_n(&g_closed, __ATOMIC_ACQUIRE) != 0) {
        result = ILC_E_NOT_READY;
    } else if (g_queued < REQUESTS) {
        g_queue[g_queued++] = r;
        __atomic_store_n(&g_awake, 1u, __ATOMIC_RELEASE);
        result = 0;
    }
    ReleaseSRWLockExclusive(&g_lock);
    return result;
}

}

bool shared_world()
{
    return __atomic_load_n(&g_shared, __ATOMIC_ACQUIRE) != SHARES_NOTHING;
}

uint64_t hosts_bodies()
{
    return __atomic_load_n(&g_bodies, __ATOMIC_ACQUIRE);
}

bool only_watches()
{
    return __atomic_load_n(&g_watches, __ATOMIC_ACQUIRE) != 0;
}

bool hosts_friends()
{
    return __atomic_load_n(&g_shared, __ATOMIC_ACQUIRE) == HOSTS_FRIENDS;
}

int32_t request(const ilc_online_command& command, bool local_route)
{
    waiting_request r = {};
    r.command = command;
    r.local_route = local_route;
    return post(r);
}

uint32_t first_asker(uint8_t name[ILC_ONLINE_NAME_MAX])
{
    AcquireSRWLockExclusive(&g_lock);
    const asker a = g_questions[0];
    ReleaseSRWLockExclusive(&g_lock);
    memcpy(name, a.name, sizeof(a.name));
    return a.peer;
}

void get(ilc_online* out)
{
    AcquireSRWLockExclusive(&g_lock);
    *out = g_shown;
    ReleaseSRWLockExclusive(&g_lock);
    out->ready = ready() ? 1 : 0;
    out->available = find_net() != nullptr ? 1 : 0;
    out->world_words = reinterpret_cast<uintptr_t>(visit_words());
    if (out->state != ILC_ONLINE_STATE_OFF) {
        return;
    }
    if (out->ready == 0 && out->reason == ILC_ONLINE_REASON_NONE) {
        out->reason = ILC_ONLINE_REASON_COOP_OFF;
        set_text(out->text, sentence(ILC_ONLINE_REASON_COOP_OFF));
    } else if (out->ready != 0 && out->reason == ILC_ONLINE_REASON_COOP_OFF) {
        out->reason = ILC_ONLINE_REASON_NONE;
        memset(out->text, 0, sizeof(out->text));
    }
}

void shut_down()
{
    __atomic_store_n(&g_closed, 1u, __ATOMIC_RELEASE);
    const uint64_t began = GetTickCount64();
    do {
        if (__atomic_exchange_n(&g_busy, 1u, __ATOMIC_ACQUIRE) == 0) {
            if (g_open) {   // g_busy stays taken: nothing calls the module again
                g_net->close();
                g_open = false;
            }
            break;
        }
        Sleep(1);
    } while (GetTickCount64() - began < SHUT_DOWN_WAIT_MS);
    AcquireSRWLockExclusive(&g_lock);
    wipe(g_queue, sizeof(g_queue));
    g_queued = 0;
    g_shown = {};
    memset(g_questions, 0, sizeof(g_questions));
    ReleaseSRWLockExclusive(&g_lock);
    __atomic_store_n(&g_awake, 0u, __ATOMIC_RELEASE);
}

namespace {

// Every FOES_TOLD_MS while the host's world is shown, and as soon as it stays worse for longer than a foe needs to come in.
void log_foes(const picture& p, uint64_t now)
{
    static uint64_t told_at = 0;
    static uint64_t worse_at = 0;
    static uint32_t missing = 0;   // the fewest since the last line
    static uint32_t extra = 0;
    if (!p.shows) {
        told_at = now - FOES_TOLD_MS + FOES_WORSE_MS;
        worse_at = missing = extra = 0;
        return;
    }
    const bool worse = p.here.foes_missing > missing || p.here.foes_extra > extra;
    worse_at = !worse ? 0 : worse_at != 0 ? worse_at : now;
    if (now - told_at < FOES_TOLD_MS && (!worse || now - worse_at < FOES_WORSE_MS)) {
        missing = p.here.foes_missing < missing ? p.here.foes_missing : missing;
        extra = p.here.foes_extra < extra ? p.here.foes_extra : extra;
        return;
    }
    told_at = now;
    worse_at = 0;
    missing = p.here.foes_missing;
    extra = p.here.foes_extra;
    log::line l;
    log::post(worse ? log::WARNING : log::INFO, l.s("online: the host's foes in area ").u(p.location).s(": here ").u(p.here.foes).s(", missing ").u(missing)
                  .s(", extra ").u(extra).s(", up to ").u(__atomic_exchange_n(&g_furthest, 0u, __ATOMIC_RELAXED)).s(" cm off at speed x")
                  .u(pace_rate(static_cast<uint8_t>(__atomic_exchange_n(&g_furthest_pace, 0u, __ATOMIC_RELAXED)))).s(" (unit ").x(__atomic_load_n(&g_furthest_who, __ATOMIC_RELAXED)).s(" in ").x(__atomic_load_n(&g_furthest_what, __ATOMIC_RELAXED)).s("), jumps ")
                  .u(__atomic_exchange_n(&g_jumps, 0u, __ATOMIC_RELAXED)).s(p.follows ? "" : ", this game's spawners could not be stopped"));
}

}

// Once for every world this player stands in.
void log_game_over()
{
    static uint32_t seen = 0;
    static uint32_t world = 0;
    const uint32_t held = game_overs_held();
    const uint32_t now_in = visit_worlds();
    if (held != seen && now_in != world) {
        world = now_in;
        log::line l;
        log::post(log::INFO, l.s("online: the party is down, and this game's own Game Over is held back"));
    }
    seen = held;
}

void log_changes()
{
    log_moments();
    log_game_over();
    static const char* const STATES[] = {"off", "opening", "hosting", "finding", "checking the password", "asking", "joined"};
    static uint32_t notice = 0;
    static uint8_t state = 0;
    static picture seen = {};
    AcquireSRWLockExclusive(&g_lock);
    const picture p = g_picture;
    const uint32_t new_notice = g_shown.notice;
    const uint8_t new_state = g_shown.state;
    const uint8_t reason = g_shown.reason;
    const uint8_t route = g_shown.route;
    const uint8_t peers = g_shown.peer_count;
    ReleaseSRWLockExclusive(&g_lock);
    if (p.checks_ok + p.checks_bad < seen.checks_ok + seen.checks_bad) {
        seen = {0, 0, 0, 0, seen.world_bytes, seen.world_location, seen.worlds, {}, false, false, 0, seen.where,
                seen.mods_compared, seen.mods_differ};
    }
    log_foes(p, GetTickCount64());
    if (p.worlds != seen.worlds) {
        if (p.world_bytes != 0) {
            log::line l;
            log::post(log::INFO, l.s("online: the host's world came, area ").u(p.world_location).s(", KB ").u((p.world_bytes + 1023) / 1024));
        }
        seen.worlds = p.worlds;
    }
    if (p.mods_compared != seen.mods_compared) {
        log::line l;
        log::post(log::INFO, l.s("online: mods compared, ").u(p.mods_differ).s(" do not match"));
        seen.mods_compared = p.mods_compared;
    }
    if (p.where != seen.where) {
        static const char* const PLACES[] = {"in the own world", "on the way into the host's world", "in the host's world", "on the way home"};
        log::line l;
        log::post(log::INFO, l.s("online: ").s(PLACES[p.where & 3]));
        seen.where = p.where;
    }
    // Once per area when the first comparison is in, and whenever one fails.
    if ((p.visit != seen.visit && p.checks_ok + p.checks_bad != seen.checks_ok + seen.checks_bad) || p.checks_bad > seen.checks_bad) {
        log::line l;
        log::post(p.checks_bad > seen.checks_bad ? log::WARNING : log::INFO, l.s("online: the host's area ").u(p.location).s(", units ").u(p.units)
                      .s(", comparisons right ").u(p.checks_ok).s(", wrong ").u(p.checks_bad).s(", found here ").u(p.here.matched).s(", not here ").u(p.here.missing)
                      .s(", only here ").u(p.here.extra));
        seen = p;
    }
    if ((new_notice == notice && new_state == state) || new_state >= sizeof(STATES) / sizeof(STATES[0])) {
        return;
    }
    notice = new_notice;
    state = new_state;
    log::line l;
    log::post(log::INFO, l.s("online: ").s(STATES[new_state]).s(", route ").u(route).s(", players ").u(peers).s(", reason ").u(reason));
}

namespace {

}

namespace {

enum state_key : uint32_t { KEY_STILL = 1, KEY_LEAVE = 2, KEY_LOST = 3, KEY_WATCHES = 4, KEY_NEWS = 16 };   // KEY_NEWS and up: one each

void tell_states(const state_lines& lines, uint64_t now)
{
    static uint32_t shown = 0;   // bit key: its line stands
    const char* const why = about_still(lines.why);
    char leave[] = ": 0 of 0 here, 00";
    if (lines.leave.of != 0) {
        const uint8_t tens = lines.leave.seconds / 10;
        char* const at = leave + sizeof(leave) - 3;
        leave[2] = static_cast<char>('0' + lines.leave.here);
        leave[7] = static_cast<char>('0' + lines.leave.of);
        at[0] = static_cast<char>('0' + (tens != 0 ? tens : lines.leave.seconds));
        at[1] = tens != 0 ? static_cast<char>('0' + lines.leave.seconds % 10) : '\0';
    }
    const struct {
        uint32_t key;
        const char* name;
        const char* what;
    } states[] = {{KEY_STILL, reinterpret_cast<const char*>(lines.name), why != nullptr ? why : ""},
                  {KEY_LEAVE, "Leaving", lines.leave.of != 0 ? leave : ""},
                  {KEY_LOST, "Connection lost", lines.lost ? ", trying again" : ""},
                  {KEY_WATCHES, "You play", !lines.watches ? "" : lines.seated ? " once somebody joins" : " once a seat is free"}};
    for (const auto& s : states) {
        const bool stands = s.what[0] != '\0';
        if (stands || (shown >> s.key & 1) != 0) {
            const bool told = hud::battle_log::announce_state(s.key, s.name, s.what, now);
            shown = (stands || !told) ? shown | 1u << s.key : shown & ~(1u << s.key);
        }
    }
}

// What a menu or a load hid comes afterwards.
void tell_news(const news (&all)[NEWS_KEPT], uint32_t count, uint64_t now)
{
    static uint32_t told = 0;
    told = count - told > NEWS_KEPT ? count - NEWS_KEPT : told;
    while (told != count && in_the_field()) {
        const news& n = all[told % NEWS_KEPT];
        if (!hud::battle_log::announce_state(KEY_NEWS + told, reinterpret_cast<const char*>(n.name), n.what, now)) {
            return;
        }
        ++told;
    }
}

}

void tell_questions(uint64_t now)
{
    struct told {
        uint32_t peer;
        uint32_t times;
        uint64_t at;
    };
    static told known[ILC_ONLINE_FRIENDS];
    asker open[ILC_ONLINE_FRIENDS];
    state_lines lines;
    news came[NEWS_KEPT];
    AcquireSRWLockExclusive(&g_lock);
    memcpy(open, g_questions, sizeof(open));
    lines = g_lines;
    memcpy(came, g_news_shown, sizeof(came));
    const uint32_t count = g_news_shown_count;
    ReleaseSRWLockExclusive(&g_lock);
    tell_news(came, count, now);
    tell_states(lines, now);
    told next[ILC_ONLINE_FRIENDS] = {};
    for (uint32_t i = 0; i < ILC_ONLINE_FRIENDS && open[i].peer != 0; ++i) {
        next[i].peer = open[i].peer;
        for (const told& t : known) {
            if (t.peer == open[i].peer) {
                next[i] = t;
            }
        }
        const bool due = next[i].times == 0 || (next[i].times == 1 && now - next[i].at >= ASK_AGAIN_MS);
        if (due && in_the_field() && hud::battle_log::announce_join(reinterpret_cast<const char*>(open[i].name), now)) {
            ++next[i].times;
            next[i].at = now;
        }
    }
    memcpy(known, next, sizeof(known));
}

const char* build_id()
{
    return BUILD_ID.text;
}

void test_set_image_base(uintptr_t image_base)
{
    g_image = image_base;
}

const scene& test_scene()
{
    return g_scene;
}

void test_visit_calls(const visit_calls* calls)
{
    g_test_calls = calls;
}

void test_force_ready(int32_t forced)
{
    __atomic_store_n(&g_forced, forced, __ATOMIC_RELAXED);
}

void test_force_world(int32_t forced)
{
    __atomic_store_n(&g_forced_world, forced, __ATOMIC_RELAXED);
}

namespace {

template <size_t N>
void fill(char (&out)[N], const char* text)
{
    for (size_t i = 0; i + 1 < N && text[i] != '\0'; ++i) {
        out[i] = text[i];
    }
}

}

int32_t test_open(const ilc_online_command& command, const char* code, const char* address)
{
    waiting_request r = {};
    r.command = command;
    r.local_route = true;
    fill(r.code, code);
    fill(r.address, address);
    const int32_t result = post(r);
    wipe(&r, sizeof(r));
    return result;
}

void test_hold()
{
    __atomic_store_n(&g_busy, 1u, __ATOMIC_RELEASE);
}

void test_bodies(uint64_t bodies)
{
    __atomic_store_n(&g_bodies, bodies, __ATOMIC_RELEASE);
}

void test_watches(bool on)
{
    __atomic_store_n(&g_watches, on ? 1u : 0u, __ATOMIC_RELEASE);
}

void test_share(uint32_t sharing)
{
    __atomic_store_n(&g_shared, sharing, __ATOMIC_RELEASE);
}

void test_force_field(int32_t forced)
{
    __atomic_store_n(&g_forced_field, forced, __ATOMIC_RELAXED);
}

uint32_t test_polls()
{
    return g_polls;
}

uint32_t test_steps()
{
    return g_steps;
}

}
