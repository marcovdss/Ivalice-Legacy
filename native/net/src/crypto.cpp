#include "crypto.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <bcrypt.h>
#include <string.h>

namespace iln::crypto {
namespace {

constexpr ULONGLONG ROUNDS = 200000;

BCRYPT_ALG_HANDLE g_hmac = nullptr;
BCRYPT_ALG_HANDLE g_aes = nullptr;

BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO mode(uint8_t nonce[12], uint64_t number, const uint8_t* head, size_t head_len, uint8_t* tag)
{
    memset(nonce, 0, 12);
    memcpy(nonce + 4, &number, 8);
    BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
    BCRYPT_INIT_AUTH_MODE_INFO(info);
    info.pbNonce = nonce;
    info.cbNonce = 12;
    info.pbAuthData = const_cast<uint8_t*>(head);
    info.cbAuthData = static_cast<ULONG>(head_len);
    info.pbTag = tag;
    info.cbTag = TAG;
    return info;
}

}  // namespace

bool open()
{
    if (!g_hmac && BCryptOpenAlgorithmProvider(&g_hmac, BCRYPT_SHA256_ALGORITHM, nullptr, BCRYPT_ALG_HANDLE_HMAC_FLAG) != 0)
        g_hmac = nullptr;
    if (!g_aes) {
        if (BCryptOpenAlgorithmProvider(&g_aes, BCRYPT_AES_ALGORITHM, nullptr, 0) != 0)
            g_aes = nullptr;
        else if (BCryptSetProperty(g_aes, BCRYPT_CHAINING_MODE, reinterpret_cast<PUCHAR>(const_cast<wchar_t*>(BCRYPT_CHAIN_MODE_GCM)),
                                   sizeof BCRYPT_CHAIN_MODE_GCM, 0) != 0) {
            BCryptCloseAlgorithmProvider(g_aes, 0);
            g_aes = nullptr;
        }
    }
    return g_hmac && g_aes;
}

void close()
{
    if (g_hmac)
        BCryptCloseAlgorithmProvider(g_hmac, 0);
    if (g_aes)
        BCryptCloseAlgorithmProvider(g_aes, 0);
    g_hmac = g_aes = nullptr;
}

bool random(void* out, size_t len)
{
    return BCryptGenRandom(nullptr, static_cast<PUCHAR>(out), static_cast<ULONG>(len), BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0;
}

bool stretch(const char* password, const char* salt, uint8_t* out, size_t len)
{
    return BCryptDeriveKeyPBKDF2(g_hmac, reinterpret_cast<PUCHAR>(const_cast<char*>(password)), static_cast<ULONG>(strlen(password)),
                                 reinterpret_cast<PUCHAR>(const_cast<char*>(salt)), static_cast<ULONG>(strlen(salt)), ROUNDS, out,
                                 static_cast<ULONG>(len), 0) == 0;
}

bool hmac(const uint8_t key[KEY], const Part* parts, size_t count, uint8_t out[32])
{
    BCRYPT_HASH_HANDLE hash = nullptr;
    if (BCryptCreateHash(g_hmac, &hash, nullptr, 0, const_cast<uint8_t*>(key), KEY, 0) != 0)
        return false;
    bool ok = true;
    for (size_t i = 0; i < count; ++i)
        ok = ok && BCryptHashData(hash, static_cast<PUCHAR>(const_cast<void*>(parts[i].data)), static_cast<ULONG>(parts[i].len), 0) == 0;
    ok = ok && BCryptFinishHash(hash, out, 32, 0) == 0;
    BCryptDestroyHash(hash);
    return ok;
}

bool sealer_open(Sealer& sealer, const uint8_t key[KEY])
{
    sealer_close(sealer);
    BCRYPT_KEY_HANDLE handle = nullptr;
    if (BCryptGenerateSymmetricKey(g_aes, &handle, nullptr, 0, const_cast<uint8_t*>(key), KEY, 0) != 0)
        return false;
    sealer.key = handle;
    return true;
}

void sealer_close(Sealer& sealer)
{
    if (sealer.key)
        BCryptDestroyKey(sealer.key);
    sealer.key = nullptr;
}

bool seal(Sealer& sealer, uint64_t number, const uint8_t* head, size_t head_len, uint8_t* body, size_t len, uint8_t* tag)
{
    uint8_t nonce[12];
    auto info = mode(nonce, number, head, head_len, tag);
    ULONG done = 0;
    return BCryptEncrypt(sealer.key, body, static_cast<ULONG>(len), &info, nullptr, 0, body, static_cast<ULONG>(len), &done, 0) == 0 &&
           done == len;
}

bool unseal(Sealer& sealer, uint64_t number, const uint8_t* head, size_t head_len, uint8_t* body, size_t len, const uint8_t* tag)
{
    uint8_t nonce[12];
    auto info = mode(nonce, number, head, head_len, const_cast<uint8_t*>(tag));
    ULONG done = 0;
    return BCryptDecrypt(sealer.key, body, static_cast<ULONG>(len), &info, nullptr, 0, body, static_cast<ULONG>(len), &done, 0) == 0 &&
           done == len;
}

bool equal(const void* a, const void* b, size_t len)
{
    const volatile uint8_t* x = static_cast<const uint8_t*>(a);
    const volatile uint8_t* y = static_cast<const uint8_t*>(b);
    uint8_t diff = 0;
    for (size_t i = 0; i < len; ++i)
        diff = static_cast<uint8_t>(diff | (x[i] ^ y[i]));
    return diff == 0;
}

void wipe(void* data, size_t len)
{
    volatile uint8_t* p = static_cast<uint8_t*>(data);
    while (len--)
        *p++ = 0;
}

}  // namespace iln::crypto
