#pragma once
// Packet layout. The handshake packets stay the same in every version: they carry the message that names two different builds.

#include <stdint.h>
#include <string.h>

namespace iln {

constexpr uint32_t PACKET_MAX = 1200;
constexpr uint32_t NONCE = 16;
constexpr uint8_t MAGIC[4] = {'I', 'L', 'N', '1'};

// Handshake: magic, kind, body.
enum Handshake : uint8_t {
    HELLO = 1,       // direct u8, tag 16, friend nonce, zero padding up to HELLO_SIZE
    CHALLENGE = 2,   // friend nonce, host nonce, host proof 32
    DENY = 3,        // friend nonce
    PROOF = 4        // friend nonce, host nonce, friend proof 32, sealed introduction, seal 16
};
// Longer than the answer, so a forged sender address gains nothing.
constexpr uint32_t HELLO_SIZE = 96;
constexpr uint32_t CHALLENGE_SIZE = 5 + NONCE * 2 + 32;
constexpr uint32_t DENY_SIZE = 5 + NONCE;
// Introduction: name 64, build 64, has token u8, token 32.
constexpr uint32_t INTRO_SIZE = 64 + 64 + 1 + 32;
constexpr uint32_t PROOF_HEAD = 5 + NONCE * 2 + 32;
constexpr uint32_t PROOF_SIZE = PROOF_HEAD + INTRO_SIZE + 16;

// Sealed: kind, session u32, number u64, sealed body, seal 16.
enum Sealed : uint8_t {
    FRAMES = 0xD1,
    END = 0xD2,      // reason u8, host build 64
    END_SEEN = 0xD3
};
constexpr uint32_t SEALED_HEAD = 13;
constexpr uint32_t BODY_MAX = PACKET_MAX - SEALED_HEAD - 16;
constexpr uint32_t END_SIZE = 1 + 64;

enum Frame : uint8_t {
    ACK = 1,         // newest number u64, its wait here in 0.1 ms u16, 256 bits for the numbers before it
    UNRELIABLE = 2,  // stream u8, order u32, len u16, bytes
    RELIABLE = 3,    // stream u8, segment u32, len u16, bytes
    PING = 4
};
constexpr uint32_t ACK_SIZE = 1 + 8 + 2 + 32;
constexpr uint32_t DATA_HEAD = 8;

// First byte of a message on the control stream, which only the host writes.
enum Control : uint8_t {
    WELCOME = 1,     // rights u32, token 32, host name 64
    RIGHTS = 2       // rights u32
};
constexpr uint32_t WELCOME_SIZE = 1 + 4 + 32 + 64;
constexpr uint32_t RIGHTS_SIZE = 1 + 4;

template <typename T>
inline void put(uint8_t* at, T value)
{
    memcpy(at, &value, sizeof value);
}

template <typename T>
inline T get(const uint8_t* at)
{
    T value;
    memcpy(&value, at, sizeof value);
    return value;
}

}  // namespace iln
