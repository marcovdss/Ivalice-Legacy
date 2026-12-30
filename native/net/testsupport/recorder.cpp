// Development only, never packaged: takes the network module's place in a game without a second computer.
// Hosting writes what a friend would get to a file; connecting plays that file as if it came from a host.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <stdint.h>
#include <string.h>

#include "iln.h"

namespace {

constexpr uint32_t MAGIC = 0x31434552;   // "REC1"
constexpr uint32_t FRIEND = 1;
constexpr uint32_t WRITE_AT = 65536;
constexpr uint64_t WRITE_MS = 1000;
constexpr uint64_t COMES_IN_MS = 1000;
const char NAME[] = "Recording";

struct file_head {
    uint32_t magic;
    uint32_t bytes;   // of the entries that are whole
    char build[ILN_NAME_MAX];
};

struct entry {
    uint32_t ms;
    uint32_t len;
    uint8_t stream;
    uint8_t reliable;
    uint8_t reserved[2];
};

enum side { NOBODY, HOST, GUEST };

side g_side = NOBODY;
uint32_t g_state = ILN_IDLE;
uint32_t g_route = 0;
bool g_told = false;       // the state event is out
bool g_in = false;
bool g_kicked = false;
uint64_t g_from = 0;
uint64_t g_written_at = 0;
HANDLE g_file = INVALID_HANDLE_VALUE;
file_head g_head;
uint8_t g_out[WRITE_AT];
uint32_t g_out_used = 0;
uint8_t* g_tape = nullptr;
uint32_t g_at = 0;

bool path(wchar_t* out, uint32_t cap)
{
    if (const DWORD n = GetEnvironmentVariableW(L"IVALICE_LEGACY_RECORDING", out, cap); n != 0 && n < cap) {
        return true;
    }
    const DWORD n = GetTempPathW(cap, out);
    const wchar_t name[] = L"ivalice-legacy-recording.bin";
    if (n == 0 || n + sizeof(name) / sizeof(name[0]) > cap) {
        return false;
    }
    memcpy(out + n, name, sizeof(name));
    return true;
}

void write_out()
{
    DWORD done = 0;
    if (g_out_used != 0 && WriteFile(g_file, g_out, g_out_used, &done, nullptr) && done == g_out_used) {
        g_head.bytes += g_out_used;
        OVERLAPPED at = {};
        WriteFile(g_file, &g_head, sizeof(g_head), &done, &at);
        SetFilePointer(g_file, 0, nullptr, FILE_END);
    }
    g_out_used = 0;
}

void put(const void* bytes, uint32_t len)
{
    const uint8_t* from = static_cast<const uint8_t*>(bytes);
    while (len != 0) {
        if (g_out_used == WRITE_AT) {
            write_out();
        }
        const uint32_t n = len < WRITE_AT - g_out_used ? len : WRITE_AT - g_out_used;
        memcpy(g_out + g_out_used, from, n);
        g_out_used += n;
        from += n;
        len -= n;
    }
}

void shut()
{
    if (g_side == HOST && g_file != INVALID_HANDLE_VALUE) {
        write_out();
    }
    if (g_file != INVALID_HANDLE_VALUE) {
        CloseHandle(g_file);
        g_file = INVALID_HANDLE_VALUE;
    }
    if (g_tape != nullptr) {
        VirtualFree(g_tape, 0, MEM_RELEASE);
        g_tape = nullptr;
    }
    g_side = NOBODY;
    g_state = ILN_IDLE;
    g_told = g_in = g_kicked = false;
    g_out_used = g_at = 0;
}

bool begin(side who, uint32_t route, const char* build)
{
    if (g_side != NOBODY) {
        return false;
    }
    wchar_t name[MAX_PATH];
    if (!path(name, MAX_PATH)) {
        return false;
    }
    g_file = CreateFileW(name, who == HOST ? GENERIC_WRITE : GENERIC_READ, FILE_SHARE_READ, nullptr, who == HOST ? CREATE_ALWAYS : OPEN_EXISTING,
                         FILE_ATTRIBUTE_NORMAL, nullptr);
    DWORD done = 0;
    bool good = g_file != INVALID_HANDLE_VALUE;
    if (good && who == HOST) {
        g_head = {MAGIC, 0, {}};
        lstrcpynA(g_head.build, build, sizeof(g_head.build));
        good = WriteFile(g_file, &g_head, sizeof(g_head), &done, nullptr) && done == sizeof(g_head);
    } else if (good) {
        good = ReadFile(g_file, &g_head, sizeof(g_head), &done, nullptr) && done == sizeof(g_head) && g_head.magic == MAGIC && g_head.bytes != 0 &&
               strncmp(g_head.build, build, sizeof(g_head.build)) == 0;
        g_tape = good ? static_cast<uint8_t*>(VirtualAlloc(nullptr, g_head.bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE)) : nullptr;
        good = g_tape != nullptr && ReadFile(g_file, g_tape, g_head.bytes, &done, nullptr) && done == g_head.bytes;
    }
    if (!good) {
        shut();
        return false;
    }
    g_side = who;
    g_route = route;
    g_state = who == HOST ? ILN_HOSTING : ILN_JOINED;
    g_from = g_written_at = GetTickCount64();
    return true;
}

iln_event* blank(iln_event* e, uint32_t kind, uint32_t peer)
{
    memset(e, 0, sizeof(*e));
    e->kind = kind;
    e->peer = peer;
    e->state = g_state;
    memcpy(e->text, NAME, sizeof(NAME));
    return e;
}

}

extern "C" {

uint32_t iln_abi(void) { return ILN_ABI; }

int32_t iln_host(uint32_t route, const char*, const char*, const char* build_id)
{
    return begin(HOST, route, build_id) ? ILN_OK : ILN_E_START;
}

int32_t iln_connect(uint32_t route, const char*, const char*, const char* build_id, const char*)
{
    return begin(GUEST, route, build_id) ? ILN_OK : ILN_E_START;
}

void iln_close(void) { shut(); }

int32_t iln_poll(iln_event* events, uint32_t max)
{
    const uint64_t now = GetTickCount64();
    uint32_t n = 0;
    if (g_side == NOBODY || max < 2) {
        return 0;
    }
    if (!g_told) {
        g_told = true;
        g_from = now;
        blank(&events[n++], ILN_EV_STATE, ILN_PEER_HOST);
        if (g_side == GUEST) {
            g_in = true;
            blank(&events[n++], ILN_EV_PEER_IN, ILN_PEER_HOST);
        }
    }
    if (g_side == HOST) {
        if (!g_in && !g_kicked && now - g_from >= COMES_IN_MS) {
            g_in = true;
            g_from = now;
            blank(&events[n++], ILN_EV_PEER_IN, FRIEND);
        }
        if (now - g_written_at >= WRITE_MS) {
            g_written_at = now;
            write_out();
        }
        return static_cast<int32_t>(n);
    }
    while (n < max && g_head.bytes - g_at >= sizeof(entry)) {
        entry e;
        memcpy(&e, g_tape + g_at, sizeof(e));
        if (e.len > g_head.bytes - g_at - sizeof(e)) {
            g_at = g_head.bytes;
            break;
        }
        if (e.ms > now - g_from) {
            return static_cast<int32_t>(n);
        }
        iln_event* const out = blank(&events[n++], ILN_EV_MESSAGE, ILN_PEER_HOST);
        out->stream = e.stream;
        out->reliable = e.reliable;
        out->len = e.len;
        out->data = g_tape + g_at + sizeof(e);
        g_at += static_cast<uint32_t>(sizeof(e)) + e.len;
    }
    if (n < max && g_head.bytes - g_at < sizeof(entry)) {   // the recording is over: the host left
        g_state = ILN_IDLE;
        blank(&events[n], ILN_EV_STATE, ILN_PEER_HOST)->reason = ILN_LEFT;
        ++n;
        g_side = NOBODY;   // the bytes stay until iln_close
    }
    return static_cast<int32_t>(n);
}

int32_t iln_answer(uint32_t, uint32_t, uint32_t) { return ILN_E_PEER; }
int32_t iln_rights(uint32_t, uint32_t) { return g_side == HOST && g_in ? ILN_OK : ILN_E_PEER; }

int32_t iln_kick(uint32_t peer)
{
    if (g_side != HOST || !g_in || peer != FRIEND) {
        return ILN_E_PEER;
    }
    write_out();
    g_in = false;
    g_kicked = true;
    return ILN_OK;
}

int32_t iln_send(uint32_t peer, uint32_t stream, const void* bytes, uint32_t len, uint32_t reliable)
{
    if (stream >= ILN_STREAMS || len == 0 || len > (reliable != 0 ? ILN_MESSAGE_MAX : ILN_UNRELIABLE_MAX)) {
        return ILN_E_ARGUMENT;
    }
    if (g_side == HOST && g_in && (peer == FRIEND || peer == ILN_PEER_ALL)) {
        const entry e = {static_cast<uint32_t>(GetTickCount64() - g_from), len, static_cast<uint8_t>(stream), static_cast<uint8_t>(reliable != 0), {}};
        put(&e, sizeof(e));
        put(bytes, len);
    }
    return g_side == NOBODY ? ILN_E_STATE : ILN_OK;
}

int32_t iln_status(iln_status_info* out)
{
    memset(out, 0, sizeof(*out));
    out->state = g_state;
    out->route = g_route;
    if (g_in) {
        out->peers = 1;
        out->peer[0].peer = g_side == HOST ? FRIEND : ILN_PEER_HOST;
        out->peer[0].present = 1;
        memcpy(out->peer[0].name, NAME, sizeof(NAME));
    }
    return ILN_OK;
}

int32_t iln_token(const void*, uint32_t) { return ILN_OK; }
int32_t iln_own_name(char* out, uint32_t size)
{
    if (size != 0) {
        out[0] = '\0';
    }
    return 0;
}

}
