// Host test of firmware/src/crypto.cpp: the same mbedtls 2.28 API the ESP32 uses (ESP-IDF 4.4),
// cross-checked against OpenSSL (PBKDF2-HMAC-SHA256, AES-256-GCM, truncated tag).
// Needs stub headers for Arduino/ESP-IDF (see test/host/README or the build line in the README).
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/sha.h>
#include <stdio.h>
#include <string.h>
#include <random>
#include <vector>
#include <algorithm>
#include "crypto.h"

void esp_fill_random(void* p, size_t n) { static std::mt19937 g(1234); for (size_t i = 0; i < n; i++) ((uint8_t*)p)[i] = (uint8_t)g(); }

static int fails = 0;
#define CHECK(c, msg) do { if (!(c)) { printf("FAIL: %s\n", msg); fails++; } else printf("ok   : %s\n", msg); } while (0)

static bool opensslSeal(const rcp::Plain& p, const uint8_t key[32], uint8_t* out, size_t* n) {
  uint8_t hdr[rcp::HDR_LEN];
  rcp::packHeader(p.h, hdr);
  uint8_t nonce[12] = {0};
  memcpy(nonce, hdr + 5, 4);
  memcpy(nonce + 4, hdr + 9, 4);
  EVP_CIPHER_CTX* c = EVP_CIPHER_CTX_new();
  int len = 0;
  uint8_t tag[16];
  memcpy(out, hdr, rcp::HDR_LEN);
  bool ok = EVP_EncryptInit_ex(c, EVP_aes_256_gcm(), nullptr, nullptr, nullptr) == 1 &&
            EVP_CIPHER_CTX_ctrl(c, EVP_CTRL_GCM_SET_IVLEN, 12, nullptr) == 1 &&
            EVP_EncryptInit_ex(c, nullptr, nullptr, key, nonce) == 1 &&
            EVP_EncryptUpdate(c, nullptr, &len, hdr, rcp::HDR_LEN) == 1 &&
            EVP_EncryptUpdate(c, out + rcp::HDR_LEN, &len, p.payload, p.plen) == 1 &&
            EVP_EncryptFinal_ex(c, out + rcp::HDR_LEN + len, &len) == 1 &&
            EVP_CIPHER_CTX_ctrl(c, EVP_CTRL_GCM_GET_TAG, 16, tag) == 1;
  EVP_CIPHER_CTX_free(c);
  memcpy(out + rcp::HDR_LEN + p.plen, tag, rcp::TAG_LEN);
  *n = rcp::wireLength(p.plen);
  return ok;
}

int main() {
  // PBKDF2: our own loop on mbedtls HMAC vs OpenSSL
  uint8_t salt[16], key[32], ref[32];
  for (int i = 0; i < 16; i++) salt[i] = (uint8_t)(i * 17 + 3);
  const char* pw = "correct horse battery staple";
  CHECK(cryptoDerive(pw, salt, key), "cryptoDerive runs");
  PKCS5_PBKDF2_HMAC(pw, strlen(pw), salt, 16, CRYPTO_PBKDF2_ITER, EVP_sha256(), 32, ref);
  CHECK(memcmp(key, ref, 32) == 0, "PBKDF2 (50000 iterations) matches OpenSSL");
  const char* pw2 = "пароль-кириллица-ю";
  CHECK(cryptoDerive(pw2, salt, key), "cryptoDerive UTF-8 password");
  PKCS5_PBKDF2_HMAC(pw2, strlen(pw2), salt, 16, CRYPTO_PBKDF2_ITER, EVP_sha256(), 32, ref);
  CHECK(memcmp(key, ref, 32) == 0, "PBKDF2 with UTF-8 password matches OpenSSL");

  // KCV and open key
  uint8_t kcv[4], full[32];
  cryptoKcv(key, kcv);
  unsigned int hl = 32;
  HMAC(EVP_sha256(), key, 32, (const uint8_t*)"rc-kcv", 6, full, &hl);
  CHECK(memcmp(kcv, full, 4) == 0, "KCV = HMAC-SHA256(key, \"rc-kcv\")[0..3]");
  uint8_t ok1[32], ok2[32];
  cryptoOpenKey(0x1a2b3c4d, ok1);
  uint8_t msg[26];
  memcpy(msg, "RadioChat open channel", 22);
  msg[22] = 0x1a; msg[23] = 0x2b; msg[24] = 0x3c; msg[25] = 0x4d;
  SHA256(msg, 26, ok2);
  CHECK(memcmp(ok1, ok2, 32) == 0, "open-channel key = SHA-256(label || id)");

  // seal / open against OpenSSL for every payload length and several counters
  std::mt19937 g(5);
  int good = 0, total = 0;
  for (int len = 1; len <= (int)rcp::MAX_PAYLOAD; len++) {
    rcp::Plain p;
    memset(&p, 0, sizeof(p));
    p.h.type = rcp::T_DATA; p.h.chan = 0x1a2b3c4d; p.h.sender = 0xdeadbeef; p.h.counter = 1000u + len;
    p.h.msgid = (uint16_t)g(); p.h.idx = 0; p.h.cnt = 1;
    p.plen = (uint8_t)len;
    for (int i = 0; i < len; i++) p.payload[i] = (uint8_t)g();
    uint8_t a[64], b[64];
    size_t na = 0, nb = 0;
    bool s1 = cryptoSeal(p, key, a, &na);
    bool s2 = opensslSeal(p, key, b, &nb);
    rcp::Plain q;
    bool o = cryptoOpen(a, na, key, q);
    total++;
    if (s1 && s2 && na == nb && memcmp(a, b, na) == 0 && o && q.plen == p.plen && memcmp(q.payload, p.payload, len) == 0 && q.h.counter == p.h.counter) good++;
  }
  CHECK(good == total, "cryptoSeal == OpenSSL and cryptoOpen round-trips for payload 1..39 bytes");

  // tampering is detected
  rcp::Plain p; memset(&p, 0, sizeof(p));
  p.h.type = rcp::T_DATA; p.h.chan = 1; p.h.sender = 2; p.h.counter = 3; p.h.msgid = 4; p.h.cnt = 1; p.plen = 10;
  memcpy(p.payload, "0123456789", 10);
  uint8_t w[64]; size_t wn = 0;
  cryptoSeal(p, key, w, &wn);
  rcp::Plain q;
  int detected = 0, tests = 0;
  for (size_t i = 0; i < wn; i++) {
    uint8_t t[64]; memcpy(t, w, wn); t[i] ^= 0x01;
    tests++;
    if (!cryptoOpen(t, wn, key, q)) detected++;
  }
  CHECK(detected == tests, "flipping any single bit of a packet (header, ciphertext or tag) is rejected");
  uint8_t other[32]; memcpy(other, key, 32); other[0] ^= 1;
  CHECK(!cryptoOpen(w, wn, other, q), "a different key is rejected");
  CHECK(!cryptoOpen(w, rcp::HDR_LEN + rcp::TAG_LEN, key, q), "empty payload is rejected");
  CHECK(!cryptoOpen(w, 5, key, q), "too-short frame is rejected");

  // hex helpers
  char hx[9]; uint8_t bin[4] = {0xde, 0xad, 0x00, 0xff}, back[4];
  hexEncode(bin, 4, hx);
  CHECK(strcmp(hx, "dead00ff") == 0 && hexDecode(hx, back, 4) && memcmp(back, bin, 4) == 0, "hex encode/decode");
  CHECK(!hexDecode("dead00f", back, 4) && !hexDecode("dead00fg", back, 4), "hexDecode rejects bad input");

  // streaming SHA-256 (files)
  {
    std::mt19937 g(99);
    int okc = 0, cases = 0;
    for (size_t len : {1u, 36u, 37u, 38u, 1000u, 32768u}) {
      std::vector<uint8_t> data(len);
      for (auto& b : data) b = (uint8_t)g();
      uint8_t want[32], got[32];
      SHA256(data.data(), len, want);
      Sha256 sh;
      size_t off = 0;
      while (off < len) { size_t n = std::min<size_t>(1 + g() % 97, len - off); sh.update(data.data() + off, n); off += n; }
      sh.finish(got);
      cases++;
      okc += memcmp(want, got, 32) == 0;
    }
    CHECK(okc == cases, "streaming Sha256 == OpenSSL SHA256 for 1..32768 bytes in odd chunk sizes");
  }

  printf(fails ? "\n%d FAILED\n" : "\nALL PASSED\n", fails);
  return fails ? 1 : 0;
}
