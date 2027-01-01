#pragma once
// Flat C interface of ivalice-legacy-net.dll. Find it with GetModuleHandleW and GetProcAddress, check iln_abi() first.
// All calls come from one thread. Text is UTF-8 and ends with a zero byte.

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ILN_ABI 3u
#define ILN_TEXT_MAX 96u              // bytes of a text field, zero byte included
#define ILN_NAME_MAX 64u              // name, build id and password, zero byte included
#define ILN_MESSAGE_MAX 1048576u      // reliable message
#define ILN_UNRELIABLE_MAX 1100u
#define ILN_STREAMS 8u                // stream numbers 0 to 7
#define ILN_STREAM_BULK 2u            // whatever is sent on it leaves with the next poll, as far as the line allows
#define ILN_FRIENDS 3u
#define ILN_TOKEN_SIZE 32u
#define ILN_PEER_HOST 0u              // the host, as a friend addresses it
#define ILN_PEER_ALL 0xFFFFFFFFu
#define ILN_PORT 41712u

enum iln_route {
    ILN_ROUTE_LAN = 1,
    ILN_ROUTE_STEAM = 2,
    ILN_ROUTE_LOCAL = 3               // LAN bound to 127.0.0.1: two games on one PC, no firewall question
};

enum iln_state {
    ILN_IDLE = 0,
    ILN_OPENING = 1,                  // Steam: lobby not there yet, or lost and opening again while the party plays on
    ILN_HOSTING = 2,
    ILN_FINDING = 3,                  // also after a lost line, for 60 s: the friend returns without a call
    ILN_PROVING = 4,
    ILN_ASKING = 5,                   // waiting for the host's answer
    ILN_JOINED = 6
};

enum iln_reason {
    ILN_NONE = 0,
    ILN_LEFT = 1,
    ILN_LOST = 2,
    ILN_KICKED = 3,
    ILN_REFUSED = 4,
    ILN_NO_ANSWER = 5,                // the host did not answer the question in 60 s
    ILN_WRONG_PASSWORD = 6,
    ILN_VERSION = 7,
    ILN_FULL = 8,
    ILN_NOT_FOUND = 9,
    ILN_BAD_DATA = 10,
    ILN_NO_STEAM = 11,
    ILN_STEAM_FAILED = 12,
    ILN_PORT_TAKEN = 13,
    ILN_SOCKET = 14,
    ILN_MEMORY = 15,
    ILN_CRYPTO = 16
};

enum iln_result {
    ILN_OK = 0,
    ILN_E_ARGUMENT = -1,
    ILN_E_STATE = -2,                 // not possible now, such as hosting twice
    ILN_E_PEER = -3,
    ILN_E_BUSY = -4,                  // more than 4 MB waiting for that peer, nothing was queued
    ILN_E_START = -5                  // the route did not start, iln_status names the reason
};

enum iln_event_kind {
    ILN_EV_STATE = 1,                 // state, and reason when it fell back to idle or lost its line
    ILN_EV_ASKS = 2,                  // host: peer, text = name. Answer with iln_answer
    ILN_EV_PEER_IN = 3,               // peer, rights, text = name, returned. Friend: data = token
    ILN_EV_PEER_OUT = 4,              // peer, reason. After ILN_LOST the place is kept for 60 s
    ILN_EV_PLACE_FREE = 5,            // host: a lost peer did not come back in time
    ILN_EV_RIGHTS = 6,                // friend: rights
    ILN_EV_MESSAGE = 7,               // peer, stream, data, len, reliable
    ILN_EV_ERROR = 8                  // reason, text = English sentence, the builds when reason is ILN_VERSION
};

typedef struct iln_event {
    uint32_t kind;
    uint32_t peer;
    uint32_t reason;
    uint32_t state;
    uint32_t rights;
    uint32_t stream;
    uint32_t len;
    uint8_t reliable;
    uint8_t returned;
    uint8_t reserved[2];
    const uint8_t* data;              // valid until the next iln_poll, iln_close, iln_host or iln_connect
    char text[ILN_TEXT_MAX];
    char host_build[ILN_NAME_MAX];
    char friend_build[ILN_NAME_MAX];
} iln_event;

typedef struct iln_peer_status {
    uint32_t peer;
    uint32_t present;                 // 0 = the line is lost and the place is held
    uint32_t rights;
    uint32_t round_trip_ms;
    uint32_t loss_permille;
    uint32_t queued;                  // reliable bytes the peer has not confirmed
    uint32_t silent_ms;               // since the last packet of the peer, the line is lost at 30000
    char name[ILN_NAME_MAX];
} iln_peer_status;

typedef struct iln_status_info {
    uint32_t state;
    uint32_t route;
    uint32_t peers;                   // entries used in peer[]
    uint32_t last_error;              // iln_reason
    uint64_t packets_in;
    uint64_t packets_bad;
    char last_error_text[ILN_TEXT_MAX];
    iln_peer_status peer[ILN_FRIENDS];
} iln_status_info;

uint32_t iln_abi(void);

// Both derive the keys from the password, which takes a noticeable moment. Call them from a menu.
int32_t iln_host(uint32_t route, const char* password, const char* name, const char* build_id);
// address: "a.b.c.d" or "a.b.c.d:port" for the LAN route, null to search. Other routes take null.
int32_t iln_connect(uint32_t route, const char* password, const char* name, const char* build_id, const char* address);

// Tells the other side, then drops everything. No event follows. Once the Steam route was used, the module stays loaded
// until the game ends, whatever FreeLibrary is told, because Steam may still answer it.
void iln_close(void);

// Once per frame, also while loading: receives, sends what iln_send queued, then fills up to max events.
int32_t iln_poll(iln_event* events, uint32_t max);

int32_t iln_answer(uint32_t peer, uint32_t accept, uint32_t rights);
int32_t iln_rights(uint32_t peer, uint32_t rights);
int32_t iln_kick(uint32_t peer);

// Order holds per stream, not between streams. The bytes are copied and leave with the next iln_poll.
int32_t iln_send(uint32_t peer, uint32_t stream, const void* bytes, uint32_t len, uint32_t reliable);

int32_t iln_status(iln_status_info* out);

// Optional, before iln_connect: the token of an earlier run. Within one run the module remembers it by itself.
int32_t iln_token(const void* token, uint32_t len);

// This player's Steam name as Steam has it, on every route. Returns its bytes, cut between characters to fit, or 0 when Steam is
// not running or has none. It can hold anything a player types.
int32_t iln_own_name(char* out, uint32_t size);

#ifdef __cplusplus
}
#endif
