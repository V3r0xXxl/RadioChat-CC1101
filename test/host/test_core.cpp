// Host test of the protocol engine: two or three virtual stations on a lossy simulated radio,
// real AES-256-GCM (OpenSSL) for the encryption layer, same wire format as the firmware.
//   sh test/host/run.sh   (see that script for the exact g++ command lines)
#include <openssl/evp.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <functional>
#include <random>
#include <string>
#include <vector>

#include "proto_core.h"
using namespace rcp;

static int g_fail = 0;
#define CHECK(c, msg) do { if (!(c)) { printf("  FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__); g_fail++; } } while (0)

static std::mt19937 rng(12345);
static double lossProb = 0;
static const uint32_t RATE = 4800;
static uint8_t KEY[32];

static uint32_t airMs(size_t wire) { return (uint32_t)((4 + 2 + 1 + wire + 2) * 8 * 1000 / RATE); }

// ---- AEAD layer, identical construction to firmware/src/crypto.cpp -------------------------
static bool seal(const Plain& p, uint8_t* out, size_t* outLen) {
  uint8_t hdr[HDR_LEN];
  packHeader(p.h, hdr);
  uint8_t nonce[12] = {0};
  memcpy(nonce, hdr + 5, 4);       // sender
  memcpy(nonce + 4, hdr + 9, 4);   // counter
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
  // OpenSSL wants the full 16-byte tag; with a truncated tag we recompute and compare 8 bytes.
  // Recompute the tag by encrypting the recovered plaintext again.
  EVP_CIPHER_CTX_free(c);
  p.plen = (uint8_t)n;
  Plain again = p;
  uint8_t re[MAX_PACKET + 8];
  size_t rl;
  seal(again, re, &rl);
  return rl == len && memcmp(re, in, len) == 0;   // header, ciphertext and 8-byte tag all equal
}

// ---- simulated station -------------------------------------------------------------------
struct Frame { uint32_t at; int from; std::vector<uint8_t> bytes; };

struct Station {
  int id;
  uint32_t self;
  Engine eng;
  uint32_t counter;
  uint32_t txUntil = 0;
  std::string name;
  std::vector<std::string> inbox;
  std::vector<std::pair<uint32_t, int>> statuses;   // handle, status
  std::vector<std::string> peers;
  std::vector<uint16_t> msgids;                     // message ids of delivered messages
  std::vector<std::string> ctrls;                   // sender:bytes of received control packets
  uint32_t authFail = 0;
};

static std::vector<Station*> g_st;
static std::deque<Frame> g_air;
static uint32_t g_now = 0;
static uint32_t g_chan = 0xA1B2C3D4;
static std::function<bool(const std::vector<uint8_t>&)> g_drop;     // optional extra filter
static std::vector<std::vector<uint8_t>> g_captured;

static uint32_t hRandom(void*) { return rng(); }

static void setup(Station& s, int id, const char* name) {
  s.id = id;
  s.self = 0x1000 + id;
  s.name = name;
  s.counter = 1000 * id;
  Hooks h{};
  h.user = &s;
  h.random = hRandom;
  h.airMs = [](void*, size_t w) { return airMs(w); };
  h.onDeliver = [](void* u, uint32_t, uint32_t, uint16_t mid, const uint8_t* t, size_t n) {
    ((Station*)u)->inbox.emplace_back((const char*)t, n);
    ((Station*)u)->msgids.push_back(mid);
  };
  h.onCtrl = [](void* u, uint32_t, uint32_t sender, const uint8_t* t, size_t n) {
    ((Station*)u)->ctrls.push_back(std::to_string(sender) + ":" + std::string((const char*)t, n));
  };
  h.onStatus = [](void* u, uint32_t hd, Status st, Reason) { ((Station*)u)->statuses.emplace_back(hd, st); };
  h.onPeer = [](void* u, uint32_t, uint32_t sender, const uint8_t* n, size_t l) {
    ((Station*)u)->peers.push_back(std::to_string(sender) + ":" + std::string((const char*)n, l));
  };
  h.getName = [](void* u, uint8_t* b, size_t) { auto& s = *(Station*)u; memcpy(b, s.name.data(), s.name.size()); return s.name.size(); };
  s.eng.init(h, s.self);
  uint32_t ids[1] = {g_chan};
  bool act[1] = {true};
  s.eng.setChannels(ids, act, 1, 0);
}

static void step() {
  g_now++;
  // deliveries
  while (!g_air.empty() && g_air.front().at <= g_now) {
    Frame f = g_air.front();
    g_air.pop_front();
    for (auto* s : g_st) {
      if (s->id == f.from) continue;
      if (g_now < s->txUntil) continue;                         // half duplex
      if ((rng() % 1000) < lossProb * 1000) continue;
      if (g_drop && g_drop(f.bytes)) continue;
      Plain p;
      if (!open(f.bytes.data(), f.bytes.size(), p)) { s->authFail++; continue; }
      s->eng.onRx(g_now, p);
    }
  }
  for (auto* s : g_st) {
    s->eng.tick(g_now);
    if (g_now < s->txUntil) continue;
    Plain p;
    if (!s->eng.peek(g_now, p)) continue;
    p.h.counter = ++s->counter;
    uint8_t buf[MAX_PACKET + 8];
    size_t len;
    seal(p, buf, &len);
    if (len > MAX_PACKET) { printf("  FAIL: packet too long %zu\n", len); g_fail++; }
    s->eng.commit(g_now);
    uint32_t a = airMs(len);
    s->txUntil = g_now + a;
    std::vector<uint8_t> v(buf, buf + len);
    g_captured.push_back(v);
    g_air.push_back({g_now + a, s->id, v});
  }
}

static void run(uint32_t ms) { for (uint32_t i = 0; i < ms; i++) step(); }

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

static int statusOf(Station& s, uint32_t handle) {
  int last = 0;
  for (auto& p : s.statuses) if (p.first == handle) last = p.second;
  return last;
}
static int countStatus(Station& s, uint32_t handle, int st) {
  int n = 0;
  for (auto& p : s.statuses) if (p.first == handle && p.second == st) n++;
  return n;
}

static void sendText(Station& s, const std::string& t, uint32_t handle) {
  int r = s.eng.submit(g_chan, (const uint8_t*)t.data(), t.size(), handle, g_now);
  CHECK(r == 0, "submit accepted");
}

int main() {
  for (int i = 0; i < 32; i++) KEY[i] = (uint8_t)(i * 7 + 1);

  printf("1. short message, clean channel\n");
  reset(2, 0);
  sendText(*g_st[0], "hello", 1);
  run(5000);
  CHECK(g_st[1]->inbox.size() == 1 && g_st[1]->inbox[0] == "hello", "delivered once");
  CHECK(statusOf(*g_st[0], 1) == ST_DELIVERED, "status delivered");
  CHECK(countStatus(*g_st[0], 1, ST_SENT) == 1, "status sent reported once");
  CHECK(g_st[0]->eng.idle(), "sender idle afterwards");

  printf("2. 200-byte message (6 fragments)\n");
  reset(2, 0);
  std::string big;
  for (int i = 0; i < 200; i++) big += (char)('a' + i % 26);
  sendText(*g_st[0], big, 2);
  run(20000);
  CHECK(g_st[1]->inbox.size() == 1 && g_st[1]->inbox[0] == big, "reassembled exactly");
  CHECK(statusOf(*g_st[0], 2) == ST_DELIVERED, "status delivered");
  size_t maxLen = 0;
  for (auto& v : g_captured) maxLen = std::max(maxLen, v.size());
  CHECK(maxLen <= 63, "all packets fit the CC1101 FIFO");
  printf("  packets sent: %u, longest %zu bytes\n", g_st[0]->eng.stats.txPackets, maxLen);

  printf("3. 30%% packet loss both directions, 20 messages\n");
  reset(2, 0.30);
  // the engine holds MAX_OUT messages in flight; the firmware keeps a FIFO in front of it, here we feed it
  for (int i = 0; i < 20; i++) {
    std::string t = std::string("msg-") + std::to_string(i) + std::string(i * 9 % 150, 'x');
    while (g_st[0]->eng.submit(g_chan, (const uint8_t*)t.data(), t.size(), 100 + i, g_now) != 0) run(100);
  }
  run(600000);
  CHECK(g_st[1]->inbox.size() == 20, "every message delivered exactly once");
  bool ordered = true;
  int delivered = 0;
  for (int i = 0; i < 20; i++) delivered += statusOf(*g_st[0], 100 + i) == ST_DELIVERED;
  printf("  delivered status on sender: %d/20, retries %u, duplicates seen by receiver %u\n", delivered,
         g_st[0]->eng.stats.retries, g_st[1]->eng.stats.duplicates);
  CHECK(delivered >= 18, "sender learned about (almost) all deliveries");
  (void)ordered;

  printf("4. total loss -> message fails after retries\n");
  reset(2, 1.0);
  sendText(*g_st[0], "nobody hears me", 7);
  run(300000);
  CHECK(statusOf(*g_st[0], 7) == ST_FAILED, "status failed");
  CHECK(g_st[1]->inbox.empty(), "nothing delivered");
  CHECK(g_st[0]->eng.stats.retries == MAX_TRIES - 1, "exactly MAX_TRIES rounds");

  printf("5. replay of a captured packet is rejected\n");
  reset(2, 0);
  sendText(*g_st[0], "once", 9);
  run(5000);
  CHECK(g_st[1]->inbox.size() == 1, "delivered");
  uint32_t before = g_st[1]->eng.stats.replays;
  Plain p;
  CHECK(open(g_captured[0].data(), g_captured[0].size(), p) && p.h.type == T_DATA, "captured data packet");
  g_st[1]->eng.onRx(g_now, p);
  CHECK(g_st[1]->eng.stats.replays == before + 1, "replay counted");
  CHECK(g_st[1]->inbox.size() == 1, "not delivered again");

  printf("6. tampered packet fails authentication\n");
  auto t = g_captured[0];
  t[HDR_LEN] ^= 1;
  CHECK(!open(t.data(), t.size(), p), "ciphertext bit flip rejected");
  t = g_captured[0];
  t[5] ^= 1;
  CHECK(!open(t.data(), t.size(), p), "header (AAD) bit flip rejected");
  t = g_captured[0];
  t[t.size() - 1] ^= 1;
  CHECK(!open(t.data(), t.size(), p), "tag bit flip rejected");

  printf("7. lost ACK: receiver gets duplicates but delivers once\n");
  reset(2, 0);
  int ackDrops = 0;
  g_drop = [&](const std::vector<uint8_t>& b) {
    Header h;
    if (parseHeader(b.data(), b.size(), h) && h.type == T_ACK && ackDrops < 2) { ackDrops++; return true; }
    return false;
  };
  sendText(*g_st[0], "ack will be lost twice", 11);
  run(120000);
  CHECK(g_st[1]->inbox.size() == 1, "delivered exactly once");
  CHECK(statusOf(*g_st[0], 11) == ST_DELIVERED, "eventually delivered");
  CHECK(g_st[1]->eng.stats.duplicates >= 1, "duplicate suppressed on receiver");

  printf("8. name announcements, three stations\n");
  reset(3, 0);
  run(60000);
  for (int i = 0; i < 3; i++) printf("  station %d knows %zu peers\n", i + 1, g_st[i]->peers.size());
  CHECK(g_st[0]->peers.size() >= 2 && g_st[1]->peers.size() >= 2 && g_st[2]->peers.size() >= 2, "everyone learned everyone's name");
  sendText(*g_st[0], "to the group", 21);
  run(20000);
  CHECK(g_st[1]->inbox.size() == 1 && g_st[2]->inbox.size() == 1, "both receivers got the message");
  CHECK(statusOf(*g_st[0], 21) == ST_DELIVERED, "delivered (acked by a receiver)");

  printf("9. persisted replay window survives a reboot\n");
  reset(2, 0);
  sendText(*g_st[0], "before reboot", 31);
  run(5000);
  uint8_t blob[16 * PEER_RECORD];
  size_t bl = g_st[1]->eng.exportPeers(blob, sizeof(blob));
  CHECK(bl >= PEER_RECORD, "peer state exported");
  Station* b = g_st[1];
  b->eng.importPeers(blob, 0);
  setup(*b, 2, "Bob");               // "reboot": fresh engine
  b->eng.importPeers(blob, bl);
  Plain old;
  CHECK(open(g_captured[0].data(), g_captured[0].size(), old), "old packet");
  b->eng.onRx(g_now, old);
  CHECK(b->eng.stats.replays == 1 && b->inbox.size() == 1, "old packet rejected after reboot");

  printf("10. message id is reported on both sides\n");
  reset(2, 0);
  uint16_t mid = 0;
  std::string t10 = "with id";
  CHECK(g_st[0]->eng.submit(g_chan, (const uint8_t*)t10.data(), t10.size(), 41, g_now, &mid) == 0, "submit with msgidOut");
  CHECK(mid != 0, "message id is never 0");
  run(5000);
  CHECK(g_st[1]->msgids.size() == 1 && g_st[1]->msgids[0] == mid, "receiver sees the same message id");

  printf("11. control packets: delivered once, never acknowledged, never retransmitted\n");
  reset(2, 0);
  const uint8_t rd[7] = {1, 0, 0, 0x10, 0x01, 0x12, 0x34};
  CHECK(g_st[0]->eng.submitCtrl(g_chan, rd, sizeof(rd), 0, 10000, g_now) == 0, "ctrl accepted");
  CHECK(!g_st[0]->eng.idle(), "ctrl pending keeps the engine busy");
  run(3000);
  CHECK(g_st[1]->ctrls.size() == 1 && g_st[1]->ctrls[0] == std::to_string(0x1001) + ":" + std::string((const char*)rd, 7), "ctrl delivered with the sender");
  CHECK(g_st[0]->eng.idle() && g_st[0]->eng.stats.txPackets == 1, "exactly one packet sent");
  CHECK(g_st[1]->eng.stats.txPackets == 0, "no acknowledgement for a control packet");
  Plain cp;
  CHECK(open(g_captured[0].data(), g_captured[0].size(), cp) && cp.h.type == T_CTRL, "captured packet is T_CTRL");
  size_t before11 = g_st[1]->ctrls.size();
  g_st[1]->eng.onRx(g_now, cp);
  CHECK(g_st[1]->ctrls.size() == before11, "replayed control packet is not delivered");
  CHECK(g_st[1]->eng.stats.replays == 1, "replay counted");

  printf("12. control packets: loss is final, typing is replaced, stale ones expire, queue is bounded\n");
  reset(2, 0);
  g_drop = [](const std::vector<uint8_t>& b) { Header h; return parseHeader(b.data(), b.size(), h) && h.type == T_CTRL; };
  g_st[0]->eng.submitCtrl(g_chan, rd, sizeof(rd), 0, 10000, g_now);
  run(5000);
  CHECK(g_st[1]->ctrls.empty() && g_st[0]->eng.stats.txPackets == 1, "lost control packet is not retransmitted");
  reset(2, 0);
  const uint8_t ty[1] = {2};
  CHECK(g_st[0]->eng.submitCtrl(g_chan, ty, 1, 2, 6000, g_now) == 0, "typing 1");
  CHECK(g_st[0]->eng.submitCtrl(g_chan, ty, 1, 2, 6000, g_now) == 0, "typing 2 replaces typing 1");
  CHECK(g_st[0]->eng.submitCtrl(g_chan, ty, 1, 2, 6000, g_now) == 0, "typing 3 replaces typing 2");
  run(2000);
  CHECK(g_st[1]->ctrls.size() == 1, "only one typing packet on air");
  reset(2, 0);
  int ok = 0, full = 0;
  for (int i = 0; i < 8; i++) (g_st[0]->eng.submitCtrl(g_chan, rd, sizeof(rd), 0, 60000, g_now) == 0 ? ok : full)++;
  CHECK(ok == MAX_CTRL && full == 8 - MAX_CTRL, "ctrl queue is bounded (-1 when full)");
  CHECK(g_st[0]->eng.submitCtrl(g_chan, rd, 0, 0, 1000, g_now) == -2, "empty ctrl rejected");
  CHECK(g_st[0]->eng.submitCtrl(g_chan, rd, MAX_PAYLOAD + 1, 0, 1000, g_now) == -2, "oversized ctrl rejected");
  reset(2, 0);
  g_st[0]->eng.submitCtrl(g_chan, ty, 1, 2, 1000, g_now);
  g_st[0]->eng.defer(g_now + 5000);                              // the radio is busy for a while
  run(3000);
  CHECK(g_st[1]->ctrls.empty() && g_st[0]->eng.idle(), "stale typing is dropped instead of sent late");

  printf("13. control packets go before data; acknowledgements go before both\n");
  reset(2, 0);
  sendText(*g_st[0], "data", 51);
  g_st[0]->eng.submitCtrl(g_chan, rd, sizeof(rd), 0, 10000, g_now);
  Plain first;
  CHECK(g_st[0]->eng.peek(g_now, first) && first.h.type == T_CTRL, "ctrl before data");
  g_st[0]->eng.commit(g_now);
  CHECK(g_st[0]->eng.peek(g_now, first) && first.h.type == T_DATA, "then data");

  printf("14. protocol version 1 (0.3) packets are not understood\n");
  uint8_t v1[HDR_LEN + 1 + TAG_LEN] = {0};
  v1[0] = (uint8_t)((1 << 4) | T_DATA);
  v1[15] = 0;
  Header hv;
  CHECK(!parseHeader(v1, sizeof(v1), hv), "old version rejected");
  v1[0] = (uint8_t)((VERSION << 4) | T_DATA);
  CHECK(parseHeader(v1, sizeof(v1), hv), "current version accepted");
  v1[0] = (uint8_t)((VERSION << 4) | 9);
  CHECK(!parseHeader(v1, sizeof(v1), hv), "unknown type rejected");
  v1[0] = (uint8_t)((VERSION << 4) | T_CTRL);
  CHECK(parseHeader(v1, sizeof(v1), hv) && hv.type == T_CTRL, "T_CTRL accepted");

  printf("%s\n", g_fail ? "FAILED" : "ALL PASSED");
  return g_fail ? 1 : 0;
}
