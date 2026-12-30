#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <stddef.h>
#include <string.h>

#include "link.h"

// Uses the Steam the game has started, through the flat exports of its own steam_api64.dll. Nothing here starts or runs Steam.
namespace iln::steam {
namespace {

constexpr int CHANNEL = 17;
constexpr int LOBBY_INVISIBLE = 3;
constexpr int LOBBY_MEMBERS = 32;
constexpr int DISTANCE_WORLDWIDE = 3;
constexpr int SEND_UNRELIABLE = 0;
constexpr int SEND_RELIABLE = 2;
constexpr int32_t ID_LOBBY_ENTER = 504;
constexpr int32_t ID_LOBBY_LIST = 510;
constexpr int32_t ID_LOBBY_KICKED = 512;
constexpr int32_t ID_LOBBY_CREATED = 513;
constexpr int32_t ID_SESSION_REQUEST = 1202;
constexpr int32_t ID_SESSION_FAILED = 1203;
constexpr int64_t SEARCH_AGAIN = 2000000;
constexpr int64_t CREATE_AGAIN = 5000000;
constexpr int64_t CREATE_WAIT = 20000000;
constexpr int64_t ANSWER_WAIT = 10000000;
constexpr int64_t MEMBER_WAIT = 5000000;
constexpr int64_t PROOF_TIME = 4000000;
constexpr int64_t NEWCOMER_TIME = 10000000;
constexpr int64_t LOOK_TIME = 5000000;
constexpr uint32_t FOUND_MAX = 50;
constexpr uint32_t REQUESTS = 32;
constexpr uint32_t CALLS = 10;
constexpr uint32_t BAD_MAX = 64;
constexpr char KEY_TAG[] = "iln_tag";
constexpr char KEY_HOST[] = "iln_host";

struct Api {
    int32_t (*user)();
    int32_t (*pipe)();
    void* (*client)();
    void* (*matchmaking)(void*, int32_t, int32_t, const char*);
    void* (*networking)(void*, int32_t, int32_t, const char*);
    void (*register_callback)(void*, int);
    void (*unregister_callback)(void*);
    void (*register_result)(void*, uint64_t);
    uint64_t (*create_lobby)(void*, int, int);
    bool (*set_data)(void*, uint64_t, const char*, const char*);
    const char* (*get_data)(void*, uint64_t, const char*);
    void (*filter_text)(void*, const char*, const char*, int);
    void (*filter_distance)(void*, int);
    uint64_t (*request_list)(void*);
    uint64_t (*lobby_at)(void*, int);
    uint64_t (*join_lobby)(void*, uint64_t);
    void (*leave_lobby)(void*, uint64_t);
    int (*members)(void*, uint64_t);
    uint64_t (*member_at)(void*, uint64_t, int);
    uint64_t (*owner)(void*, uint64_t);
    bool (*send)(void*, uint64_t, const void*, uint32_t, int, int);
    bool (*available)(void*, uint32_t*, int);
    bool (*read)(void*, void*, uint32_t, uint32_t*, uint64_t*, int);
    bool (*accept)(void*, uint64_t);
    bool (*close)(void*, uint64_t);
    bool (*relay)(void*, bool);
};

constexpr const char* NAMES[] = {
    "SteamAPI_GetHSteamUser",
    "SteamAPI_GetHSteamPipe",
    "SteamClient",
    "SteamAPI_ISteamClient_GetISteamMatchmaking",
    "SteamAPI_ISteamClient_GetISteamNetworking",
    "SteamAPI_RegisterCallback",
    "SteamAPI_UnregisterCallback",
    "SteamAPI_RegisterCallResult",
    "SteamAPI_ISteamMatchmaking_CreateLobby",
    "SteamAPI_ISteamMatchmaking_SetLobbyData",
    "SteamAPI_ISteamMatchmaking_GetLobbyData",
    "SteamAPI_ISteamMatchmaking_AddRequestLobbyListStringFilter",
    "SteamAPI_ISteamMatchmaking_AddRequestLobbyListDistanceFilter",
    "SteamAPI_ISteamMatchmaking_RequestLobbyList",
    "SteamAPI_ISteamMatchmaking_GetLobbyByIndex",
    "SteamAPI_ISteamMatchmaking_JoinLobby",
    "SteamAPI_ISteamMatchmaking_LeaveLobby",
    "SteamAPI_ISteamMatchmaking_GetNumLobbyMembers",
    "SteamAPI_ISteamMatchmaking_GetLobbyMemberByIndex",
    "SteamAPI_ISteamMatchmaking_GetLobbyOwner",
    "SteamAPI_ISteamNetworking_SendP2PPacket",
    "SteamAPI_ISteamNetworking_IsP2PPacketAvailable",
    "SteamAPI_ISteamNetworking_ReadP2PPacket",
    "SteamAPI_ISteamNetworking_AcceptP2PSessionWithUser",
    "SteamAPI_ISteamNetworking_CloseP2PSessionWithUser",
    "SteamAPI_ISteamNetworking_AllowP2PPacketRelay",
};
static_assert(sizeof NAMES == sizeof(Api));

// What the Steam library expects: a table pointer, flags at +8, the id at +0xC. The fields after that are ours.
struct Listener {
    const void* const* table;
    uint8_t flags;
    int32_t id;
    int32_t size;
    bool busy;
    bool orphan;
};
static_assert(offsetof(Listener, flags) == 8 && offsetof(Listener, id) == 12);

enum class Step : uint8_t { OFF, CREATING, SEARCHING, WAITING, ENTERING, OPEN, FAILED };

struct Request {
    uint64_t user;
    int64_t since;
};

struct Link {
    Step step;
    void* lobbies;
    void* packets;
    uint64_t lobby;
    uint64_t host;
    uint64_t found[FOUND_MAX];
    uint32_t found_count;
    uint32_t found_at;
    int64_t now;
    int64_t since;         // when the current step began
    char label[LABEL];
    bool opened;           // the lobby was open before, so a failure is not the end
    bool gone;
    int64_t looked;
    uint64_t bad[BAD_MAX]; // owners and lobbies that did not work out
    uint32_t bad_count;
    uint32_t tried;
    uint32_t denied;
    Request requests[REQUESTS];
    Request newcomers[REQUESTS];
    uint64_t failed[REQUESTS];
    uint32_t failed_count;
    bool hosting;
};

Api g_api;
Link g_link;

void on_result(Listener* self, const uint8_t* data, bool failed, uint64_t call);
void on_event(Listener* self, const uint8_t* data);
int32_t size_of(Listener* self)
{
    return self->size;
}

const void* const TABLE[3] = {reinterpret_cast<const void*>(&on_result), reinterpret_cast<const void*>(&on_event),
                              reinterpret_cast<const void*>(&size_of)};
Listener g_calls[CALLS];
Listener g_request;
Listener g_failure;
Listener g_kicked;
bool g_pinned = false;

template <typename T>
T field(const uint8_t* data, uint32_t at)
{
    T value;
    memcpy(&value, data + at, sizeof value);
    return value;
}

bool resolve()
{
    HMODULE module = GetModuleHandleW(L"steam_api64.dll");
    if (!module)
        return false;
    FARPROC found[sizeof NAMES / sizeof NAMES[0]];
    for (uint32_t i = 0; i < sizeof NAMES / sizeof NAMES[0]; ++i) {
        found[i] = GetProcAddress(module, NAMES[i]);
        if (!found[i])
            return false;
    }
    memcpy(&g_api, found, sizeof g_api);
    return true;
}

void listen(Listener& listener, int32_t id, int32_t size)
{
    listener = {TABLE, 0, id, size, true, false};
    g_api.register_callback(&listener, id);
}

bool expect(uint64_t call, int32_t id, int32_t size)
{
    if (!call)
        return false;
    for (Listener& listener : g_calls) {
        if (listener.busy)
            continue;
        listener = {TABLE, 0, id, size, true, false};
        g_api.register_result(&listener, call);
        return true;
    }
    return false;
}

void go(Step step)
{
    g_link.step = step;
    g_link.since = g_link.now;
}

bool is_bad(uint64_t id)
{
    for (uint32_t i = 0; i < g_link.bad_count && i < BAD_MAX; ++i)
        if (g_link.bad[i] == id)
            return true;
    return false;
}

void mark_bad(uint64_t id)
{
    if (id && !is_bad(id))
        g_link.bad[g_link.bad_count++ % BAD_MAX] = id;
}

void leave()
{
    if (g_link.lobby)
        g_api.leave_lobby(g_link.lobbies, g_link.lobby);
    g_link.lobby = g_link.host = 0;
}

void enter_next()
{
    while (g_link.found_at < g_link.found_count) {
        const uint64_t lobby = g_link.found[g_link.found_at++];
        if (expect(g_api.join_lobby(g_link.lobbies, lobby), ID_LOBBY_ENTER, 24)) {
            go(Step::ENTERING);
            return;
        }
    }
    go(Step::WAITING);
}

void search()
{
    g_api.filter_text(g_link.lobbies, KEY_TAG, g_link.label, 0);
    g_api.filter_distance(g_link.lobbies, DISTANCE_WORLDWIDE);
    go(expect(g_api.request_list(g_link.lobbies), ID_LOBBY_LIST, 4) ? Step::SEARCHING : Step::WAITING);
}

void create()
{
    const bool asked = expect(g_api.create_lobby(g_link.lobbies, LOBBY_INVISIBLE, LOBBY_MEMBERS), ID_LOBBY_CREATED, 16);
    go(asked ? Step::CREATING : g_link.opened ? Step::WAITING : Step::FAILED);
}

void to_text(uint64_t value, char* out)
{
    for (int i = 0; i < 16; ++i)
        out[i] = "0123456789abcdef"[value >> (60 - 4 * i) & 15];
    out[16] = 0;
}

void created(const uint8_t* data)
{
    const uint64_t lobby = field<uint32_t>(data, 0) == 1 ? field<uint64_t>(data, 8) : 0;
    bool named = false;
    if (lobby) {
        g_link.lobby = lobby;
        g_link.host = g_api.owner(g_link.lobbies, lobby);
        char host[17];
        to_text(g_link.host, host);
        named = g_api.set_data(g_link.lobbies, lobby, KEY_HOST, host) && g_api.set_data(g_link.lobbies, lobby, KEY_TAG, g_link.label);
        if (!named)
            leave();
    }
    g_link.gone = false;
    g_link.looked = g_link.now;
    go(named ? Step::OPEN : g_link.opened ? Step::WAITING : Step::FAILED);
    g_link.opened = g_link.opened || named;
}

void listed(uint32_t count)
{
    g_link.found_count = g_link.found_at = 0;
    bool skipped = false;
    for (uint32_t i = 0; i < count && i < FOUND_MAX; ++i) {
        const uint64_t lobby = g_api.lobby_at(g_link.lobbies, static_cast<int>(i));
        if (!lobby)
            continue;
        const char* named = g_api.get_data(g_link.lobbies, lobby, KEY_HOST);
        uint64_t host = 0;
        for (uint32_t c = 0; named && named[c] && c < 16; ++c)
            host = host << 4 | static_cast<uint64_t>(named[c] <= '9' ? named[c] - '0' : named[c] - 'a' + 10);
        if (is_bad(lobby) || is_bad(host))
            skipped = true;
        else
            g_link.found[g_link.found_count++] = lobby;
    }
    // Nobody new: a host that was only slow gets another chance.
    if (skipped && !g_link.found_count)
        g_link.bad_count = 0;
    enter_next();
}

void entered(const uint8_t* data)
{
    const uint64_t lobby = field<uint64_t>(data, 0);
    if (field<uint32_t>(data, 16) != 1) {
        enter_next();
        return;
    }
    // A lobby outlives its host by handing itself to a member, so the owner must be the one who opened it.
    const uint64_t owner = g_api.owner(g_link.lobbies, lobby);
    char host[17];
    to_text(owner, host);
    const char* named = g_api.get_data(g_link.lobbies, lobby, KEY_HOST);
    g_link.lobby = lobby;
    if (!owner || !named || strcmp(named, host) != 0 || is_bad(owner)) {
        mark_bad(lobby);
        leave();
        enter_next();
        return;
    }
    g_link.host = owner;
    ++g_link.tried;
    go(Step::OPEN);
}

void on_result(Listener* self, const uint8_t* data, bool failed, uint64_t)
{
    const int32_t id = self->id;
    const bool orphan = self->orphan;
    self->busy = self->orphan = false;
    if (orphan) {
        // The caller closed while Steam was still answering: do not stay in that lobby.
        const uint64_t lobby = failed ? 0 : id == ID_LOBBY_CREATED ? field<uint64_t>(data, 8) : id == ID_LOBBY_ENTER ? field<uint64_t>(data, 0) : 0;
        if (lobby && lobby != g_link.lobby)
            g_api.leave_lobby(g_link.lobbies, lobby);
        return;
    }
    if (failed) {
        if (id == ID_LOBBY_ENTER)
            enter_next();
        else
            go(id == ID_LOBBY_CREATED && !g_link.opened ? Step::FAILED : Step::WAITING);
        return;
    }
    if (id == ID_LOBBY_CREATED)
        created(data);
    else if (id == ID_LOBBY_LIST)
        listed(field<uint32_t>(data, 0));
    else if (id == ID_LOBBY_ENTER)
        entered(data);
}

void on_event(Listener* self, const uint8_t* data)
{
    const uint64_t user = field<uint64_t>(data, 0);
    if (self == &g_failure) {
        if (g_link.failed_count < REQUESTS)
            g_link.failed[g_link.failed_count++] = user;
    } else if (self == &g_request && g_link.hosting) {
        Request* place = nullptr;
        for (Request& request : g_link.requests) {
            if (request.user == user)
                return;
            if (!request.user && !place)
                place = &request;
        }
        if (place)
            *place = {user, 0};
    } else if (self == &g_kicked) {
        g_link.gone = g_link.gone || (user == g_link.lobby && g_link.lobby);
    } else if (self != &g_request) {
        on_result(self, data, false, 0);
    }
}

bool in_lobby(uint64_t user)
{
    const int count = g_api.members(g_link.lobbies, g_link.lobby);
    for (int i = 0; i < count; ++i)
        if (g_api.member_at(g_link.lobbies, g_link.lobby, i) == user)
            return true;
    return false;
}

// Steam may still answer a call after iln_close, so this module must never leave the process.
bool pin()
{
    HMODULE self;
    g_pinned = g_pinned || GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                                              reinterpret_cast<const wchar_t*>(&g_link), &self);
    return g_pinned;
}

// Calls that are still out belong to nobody any more.
void abandon()
{
    for (Listener& listener : g_calls)
        listener.orphan = listener.busy;
}

bool still_ours()
{
    if (g_link.gone)
        return false;
    if (g_link.now - g_link.looked < LOOK_TIME)
        return true;
    g_link.looked = g_link.now;
    return g_api.owner(g_link.lobbies, g_link.lobby) == g_link.host;
}

void answer_requests()
{
    for (Request& request : g_link.requests) {
        if (!request.user)
            continue;
        if (!request.since)
            request.since = g_link.now;
        Request* place = nullptr;
        for (Request& newcomer : g_link.newcomers)
            if (!newcomer.user)
                place = &newcomer;
        // The member list can lag behind the first packet, so a stranger is only forgotten after a while.
        if (place && in_lobby(request.user)) {
            g_api.accept(g_link.packets, request.user);
            *place = {request.user, g_link.now};
        } else if (g_link.now - request.since < MEMBER_WAIT) {
            continue;
        }
        request = {};
    }
}

iln_reason start(const char* label)
{
    if (!resolve())
        return ILN_NO_STEAM;
    const int32_t user = g_api.user(), pipe = g_api.pipe();
    void* client = g_api.client();
    if (!user || !pipe || !client)
        return ILN_NO_STEAM;
    void* lobbies = g_api.matchmaking(client, user, pipe, "SteamMatchMaking009");
    void* packets = g_api.networking(client, user, pipe, "SteamNetworking005");
    if (!lobbies || !packets || !pin())
        return ILN_STEAM_FAILED;
    memset(&g_link, 0, sizeof g_link);
    g_link.lobbies = lobbies;
    g_link.packets = packets;
    memcpy(g_link.label, label, LABEL);
    g_api.relay(packets, true);
    listen(g_request, ID_SESSION_REQUEST, 8);
    listen(g_failure, ID_SESSION_FAILED, 9);
    listen(g_kicked, ID_LOBBY_KICKED, 24);
    return ILN_NONE;
}

}  // namespace

iln_reason host(const char* label)
{
    const iln_reason reason = start(label);
    if (reason != ILN_NONE)
        return reason;
    g_link.hosting = true;
    create();
    if (g_link.step == Step::FAILED) {
        close();
        return ILN_STEAM_FAILED;
    }
    return ILN_NONE;
}

iln_reason join(const char* label)
{
    const iln_reason reason = start(label);
    if (reason != ILN_NONE)
        return reason;
    search();
    if (g_link.step == Step::WAITING) {
        close();
        return ILN_STEAM_FAILED;
    }
    return ILN_NONE;
}

void close()
{
    if (g_link.step == Step::OFF)
        return;
    abandon();
    g_api.unregister_callback(&g_request);
    g_api.unregister_callback(&g_failure);
    g_api.unregister_callback(&g_kicked);
    leave();
    g_link.step = Step::OFF;
}

void poll(int64_t now)
{
    g_link.now = now;
    if (!g_link.since)
        g_link.since = now;
    const int64_t age = now - g_link.since;
    if (g_link.step == Step::CREATING && age > CREATE_WAIT) {
        abandon();
        go(g_link.opened ? Step::WAITING : Step::FAILED);
    } else if (g_link.step == Step::SEARCHING && age > ANSWER_WAIT) {
        abandon();
        go(Step::WAITING);
    } else if (g_link.step == Step::ENTERING && age > ANSWER_WAIT) {
        abandon();
        enter_next();
    } else if (g_link.step == Step::WAITING && age > (g_link.hosting ? CREATE_AGAIN : SEARCH_AGAIN)) {
        if (g_link.hosting)
            create();
        else
            search();
    } else if (g_link.step == Step::OPEN && g_link.hosting) {
        if (still_ours()) {
            answer_requests();
        } else {
            if (g_api.owner(g_link.lobbies, g_link.lobby))
                leave();
            g_link.lobby = 0;
            create();
        }
    }
}

LinkState state()
{
    return g_link.step == Step::OPEN ? LinkState::READY : g_link.step == Step::FAILED ? LinkState::FAILED : LinkState::OPENING;
}

bool send(const Address& to, const uint8_t* bytes, uint32_t len, bool last_words)
{
    return g_api.send(g_link.packets, to.host, bytes, len, last_words ? SEND_RELIABLE : SEND_UNRELIABLE, CHANNEL);
}

int32_t receive(uint8_t* bytes, uint32_t cap, Address& from)
{
    uint32_t size = 0;
    if (!g_api.available(g_link.packets, &size, CHANNEL))
        return 0;
    uint64_t user = 0;
    uint32_t got = 0;
    if (!g_api.read(g_link.packets, bytes, cap, &got, &user, CHANNEL) || size > cap || got > cap || !got)
        return -1;
    from = {user, 0};
    return static_cast<int32_t>(got);
}

bool target(uint32_t index, Address& out)
{
    if (index || g_link.step != Step::OPEN)
        return false;
    out = {g_link.host, 0};
    return true;
}

bool too_quiet()
{
    return g_link.step == Step::OPEN && g_link.now - g_link.since > PROOF_TIME;
}

void next_host(bool denied)
{
    if (g_link.step != Step::OPEN)
        return;
    g_link.denied += denied;
    mark_bad(g_link.host);
    g_api.close(g_link.packets, g_link.host);
    leave();
    enter_next();
}

bool all_denied()
{
    return g_link.tried && g_link.tried == g_link.denied;
}

void again()
{
    leave();
    g_link.bad_count = 0;
    search();
}

bool failed_user(uint64_t& user)
{
    if (!g_link.failed_count)
        return false;
    user = g_link.failed[--g_link.failed_count];
    return true;
}

bool newcomer(bool any, uint64_t& user)
{
    for (Request& newcomer : g_link.newcomers) {
        if (!newcomer.user || (!any && g_link.now - newcomer.since < NEWCOMER_TIME))
            continue;
        user = newcomer.user;
        newcomer = {};
        return true;
    }
    return false;
}

void drop(uint64_t user)
{
    g_api.close(g_link.packets, user);
}

const char* own_name()
{
    struct {
        int32_t (*user)();
        int32_t (*pipe)();
        void* (*client)();
        void* (*friends)(void*, int32_t, int32_t, const char*);
        const char* (*name)(void*);
    } api;
    constexpr const char* WANTED[] = {"SteamAPI_GetHSteamUser", "SteamAPI_GetHSteamPipe", "SteamClient", "SteamAPI_ISteamClient_GetISteamFriends",
                                      "SteamAPI_ISteamFriends_GetPersonaName"};
    static_assert(sizeof WANTED == sizeof api);
    const HMODULE module = GetModuleHandleW(L"steam_api64.dll");
    if (!module)
        return nullptr;
    FARPROC found[sizeof WANTED / sizeof WANTED[0]];
    for (uint32_t i = 0; i < sizeof WANTED / sizeof WANTED[0]; ++i) {
        found[i] = GetProcAddress(module, WANTED[i]);
        if (!found[i])
            return nullptr;
    }
    memcpy(&api, found, sizeof api);
    const int32_t user = api.user(), pipe = api.pipe();
    void* client = api.client();
    void* friends = user && pipe && client ? api.friends(client, user, pipe, "SteamFriends015") : nullptr;
    return friends ? api.name(friends) : nullptr;
}

}  // namespace iln::steam
