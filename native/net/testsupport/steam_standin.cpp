// Test file, never packaged: the flat exports of Steam's library over shared memory, so several processes on one PC can meet.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <stdint.h>
#include <string.h>

namespace {

constexpr int USERS = 4, LOBBIES = 6, MEMBERS = 32, VALUES = 4, MAIL = 1024;

struct Lobby {
    uint64_t id;
    uint64_t member[MEMBERS];   // the first one owns it
    char key[VALUES][32];
    char value[VALUES][64];
};

struct Letter {
    uint64_t from;
    int channel;
    uint32_t len;
    uint8_t bytes[1200];
};

struct Box {
    uint32_t read, written;
    Letter letters[MAIL];
};

struct Shared {
    uint64_t next_id;
    Lobby lobbies[LOBBIES];
    bool accepted[USERS][USERS];   // [who][whom]
    bool asked[USERS][USERS];
    bool failed[USERS][USERS];
    Box boxes[USERS][USERS];       // [to][from]
};

struct Object {
    const void* const* table;
    uint8_t flags;
    int32_t id;
};

struct Call {
    uint64_t handle;
    int32_t id;
    int wait;
    Object* listener;
    uint64_t lobby;
    uint8_t data[24];
    int spoiled;
};

enum Spoil { FAILED_CALL = 1, BAD_RESULT = 2, NEVER = 3 };
enum Decoy { SILENT = 1, DENIES = 2 };

Shared* g_shared = nullptr;
HANDLE g_mutex = nullptr;
int g_user = -1;
int g_delay = 1;
int g_forbidden = 0;
int g_wrong = 0;
uint64_t g_handles = 100;
Call g_calls[16];
Object* g_listeners[8];
char g_filter_key[32], g_filter_value[64];
bool g_worldwide = false;
uint64_t g_found[LOBBIES];
int g_client, g_matchmaking, g_networking, g_friends;
char g_name[512] = "Steam Player";
bool g_nameless = false;
int g_spoil_id = 0, g_spoil_how = 0, g_spoil_count = 0;
int g_decoy = 0;

struct Lock {
    Lock() { WaitForSingleObject(g_mutex, INFINITE); }
    ~Lock() { ReleaseMutex(g_mutex); }
};

uint64_t steam_id(int user)
{
    return 76561197960265728ull + 1000 + static_cast<uint64_t>(user);
}

int index_of(uint64_t id)
{
    const uint64_t user = id - steam_id(0);
    return user < USERS ? static_cast<int>(user) : -1;
}

Lobby* find(uint64_t id)
{
    for (Lobby& lobby : g_shared->lobbies)
        if (id && lobby.id == id)
            return &lobby;
    return nullptr;
}

bool inside(const Lobby* lobby)
{
    for (int i = 0; lobby && i < MEMBERS; ++i)
        if (lobby->member[i] == steam_id(g_user))
            return true;
    return false;
}

uint64_t begin(int32_t id, const void* data, uint32_t len)
{
    for (Call& call : g_calls) {
        if (call.handle)
            continue;
        call = {++g_handles, id, g_delay, nullptr, 0, {}, 0};
        memcpy(call.data, data, len);
        if (id != g_spoil_id || !g_spoil_count)
            return call.handle;
        --g_spoil_count;
        call.spoiled = g_spoil_how;
        if (g_spoil_how == NEVER)
            call.wait = 1 << 30;
        if (g_spoil_how == BAD_RESULT)
            call.data[id == 504 ? 16 : 0] = id == 510 ? 0 : 2;
        return call.handle;
    }
    return 0;
}

void check(bool ok)
{
    g_wrong += !ok;
}

void tell(int32_t id, const void* data)
{
    for (Object* object : g_listeners)
        if (object && object->id == id)
            reinterpret_cast<void (*)(Object*, const void*)>(const_cast<void*>(object->table[1]))(object, data);
}

// Answers every greeting with a "no".
void deny_all()
{
    for (int from = 0; from < USERS; ++from) {
        Box& box = g_shared->boxes[g_user][from];
        Box& back = g_shared->boxes[from][g_user];
        while (box.read != box.written) {
            const Letter& letter = box.letters[box.read++ % MAIL];
            if (g_decoy != DENIES || letter.len != 96)
                continue;
            Letter& answer = back.letters[back.written++ % MAIL];
            answer = {steam_id(g_user), letter.channel, 21, {'I', 'L', 'N', '1', 3}};
            memcpy(answer.bytes + 5, letter.bytes + 22, 16);
        }
    }
}

}  // namespace

extern "C" {

int standin_open(const char* name, int user, int delay)
{
    char full[128];
    lstrcpynA(full, name, 100);
    lstrcatA(full, "-lock");
    g_mutex = CreateMutexA(nullptr, FALSE, full);
    HANDLE section = CreateFileMappingA(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(Shared), name);
    g_shared = section ? static_cast<Shared*>(MapViewOfFile(section, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Shared))) : nullptr;
    g_user = user;
    g_delay = delay;
    return g_shared && g_mutex;
}

// What the game's own frame does with SteamAPI_RunCallbacks.
void standin_run()
{
    if (g_user < 0)
        return;
    if (g_decoy) {
        Lock lock;
        deny_all();
    }
    for (Call& call : g_calls) {
        if (!call.handle || --call.wait > 0)
            continue;
        const Call done = call;
        call = {};
        if (done.listener) {
            check(reinterpret_cast<int (*)(Object*)>(const_cast<void*>(done.listener->table[2]))(done.listener) ==
                  (done.id == 504 ? 24 : done.id == 513 ? 16 : 4));
            reinterpret_cast<void (*)(Object*, const void*, bool, uint64_t)>(const_cast<void*>(done.listener->table[0]))(
                done.listener, done.data, done.spoiled == FAILED_CALL, done.handle);
        }
    }
    for (int other = 0; other < USERS; ++other) {
        bool ask, fail;
        {
            Lock lock;
            Box& box = g_shared->boxes[g_user][other];
            ask = box.read != box.written && !g_shared->accepted[g_user][other] && !g_shared->asked[g_user][other];
            if (ask)
                g_shared->asked[g_user][other] = true;
            fail = g_shared->failed[g_user][other];
            g_shared->failed[g_user][other] = false;
        }
        uint8_t data[9];
        const uint64_t id = steam_id(other);
        memcpy(data, &id, 8);
        data[8] = 4;
        if (ask)
            tell(1202, data);
        if (fail)
            tell(1203, data);
    }
}

// The next answers of this kind go wrong.
void standin_spoil(int id, int how, int count)
{
    g_spoil_id = id;
    g_spoil_how = how;
    g_spoil_count = count;
}

// Steam puts this user out of the lobby they opened, with or without saying so.
void standin_lose_lobby(int told)
{
    uint8_t data[24] = {};
    {
        Lock lock;
        for (Lobby& lobby : g_shared->lobbies) {
            if (!lobby.id || lobby.member[0] != steam_id(g_user))
                continue;
            memcpy(data, &lobby.id, 8);
            lobby.id = 0;
        }
    }
    data[16] = 1;
    if (told)
        tell(512, data);
}

int standin_sessions()
{
    Lock lock;
    int count = 0;
    for (const bool open : g_shared->accepted[g_user])
        count += open;
    return count;
}

void standin_fail(int a, int b)
{
    Lock lock;
    for (int i = 0; i < 2; ++i) {
        const int to = i ? a : b, from = i ? b : a;
        g_shared->failed[to][from] = true;
        g_shared->accepted[to][from] = g_shared->asked[to][from] = false;
        g_shared->boxes[to][from].read = g_shared->boxes[to][from].written;
    }
}

// The user's game died: Steam takes them out of their lobbies.
void standin_gone(int user)
{
    Lock lock;
    for (Lobby& lobby : g_shared->lobbies) {
        int kept = 0;
        for (uint64_t& place : lobby.member) {
            const uint64_t member = place;
            place = 0;
            if (member && member != steam_id(user))
                lobby.member[kept++] = member;
        }
        if (!kept)
            lobby.id = 0;
    }
}

// The name Steam gives; nullptr = none at all.
void standin_name(const char* name)
{
    g_nameless = !name;
    lstrcpynA(g_name, name ? name : "", sizeof g_name);
}

int standin_forbidden() { return g_forbidden; }
int standin_wrong() { return g_wrong; }

int standin_lobbies()
{
    Lock lock;
    int count = 0;
    for (const Lobby& lobby : g_shared->lobbies)
        count += lobby.id != 0;
    return count;
}

// Listeners still registered and answers still owed.
int standin_open_ends()
{
    int count = 0;
    for (const Object* object : g_listeners)
        count += object != nullptr;
    for (const Call& call : g_calls)
        count += call.handle != 0;
    return count;
}

int SteamAPI_GetHSteamUser() { return g_user >= 0; }
int SteamAPI_GetHSteamPipe() { return g_user >= 0; }
void* SteamClient() { return g_user >= 0 ? &g_client : nullptr; }

void* SteamAPI_ISteamClient_GetISteamMatchmaking(void* self, int user, int pipe, const char* version)
{
    return self == &g_client && user == 1 && pipe == 1 && !strcmp(version, "SteamMatchMaking009") ? &g_matchmaking : nullptr;
}

void* SteamAPI_ISteamClient_GetISteamNetworking(void* self, int user, int pipe, const char* version)
{
    return self == &g_client && user == 1 && pipe == 1 && !strcmp(version, "SteamNetworking005") ? &g_networking : nullptr;
}

void* SteamAPI_ISteamClient_GetISteamFriends(void* self, int user, int pipe, const char* version)
{
    return self == &g_client && user == 1 && pipe == 1 && !strcmp(version, "SteamFriends015") ? &g_friends : nullptr;
}

const char* SteamAPI_ISteamFriends_GetPersonaName(void* self)
{
    check(self == &g_friends);
    return g_nameless ? nullptr : g_name;
}

void SteamAPI_RegisterCallback(Object* object, int id)
{
    check(id == 1202 || id == 1203 || id == 512);
    object->flags |= 1;
    object->id = id;
    for (Object*& place : g_listeners) {
        if (!place) {
            place = object;
            return;
        }
    }
}

void SteamAPI_UnregisterCallback(Object* object)
{
    for (Object*& place : g_listeners)
        if (place == object)
            place = nullptr;
    object->flags = 0;
}

void SteamAPI_RegisterCallResult(Object* object, uint64_t handle)
{
    for (Call& call : g_calls)
        if (call.handle == handle && call.id == object->id)
            call.listener = object;
}

uint64_t SteamAPI_ISteamMatchmaking_CreateLobby(void* self, int type, int members)
{
    check(self == &g_matchmaking && type == 3 && members == MEMBERS);
    Lock lock;
    uint8_t data[16] = {1};
    for (Lobby& lobby : g_shared->lobbies) {
        if (lobby.id)
            continue;
        memset(&lobby, 0, sizeof lobby);
        lobby.id = 109775240000000000ull + ++g_shared->next_id;
        lobby.member[0] = steam_id(g_user);
        memcpy(data + 8, &lobby.id, 8);
        if (g_spoil_id == 513 && g_spoil_count && g_spoil_how != NEVER)
            lobby.id = 0;
        return begin(513, data, sizeof data);
    }
    return 0;
}

bool SteamAPI_ISteamMatchmaking_SetLobbyData(void* self, uint64_t id, const char* key, const char* value)
{
    Lock lock;
    Lobby* lobby = find(id);
    check(self == &g_matchmaking && lobby && lobby->member[0] == steam_id(g_user));
    for (int i = 0; lobby && i < VALUES; ++i) {
        if (lobby->key[i][0] && strcmp(lobby->key[i], key) != 0)
            continue;
        lstrcpynA(lobby->key[i], key, 32);
        lstrcpynA(lobby->value[i], value, 64);
        return true;
    }
    return false;
}

const char* SteamAPI_ISteamMatchmaking_GetLobbyData(void* self, uint64_t id, const char* key)
{
    static char value[64];
    Lock lock;
    const Lobby* lobby = find(id);
    check(self == &g_matchmaking);
    value[0] = 0;
    for (int i = 0; lobby && i < VALUES; ++i)
        if (!strcmp(lobby->key[i], key))
            memcpy(value, lobby->value[i], sizeof value);
    return value;
}

void SteamAPI_ISteamMatchmaking_AddRequestLobbyListStringFilter(void* self, const char* key, const char* value, int comparison)
{
    check(self == &g_matchmaking && comparison == 0);
    lstrcpynA(g_filter_key, key, 32);
    lstrcpynA(g_filter_value, value, 64);
}

void SteamAPI_ISteamMatchmaking_AddRequestLobbyListDistanceFilter(void* self, int distance)
{
    check(self == &g_matchmaking);
    g_worldwide = distance == 3;
}

uint64_t SteamAPI_ISteamMatchmaking_RequestLobbyList(void* self)
{
    check(self == &g_matchmaking && g_filter_key[0] && g_worldwide);
    Lock lock;
    uint32_t count = 0;
    for (const Lobby& lobby : g_shared->lobbies)
        for (int i = 0; lobby.id && i < VALUES; ++i)
            if (!strcmp(lobby.key[i], g_filter_key) && !strcmp(lobby.value[i], g_filter_value))
                g_found[count++] = lobby.id;
    g_filter_key[0] = 0;
    g_worldwide = false;
    return begin(510, &count, 4);
}

uint64_t SteamAPI_ISteamMatchmaking_GetLobbyByIndex(void* self, int index)
{
    check(self == &g_matchmaking && index >= 0 && index < LOBBIES);
    return g_found[index];
}

uint64_t SteamAPI_ISteamMatchmaking_JoinLobby(void* self, uint64_t id)
{
    check(self == &g_matchmaking);
    Lock lock;
    Lobby* lobby = find(id);
    uint32_t data[6] = {};
    memcpy(data, &id, 8);
    data[4] = 2;
    for (int i = 0; lobby && i < MEMBERS; ++i) {
        if (!lobby->member[i]) {
            lobby->member[i] = steam_id(g_user);
            data[4] = 1;
            break;
        }
    }
    return begin(504, data, sizeof data);
}

void SteamAPI_ISteamMatchmaking_LeaveLobby(void* self, uint64_t id)
{
    check(self == &g_matchmaking);
    Lock lock;
    Lobby* lobby = find(id);
    check(!lobby || inside(lobby));
    int kept = 0;
    for (int i = 0; lobby && i < MEMBERS; ++i) {
        const uint64_t member = lobby->member[i];
        lobby->member[i] = 0;
        if (member && member != steam_id(g_user))
            lobby->member[kept++] = member;
    }
    if (lobby && !kept)
        lobby->id = 0;
}

int SteamAPI_ISteamMatchmaking_GetNumLobbyMembers(void* self, uint64_t id)
{
    check(self == &g_matchmaking);
    Lock lock;
    const Lobby* lobby = find(id);
    int count = 0;
    while (lobby && count < MEMBERS && lobby->member[count])
        ++count;
    return count;
}

uint64_t SteamAPI_ISteamMatchmaking_GetLobbyMemberByIndex(void* self, uint64_t id, int index)
{
    check(self == &g_matchmaking && index >= 0 && index < MEMBERS);
    Lock lock;
    const Lobby* lobby = find(id);
    return lobby ? lobby->member[index] : 0;
}

uint64_t SteamAPI_ISteamMatchmaking_GetLobbyOwner(void* self, uint64_t id)
{
    check(self == &g_matchmaking);
    Lock lock;
    const Lobby* lobby = find(id);
    return inside(lobby) ? lobby->member[0] : 0;
}

bool SteamAPI_ISteamNetworking_SendP2PPacket(void* self, uint64_t to, const void* bytes, uint32_t len, int type, int channel)
{
    const int user = index_of(to);
    check(self == &g_networking && user >= 0 && len <= 1200 && (type == 0 || type == 2));
    if (user < 0 || len > 1200)
        return false;
    Lock lock;
    g_shared->accepted[g_user][user] = true;
    Box& box = g_shared->boxes[user][g_user];
    if (box.written - box.read >= MAIL)
        return true;
    Letter& letter = box.letters[box.written++ % MAIL];
    letter.from = steam_id(g_user);
    letter.channel = channel;
    letter.len = len;
    memcpy(letter.bytes, bytes, len);
    return true;
}

static Letter* waiting(int channel)
{
    for (int from = 0; from < USERS; ++from) {
        Box& box = g_shared->boxes[g_user][from];
        if (g_shared->accepted[g_user][from] && box.read != box.written && box.letters[box.read % MAIL].channel == channel)
            return &box.letters[box.read % MAIL];
    }
    return nullptr;
}

bool SteamAPI_ISteamNetworking_IsP2PPacketAvailable(void* self, uint32_t* size, int channel)
{
    check(self == &g_networking);
    Lock lock;
    const Letter* letter = waiting(channel);
    *size = letter ? letter->len : 0;
    return letter != nullptr;
}

bool SteamAPI_ISteamNetworking_ReadP2PPacket(void* self, void* bytes, uint32_t cap, uint32_t* size, uint64_t* from, int channel)
{
    check(self == &g_networking);
    Lock lock;
    const Letter* letter = waiting(channel);
    if (!letter)
        return false;
    *size = letter->len < cap ? letter->len : cap;
    *from = letter->from;
    memcpy(bytes, letter->bytes, *size);
    ++g_shared->boxes[g_user][index_of(letter->from)].read;
    return true;
}

bool SteamAPI_ISteamNetworking_AcceptP2PSessionWithUser(void* self, uint64_t user)
{
    check(self == &g_networking && index_of(user) >= 0);
    Lock lock;
    g_shared->accepted[g_user][index_of(user)] = true;
    return true;
}

bool SteamAPI_ISteamNetworking_CloseP2PSessionWithUser(void* self, uint64_t user)
{
    check(self == &g_networking && index_of(user) >= 0);
    Lock lock;
    const int other = index_of(user);
    g_shared->accepted[g_user][other] = g_shared->asked[g_user][other] = false;
    g_shared->boxes[g_user][other].read = g_shared->boxes[g_user][other].written;
    return true;
}

// Somebody without the password who copied the tag into a lobby of their own.
void standin_decoy(const char* tag, int how)
{
    SteamAPI_ISteamMatchmaking_CreateLobby(&g_matchmaking, 3, MEMBERS);
    uint64_t lobby = 0;
    for (const Lobby& other : g_shared->lobbies)
        if (other.id && other.member[0] == steam_id(g_user))
            lobby = other.id;
    char host[17] = {};
    for (int i = 0; i < 16; ++i)
        host[i] = "0123456789abcdef"[steam_id(g_user) >> (60 - 4 * i) & 15];
    SteamAPI_ISteamMatchmaking_SetLobbyData(&g_matchmaking, lobby, "iln_host", host);
    SteamAPI_ISteamMatchmaking_SetLobbyData(&g_matchmaking, lobby, "iln_tag", tag);
    g_decoy = how;
}

// Joins the lobby this user opened.
void standin_visit(int user)
{
    for (const Lobby& other : g_shared->lobbies) {
        if (other.id && other.member[0] == steam_id(user)) {
            SteamAPI_ISteamMatchmaking_JoinLobby(&g_matchmaking, other.id);
            return;
        }
    }
}

bool SteamAPI_ISteamNetworking_AllowP2PPacketRelay(void* self, bool allow)
{
    check(self == &g_networking && allow);
    return true;
}

// Traps.
bool SteamAPI_Init() { return ++g_forbidden; }
bool SteamAPI_InitSafe() { return ++g_forbidden; }
const char* SteamAPI_ISteamFriends_GetFriendPersonaName(void*, uint64_t) { return ++g_forbidden, nullptr; }
int SteamAPI_ISteamFriends_GetFriendCount(void*, int) { return ++g_forbidden, 0; }
void SteamAPI_Shutdown() { ++g_forbidden; }
void SteamAPI_RunCallbacks() { ++g_forbidden; }
bool SteamAPI_RestartAppIfNecessary(uint32_t) { return ++g_forbidden; }
void* SteamInternal_CreateInterface(const char*) { return ++g_forbidden, nullptr; }
void* SteamAPI_ISteamClient_GetISteamUser(void*, int, int, const char*) { return ++g_forbidden, nullptr; }
void* SteamAPI_ISteamClient_GetISteamApps(void*, int, int, const char*) { return ++g_forbidden, nullptr; }
uint32_t SteamAPI_ISteamUser_GetAuthSessionTicket(void*, void*, int, uint32_t*) { return static_cast<uint32_t>(++g_forbidden); }
bool SteamAPI_ISteamApps_BIsSubscribed(void*) { return ++g_forbidden; }
bool SteamAPI_ISteamApps_BIsDlcInstalled(void*, uint32_t) { return ++g_forbidden; }

}  // extern "C"
