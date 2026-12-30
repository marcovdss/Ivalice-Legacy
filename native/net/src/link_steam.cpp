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
constexpr int LOBBY_MEMBERS = 8;
constexpr int DISTANCE_WORLDWIDE = 3;
constexpr int SEND_UNRELIABLE = 0;
constexpr int SEND_RELIABLE = 2;
constexpr int32_t ID_LOBBY_ENTER = 504;
constexpr int32_t ID_LOBBY_LIST = 510;
constexpr int32_t ID_LOBBY_CREATED = 513;
constexpr int32_t ID_SESSION_REQUEST = 1202;
constexpr int32_t ID_SESSION_FAILED = 1203;
constexpr int64_t SEARCH_AGAIN = 2000000;
constexpr int64_t ANSWER_WAIT = 20000000;
constexpr uint32_t FOUND_MAX = 8;
constexpr uint32_t REQUESTS = 8;
constexpr uint32_t CALLS = 6;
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
    int64_t since;
    char label[LABEL];
    Request requests[REQUESTS];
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

void enter_next()
{
    while (g_link.found_at < g_link.found_count) {
        const uint64_t lobby = g_link.found[g_link.found_at++];
        if (expect(g_api.join_lobby(g_link.lobbies, lobby), ID_LOBBY_ENTER, 24)) {
            g_link.step = Step::ENTERING;
            return;
        }
    }
    g_link.step = Step::WAITING;
}

void search()
{
    g_api.filter_text(g_link.lobbies, KEY_TAG, g_link.label, 0);
    g_api.filter_distance(g_link.lobbies, DISTANCE_WORLDWIDE);
    g_link.step = expect(g_api.request_list(g_link.lobbies), ID_LOBBY_LIST, 4) ? Step::SEARCHING : Step::FAILED;
}

void to_text(uint64_t value, char* out)
{
    for (int i = 0; i < 16; ++i)
        out[i] = "0123456789abcdef"[value >> (60 - 4 * i) & 15];
    out[16] = 0;
}

void created(const uint8_t* data)
{
    const uint64_t lobby = field<uint64_t>(data, 8);
    if (field<uint32_t>(data, 0) != 1 || !lobby) {
        g_link.step = Step::FAILED;
        return;
    }
    g_link.lobby = lobby;
    g_link.host = g_api.owner(g_link.lobbies, lobby);
    char host[17];
    to_text(g_link.host, host);
    const bool named = g_api.set_data(g_link.lobbies, lobby, KEY_HOST, host) && g_api.set_data(g_link.lobbies, lobby, KEY_TAG, g_link.label);
    g_link.step = named ? Step::OPEN : Step::FAILED;
}

void listed(uint32_t count)
{
    g_link.found_count = g_link.found_at = 0;
    for (uint32_t i = 0; i < count && i < FOUND_MAX; ++i)
        if (const uint64_t lobby = g_api.lobby_at(g_link.lobbies, static_cast<int>(i)))
            g_link.found[g_link.found_count++] = lobby;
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
    if (!owner || !named || strcmp(named, host) != 0) {
        g_api.leave_lobby(g_link.lobbies, lobby);
        enter_next();
        return;
    }
    g_link.lobby = lobby;
    g_link.host = owner;
    g_link.step = Step::OPEN;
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
        g_link.step = id == ID_LOBBY_CREATED ? Step::FAILED : Step::WAITING;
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
    if (!lobbies || !packets)
        return ILN_STEAM_FAILED;
    memset(&g_link, 0, sizeof g_link);
    g_link.lobbies = lobbies;
    g_link.packets = packets;
    memcpy(g_link.label, label, LABEL);
    g_api.relay(packets, true);
    listen(g_request, ID_SESSION_REQUEST, 8);
    listen(g_failure, ID_SESSION_FAILED, 9);
    return ILN_NONE;
}

}  // namespace

iln_reason host(const char* label)
{
    const iln_reason reason = start(label);
    if (reason != ILN_NONE)
        return reason;
    g_link.hosting = true;
    g_link.step = Step::CREATING;
    if (!expect(g_api.create_lobby(g_link.lobbies, LOBBY_INVISIBLE, LOBBY_MEMBERS), ID_LOBBY_CREATED, 16)) {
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
    if (g_link.step == Step::FAILED) {
        close();
        return ILN_STEAM_FAILED;
    }
    return ILN_NONE;
}

void close()
{
    if (g_link.step == Step::OFF)
        return;
    for (Listener& listener : g_calls)
        listener.orphan = listener.busy;
    g_api.unregister_callback(&g_request);
    g_api.unregister_callback(&g_failure);
    if (g_link.lobby)
        g_api.leave_lobby(g_link.lobbies, g_link.lobby);
    g_link.lobby = 0;
    g_link.step = Step::OFF;
}

void poll(int64_t now)
{
    if (!g_link.since)
        g_link.since = now;
    if (g_link.step == Step::CREATING && now - g_link.since > ANSWER_WAIT) {
        g_link.step = Step::FAILED;
    } else if (g_link.step == Step::WAITING && now - g_link.since > SEARCH_AGAIN) {
        g_link.since = now;
        search();
    } else if (g_link.step == Step::OPEN && g_link.hosting) {
        for (Request& request : g_link.requests) {
            if (!request.user)
                continue;
            if (!request.since)
                request.since = now;
            // The member list can lag behind the first packet, so a stranger is only forgotten after a while.
            if (in_lobby(request.user))
                g_api.accept(g_link.packets, request.user);
            else if (now - request.since < ANSWER_WAIT)
                continue;
            request = {};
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

void again()
{
    if (g_link.lobby)
        g_api.leave_lobby(g_link.lobbies, g_link.lobby);
    g_link.lobby = g_link.host = 0;
    search();
}

bool failed_user(uint64_t& user)
{
    if (!g_link.failed_count)
        return false;
    user = g_link.failed[--g_link.failed_count];
    return true;
}

void drop(uint64_t user)
{
    g_api.close(g_link.packets, user);
}

}  // namespace iln::steam
