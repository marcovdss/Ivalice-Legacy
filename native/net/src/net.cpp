#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <stdlib.h>
#include <string.h>

#include "channel.h"
#include "crypto.h"
#include "gate.h"
#include "iln.h"
#include "lanes.h"
#include "link.h"
#include "wire.h"

namespace iln {
namespace {

constexpr int64_t MS = 1000;
constexpr int64_t SECOND = 1000 * MS;
constexpr int64_t SILENCE = 30 * SECOND;        // a line is lost after this long without a packet
constexpr int64_t KEEP_PLACE = 60 * SECOND;
constexpr int64_t RETURN_TIME = 60 * SECOND;
constexpr int64_t LONG_PAUSE = 10 * SECOND;
constexpr int64_t DOUBT = 5 * SECOND;           // after a long pause the host has this long to be heard again,
constexpr int64_t QUIET = 4 * SECOND;           // and what had arrived during the pause does not count
constexpr int64_t ANSWER_TIME = 60 * SECOND;
constexpr int64_t CHALLENGE_SLOT = 10 * SECOND; // a challenge is good for this one and the next
constexpr int64_t PROOF_WAIT = 2 * SECOND;
constexpr int64_t PING_TIME = 1 * SECOND;
constexpr int64_t END_TIME = 2 * SECOND;
constexpr int64_t END_AGAIN = 150 * MS;
constexpr int64_t FIND_LAN = 15 * SECOND;
constexpr int64_t FIND_STEAM = 45 * SECOND;
constexpr int64_t STALL = 500 * MS;
constexpr int64_t SEND_TIME = 100;              // per poll, once every peer had its first packets
constexpr uint32_t SEND_FIRST = 3;
constexpr uint32_t SEND_PACKETS = 8;            // per peer and poll
constexpr int64_t RECEIVE_TIME = 75;            // per poll, and the door's share comes on top
constexpr int64_t DOOR_TIME = 25;
constexpr int64_t CATCH_UP_MAX = 10 * MS;       // for the one poll after a long pause
constexpr int64_t CATCH_UP_TIME = 5 * SECOND;
constexpr uint32_t GREETINGS = 4;               // per poll
constexpr uint32_t CONFIRM_EVERY = 64;
// Above what a sender may have waiting, or two honest sides could block each other for good.
constexpr uint32_t INBOX_MAX = WAITING_MAX + (1u << 20);
constexpr uint32_t EVENTS_HOLD = 512;           // unread events that stop reliable messages of a peer
constexpr uint32_t EVENTS_MAX = 1024;           // unread unreliable messages that end a peer
constexpr int64_t STUCK_TIME = 20 * SECOND;
constexpr int64_t TALKING = 3 * SECOND;
constexpr uint32_t CONNS = 8;

constexpr char SALT_TAG[] = "Ivalice Legacy online, tag 1";
constexpr char SALT_KEY[] = "Ivalice Legacy online, key 1";

enum class Use : uint8_t { FREE, PROVING, ASKING, INSIDE, ENDING };

struct Conn {
    Use use;
    bool greeted;          // the welcome is confirmed, or was received
    uint8_t reason;
    uint32_t session;
    uint32_t peer;
    Address at;
    uint8_t nonce[NONCE];  // the friend's
    crypto::Sealer out;
    crypto::Sealer in;
    int64_t since;
    int64_t heard;
    int64_t spoke;
    char name[ILN_NAME_MAX];
    Channel channel;
};

struct Place {
    bool used;
    Conn* conn;            // null while the line is lost
    int64_t until;
    uint64_t user;
    uint32_t peer;
    uint32_t rights;
    uint8_t token[ILN_TOKEN_SIZE];
    char name[ILN_NAME_MAX];
};

struct Net {
    uint32_t state;
    uint32_t route;
    bool hosting;
    uint8_t tag[16];
    uint8_t key[crypto::KEY];
    char name[ILN_NAME_MAX];
    char build[ILN_NAME_MAX];
    int64_t real;
    int64_t skipped;
    int64_t now;
    uint64_t packets_in;
    uint64_t packets_bad;
    uint32_t next_peer;
    uint32_t turn;
    Lanes lanes;
    int64_t find_since;
    int64_t find_next;
    bool direct;
    uint8_t nonce[NONCE];
    uint8_t proof[PROOF_SIZE];
    uint32_t rights;
    bool denied;           // friend: the host said no
    uint32_t find_at;      // next target of this round of greetings
    bool find_round;       // the round goes on in the next poll
    bool returning;        // friend: on the way back into a party it lost
    int64_t doubt;
    int64_t receive_time;
    int64_t catch_up;      // until then old unreliable messages may be skipped
    uint8_t secret[crypto::KEY];
    Door door;
    UsedProofs used;
    FailedProofs failed;
    Askers askers;
    Place places[ILN_FRIENDS];
    Conn conns[CONNS];
};

static_assert(sizeof(iln_event) == 264 && sizeof(iln_peer_status) == 92 && sizeof(iln_status_info) == 408);

Net* g = nullptr;
uint32_t g_error = ILN_NONE;
uint8_t g_token[ILN_TOKEN_SIZE];
bool g_have_token = false;

const char* sentence(uint32_t reason)
{
    switch (reason) {
    case ILN_LEFT: return "The other side left.";
    case ILN_LOST: return "The connection was lost.";
    case ILN_KICKED: return "The host removed you.";
    case ILN_REFUSED: return "The host said no.";
    case ILN_NO_ANSWER: return "The host did not answer.";
    case ILN_WRONG_PASSWORD: return "Wrong password.";
    case ILN_VERSION: return "The two games have different versions.";
    case ILN_FULL: return "The party is full.";
    case ILN_NOT_FOUND: return "No game answered. Check the password with the host.";
    case ILN_BAD_DATA: return "The other side sent data that makes no sense.";
    case ILN_NO_STEAM: return "Steam is not running.";
    case ILN_STEAM_FAILED: return "Steam could not connect.";
    case ILN_PORT_TAKEN: return "Another program uses the network port.";
    case ILN_SOCKET: return "Windows refused the network connection.";
    case ILN_MEMORY: return "Out of memory.";
    case ILN_CRYPTO: return "Windows could not start its encryption.";
    default: return "";
    }
}

int64_t real_time()
{
    LARGE_INTEGER count, rate;
    QueryPerformanceCounter(&count);
    QueryPerformanceFrequency(&rate);
    return count.QuadPart / rate.QuadPart * 1000000 + count.QuadPart % rate.QuadPart * 1000000 / rate.QuadPart;
}

void copy_text(char* out, size_t cap, const char* text)
{
    const size_t len = strnlen(text, cap - 1);
    memcpy(out, text, len);
    memset(out + len, 0, cap - len);
}

bool text_ok(const char* text)
{
    if (!text)
        return false;
    const size_t len = strnlen(text, ILN_NAME_MAX);
    return len > 0 && len < ILN_NAME_MAX;
}

// Control characters and broken UTF-8 become question marks.
void clean(char (&text)[ILN_NAME_MAX])
{
    text[ILN_NAME_MAX - 1] = 0;
    uint8_t* at = reinterpret_cast<uint8_t*>(text);
    if (!*at)
        *at = '?';
    while (*at) {
        const uint32_t more = *at < 0x80 ? 0 : *at >= 0xC2 && *at < 0xE0 ? 1 : *at >= 0xE0 && *at < 0xF0 ? 2 : *at >= 0xF0 && *at < 0xF5 ? 3 : 9;
        bool good = more != 9 && *at >= 0x20 && *at != 0x7F;
        for (uint32_t i = 1; good && i <= more; ++i)
            good = (at[i] & 0xC0) == 0x80;
        if (good && ((*at == 0xE0 && at[1] < 0xA0) || (*at == 0xED && at[1] > 0x9F) || (*at == 0xF0 && at[1] < 0x90) ||
                     (*at == 0xF4 && at[1] > 0x8F) || (*at == 0xC2 && at[1] < 0xA0)))
            good = false;
        if (good) {
            at += more + 1;
        } else {
            *at++ = '?';
        }
    }
}

iln_event* emit(uint32_t kind, uint32_t peer, uint32_t reason, const char* text, uint32_t data = 0)
{
    static iln_event nowhere;
    Node* node = node_new(kind, data);
    if (!node)
        return &nowhere;
    node->event.peer = peer;
    node->event.reason = reason;
    node->event.state = g->state;
    copy_text(node->event.text, ILN_TEXT_MAX, text);
    lane_add(g->lanes, node);
    return &node->event;
}

void set_state(uint32_t state, uint32_t reason = ILN_NONE)
{
    if (g->state == state)
        return;
    g->state = state;
    emit(ILN_EV_STATE, ILN_PEER_HOST, reason, sentence(reason));
}

bool link_send(const Address& to, const uint8_t* bytes, uint32_t len, bool last_words = false)
{
    return g->route == ILN_ROUTE_STEAM ? steam::send(to, bytes, len, last_words) : udp::send(to, bytes, len);
}

bool link_target(uint32_t index, Address& out)
{
    return g->route == ILN_ROUTE_STEAM ? steam::target(index, out) : udp::target(index, out);
}

// Host on Steam: nobody who only opened a session keeps it.
void drop_strangers(bool all)
{
    uint64_t user = 0;
    while (g->hosting && steam::newcomer(all, user)) {
        bool known = false;
        for (const Conn& c : g->conns)
            known = known || (c.use != Use::FREE && c.at.host == user);
        if (!known)
            steam::drop(user);
    }
}

void link_close()
{
    Address target = {};
    if (g->route != ILN_ROUTE_STEAM) {
        udp::close();
        return;
    }
    if (g->state == ILN_FINDING && steam::target(0, target))
        steam::drop(target.host);
    steam::close();
}

bool prove(const char* label, const uint8_t* friend_nonce, const uint8_t* host_nonce, uint8_t out[32])
{
    const crypto::Part parts[] = {{label, strlen(label)}, {friend_nonce, NONCE}, {host_nonce, NONCE}};
    return crypto::hmac(g->key, parts, 3, out);
}

bool open_keys(Conn& c, const uint8_t* friend_nonce, const uint8_t* host_nonce)
{
    uint8_t to_host[32], to_friend[32], session[32];
    const bool ok = prove("to host", friend_nonce, host_nonce, to_host) && prove("to friend", friend_nonce, host_nonce, to_friend) &&
                    prove("session", friend_nonce, host_nonce, session) &&
                    crypto::sealer_open(c.out, g->hosting ? to_friend : to_host) && crypto::sealer_open(c.in, g->hosting ? to_host : to_friend);
    c.session = get<uint32_t>(session);
    crypto::wipe(to_host, sizeof to_host);
    crypto::wipe(to_friend, sizeof to_friend);
    return ok;
}

Conn* new_conn()
{
    Conn* chosen = nullptr;
    for (Conn& c : g->conns) {
        if (c.use == Use::FREE) {
            chosen = &c;
            break;
        }
        if (c.use == Use::ENDING && !chosen)
            chosen = &c;
    }
    return chosen;
}

void free_conn(Conn& c)
{
    if (c.use == Use::FREE)
        return;
    crypto::sealer_close(c.out);
    crypto::sealer_close(c.in);
    channel_free(c.channel);
    c.use = Use::FREE;
    if (g->route != ILN_ROUTE_STEAM || !g->hosting)
        return;
    for (const Conn& other : g->conns)
        if (other.use != Use::FREE && same(other.at, c.at))
            return;
    steam::drop(c.at.host);
}

// bytes holds SEALED_HEAD free bytes, the body, and room for the seal.
void send_sealed(Conn& c, uint8_t kind, uint64_t number, uint8_t* bytes, uint32_t len, bool last_words = false)
{
    bytes[0] = kind;
    put(bytes + 1, c.session);
    put(bytes + 5, number);
    if (crypto::seal(c.out, number, bytes, SEALED_HEAD, bytes + SEALED_HEAD, len, bytes + SEALED_HEAD + len))
        link_send(c.at, bytes, SEALED_HEAD + len + crypto::TAG, last_words);
    c.spoke = g->now;
}

void send_end(Conn& c, uint8_t kind, uint8_t reason, bool last_words = false)
{
    uint8_t bytes[SEALED_HEAD + END_SIZE + crypto::TAG] = {};
    bytes[SEALED_HEAD] = reason;
    if (g->hosting)
        memcpy(bytes + SEALED_HEAD + 1, g->build, ILN_NAME_MAX);
    send_sealed(c, kind, c.channel.number++, bytes, END_SIZE, last_words);
}

void end_conn(Conn& c, uint8_t reason)
{
    c.use = Use::ENDING;
    c.reason = reason;
    c.since = g->now;
    send_end(c, END, reason);
}

Place* place_of(uint32_t peer)
{
    for (Place& p : g->places)
        if (p.used && p.peer == peer)
            return &p;
    return nullptr;
}

Place* place_with(const Conn& c)
{
    for (Place& p : g->places)
        if (p.used && p.conn == &c)
            return &p;
    return nullptr;
}

Conn* asking(uint32_t peer)
{
    for (Conn& c : g->conns)
        if (c.use == Use::ASKING && c.peer == peer)
            return &c;
    return nullptr;
}

void free_place(Place& p)
{
    crypto::wipe(&p, sizeof p);
}

// Whom a refusal or a kick is remembered for. Two games on one PC share the address, so there the port counts too.
Address person(const Conn& c)
{
    return {c.at.host, g->route == ILN_ROUTE_LOCAL ? c.at.port : 0};
}

// Host: takes the peer out of the party. The connection itself is the caller's business.
void out(Conn& c, uint32_t reason)
{
    emit(ILN_EV_PEER_OUT, c.peer, reason, c.name);
    if (reason == ILN_KICKED)
        asker_kicked(g->askers, person(c), g->now);
    else if (c.use == Use::ASKING && reason == ILN_REFUSED)
        asker_refused(g->askers, person(c), g->now);
    else if (c.use == Use::ASKING)
        asker_left(g->askers, person(c), g->now);
    Place* p = place_with(c);
    if (p && reason == ILN_LOST) {
        p->conn = nullptr;
        p->until = g->now + KEEP_PLACE;
        return;
    }
    if (p)
        free_place(*p);
    lane_shut(g->lanes, c.peer);
}

// Friend: the attempt or the visit is over.
void finish(uint32_t reason, const char* host_build = "")
{
    const bool was_in = g->state == ILN_JOINED || (g->returning && reason == ILN_LOST);
    if (was_in ? reason != ILN_LOST : reason == ILN_REFUSED || reason == ILN_NO_ANSWER)
        g_have_token = false;
    const bool error = !was_in && (reason == ILN_LOST || reason > ILN_NO_ANSWER);
    if (g->returning && error)
        emit(ILN_EV_PEER_OUT, ILN_PEER_HOST, ILN_LOST, sentence(ILN_LOST));
    if (!error) {
        emit(ILN_EV_PEER_OUT, ILN_PEER_HOST, reason, sentence(reason));
    } else {
        g_error = reason;
        iln_event* e = emit(ILN_EV_ERROR, ILN_PEER_HOST, reason, sentence(reason));
        if (reason == ILN_VERSION) {
            copy_text(e->host_build, ILN_NAME_MAX, host_build);
            copy_text(e->friend_build, ILN_NAME_MAX, g->build);
        }
    }
    for (Conn& c : g->conns)
        free_conn(c);
    link_close();
    crypto::close();
    crypto::wipe(g->key, sizeof g->key);
    set_state(ILN_IDLE, reason);
}

void greet(Conn& c, const Place& p)
{
    uint8_t bytes[WELCOME_SIZE];
    bytes[0] = WELCOME;
    put(bytes + 1, p.rights);
    memcpy(bytes + 5, p.token, ILN_TOKEN_SIZE);
    memcpy(bytes + 5 + ILN_TOKEN_SIZE, g->name, ILN_NAME_MAX);
    channel_send(c.channel, CONTROL, bytes, sizeof bytes);
}

void let_in(Conn& c, Place& p, bool returned)
{
    asker_let_in(g->askers, person(c));
    p.conn = &c;
    p.until = 0;
    p.user = c.at.host;
    memcpy(p.name, c.name, ILN_NAME_MAX);
    c.peer = p.peer;
    c.use = Use::INSIDE;
    greet(c, p);
    iln_event* e = emit(ILN_EV_PEER_IN, p.peer, ILN_NONE, p.name);
    e->rights = p.rights;
    e->returned = returned;
}

// The same socket greets once more when it did not hear the answer: it keeps its question or its place.
bool again(Conn& c)
{
    for (Conn& old : g->conns) {
        if (&old == &c || !same(old.at, c.at) || (old.use != Use::ASKING && (old.use != Use::INSIDE || old.greeted)))
            continue;
        c.peer = old.peer;
        c.use = Use::ASKING;
        if (Place* p = place_with(old)) {
            p->conn = &c;
            c.use = Use::INSIDE;
            greet(c, *p);
        }
        free_conn(old);
        return true;
    }
    return false;
}

void arrived(Conn& c, const uint8_t* intro)
{
    char build[ILN_NAME_MAX];
    memcpy(c.name, intro, ILN_NAME_MAX);
    memcpy(build, intro + ILN_NAME_MAX, ILN_NAME_MAX);
    clean(c.name);
    clean(build);
    if (strcmp(build, g->build) != 0) {
        iln_event* e = emit(ILN_EV_ERROR, 0, ILN_VERSION, c.name);
        copy_text(e->text + strlen(e->text), ILN_TEXT_MAX - strlen(e->text), " has another version.");
        copy_text(e->host_build, ILN_NAME_MAX, g->build);
        copy_text(e->friend_build, ILN_NAME_MAX, build);
        end_conn(c, ILN_VERSION);
        return;
    }
    if (intro[ILN_NAME_MAX * 2]) {
        for (Place& p : g->places) {
            if (!p.used || !crypto::equal(p.token, intro + ILN_NAME_MAX * 2 + 1, ILN_TOKEN_SIZE))
                continue;
            if (g->route == ILN_ROUTE_STEAM && p.user != c.at.host)
                continue;
            if (Conn* old = p.conn) {
                out(*old, ILN_LOST);
                free_conn(*old);
            }
            let_in(c, p, true);
            return;
        }
    }
    if (again(c))
        return;
    const Askers::Entry* known = asker_find(g->askers, person(c));
    if (known && (known->kicked || g->now < known->until)) {
        end_conn(c, known->kicked ? ILN_KICKED : ILN_REFUSED);
        return;
    }
    for (Conn& other : g->conns) {
        if (other.use != Use::ASKING || !same(person(other), person(c)))
            continue;
        if (g->now - other.heard < TALKING) {
            free_conn(c);
            return;
        }
        out(other, ILN_LOST);
        free_conn(other);
    }
    uint32_t taken = 0;
    for (const Place& p : g->places)
        taken += p.used;
    for (const Conn& other : g->conns)
        taken += other.use == Use::ASKING;
    if (taken >= ILN_FRIENDS || !lane_open(g->lanes, g->next_peer)) {
        end_conn(c, ILN_FULL);
        return;
    }
    c.use = Use::ASKING;
    c.peer = g->next_peer++;
    emit(ILN_EV_ASKS, c.peer, ILN_NONE, c.name);
}

// The host keeps nothing about a greeting: the nonce it hands out can be computed again from the proof.
bool host_nonce(const Address& from, const uint8_t* friend_nonce, int64_t slot, uint8_t out[NONCE])
{
    uint8_t digest[32];
    const crypto::Part parts[] = {{&from.host, sizeof from.host}, {&from.port, sizeof from.port}, {friend_nonce, NONCE}, {&slot, sizeof slot}};
    if (!crypto::hmac(g->secret, parts, 4, digest))
        return false;
    memcpy(out, digest, NONCE);
    return true;
}

void begin(uint8_t* bytes, uint8_t kind)
{
    memcpy(bytes, MAGIC, 4);
    bytes[4] = kind;
}

void say_no(const Address& to, const uint8_t* nonce)
{
    uint8_t deny[DENY_SIZE];
    begin(deny, DENY);
    memcpy(deny + 5, nonce, NONCE);
    link_send(to, deny, sizeof deny);
}

bool on_hello(const uint8_t* bytes, uint32_t len, const Address& from)
{
    if (len != HELLO_SIZE)
        return false;
    const uint8_t* nonce = bytes + 22;
    if (!crypto::equal(bytes + 6, g->tag, 16)) {
        if (bytes[5])
            say_no(from, nonce);
        return true;
    }
    uint8_t reply[CHALLENGE_SIZE];
    begin(reply, CHALLENGE);
    memcpy(reply + 5, nonce, NONCE);
    if (host_nonce(from, nonce, g->now / CHALLENGE_SLOT, reply + 5 + NONCE) &&
        prove("host proof", nonce, reply + 5 + NONCE, reply + 5 + NONCE * 2))
        link_send(from, reply, sizeof reply);
    return true;
}

bool on_proof(const uint8_t* bytes, uint32_t len, const Address& from)
{
    if (len != PROOF_SIZE)
        return false;
    for (Conn& c : g->conns) {
        if (c.use != Use::FREE && same(c.at, from) && !memcmp(c.nonce, bytes + 5, NONCE)) {
            channel_confirm_now(c.channel);
            return true;
        }
    }
    const uint8_t* friend_nonce = bytes + 5;
    const uint8_t* given = friend_nonce + NONCE;
    uint8_t expected[32];
    bool ours = false;
    for (int64_t back = 0; back < 2 && !ours; ++back)
        ours = host_nonce(from, friend_nonce, g->now / CHALLENGE_SLOT - back, expected) && crypto::equal(expected, given, NONCE);
    if (!ours || !prove("friend proof", friend_nonce, given, expected))
        return false;
    if (!crypto::equal(expected, given + NONCE, 32)) {
        if (proof_failed(g->failed, from.host, g->now))
            say_no(from, friend_nonce);
        return false;
    }
    if (proof_used(g->used, friend_nonce))
        return true;
    proof_use(g->used, friend_nonce);
    Conn* c = new_conn();
    if (!c)
        return true;
    free_conn(*c);
    memset(c, 0, offsetof(Conn, channel));
    uint8_t intro[INTRO_SIZE];
    memcpy(intro, bytes + PROOF_HEAD, INTRO_SIZE);
    if (!open_keys(*c, friend_nonce, given) || !crypto::unseal(c->in, 0, bytes, PROOF_HEAD, intro, INTRO_SIZE, bytes + PROOF_HEAD + INTRO_SIZE)) {
        crypto::sealer_close(c->out);
        crypto::sealer_close(c->in);
        return false;
    }
    channel_start(c->channel);
    channel_confirm_now(c->channel);
    c->at = from;
    memcpy(c->nonce, friend_nonce, NONCE);
    c->since = c->heard = c->spoke = g->now;
    c->use = Use::PROVING;
    arrived(*c, intro);
    crypto::wipe(intro, sizeof intro);
    return true;
}

bool on_challenge(const uint8_t* bytes, uint32_t len, const Address& from)
{
    if (len != CHALLENGE_SIZE || memcmp(bytes + 5, g->nonce, NONCE) != 0)
        return false;
    if (g->state != ILN_FINDING)
        return true;
    uint8_t expected[32];
    const uint8_t* given = bytes + 5 + NONCE;
    if (!prove("host proof", g->nonce, given, expected) || !crypto::equal(expected, bytes + 5 + NONCE * 2, 32))
        return false;
    Conn& c = g->conns[0];
    memset(&c, 0, offsetof(Conn, channel));
    channel_start(c.channel);
    c.use = Use::PROVING;
    c.at = from;
    c.since = c.heard = c.spoke = g->now;
    begin(g->proof, PROOF);
    memcpy(g->proof + 5, bytes + 5, NONCE * 2);
    uint8_t* intro = g->proof + PROOF_HEAD;
    memset(intro, 0, INTRO_SIZE);
    memcpy(intro, g->name, ILN_NAME_MAX);
    memcpy(intro + ILN_NAME_MAX, g->build, ILN_NAME_MAX);
    if (g_have_token) {
        intro[ILN_NAME_MAX * 2] = 1;
        memcpy(intro + ILN_NAME_MAX * 2 + 1, g_token, ILN_TOKEN_SIZE);
    }
    if (!open_keys(c, g->nonce, given) || !prove("friend proof", g->nonce, given, g->proof + 5 + NONCE * 2) ||
        !crypto::seal(c.out, 0, g->proof, PROOF_HEAD, intro, INTRO_SIZE, intro + INTRO_SIZE)) {
        crypto::wipe(intro, INTRO_SIZE);
        finish(ILN_CRYPTO);
        return true;
    }
    set_state(ILN_PROVING);
    g->find_next = g->now;
    return true;
}

// The keys come from both nonces, so every attempt needs a new one.
bool start_greeting()
{
    g->find_next = g->now;
    g->find_round = false;
    return crypto::random(g->nonce, NONCE);
}

void greet_again()
{
    free_conn(g->conns[0]);
    if (start_greeting())
        set_state(ILN_FINDING);
    else
        finish(ILN_CRYPTO);
}

void next_host(bool denied)
{
    steam::next_host(denied);
    greet_again();
}

bool on_handshake(const uint8_t* bytes, uint32_t len, const Address& from)
{
    if (g->hosting)
        return bytes[4] == HELLO ? on_hello(bytes, len, from) : bytes[4] == PROOF && on_proof(bytes, len, from);
    if (bytes[4] == CHALLENGE)
        return on_challenge(bytes, len, from);
    if (bytes[4] != DENY || len != DENY_SIZE || memcmp(bytes + 5, g->nonce, NONCE) != 0)
        return false;
    Address target = {};
    for (uint32_t i = 0; g->state == ILN_FINDING && link_target(i, target); ++i) {
        if (!same(target, from))
            continue;
        g->denied = true;
        if (g->route == ILN_ROUTE_STEAM)
            next_host(true);
        break;
    }
    return true;
}

bool on_control(const Node& node)
{
    const uint8_t* bytes = node.event.data;
    if (node.event.len == WELCOME_SIZE && bytes[0] == WELCOME && g->state != ILN_JOINED) {
        Conn& c = g->conns[0];
        char name[ILN_NAME_MAX];
        memcpy(name, bytes + 5 + ILN_TOKEN_SIZE, ILN_NAME_MAX);
        clean(name);
        memcpy(c.name, name, ILN_NAME_MAX);
        g->rights = get<uint32_t>(bytes + 1);
        const bool returned = g_have_token && crypto::equal(g_token, bytes + 5, ILN_TOKEN_SIZE);
        g->returning = false;
        memcpy(g_token, bytes + 5, ILN_TOKEN_SIZE);
        g_have_token = true;
        c.use = Use::INSIDE;
        c.greeted = c.channel.user_open = true;
        set_state(ILN_JOINED);
        iln_event* e = emit(ILN_EV_PEER_IN, ILN_PEER_HOST, ILN_NONE, name, ILN_TOKEN_SIZE);
        e->rights = g->rights;
        e->returned = returned;
        if (e->data)
            memcpy(const_cast<uint8_t*>(e->data), g_token, ILN_TOKEN_SIZE);
        return true;
    }
    if (node.event.len == RIGHTS_SIZE && bytes[0] == RIGHTS && g->state == ILN_JOINED) {
        g->rights = get<uint32_t>(bytes + 1);
        emit(ILN_EV_RIGHTS, ILN_PEER_HOST, ILN_NONE, "")->rights = g->rights;
        return true;
    }
    return false;
}

void bad_peer(Conn& c)
{
    if (g->hosting) {
        out(c, ILN_BAD_DATA);
        end_conn(c, ILN_BAD_DATA);
    } else {
        send_end(c, END, ILN_BAD_DATA, true);
        finish(ILN_BAD_DATA);
    }
}

// Friend: the line is gone, the place is not. Greets again with the token.
void come_back()
{
    free_conn(g->conns[0]);
    g->returning = true;
    g->denied = false;
    g->find_since = g->now;
    if (g->route == ILN_ROUTE_STEAM)
        steam::again();
    if (start_greeting())
        set_state(ILN_FINDING, ILN_LOST);
    else
        finish(ILN_CRYPTO);
}

void on_end(Conn& c, const uint8_t* body, uint32_t len)
{
    if (len != END_SIZE) {
        bad_peer(c);
        return;
    }
    send_end(c, END_SEEN, 0, true);
    if (g->hosting) {
        out(c, body[0] == ILN_LOST ? ILN_LOST : ILN_LEFT);
        free_conn(c);
        return;
    }
    const uint32_t reason = body[0];
    if (reason == ILN_LOST && g->state == ILN_JOINED) {
        come_back();
        return;
    }
    char build[ILN_NAME_MAX];
    memcpy(build, body + 1, ILN_NAME_MAX);
    clean(build);
    const bool known = reason == ILN_LEFT || reason == ILN_KICKED || reason == ILN_REFUSED || reason == ILN_NO_ANSWER || reason == ILN_VERSION ||
                       reason == ILN_FULL || reason == ILN_BAD_DATA || reason == ILN_LOST;
    finish(known ? reason : static_cast<uint32_t>(ILN_LEFT), build);
}

void send_one(Conn& c, bool ping, bool& sent)
{
    uint8_t bytes[PACKET_MAX];
    uint64_t number = 0;
    const uint32_t len = channel_build(c.channel, bytes + SEALED_HEAD, ping, g->now, number);
    sent = len != 0;
    if (len)
        send_sealed(c, FRAMES, number, bytes, len);
}

bool on_sealed(uint8_t* bytes, uint32_t len, const Address& from)
{
    if (len < SEALED_HEAD + crypto::TAG)
        return false;
    const uint32_t session = get<uint32_t>(bytes + 1);
    Conn* c = nullptr;
    for (Conn& other : g->conns)
        if (other.use != Use::FREE && other.session == session && same(other.at, from))
            c = &other;
    if (!c)
        return false;
    const uint64_t number = get<uint64_t>(bytes + 5);
    if (!channel_fresh(c->channel, number))
        return true;
    uint8_t* body = bytes + SEALED_HEAD;
    const uint32_t size = len - SEALED_HEAD - static_cast<uint32_t>(crypto::TAG);
    if (!crypto::unseal(c->in, number, bytes, SEALED_HEAD, body, size, body + size))
        return false;
    c->heard = g->now;
    const Lane& lane = lane_of(g->lanes, g->hosting ? c->peer : ILN_PEER_HOST);
    const bool full = lane.count > EVENTS_HOLD || lane.bytes + c->channel.partial > INBOX_MAX;
    if (full && c->use == Use::INSIDE && bytes[0] == FRAMES && channel_holds_reliable(body, size)) {
        // Not marked as seen: to the sender it looks lost, so it slows down and tries again.
        if (!channel_read_acks(c->channel, body, size, g->now))
            bad_peer(*c);
        return true;
    }
    c->channel.skip_loose = g->now < g->catch_up && lane.loose > EVENTS_HOLD;
    channel_seen(c->channel, number, g->now);
    if (c->use == Use::ENDING) {
        if (bytes[0] != FRAMES)
            free_conn(*c);
        return true;
    }
    if (bytes[0] == END) {
        on_end(*c, body, size);
        return true;
    }
    if (bytes[0] == END_SEEN)
        return true;
    if (!channel_read(c->channel, body, size, c->use == Use::INSIDE, !g->hosting, g->now)) {
        bad_peer(*c);
        return true;
    }
    while (Node* node = c->channel.ready_head) {
        c->channel.ready_head = node->next;
        if (!c->channel.ready_head)
            c->channel.ready_tail = nullptr;
        if (node->event.stream == CONTROL) {
            const bool ok = on_control(*node);
            free(node);
            if (!ok) {
                bad_peer(*c);
                return true;
            }
            continue;
        }
        node->event.peer = g->hosting ? c->peer : ILN_PEER_HOST;
        node->event.state = g->state;
        lane_add(g->lanes, node);
    }
    if (lane.loose > EVENTS_MAX) {
        bad_peer(*c);
        return true;
    }
    if (g->state == ILN_PROVING)
        set_state(ILN_ASKING);
    if (c->channel.unconfirmed >= CONFIRM_EVERY) {
        bool sent;
        send_one(*c, false, sent);
    }
    return true;
}

// By the clock: whoever floods this game takes no more of a frame than this.
void receive()
{
    uint8_t bytes[PACKET_MAX + 1];
    const int64_t start = real_time();
    // One answer at the door takes about two shares of the door.
    const int64_t end = start + g->receive_time - (g->door.waiting ? DOOR_TIME : 0);
    for (uint32_t i = 0; g->state != ILN_IDLE && (!i || real_time() < end); ++i) {
        Address from = {};
        const int32_t len = g->route == ILN_ROUTE_STEAM ? steam::receive(bytes, sizeof bytes, from) : udp::receive(bytes, sizeof bytes, from);
        if (!len)
            break;
        ++g->packets_in;
        if (len >= 5 && static_cast<uint32_t>(len) <= HANDSHAKE_MAX && !memcmp(bytes, MAGIC, 4))
            door_add(g->door, bytes, static_cast<uint32_t>(len), from);
        else if (len < 1 || static_cast<uint32_t>(len) > PACKET_MAX || bytes[0] < FRAMES || bytes[0] > END_SEEN ||
                 !on_sealed(bytes, static_cast<uint32_t>(len), from))
            ++g->packets_bad;
    }
    g->receive_time = RECEIVE_TIME;
    const int64_t opened = real_time();
    Visit visit;
    while (g->state != ILN_IDLE && door_take(g->door, visit)) {
        g->packets_bad += !on_handshake(visit.bytes, visit.len, visit.from);
        if (real_time() - opened >= DOOR_TIME)
            break;
    }
}

void lost(Conn& c)
{
    if (g->hosting) {
        if (c.use != Use::ENDING)
            out(c, ILN_LOST);
        free_conn(c);
    } else if (g->state == ILN_JOINED) {
        come_back();
    } else {
        finish(ILN_LOST);
    }
}

// The peer talks but does not take what it is sent.
void give_up(Conn& c)
{
    if (g->hosting) {
        out(c, ILN_LOST);
        end_conn(c, ILN_LOST);
    } else {
        send_end(c, END, ILN_LOST, true);
        lost(c);
    }
}

void host_timers()
{
    for (Place& p : g->places) {
        if (p.used && !p.conn && g->now > p.until) {
            emit(ILN_EV_PLACE_FREE, p.peer, ILN_LOST, p.name);
            lane_shut(g->lanes, p.peer);
            free_place(p);
        }
    }
    for (Conn& c : g->conns) {
        if (c.use == Use::FREE)
            continue;
        if (c.use == Use::ENDING) {
            if (g->now - c.since > END_TIME)
                free_conn(c);
            else if (g->now - c.spoke > END_AGAIN)
                send_end(c, END, c.reason);
        } else if (g->now - c.heard > SILENCE) {
            lost(c);
        } else if (channel_stuck(c.channel) > STUCK_TIME) {
            give_up(c);
        } else if (c.use == Use::ASKING && g->now - c.since > ANSWER_TIME) {
            out(c, ILN_NO_ANSWER);
            end_conn(c, ILN_NO_ANSWER);
        } else if (c.use == Use::INSIDE && !c.greeted && !c.channel.tx[CONTROL].head) {
            c.greeted = c.channel.user_open = true;
        }
    }
}

void greet_hosts()
{
    if (!g->find_round) {
        if (g->now < g->find_next)
            return;
        g->find_round = true;
        g->find_at = 0;
        g->find_next = g->now + (g->now - g->find_since < 2 * SECOND ? 250 * MS : SECOND);
    }
    uint8_t hello[HELLO_SIZE] = {};
    begin(hello, HELLO);
    hello[5] = g->direct;
    memcpy(hello + 6, g->tag, 16);
    memcpy(hello + 22, g->nonce, NONCE);
    Address target = {};
    for (uint32_t i = 0; i < GREETINGS && g->find_round; ++i) {
        g->find_round = link_target(g->find_at++, target);
        if (g->find_round)
            link_send(target, hello, sizeof hello);
    }
}

void friend_timers()
{
    if (g->state == ILN_FINDING) {
        // A "no" can be forged, so it only names the reason once the time is up.
        const bool denied = g->route == ILN_ROUTE_STEAM ? steam::all_denied() : g->denied;
        const int64_t limit = g->returning ? RETURN_TIME : g->route == ILN_ROUTE_STEAM ? FIND_STEAM : FIND_LAN;
        if (g->now - g->find_since > limit)
            finish(g->returning ? ILN_LOST : denied ? ILN_WRONG_PASSWORD : ILN_NOT_FOUND);
        else if (g->route == ILN_ROUTE_STEAM && steam::too_quiet())
            next_host(false);
        else
            greet_hosts();
        return;
    }
    Conn& c = g->conns[0];
    if (g->state == ILN_PROVING) {
        if (g->now - c.since > PROOF_WAIT) {
            greet_again();
        } else if (g->now >= g->find_next) {
            link_send(c.at, g->proof, PROOF_SIZE);
            g->find_next = g->now + 250 * MS;
        }
    } else if (g->now - c.heard > SILENCE || (g->doubt && g->now > g->doubt && g->now - c.heard > QUIET)) {
        lost(c);
    } else if (channel_stuck(c.channel) > STUCK_TIME) {
        give_up(c);
    }
    if (g->now > g->doubt)
        g->doubt = 0;
}

void steam_news()
{
    steam::poll(g->now);
    uint64_t user = 0;
    while (g->state != ILN_IDLE && steam::failed_user(user)) {
        Address target = {};
        if (!g->hosting && g->state <= ILN_PROVING) {
            if (steam::target(0, target) && target.host == user)
                next_host(false);
            continue;
        }
        for (Conn& c : g->conns)
            if (c.use != Use::FREE && c.at.host == user)
                lost(c);
    }
    if (g->state == ILN_IDLE)
        return;
    if (steam::state() == LinkState::FAILED)
        finish(ILN_STEAM_FAILED);
    else if (g->hosting)
        set_state(steam::state() == LinkState::READY ? ILN_HOSTING : ILN_OPENING);
    drop_strangers(false);
}

void send_all()
{
    const int64_t start = real_time();
    const uint32_t turn = g->turn++;
    for (uint32_t i = 0; i < CONNS; ++i) {
        Conn& c = g->conns[(turn + i) % CONNS];
        if (c.use == Use::FREE || c.use == Use::ENDING || (!g->hosting && g->state == ILN_PROVING))
            continue;
        channel_tick(c.channel, g->now - c.heard < TALKING, g->now);
        bool ping = g->now - c.spoke >= PING_TIME;
        for (uint32_t n = 0;; ++n) {
            if (!channel_loose_waiting(c.channel) && (n >= SEND_PACKETS || (n >= SEND_FIRST && real_time() - start > SEND_TIME)))
                break;
            bool sent;
            send_one(c, ping, sent);
            if (!sent)
                break;
            ping = false;
        }
    }
}

void discard()
{
    if (!g)
        return;
    lanes_free_given(g->lanes);
    lanes_clear(g->lanes);
    crypto::wipe(g, offsetof(Net, conns));
    free(g);
    g = nullptr;
}

iln_reason open_link(bool hosting, uint32_t route, const Address* address)
{
    if (route == ILN_ROUTE_STEAM) {
        char label[steam::LABEL];
        for (uint32_t i = 0; i < 16; ++i) {
            label[i * 2] = "0123456789abcdef"[g->tag[i] >> 4];
            label[i * 2 + 1] = "0123456789abcdef"[g->tag[i] & 15];
        }
        label[32] = 0;
        return hosting ? steam::host(label) : steam::join(label);
    }
    const bool local = route == ILN_ROUTE_LOCAL;
    return hosting ? udp::host(local) : udp::join(local, address);
}

int32_t start(bool hosting, uint32_t route, const char* password, const char* name, const char* build, const Address* address)
{
    if (g && g->state != ILN_IDLE)
        return ILN_E_STATE;
    discard();
    iln_reason reason = ILN_MEMORY;
    g = static_cast<Net*>(calloc(1, sizeof(Net)));
    if (g) {
        g->route = route;
        g->hosting = hosting;
        g->direct = address || route != ILN_ROUTE_LAN;
        g->next_peer = 1;
        copy_text(g->name, ILN_NAME_MAX, name);
        copy_text(g->build, ILN_NAME_MAX, build);
        clean(g->name);
        clean(g->build);
        reason = ILN_CRYPTO;
        if (crypto::open() && crypto::random(g->nonce, NONCE) && crypto::random(g->secret, sizeof g->secret) &&
            crypto::random(&g->door.dice, sizeof g->door.dice) && crypto::stretch(password, SALT_TAG, g->tag, sizeof g->tag) &&
            crypto::stretch(password, SALT_KEY, g->key, sizeof g->key))
            reason = open_link(hosting, route, address);
    }
    if (reason != ILN_NONE) {
        g_error = reason;
        crypto::close();
        discard();
        return ILN_E_START;
    }
    g_error = ILN_NONE;
    g->real = real_time();
    g->skipped = g->real - SECOND;
    g->now = g->find_since = g->find_next = SECOND;
    g->receive_time = RECEIVE_TIME;
    set_state(hosting ? (route == ILN_ROUTE_STEAM ? ILN_OPENING : ILN_HOSTING) : ILN_FINDING);
    return ILN_OK;
}

bool route_ok(uint32_t route)
{
    return route == ILN_ROUTE_LAN || route == ILN_ROUTE_STEAM || route == ILN_ROUTE_LOCAL;
}

int32_t queue(Conn& c, uint32_t stream, const void* bytes, uint32_t len, bool reliable)
{
    if (reliable)
        return channel_send(c.channel, stream, bytes, len) ? ILN_OK : ILN_E_BUSY;
    if (c.channel.user_open)
        channel_send_loose(c.channel, stream, bytes, len);
    return ILN_OK;
}

bool busy(const Conn& c, uint32_t len, uint32_t reliable)
{
    return reliable && c.channel.queued + len + 4 > WAITING_MAX;
}

}  // namespace
}  // namespace iln

using namespace iln;

extern "C" uint32_t iln_abi(void)
{
    return ILN_ABI;
}

extern "C" int32_t iln_host(uint32_t route, const char* password, const char* name, const char* build_id)
{
    if (!route_ok(route) || !text_ok(password) || !text_ok(name) || !text_ok(build_id))
        return ILN_E_ARGUMENT;
    return start(true, route, password, name, build_id, nullptr);
}

extern "C" int32_t iln_connect(uint32_t route, const char* password, const char* name, const char* build_id, const char* address)
{
    if (!route_ok(route) || !text_ok(password) || !text_ok(name) || !text_ok(build_id))
        return ILN_E_ARGUMENT;
    Address at = {};
    if (address && (route != ILN_ROUTE_LAN || strnlen(address, 32) >= 32 || !parse_address(address, at)))
        return ILN_E_ARGUMENT;
    return start(false, route, password, name, build_id, address ? &at : nullptr);
}

extern "C" void iln_close(void)
{
    if (!g)
        return;
    if (g->state != ILN_IDLE) {
        if (g->route == ILN_ROUTE_STEAM)
            drop_strangers(true);
        for (Conn& c : g->conns) {
            if (c.use == Use::FREE)
                continue;
            const uint8_t reason = c.use == Use::ENDING ? c.reason : static_cast<uint8_t>(ILN_LEFT);
            for (int i = g->route == ILN_ROUTE_STEAM ? 2 : 0; i < 3; ++i)
                send_end(c, END, reason, true);
            // The Steam session stays open here: closing it now would throw the goodbye away.
            crypto::sealer_close(c.out);
            crypto::sealer_close(c.in);
            channel_free(c.channel);
            c.use = Use::FREE;
        }
        if (g->state == ILN_JOINED)
            g_have_token = false;
        link_close();
        crypto::close();
    }
    discard();
}

extern "C" int32_t iln_poll(iln_event* events, uint32_t max)
{
    if (!g)
        return 0;
    lanes_free_given(g->lanes);
    if (g->state != ILN_IDLE) {
        const int64_t real = real_time();
        // While this game stood still, nobody else is to blame for the silence.
        const int64_t pause = real - g->real;
        if (pause > STALL)
            g->skipped += pause - 100 * MS;
        g->real = real;
        g->now = real - g->skipped;
        if (pause > STALL) {
            g->receive_time = pause / 1000 < CATCH_UP_MAX ? pause / 1000 : CATCH_UP_MAX;
            g->catch_up = g->now + CATCH_UP_TIME;
            if (pause > LONG_PAUSE)
                g->doubt = g->now + DOUBT;
        }
        if (g->route == ILN_ROUTE_STEAM)
            steam_news();
        receive();
        if (g->state != ILN_IDLE) {
            if (g->hosting)
                host_timers();
            else
                friend_timers();
        }
        if (g->state != ILN_IDLE)
            send_all();
    }
    uint32_t count = 0;
    while (events && count < max) {
        const Node* node = lane_take(g->lanes);
        if (!node)
            break;
        memcpy(&events[count++], &node->event, sizeof node->event);
    }
    return static_cast<int32_t>(count);
}

extern "C" int32_t iln_answer(uint32_t peer, uint32_t accept, uint32_t rights)
{
    if (!g || !g->hosting)
        return ILN_E_STATE;
    Conn* c = asking(peer);
    if (!c)
        return ILN_E_PEER;
    if (accept) {
        for (Place& p : g->places) {
            if (p.used)
                continue;
            if (!crypto::random(p.token, ILN_TOKEN_SIZE))
                break;
            p.used = true;
            p.peer = peer;
            p.rights = rights;
            let_in(*c, p, false);
            return ILN_OK;
        }
    }
    out(*c, ILN_REFUSED);
    end_conn(*c, ILN_REFUSED);
    return accept ? ILN_E_STATE : ILN_OK;
}

extern "C" int32_t iln_rights(uint32_t peer, uint32_t rights)
{
    if (!g || !g->hosting)
        return ILN_E_STATE;
    Place* p = place_of(peer);
    if (!p)
        return ILN_E_PEER;
    p->rights = rights;
    if (p->conn) {
        uint8_t bytes[RIGHTS_SIZE] = {RIGHTS};
        put(bytes + 1, rights);
        channel_send(p->conn->channel, CONTROL, bytes, sizeof bytes);
    }
    return ILN_OK;
}

extern "C" int32_t iln_kick(uint32_t peer)
{
    if (!g || !g->hosting)
        return ILN_E_STATE;
    if (asking(peer))
        return iln_answer(peer, 0, 0);
    Place* p = place_of(peer);
    if (!p)
        return ILN_E_PEER;
    if (Conn* c = p->conn) {
        out(*c, ILN_KICKED);
        end_conn(*c, ILN_KICKED);
    } else {
        emit(ILN_EV_PEER_OUT, peer, ILN_KICKED, p->name);
        if (g->route != ILN_ROUTE_LOCAL)
            asker_kicked(g->askers, {p->user, 0}, g->now);
        lane_shut(g->lanes, peer);
        free_place(*p);
    }
    return ILN_OK;
}

extern "C" int32_t iln_send(uint32_t peer, uint32_t stream, const void* bytes, uint32_t len, uint32_t reliable)
{
    if (stream >= ILN_STREAMS || (len && !bytes) || len > (reliable ? ILN_MESSAGE_MAX : ILN_UNRELIABLE_MAX))
        return ILN_E_ARGUMENT;
    if (!g || g->state == ILN_IDLE)
        return ILN_E_STATE;
    if (!g->hosting) {
        if (g->state != ILN_JOINED)
            return ILN_E_STATE;
        if (peer != ILN_PEER_HOST && peer != ILN_PEER_ALL)
            return ILN_E_PEER;
        return busy(g->conns[0], len, reliable) ? ILN_E_BUSY : queue(g->conns[0], stream, bytes, len, reliable);
    }
    if (peer != ILN_PEER_ALL) {
        Place* p = place_of(peer);
        if (!p || !p->conn)
            return ILN_E_PEER;
        return busy(*p->conn, len, reliable) ? ILN_E_BUSY : queue(*p->conn, stream, bytes, len, reliable);
    }
    for (const Place& p : g->places)
        if (p.used && p.conn && busy(*p.conn, len, reliable))
            give_up(*p.conn);
    int32_t result = ILN_OK;
    for (const Place& p : g->places)
        if (p.used && p.conn && queue(*p.conn, stream, bytes, len, reliable) != ILN_OK)
            result = ILN_E_BUSY;
    return result;
}

extern "C" int32_t iln_status(iln_status_info* info)
{
    if (!info)
        return ILN_E_ARGUMENT;
    memset(info, 0, sizeof *info);
    info->last_error = g_error;
    copy_text(info->last_error_text, ILN_TEXT_MAX, sentence(g_error));
    if (!g)
        return ILN_OK;
    info->state = g->state;
    info->route = g->route;
    info->packets_in = g->packets_in;
    info->packets_bad = g->packets_bad;
    auto line = [](iln_peer_status& s, const Conn* c) {
        s.present = c != nullptr;
        if (!c)
            return;
        s.round_trip_ms = static_cast<uint32_t>(c->channel.round_trip / MS);
        s.loss_permille = c->channel.loss * 1000 >> 16;
        s.queued = c->channel.queued;
        s.silent_ms = static_cast<uint32_t>((g->now - c->heard) / MS);
    };
    if (!g->hosting) {
        if (g->state != ILN_JOINED)
            return ILN_OK;
        iln_peer_status& s = info->peer[info->peers++];
        s.peer = ILN_PEER_HOST;
        s.rights = g->rights;
        copy_text(s.name, ILN_NAME_MAX, g->conns[0].name);
        line(s, &g->conns[0]);
        return ILN_OK;
    }
    for (const Place& p : g->places) {
        if (!p.used)
            continue;
        iln_peer_status& s = info->peer[info->peers++];
        s.peer = p.peer;
        s.rights = p.rights;
        copy_text(s.name, ILN_NAME_MAX, p.name);
        line(s, p.conn);
    }
    return ILN_OK;
}

extern "C" int32_t iln_token(const void* token, uint32_t len)
{
    if (!token || len != ILN_TOKEN_SIZE)
        return ILN_E_ARGUMENT;
    if (g && g->state != ILN_IDLE)
        return ILN_E_STATE;
    memcpy(g_token, token, ILN_TOKEN_SIZE);
    g_have_token = true;
    return ILN_OK;
}

extern "C" int32_t iln_own_name(char* out, uint32_t size)
{
    if (!out || !size)
        return ILN_E_ARGUMENT;
    const char* name = steam::own_name();
    uint32_t n = name ? static_cast<uint32_t>(strnlen(name, size)) : 0;
    if (n == size)
        for (--n; n && (name[n] & 0xC0) == 0x80; --n) {
        }
    if (n)
        memcpy(out, name, n);
    out[n] = 0;
    return static_cast<int32_t>(n);
}
