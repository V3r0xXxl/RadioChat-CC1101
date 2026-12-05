// crypto.h - channel keys and packet encryption (mbedtls, hardware accelerated on the ESP32).
//
//   key      = PBKDF2-HMAC-SHA256(password, per-channel random 16-byte salt, 50000 iterations, 32 bytes)
//   packet   = AES-256-GCM, nonce = sender id | packet counter | 4 zero bytes (never repeats:
//              the counter only grows, see protocol.cpp), the 16 header bytes are the AAD,
//              the 16-byte tag is truncated to 8 bytes (64 bit).
//   kcv      = first 4 bytes of HMAC-SHA256(key, "rc-kcv"): lets a joining user find out at once
//              that the password is wrong. It is public and does not weaken the key beyond what
//              any captured packet already allows (offline guessing).
// Channels without a password use a key derived from the public channel id: such packets are
// still checked for integrity against noise, but anybody can read them.
#pragma once

#include <Arduino.h>
#include <mbedtls/md.h>

#include "proto_core.h"

constexpr size_t   CRYPTO_KEY_LEN = 32;
constexpr size_t   CRYPTO_SALT_LEN = 16;
constexpr size_t   CRYPTO_KCV_LEN = 4;
constexpr uint32_t CRYPTO_PBKDF2_ITER = 50000;
constexpr size_t   CRYPTO_PASS_MIN = 8;
constexpr size_t   CRYPTO_PASS_MAX = 64;

void cryptoRandom(uint8_t* out, size_t n);
void cryptoOpenKey(uint32_t chanId, uint8_t key[CRYPTO_KEY_LEN]);
void cryptoKcv(const uint8_t key[CRYPTO_KEY_LEN], uint8_t kcv[CRYPTO_KCV_LEN]);

// Blocking PBKDF2 (several seconds on an ESP32); yields to other tasks while it runs.
bool cryptoDerive(const char* password, const uint8_t salt[CRYPTO_SALT_LEN], uint8_t key[CRYPTO_KEY_LEN]);

// The same in a separate task; `done` is called from that task. Returns false if one is already running.
typedef void (*CryptoDeriveDone)(void* ctx, bool ok, const uint8_t key[CRYPTO_KEY_LEN]);
bool cryptoDeriveAsync(const char* password, const uint8_t salt[CRYPTO_SALT_LEN], CryptoDeriveDone done, void* ctx);

// Encrypt `p` into out[] (header | ciphertext | 8-byte tag); *outLen <= rcp::MAX_PACKET.
bool cryptoSeal(const rcp::Plain& p, const uint8_t key[CRYPTO_KEY_LEN], uint8_t* out, size_t* outLen);
// Verify and decrypt. False on any malformed packet or failed authentication.
bool cryptoOpen(const uint8_t* in, size_t len, const uint8_t key[CRYPTO_KEY_LEN], rcp::Plain& p);

void hexEncode(const uint8_t* in, size_t n, char* out);       // out needs 2n+1 bytes
bool hexDecode(const char* in, uint8_t* out, size_t n);       // exactly 2n hex chars

// Streaming SHA-256 (file integrity check: the hash travels inside the encrypted offer packet).
class Sha256 {
 public:
  Sha256();
  ~Sha256();
  Sha256(const Sha256&) = delete;
  Sha256& operator=(const Sha256&) = delete;
  void update(const uint8_t* data, size_t n);
  void finish(uint8_t out[32]);       // once; the object cannot be reused afterwards
 private:
  mbedtls_md_context_t ctx_;
  bool ok_;
};
