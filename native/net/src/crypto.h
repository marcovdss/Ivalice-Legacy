#pragma once

#include <stddef.h>
#include <stdint.h>

namespace iln::crypto {

constexpr size_t KEY = 32;
constexpr size_t TAG = 16;

struct Part {
    const void* data;
    size_t len;
};

// One direction of a connection: an AES-256-GCM key that numbers its packets.
struct Sealer {
    void* key;
};

bool open();
void close();
bool random(void* out, size_t len);
bool stretch(const char* password, const char* salt, uint8_t* out, size_t len);
bool hmac(const uint8_t key[KEY], const Part* parts, size_t count, uint8_t out[32]);
bool sealer_open(Sealer& sealer, const uint8_t key[KEY]);
void sealer_close(Sealer& sealer);
// In place. A number must never be used twice with one key for different bytes.
bool seal(Sealer& sealer, uint64_t number, const uint8_t* head, size_t head_len, uint8_t* body, size_t len, uint8_t* tag);
bool unseal(Sealer& sealer, uint64_t number, const uint8_t* head, size_t head_len, uint8_t* body, size_t len, const uint8_t* tag);
bool equal(const void* a, const void* b, size_t len);
void wipe(void* data, size_t len);

}  // namespace iln::crypto
