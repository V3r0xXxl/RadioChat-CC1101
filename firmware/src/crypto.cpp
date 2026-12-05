#include "crypto.h"

#include <esp_system.h>
#include <mbedtls/gcm.h>
#include <mbedtls/md.h>

void cryptoRandom(uint8_t* out, size_t n) {
  esp_fill_random(out, n);               // hardware RNG; truly random while Wi-Fi is running
}

void hexEncode(const uint8_t* in, size_t n, char* out) {
  static const char D[] = "0123456789abcdef";
  for (size_t i = 0; i < n; i++) {
    out[2 * i] = D[in[i] >> 4];
    out[2 * i + 1] = D[in[i] & 15];
  }
  out[2 * n] = 0;
}

static int hexVal(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

bool hexDecode(const char* in, uint8_t* out, size_t n) {
  if (!in || strlen(in) != 2 * n) return false;
  for (size_t i = 0; i < n; i++) {
    int a = hexVal(in[2 * i]), b = hexVal(in[2 * i + 1]);
    if (a < 0 || b < 0) return false;
    out[i] = (uint8_t)((a << 4) | b);
  }
  return true;
}

void cryptoOpenKey(uint32_t chanId, uint8_t key[CRYPTO_KEY_LEN]) {
  uint8_t msg[32];
  static const char LABEL[] = "RadioChat open channel";   // 22 chars
  memcpy(msg, LABEL, 22);
  msg[22] = (uint8_t)(chanId >> 24);
  msg[23] = (uint8_t)(chanId >> 16);
  msg[24] = (uint8_t)(chanId >> 8);
  msg[25] = (uint8_t)chanId;
  mbedtls_md(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), msg, 26, key);
}

void cryptoKcv(const uint8_t key[CRYPTO_KEY_LEN], uint8_t kcv[CRYPTO_KCV_LEN]) {
  uint8_t full[32];
  static const char LABEL[] = "rc-kcv";
  mbedtls_md_hmac(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), key, CRYPTO_KEY_LEN,
                  (const uint8_t*)LABEL, 6, full);
  memcpy(kcv, full, CRYPTO_KCV_LEN);
}

// PBKDF2-HMAC-SHA256, one output block (dkLen = 32 = hLen), RFC 8018 section 5.2.
// Written out here instead of mbedtls_pkcs5_pbkdf2_hmac() so that the CPU can be released
// every few hundred iterations (a multi-second monolithic call would starve the idle task).
bool cryptoDerive(const char* password, const uint8_t salt[CRYPTO_SALT_LEN], uint8_t key[CRYPTO_KEY_LEN]) {
  const mbedtls_md_info_t* info = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
  mbedtls_md_context_t ctx;
  mbedtls_md_init(&ctx);
  bool ok = false;
  if (mbedtls_md_setup(&ctx, info, 1) == 0 &&
      mbedtls_md_hmac_starts(&ctx, (const uint8_t*)password, strlen(password)) == 0) {
    uint8_t u[32], t[32];
    uint8_t block[CRYPTO_SALT_LEN + 4];
    memcpy(block, salt, CRYPTO_SALT_LEN);
    block[CRYPTO_SALT_LEN] = 0;
    block[CRYPTO_SALT_LEN + 1] = 0;
    block[CRYPTO_SALT_LEN + 2] = 0;
    block[CRYPTO_SALT_LEN + 3] = 1;                       // INT(1)
    ok = mbedtls_md_hmac_update(&ctx, block, sizeof(block)) == 0 && mbedtls_md_hmac_finish(&ctx, u) == 0;
    if (ok) {
      memcpy(t, u, 32);
      for (uint32_t i = 1; i < CRYPTO_PBKDF2_ITER && ok; i++) {
        ok = mbedtls_md_hmac_reset(&ctx) == 0 && mbedtls_md_hmac_update(&ctx, u, 32) == 0 &&
             mbedtls_md_hmac_finish(&ctx, u) == 0;
        for (uint8_t k = 0; k < 32; k++) t[k] ^= u[k];
        if ((i & 0xFF) == 0) vTaskDelay(1);               // let the Wi-Fi and idle tasks run
      }
      if (ok) memcpy(key, t, 32);
      memset(t, 0, sizeof(t));
      memset(u, 0, sizeof(u));
    }
  }
  mbedtls_md_free(&ctx);
  return ok;
}

// ---------------------------------------------------------------------------
struct DeriveJob {
  char password[CRYPTO_PASS_MAX + 1];
  uint8_t salt[CRYPTO_SALT_LEN];
  CryptoDeriveDone done;
  void* ctx;
};
static volatile bool s_busy = false;

static void deriveTask(void* arg) {
  DeriveJob* job = (DeriveJob*)arg;
  uint8_t key[CRYPTO_KEY_LEN];
  bool ok = cryptoDerive(job->password, job->salt, key);
  job->done(job->ctx, ok, key);
  memset(key, 0, sizeof(key));
  memset(job->password, 0, sizeof(job->password));
  delete job;
  s_busy = false;
  vTaskDelete(nullptr);
}

bool cryptoDeriveAsync(const char* password, const uint8_t salt[CRYPTO_SALT_LEN], CryptoDeriveDone done, void* ctx) {
  if (s_busy) return false;
  DeriveJob* job = new DeriveJob();
  strlcpy(job->password, password, sizeof(job->password));
  memcpy(job->salt, salt, CRYPTO_SALT_LEN);
  job->done = done;
  job->ctx = ctx;
  s_busy = true;
  if (xTaskCreate(deriveTask, "kdf", 6144, job, 1, nullptr) != pdPASS) {
    memset(job->password, 0, sizeof(job->password));
    delete job;
    s_busy = false;
    return false;
  }
  return true;
}

// ---------------------------------------------------------------------------
static void makeNonce(const uint8_t* hdr, uint8_t nonce[12]) {
  memset(nonce, 0, 12);
  memcpy(nonce, hdr + 5, 4);             // sender id
  memcpy(nonce + 4, hdr + 9, 4);         // counter
}

bool cryptoSeal(const rcp::Plain& p, const uint8_t key[CRYPTO_KEY_LEN], uint8_t* out, size_t* outLen) {
  uint8_t hdr[rcp::HDR_LEN];
  rcp::packHeader(p.h, hdr);
  uint8_t nonce[12];
  makeNonce(hdr, nonce);
  uint8_t tag[16];

  mbedtls_gcm_context gcm;
  mbedtls_gcm_init(&gcm);
  bool ok = mbedtls_gcm_setkey(&gcm, MBEDTLS_CIPHER_ID_AES, key, 256) == 0;
  if (ok) {
    memcpy(out, hdr, rcp::HDR_LEN);
    ok = mbedtls_gcm_crypt_and_tag(&gcm, MBEDTLS_GCM_ENCRYPT, p.plen, nonce, sizeof(nonce), hdr, rcp::HDR_LEN,
                                   p.payload, out + rcp::HDR_LEN, sizeof(tag), tag) == 0;
  }
  mbedtls_gcm_free(&gcm);
  if (!ok) return false;
  memcpy(out + rcp::HDR_LEN + p.plen, tag, rcp::TAG_LEN);
  *outLen = rcp::wireLength(p.plen);
  return true;
}

bool cryptoOpen(const uint8_t* in, size_t len, const uint8_t key[CRYPTO_KEY_LEN], rcp::Plain& p) {
  if (!rcp::parseHeader(in, len, p.h)) return false;
  size_t n = len - rcp::HDR_LEN - rcp::TAG_LEN;
  if (n == 0 || n > rcp::MAX_PAYLOAD) return false;
  uint8_t nonce[12];
  makeNonce(in, nonce);

  mbedtls_gcm_context gcm;
  mbedtls_gcm_init(&gcm);
  bool ok = mbedtls_gcm_setkey(&gcm, MBEDTLS_CIPHER_ID_AES, key, 256) == 0;
  if (ok) {
    // compares the tag in constant time; returns MBEDTLS_ERR_GCM_AUTH_FAILED on a mismatch
    ok = mbedtls_gcm_auth_decrypt(&gcm, n, nonce, sizeof(nonce), in, rcp::HDR_LEN, in + rcp::HDR_LEN + n,
                                  rcp::TAG_LEN, in + rcp::HDR_LEN, p.payload) == 0;
  }
  mbedtls_gcm_free(&gcm);
  if (!ok) return false;
  p.plen = (uint8_t)n;
  return true;
}

Sha256::Sha256() {
  mbedtls_md_init(&ctx_);
  ok_ = mbedtls_md_setup(&ctx_, mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), 0) == 0 && mbedtls_md_starts(&ctx_) == 0;
}

Sha256::~Sha256() { mbedtls_md_free(&ctx_); }

void Sha256::update(const uint8_t* data, size_t n) {
  if (ok_ && n) mbedtls_md_update(&ctx_, data, n);
}

void Sha256::finish(uint8_t out[32]) {
  if (!ok_ || mbedtls_md_finish(&ctx_, out) != 0) memset(out, 0, 32);   // all zero never matches a real hash
}
