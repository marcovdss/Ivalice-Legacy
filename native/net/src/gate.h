#pragma once
// What the module remembers about senders it does not know yet. Every table has a fixed size.

#include <stdint.h>

#include "link.h"
#include "wire.h"

namespace iln {

constexpr uint32_t DOOR_SLOTS = 128;
constexpr uint32_t USED_PROOFS = 128;
constexpr uint32_t FAILED_HOSTS = 16;
constexpr uint32_t ASKERS = 32;
constexpr uint32_t HANDSHAKE_MAX = PROOF_SIZE;

struct Visit {
    uint32_t len;
    Address from;
    uint8_t bytes[HANDSHAKE_MAX];
};

// Handshake packets that wait for their share of the frame, the newest one of each sender.
struct Door {
    struct Head {
        Address from;
        uint32_t len;      // 0 = free
    };
    Head head[DOOR_SLOTS];
    uint8_t bytes[DOOR_SLOTS][HANDSHAKE_MAX];
    uint32_t waiting;
    uint32_t turn;
    uint32_t dice;
    uint64_t last;         // host that was served last
};

void door_add(Door& door, const uint8_t* bytes, uint32_t len, const Address& from);
// Hosts take turns, so many ports on one of them do not hold up the others.
bool door_take(Door& door, Visit& out);

// Friend nonces of proofs that passed. A repeated proof would repeat the keys.
struct UsedProofs {
    uint8_t nonce[USED_PROOFS][NONCE];
    uint32_t next;
};

bool proof_used(const UsedProofs& used, const uint8_t* nonce);
void proof_use(UsedProofs& used, const uint8_t* nonce);

struct FailedProofs {
    struct Entry {
        uint64_t host;     // 0 = free
        int64_t since;
        uint32_t count;
    };
    Entry entry[FAILED_HOSTS];
};

// Counts one and tells whether the sender still gets an answer: three a minute.
bool proof_failed(FailedProofs& failed, uint64_t host, int64_t now);

// People who asked to join and did not get in.
struct Askers {
    struct Entry {
        Address who;       // host 0 = free
        int64_t until;     // no question before this
        int64_t touched;
        uint8_t refusals;
        uint8_t left;
        bool kicked;
    };
    Entry entry[ASKERS];
};

const Askers::Entry* asker_find(const Askers& askers, const Address& who);
// The next question waits 10 s, then 30 s, then 60 s.
void asker_refused(Askers& askers, const Address& who, int64_t now);
// Took the question back. From the third time on it counts as refused.
void asker_left(Askers& askers, const Address& who, int64_t now);
void asker_kicked(Askers& askers, const Address& who, int64_t now);
void asker_let_in(Askers& askers, const Address& who);

}  // namespace iln
