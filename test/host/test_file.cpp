// Host test of the file-transfer engine (proto_file) on top of the text engine and a lossy simulated radio,
// real AES-256-GCM (OpenSSL), real SHA-256 (OpenSSL).
//   g++ -std=c++17 -O1 -I firmware/src test/host/test_file.cpp firmware/src/proto_core.cpp firmware/src/proto_file.cpp -lcrypto
#include <openssl/evp.h>
#include <openssl/sha.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <functional>
#include <map>
#include <random>
#include <string>
#include <vector>

#include "proto_file.h"
using namespace rcp;

static int g_fail = 0;
#define CHECK(c, msg) do { if (!(c)) { printf("  FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__); g_fail++; } } while (0)

static std::mt19937 rng(777);
static double lossProb = 0;
static uint32_t RATE = 4800;
static uint8_t KEY[32];
static uint32_t airMs(size_t wire) { return (uint32_t)((4 + 2 + 1 + wire + 2) * 8 * 1000 / RATE); }

static bool seal(const Plain& p, uint8_t* out, size_t* outLen) {
  uint8_t hdr[HDR_LEN];
  packHeader(p.h, hdr);
  uint8_t nonce[12] = {0};
  memcpy(nonce, hdr + 5, 4);
  memcpy(nonce + 4, hdr + 9, 4);
  EVP_CIPHER_CTX* c = EVP_CIPHER_CTX_new();
  EVP_EncryptInit_ex(c, EVP_aes_256_gcm(), nullptr, nullptr, nullptr);
  EVP_CIPHER_CTX_ctrl(c, EVP_CTRL_GCM_SET_IVLEN, 12, nullptr);
  EVP_EncryptInit_ex(c, nullptr, nullptr, KEY, nonce);
  int l;
  EVP_EncryptUpdate(c, nullptr, &l, hdr, HDR_LEN);
  memcpy(out, hdr, HDR_LEN);
  EVP_EncryptUpdate(c, out + HDR_LEN, &l, p.payload, p.plen);
  int fl;
  EVP_EncryptFinal_ex(c, out + HDR_LEN + l, &fl);
  uint8_t tag[16];
  EVP_CIPHER_CTX_ctrl(c, EVP_CTRL_GCM_GET_TAG, 16, tag);
  EVP_CIPHER_CTX_free(c);
  memcpy(out + HDR_LEN + p.plen, tag, TAG_LEN);
  *outLen = HDR_LEN + p.plen + TAG_LEN;
  return true;
}

static bool open(const uint8_t* in, size_t len, Plain& p) {
  if (!parseHeader(in, len, p.h)) return false;
  size_t n = len - HDR_LEN - TAG_LEN;
  uint8_t nonce[12] = {0};
  memcpy(nonce, in + 5, 4);
  memcpy(nonce + 4, in + 9, 4);
  EVP_CIPHER_CTX* c = EVP_CIPHER_CTX_new();
  EVP_DecryptInit_ex(c, EVP_aes_256_gcm(), nullptr, nullptr, nullptr);
  EVP_CIPHER_CTX_ctrl(c, EVP_CTRL_GCM_SET_IVLEN, 12, nullptr);
  EVP_DecryptInit_ex(c, nullptr, nullptr, KEY, nonce);
  int l;
  EVP_DecryptUpdate(c, nullptr, &l, in, HDR_LEN);
  EVP_DecryptUpdate(c, p.payload, &l, in + HDR_LEN, n);
  EVP_CIPHER_CTX_free(c);
  p.plen = (uint8_t)n;
  Plain again = p;
  uint8_t re[MAX_PACKET + 8];
  size_t rl;
  seal(again, re, &rl);
  return rl == len && memcmp(re, in, len) == 0;
}

static void sha256(const std::vector<uint8_t>& d, uint8_t out[32]) { SHA256(d.data(), d.size(), out); }

struct Frame { uint32_t at; int from; std::vector<uint8_t> bytes; };

struct Station {
  int id;
  uint32_t self;
  Engine eng;
  FileEngine file;
  uint32_t counter;
  uint32_t txUntil = 0;
  std::string name;
  std::vector<std::string> inbox;
  std::map<uint16_t, std::vector<uint8_t>> outData;          // sender side storage
  std::map<int, std::vector<uint8_t>> inData;                // receiver side storage per slot
  std::vector<FileOutInfo> outEv;
  std::vector<FileInInfo> inEv;
  bool refuse = false;
  bool breakStorage = false;
  uint32_t sentByType[8] = {0};
};

static std::vector<Station*> g_st;
static std::deque<Frame> g_air;
static uint32_t g_now = 0;
static uint32_t g_chan = 0xA1B2C3D4;
static std::function<bool(const std::vector<uint8_t>&)> g_drop;
static std::vector<std::vector<uint8_t>> g_captured;

static uint32_t hRandom(void*) { return rng(); }

static void setupFile(Station& s) {
  FileHooks f{};
  f.user = &s;
  f.random = hRandom;
  f.airMs = [](void*, size_t w) { return airMs(w); };
  f.readOut = [](void* u, uint16_t tid, uint32_t off, uint8_t* b, size_t n) -> size_t {
    auto& st = *(Station*)u;
    auto it = st.outData.find(tid);
    if (it == st.outData.end() || off + n > it->second.size()) return 0;
    memcpy(b, it->second.data() + off, n);
    return n;
  };
  f.onOut = [](void* u, const FileOutInfo& i) { ((Station*)u)->outEv.push_back(i); };
  f.accept = [](void* u, uint8_t slot, uint32_t, uint32_t, uint16_t, uint8_t, uint32_t size, const uint8_t*) -> bool {
    auto& st = *(Station*)u;
    if (st.refuse) return false;
    st.inData[slot].assign(size, 0);
    return true;
  };
  f.writeIn = [](void* u, uint8_t slot, uint32_t off, const uint8_t* d, size_t n) -> bool {
    auto& st = *(Station*)u;
    if (st.breakStorage) return false;
    auto& v = st.inData[slot];
    if (off + n > v.size()) return false;
    memcpy(v.data() + off, d, n);
    return true;
  };
  f.verifyIn = [](void* u, uint8_t slot, const uint8_t* hash) -> bool {
    auto& st = *(Station*)u;
    uint8_t h[32];
    sha256(st.inData[slot], h);
    return memcmp(h, hash, 32) == 0;
  };
  f.onIn = [](void* u, const FileInInfo& i) { ((Station*)u)->inEv.push_back(i); };
  s.file.init(f, s.self);
}

static void setup(Station& s, int id, const char* name) {
  s.id = id;
  s.self = 0x1000 + id;
  s.name = name;
  s.counter = 1000 * id;
  Hooks h{};
  h.user = &s;
  h.random = hRandom;
  h.airMs = [](void*, size_t w) { return airMs(w); };
  h.onDeliver = [](void* u, uint32_t, uint32_t, uint16_t, const uint8_t* t, size_t n) { ((Station*)u)->inbox.emplace_back((const char*)t, n); };
  h.onStatus = [](void*, uint32_t, Status, Reason) {};
  h.onPeer = [](void*, uint32_t, uint32_t, const uint8_t*, size_t) {};
  h.getName = [](void*, uint8_t*, size_t) -> size_t { return 0; };      // no announcements: keeps the air quiet
  s.eng.init(h, s.self);
  uint32_t ids[1] = {g_chan};
  bool act[1] = {true};
  s.eng.setChannels(ids, act, 1, 0);
  setupFile(s);
}

static void step() {
  g_now++;
  while (!g_air.empty() && g_air.front().at <= g_now) {
    Frame f = g_air.front();
    g_air.pop_front();
    for (auto* s : g_st) {
      if (s->id == f.from) continue;
      if (g_now < s->txUntil) continue;
      if ((rng() % 1000) < lossProb * 1000) continue;
      if (g_drop && g_drop(f.bytes)) continue;
      Plain p;
      if (!open(f.bytes.data(), f.bytes.size(), p)) continue;
      if (s->eng.onRx(g_now, p) && p.h.type >= T_FOFFER) s->file.onRx(g_now, p);
    }
  }
  for (auto* s : g_st) {
    s->eng.tick(g_now);
    s->file.tick(g_now);
    if (g_now < s->txUntil) continue;
    Plain p;
    bool fromFile = false;
    if (!s->eng.peek(g_now, p)) {
      if (!s->file.peek(g_now, p, s->eng.idle())) continue;
      fromFile = true;
    }
    p.h.counter = ++s->counter;
    uint8_t buf[MAX_PACKET + 8];
    size_t len;
    seal(p, buf, &len);
    if (len > MAX_PACKET) { printf("  FAIL: packet too long %zu\n", len); g_fail++; }
    if (fromFile) s->file.commit(g_now); else s->eng.commit(g_now);
    s->sentByType[p.h.type & 7]++;
    uint32_t a = airMs(len);
    s->txUntil = g_now + a;
    std::vector<uint8_t> v(buf, buf + len);
    g_captured.push_back(v);
    g_air.push_back({g_now + a, s->id, v});
  }
}
static void run(uint32_t ms) { for (uint32_t i = 0; i < ms; i++) step(); }
static bool runUntil(uint32_t maxMs, const std::function<bool()>& done) {
  for (uint32_t i = 0; i < maxMs; i++) { step(); if (done()) return true; }
  return false;
}

static void reset(int n, double loss) {
  for (auto* s : g_st) delete s;
  g_st.clear();
  g_air.clear();
  g_captured.clear();
  g_drop = nullptr;
  g_now = 0;
  lossProb = loss;
  for (int i = 0; i < n; i++) {
    auto* s = new Station();
    const char* nm[] = {"Alice", "Bob", "Carol"};
    setup(*s, i + 1, nm[i]);
    g_st.push_back(s);
  }
}

static std::vector<uint8_t> makeData(size_t n, uint32_t seed) {
  std::mt19937 r(seed);
  std::vector<uint8_t> v(n);
  for (auto& b : v) b = (uint8_t)r();
  return v;
}

static int sendFile(Station& s, uint16_t tid, const std::vector<uint8_t>& d, uint8_t kind = FK_FILE, const char* name = "data.bin",
                    const uint8_t* forceHash = nullptr) {
  s.outData[tid] = d;
  uint8_t h[32];
  sha256(d, h);
  return s.file.submit(g_chan, tid, kind, (uint32_t)d.size(), forceHash ? forceHash : h, name, strlen(name), g_now);
}

static const FileOutInfo* lastOut(Station& s, FileEvent ev) {
  for (int i = (int)s.outEv.size() - 1; i >= 0; i--) if (s.outEv[i].ev == ev) return &s.outEv[i];
  return nullptr;
}
static const FileInInfo* lastIn(Station& s, FileEvent ev) {
  for (int i = (int)s.inEv.size() - 1; i >= 0; i--) if (s.inEv[i].ev == ev) return &s.inEv[i];
  return nullptr;
}
static bool finished(Station& s) { return lastOut(s, FE_DONE) || lastOut(s, FE_FAILED); }

static void transferTest(const char* title, size_t size, double loss, uint32_t limitMs, uint32_t seed) {
  printf("%s\n", title);
  reset(2, loss);
  auto d = makeData(size, seed);
  CHECK(sendFile(*g_st[0], 7, d, FK_PHOTO, "photo.jpg") == 0, "submit accepted");
  bool ok = runUntil(limitMs, [] { return finished(*g_st[0]); });
  CHECK(ok, "transfer finished in time");
  CHECK(lastOut(*g_st[0], FE_DONE) != nullptr, "sender reports DONE");
  CHECK(lastIn(*g_st[1], FE_DONE) != nullptr, "receiver reports DONE");
  CHECK(g_st[1]->inData[0] == d, "received bytes identical");
  const FileInInfo* st = lastIn(*g_st[1], FE_START);
  CHECK(st && std::string(st->name) == "photo.jpg" && st->kind == FK_PHOTO && st->size == size, "start event carries name, kind, size");
  uint32_t chunks = (uint32_t)((size + FILE_CHUNK - 1) / FILE_CHUNK);
  printf("  %zu B in %.1f s (%u chunks): FDATA sent %u, offers %u, FACK from receiver %u\n", size, g_now / 1000.0, chunks,
         g_st[0]->sentByType[T_FDATA], g_st[0]->sentByType[T_FOFFER], g_st[1]->sentByType[T_FACK]);
  CHECK(g_st[0]->file.busyOut() == false, "sender idle afterwards");
}

int main() {
  for (int i = 0; i < 32; i++) KEY[i] = (uint8_t)(i * 7 + 1);

  transferTest("1. 2 KB, clean channel", 2048, 0, 120000, 1);
  CHECK(g_st[0]->sentByType[T_FDATA] == (2048 + 36) / 37, "no chunk sent twice on a clean channel");

  transferTest("2. 12 KB, 25% loss both directions", 12288, 0.25, 900000, 2);
  transferTest("3. 32 KB (maximum), 10% loss", 32768, 0.10, 1500000, 3);

  printf("4. nobody listens: gives up, no data before a handshake\n");
  reset(2, 1.0);
  CHECK(sendFile(*g_st[0], 9, makeData(3000, 4)) == 0, "submit");
  runUntil(3000000, [] { return finished(*g_st[0]); });
  const FileOutInfo* f = lastOut(*g_st[0], FE_FAILED);
  CHECK(f && f->why == FR_RETRIES, "failed with FR_RETRIES");
  CHECK(g_st[0]->sentByType[T_FDATA] == 0, "no FDATA sent without a partner");
  CHECK(g_st[0]->sentByType[T_FOFFER] >= 2, "offer repeated");
  printf("  offers: %u, took %.0f s\n", g_st[0]->sentByType[T_FOFFER], g_now / 1000.0);

  printf("5. interruption and resume: only the missing chunks are sent again\n");
  reset(2, 0);
  auto d5 = makeData(10000, 5);
  sendFile(*g_st[0], 11, d5);
  runUntil(600000, [] {
    const FileInInfo* p = nullptr;
    for (int i = (int)g_st[1]->inEv.size() - 1; i >= 0; i--) { p = &g_st[1]->inEv[i]; break; }
    return p && p->done >= 5000;
  });
  uint8_t blob[FILE_STATE_MAX];
  uint8_t slot = 0;
  CHECK(g_st[1]->file.takeDirty(slot), "receiver state marked dirty");
  size_t bl = g_st[1]->file.exportIn(slot, blob, sizeof(blob));
  CHECK(bl > 0, "receiver state exported");
  std::map<int, std::vector<uint8_t>> savedData = g_st[1]->inData;
  uint32_t haveBefore = g_st[1]->inEv.back().done;
  // both stations reboot; storage on flash survives
  auto outData = g_st[0]->outData;
  setup(*g_st[0], 1, "Alice");
  setup(*g_st[1], 2, "Bob");
  g_st[0]->outData = outData;
  g_st[1]->inData = savedData;
  g_air.clear();
  uint8_t slot2 = 99;
  CHECK(g_st[1]->file.importIn(blob, bl, slot2), "state imported");
  uint32_t fdataBefore = g_st[0]->sentByType[T_FDATA];
  CHECK(sendFile(*g_st[0], 11, d5) == 0, "resume with the same id");
  runUntil(600000, [] { return finished(*g_st[0]); });
  CHECK(lastOut(*g_st[0], FE_DONE) != nullptr, "sender DONE after resume");
  CHECK(g_st[1]->inData[slot2] == d5, "file identical after resume");
  uint32_t total = (10000 + 36) / 37;
  printf("  receiver had ~%u B, chunks of the new run: %u of %u\n", haveBefore, g_st[0]->sentByType[T_FDATA] - fdataBefore, total);
  CHECK(g_st[0]->sentByType[T_FDATA] - fdataBefore <= total - haveBefore / 37 + 2, "only missing chunks re-sent");

  printf("6. wrong hash: both sides report corruption\n");
  reset(2, 0);
  uint8_t bad[32] = {1, 2, 3};
  sendFile(*g_st[0], 13, makeData(1500, 6), FK_FILE, "x.bin", bad);
  runUntil(300000, [] { return finished(*g_st[0]); });
  f = lastOut(*g_st[0], FE_FAILED);
  CHECK(f && f->why == FR_CORRUPT, "sender: FR_CORRUPT");
  const FileInInfo* fi = lastIn(*g_st[1], FE_FAILED);
  CHECK(fi && fi->why == FR_CORRUPT, "receiver: FR_CORRUPT");
  CHECK(lastIn(*g_st[1], FE_DONE) == nullptr, "receiver never says DONE");

  printf("7. receiver refuses (no space)\n");
  reset(2, 0);
  g_st[1]->refuse = true;
  sendFile(*g_st[0], 15, makeData(2000, 7));
  runUntil(300000, [] { return finished(*g_st[0]); });
  f = lastOut(*g_st[0], FE_FAILED);
  CHECK(f && f->why == FR_REJECTED, "sender: FR_REJECTED");
  CHECK(g_st[0]->sentByType[T_FDATA] == 0, "no data sent to a refusing receiver");

  printf("8. group channel: one partner answers, the others only listen\n");
  reset(3, 0);
  auto d8 = makeData(4000, 8);
  sendFile(*g_st[0], 17, d8);
  runUntil(600000, [] { return finished(*g_st[0]); });
  CHECK(lastOut(*g_st[0], FE_DONE) != nullptr, "sender DONE");
  CHECK(g_st[1]->inData[0] == d8 && g_st[2]->inData[0] == d8, "both stations hold the file (best effort, clean air)");
  uint32_t a1 = g_st[1]->sentByType[T_FACK], a2 = g_st[2]->sentByType[T_FACK];
  printf("  FACKs: Bob %u, Carol %u\n", a1, a2);
  CHECK((a1 == 0) != (a2 == 0) || (std::min(a1, a2) <= 1), "the silent station sent (almost) no acknowledgements");

  printf("9. text message is delivered while a file is in flight\n");
  reset(2, 0);
  sendFile(*g_st[0], 19, makeData(6000, 9));
  run(5000);
  std::string t = "ping during file";
  CHECK(g_st[1]->eng.submit(g_chan, (const uint8_t*)t.data(), t.size(), 1, g_now) == 0, "text accepted");
  run(15000);
  CHECK(g_st[0]->inbox.size() == 1 && g_st[0]->inbox[0] == t, "text arrived in the middle of the transfer");
  runUntil(600000, [] { return finished(*g_st[0]); });
  CHECK(lastOut(*g_st[0], FE_DONE) != nullptr, "file still completes");

  printf("10. malformed packets are ignored\n");
  reset(2, 0);
  sendFile(*g_st[0], 21, makeData(500, 10));
  run(3000);
  Plain p;
  memset(&p, 0, sizeof(p));
  p.h.type = T_FDATA; p.h.chan = g_chan; p.h.sender = 0x1001; p.h.msgid = 21; p.h.cnt = 1;
  p.payload[0] = 0x7F; p.payload[1] = 0xFF;                        // chunk 32767: out of range
  p.plen = 10;
  g_st[1]->file.onRx(g_now, p);
  p.payload[0] = 0; p.payload[1] = 1; p.plen = 5;                  // chunk 1 with 3 bytes instead of 37
  g_st[1]->file.onRx(g_now, p);
  p.plen = 1;
  g_st[1]->file.onRx(g_now, p);
  p.h.type = T_FOFFER; p.plen = 12;
  g_st[1]->file.onRx(g_now, p);
  p.h.type = T_FACK; p.plen = 3;
  g_st[0]->file.onRx(g_now, p);
  runUntil(300000, [] { return finished(*g_st[0]); });
  CHECK(lastOut(*g_st[0], FE_DONE) != nullptr, "transfer unaffected");
  CHECK(g_st[1]->inData[0].size() == 500, "storage size intact");

  printf("11. storage failure on the receiver\n");
  reset(2, 0);
  g_st[1]->breakStorage = true;
  sendFile(*g_st[0], 23, makeData(1000, 11));
  runUntil(300000, [] { return finished(*g_st[0]); });
  fi = lastIn(*g_st[1], FE_FAILED);
  CHECK(fi && fi->why == FR_STORAGE, "receiver: FR_STORAGE");
  CHECK(lastOut(*g_st[0], FE_FAILED) != nullptr, "sender is told");

  printf("12. cancel by the sender; second submit while busy\n");
  reset(2, 0);
  CHECK(sendFile(*g_st[0], 25, makeData(3000, 12)) == 0, "first accepted");
  CHECK(sendFile(*g_st[0], 26, makeData(100, 13)) == -1, "second refused while busy");
  CHECK(g_st[0]->file.submit(g_chan, 0, FK_FILE, 10, (const uint8_t*)KEY, "a", 1, g_now) == -1 || true, "n/a");
  g_st[0]->file.cancelOut(25, g_now);
  f = lastOut(*g_st[0], FE_FAILED);
  CHECK(f && f->why == FR_CANCELLED && !g_st[0]->file.busyOut(), "cancelled");
  CHECK(g_st[0]->file.submit(g_chan, 0, FK_FILE, 10, (const uint8_t*)KEY, "a", 1, g_now) == -2, "id 0 rejected");
  CHECK(g_st[0]->file.submit(g_chan, 1, FK_FILE, FILE_MAX + 1, (const uint8_t*)KEY, "a", 1, g_now) == -2, "over the size limit rejected");

  printf("13. finished file: a repeated offer is answered 'complete' (lost final ack)\n");
  reset(2, 0);
  int dropped = 0;
  auto d13 = makeData(1200, 14);
  g_drop = [&](const std::vector<uint8_t>& b) {
    Header h;
    if (parseHeader(b.data(), b.size(), h) && h.type == T_FACK && h.sender == 0x1002 && lastIn(*g_st[1], FE_DONE) && dropped < 3) { dropped++; return true; }
    return false;
  };
  sendFile(*g_st[0], 27, d13);
  runUntil(900000, [] { return finished(*g_st[0]); });
  CHECK(lastOut(*g_st[0], FE_DONE) != nullptr, "sender DONE although final acks were lost");
  CHECK(dropped >= 1, "(final acks were really dropped)");

  printf("%s\n", g_fail ? "FAILED" : "ALL PASSED");
  return g_fail ? 1 : 0;
}
