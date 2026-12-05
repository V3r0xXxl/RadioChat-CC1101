#include "proto_core.h"

#include <string.h>

namespace rcp {

static inline uint8_t fullMask(uint8_t cnt) { return (uint8_t)((1u << cnt) - 1u); }
static inline bool due(uint32_t now, uint32_t t) { return (int32_t)(now - t) >= 0; }
static inline void put32(uint8_t* p, uint32_t v) {
  p[0] = (uint8_t)(v >> 24);
  p[1] = (uint8_t)(v >> 16);
  p[2] = (uint8_t)(v >> 8);
  p[3] = (uint8_t)v;
}
static inline uint32_t get32(const uint8_t* p) {
  return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

void packHeader(const Header& h, uint8_t out[HDR_LEN]) {
  out[0] = (uint8_t)((VERSION << 4) | (h.type & 0x0F));
  put32(out + 1, h.chan);
  put32(out + 5, h.sender);
  put32(out + 9, h.counter);
  out[13] = (uint8_t)(h.msgid >> 8);
  out[14] = (uint8_t)h.msgid;
  out[15] = (uint8_t)((h.idx << 4) | ((h.cnt - 1) & 0x0F));
}

bool parseHeader(const uint8_t* in, size_t len, Header& h) {
  if (len < HDR_LEN + TAG_LEN + 1 || len > MAX_PACKET) return false;
  if ((in[0] >> 4) != VERSION) return false;
  h.type = in[0] & 0x0F;
  if (h.type < T_DATA || h.type > T_CTRL) return false;
  h.chan = get32(in + 1);
  h.sender = get32(in + 5);
  h.counter = get32(in + 9);
  h.msgid = (uint16_t)((in[13] << 8) | in[14]);
  h.idx = in[15] >> 4;
  h.cnt = (uint8_t)((in[15] & 0x0F) + 1);
  return h.cnt <= MAX_FRAGS && h.idx < h.cnt;
}

// ---------------------------------------------------------------------------
void Engine::init(const Hooks& hooks, uint32_t selfId) {
  hk_ = hooks;
  self_ = selfId;
  memset(&stats, 0, sizeof(stats));
  memset(out_, 0, sizeof(out_));
  memset(rx_, 0, sizeof(rx_));
  memset(peers_, 0, sizeof(peers_));
  memset(acks_, 0, sizeof(acks_));
  memset(ctrl_, 0, sizeof(ctrl_));
  memset(ann_, 0, sizeof(ann_));
  annCount_ = 0;
  nextMsgId_ = (uint16_t)(1 + rnd(65000));
  holdUntil_ = 0;
  hold_ = false;
  peersDirty_ = false;
  lastKind_ = K_NONE;
}

uint32_t Engine::rnd(uint32_t mod) {
  if (mod == 0) return 0;
  return hk_.random(hk_.user) % mod;
}

void Engine::setChannels(const uint32_t* ids, const bool* active, uint8_t n, uint32_t now) {
  Ann fresh[MAX_CHANNELS];
  uint8_t count = 0;
  for (uint8_t i = 0; i < n && count < MAX_CHANNELS; i++) {
    Ann a;
    a.chan = ids[i];
    a.active = active[i];
    a.due = now + 5000 + rnd(4000);          // first announcement shortly after boot / join
    for (uint8_t k = 0; k < annCount_; k++) {
      if (ann_[k].chan == ids[i]) a.due = ann_[k].due;
    }
    fresh[count++] = a;
  }
  memcpy(ann_, fresh, sizeof(Ann) * count);
  annCount_ = count;
}

void Engine::requestAnnounce(uint32_t now) {
  for (uint8_t i = 0; i < annCount_; i++) ann_[i].due = now + rnd(1500);
}

void Engine::dropChannel(uint32_t chan, uint32_t now) {
  (void)now;
  for (auto& o : out_) {
    if (o.used && o.chan == chan) failOut(o, R_CHANNEL);
  }
  for (auto& r : rx_) {
    if (r.used && r.chan == chan) r.used = false;
  }
  for (auto& a : acks_) {
    if (a.used && a.chan == chan) a.used = false;
  }
  for (auto& k : ctrl_) {
    if (k.used && k.chan == chan) k.used = false;
  }
  for (auto& p : peers_) {
    if (p.used && p.chan == chan) p.used = false;
  }
  peersDirty_ = true;
  lastKind_ = K_NONE;
}

int Engine::submit(uint32_t chan, const uint8_t* text, size_t len, uint32_t handle, uint32_t now,
                   uint16_t* msgidOut) {
  if (len == 0 || len > MAX_TEXT) return -2;
  for (auto& o : out_) {
    if (o.used) continue;
    memset(&o, 0, sizeof(o));
    o.used = true;
    o.chan = chan;
    o.handle = handle;
    o.msgid = nextMsgId_++;
    if (o.msgid == 0) o.msgid = nextMsgId_++;           // 0 means "no message" in the history and the UI
    if (msgidOut) *msgidOut = o.msgid;
    o.len = (uint8_t)len;
    memcpy(o.text, text, len);
    o.cnt = (uint8_t)((len + MAX_PAYLOAD - 1) / MAX_PAYLOAD);
    o.need = fullMask(o.cnt);
    o.tries = 1;
    o.born = now;
    return 0;
  }
  return -1;
}

int Engine::submitCtrl(uint32_t chan, const uint8_t* data, size_t len, uint8_t replaceKey, uint32_t ttlMs,
                       uint32_t now) {
  if (!data || len == 0 || len > MAX_PAYLOAD) return -2;
  CtrlOut* slot = nullptr;
  if (replaceKey != 0) {
    for (auto& k : ctrl_) {
      if (k.used && k.chan == chan && k.key == replaceKey) { slot = &k; break; }
    }
  }
  if (!slot) {
    for (auto& k : ctrl_) {
      if (!k.used) { slot = &k; break; }
    }
  }
  if (!slot) return -1;
  slot->used = true;
  slot->key = replaceKey;
  slot->chan = chan;
  slot->len = (uint8_t)len;
  slot->born = now;
  slot->expire = now + ttlMs;
  memcpy(slot->data, data, len);
  return 0;
}

// ---------------------------------------------------------------------------
// transmit side
// ---------------------------------------------------------------------------
bool Engine::peek(uint32_t now, Plain& out) {
  lastKind_ = K_NONE;
  if (hold_) {
    if (!due(now, holdUntil_)) return false;
    hold_ = false;
  }
  memset(&out, 0, sizeof(out));

  // 1. acknowledgements first: the sender is waiting for them
  int best = -1;
  for (uint8_t i = 0; i < MAX_ACKS; i++) {
    if (acks_[i].used && due(now, acks_[i].due) && (best < 0 || (int32_t)(acks_[best].due - acks_[i].due) > 0)) best = i;
  }
  if (best >= 0) {
    const Ack& a = acks_[best];
    out.h.type = T_ACK;
    out.h.chan = a.chan;
    out.h.sender = self_;
    out.h.msgid = a.msgid;
    out.h.idx = 0;
    out.h.cnt = 1;
    put32(out.payload, a.peer);
    out.payload[4] = a.mask;
    out.plen = 5;
    lastKind_ = K_ACK;
    lastIdx_ = (uint8_t)best;
    return true;
  }

  // 2. control packets (read markers, typing): tiny and perishable, so before the data
  int cbest = -1;
  for (uint8_t i = 0; i < MAX_CTRL; i++) {
    if (ctrl_[i].used && (cbest < 0 || (int32_t)(ctrl_[cbest].born - ctrl_[i].born) > 0)) cbest = i;
  }
  if (cbest >= 0) {
    const CtrlOut& k = ctrl_[cbest];
    out.h.type = T_CTRL;
    out.h.chan = k.chan;
    out.h.sender = self_;
    out.h.msgid = 0;
    out.h.idx = 0;
    out.h.cnt = 1;
    memcpy(out.payload, k.data, k.len);
    out.plen = k.len;
    lastKind_ = K_CTRL;
    lastIdx_ = (uint8_t)cbest;
    return true;
  }

  // 3. data fragments, oldest message first
  int pick = -1;
  for (uint8_t i = 0; i < MAX_OUT; i++) {
    if (out_[i].used && out_[i].need != 0 && (pick < 0 || (int32_t)(out_[pick].born - out_[i].born) > 0)) pick = i;
  }
  if (pick >= 0) {
    const Out& o = out_[pick];
    uint8_t frag = 0;
    while (!(o.need & (1u << frag))) frag++;
    size_t off = (size_t)frag * MAX_PAYLOAD;
    size_t n = o.len - off;
    if (n > MAX_PAYLOAD) n = MAX_PAYLOAD;
    out.h.type = T_DATA;
    out.h.chan = o.chan;
    out.h.sender = self_;
    out.h.msgid = o.msgid;
    out.h.idx = frag;
    out.h.cnt = o.cnt;
    memcpy(out.payload, o.text + off, n);
    out.plen = (uint8_t)n;
    lastKind_ = K_DATA;
    lastIdx_ = (uint8_t)pick;
    lastFrag_ = frag;
    return true;
  }

  // 4. name announcements
  for (uint8_t i = 0; i < annCount_; i++) {
    if (!ann_[i].active || !due(now, ann_[i].due)) continue;
    uint8_t name[MAX_NAME];
    size_t n = hk_.getName(hk_.user, name, sizeof(name));
    if (n == 0 || n > MAX_NAME) {
      ann_[i].due = now + ANN_PERIOD_MS;
      continue;
    }
    out.h.type = T_ANN;
    out.h.chan = ann_[i].chan;
    out.h.sender = self_;
    out.h.msgid = 0;
    out.h.idx = 0;
    out.h.cnt = 1;
    memcpy(out.payload, name, n);
    out.plen = (uint8_t)n;
    lastKind_ = K_ANN;
    lastIdx_ = i;
    return true;
  }
  return false;
}

uint32_t Engine::ackTimeout(const Out& o) {
  uint32_t airData = hk_.airMs(hk_.user, MAX_PACKET);
  uint32_t airAck = hk_.airMs(hk_.user, wireLength(5));
  uint32_t base = (uint32_t)o.cnt * airData + airAck + 700;
  uint32_t t = base + rnd(500);
  uint8_t shift = o.tries > 1 ? (uint8_t)(o.tries - 1) : 0;
  if (shift > 3) shift = 3;
  t <<= shift;
  return t > 30000UL ? 30000UL : t;
}

void Engine::commit(uint32_t now) {
  stats.txPackets++;
  switch (lastKind_) {
    case K_ACK:
      acks_[lastIdx_].used = false;
      break;
    case K_DATA: {
      Out& o = out_[lastIdx_];
      o.need &= (uint8_t)~(1u << lastFrag_);
      if (o.need == 0) {
        if (!o.sentReported) {
          o.sentReported = true;
          hk_.onStatus(hk_.user, o.handle, ST_SENT, R_NONE);
        }
        o.deadline = now + ackTimeout(o);
        if (o.deadline == 0) o.deadline = 1;
      }
      break;
    }
    case K_ANN:
      ann_[lastIdx_].due = now + ANN_PERIOD_MS + rnd(120000);
      break;
    case K_CTRL:
      ctrl_[lastIdx_].used = false;                      // fire and forget
      break;
    default:
      stats.txPackets--;
      break;
  }
  lastKind_ = K_NONE;
}

void Engine::defer(uint32_t until) {
  hold_ = true;
  holdUntil_ = until;
  lastKind_ = K_NONE;
}

void Engine::startRound(Out& o) {
  o.need = (uint8_t)(fullMask(o.cnt) & ~o.acked);
  o.tries++;
  o.deadline = 0;
  stats.retries++;
}

void Engine::failOut(Out& o, Reason why) {
  hk_.onStatus(hk_.user, o.handle, ST_FAILED, why);
  stats.lost++;
  o.used = false;
}

void Engine::tick(uint32_t now) {
  for (auto& k : ctrl_) {
    if (k.used && (int32_t)(now - k.expire) > 0) k.used = false;      // stale: nobody wants "typing" from a minute ago
  }
  for (auto& o : out_) {
    if (!o.used) continue;
    if ((int32_t)(now - o.born) > (int32_t)MAX_AGE_MS) {
      failOut(o, R_AGE);
      continue;
    }
    if (o.deadline != 0 && due(now, o.deadline)) {
      if (o.tries >= MAX_TRIES) failOut(o, R_RETRIES);
      else startRound(o);
    }
  }
  for (auto& r : rx_) {
    if (r.used && (int32_t)(now - r.born) > (int32_t)RX_TIMEOUT_MS) {
      r.used = false;
      stats.lost++;
    }
  }
}

bool Engine::pendingChannel(uint32_t& chan) const {
  for (const auto& a : acks_) {
    if (a.used) { chan = a.chan; return true; }
  }
  for (const auto& k : ctrl_) {
    if (k.used) { chan = k.chan; return true; }
  }
  for (const auto& o : out_) {
    if (o.used) { chan = o.chan; return true; }
  }
  return false;
}

bool Engine::idle() const {
  for (const auto& a : acks_) if (a.used) return false;
  for (const auto& k : ctrl_) if (k.used) return false;
  for (const auto& o : out_) if (o.used) return false;
  return true;
}

// ---------------------------------------------------------------------------
// receive side
// ---------------------------------------------------------------------------
Engine::Peer* Engine::findPeer(uint32_t chan, uint32_t sender, bool create, uint32_t now) {
  Peer* free_ = nullptr;
  Peer* oldest = nullptr;
  for (auto& p : peers_) {
    if (p.used) {
      if (p.chan == chan && p.sender == sender) return &p;
      if (!oldest || (uint32_t)(now - p.lastUse) > (uint32_t)(now - oldest->lastUse)) oldest = &p;
    } else if (!free_) {
      free_ = &p;
    }
  }
  if (!create) return nullptr;
  Peer* p = free_ ? free_ : oldest;
  memset(p, 0, sizeof(*p));
  p->used = true;
  p->chan = chan;
  p->sender = sender;
  p->lastUse = now;
  return p;
}

// Sliding window over the sender's counter: bit i of the bitmap = counter (hi - i) was seen.
bool Engine::acceptCounter(Peer& p, uint32_t c) {
  if (!p.seen) {
    p.seen = true;
    p.hi = c;
    p.bitmap = 1;
    return true;
  }
  if (c > p.hi) {
    uint32_t d = c - p.hi;
    p.bitmap = d >= 32 ? 0 : (p.bitmap << d);
    p.bitmap |= 1u;
    p.hi = c;
    return true;
  }
  uint32_t d = p.hi - c;
  if (d >= 32) return false;               // too old to judge: treat as a replay
  if (p.bitmap & (1u << d)) return false;  // seen already
  p.bitmap |= (1u << d);
  return true;
}

bool Engine::isDone(const Peer& p, uint16_t msgid, uint8_t* cnt) const {
  for (uint8_t i = 0; i < p.doneCount; i++) {
    const Done& d = p.done[(p.doneHead + 8 - 1 - i) % 8];
    if (d.msgid == msgid) {
      *cnt = d.cnt;
      return true;
    }
  }
  return false;
}

void Engine::scheduleAck(uint32_t chan, uint32_t peer, uint16_t msgid, uint8_t mask, uint32_t dueAt) {
  Ack* slot = nullptr;
  for (auto& a : acks_) {
    if (a.used && a.chan == chan && a.peer == peer && a.msgid == msgid) { slot = &a; break; }
  }
  if (!slot) {
    for (auto& a : acks_) {
      if (!a.used) { slot = &a; break; }
    }
  }
  if (!slot) {
    slot = &acks_[0];
    for (auto& a : acks_) {
      if ((int32_t)(slot->due - a.due) > 0) slot = &a;
    }
  }
  slot->used = true;
  slot->chan = chan;
  slot->peer = peer;
  slot->msgid = msgid;
  slot->mask = mask;
  slot->due = dueAt;
}

bool Engine::onRx(uint32_t now, const Plain& p) {
  if (p.h.sender == self_) return false;               // our own echo
  Peer* peer = findPeer(p.h.chan, p.h.sender, true, now);
  bool newPeer = !peer->seen;
  if (!acceptCounter(*peer, p.h.counter)) {
    stats.replays++;
    return false;
  }
  peer->lastUse = now;
  peersDirty_ = true;
  stats.rxPackets++;

  if (newPeer) {
    // a station we have not heard before probably does not know our name either
    for (uint8_t i = 0; i < annCount_; i++) {
      if (ann_[i].chan == p.h.chan) {
        uint32_t soon = now + 2000 + rnd(4000);
        if ((int32_t)(ann_[i].due - soon) > 0) ann_[i].due = soon;
      }
    }
  }

  switch (p.h.type) {
    case T_DATA: onData(now, p); break;
    case T_ACK: onAck(now, p); break;
    case T_ANN:
      if (p.plen > 0 && p.plen <= MAX_NAME) hk_.onPeer(hk_.user, p.h.chan, p.h.sender, p.payload, p.plen);
      break;
    case T_CTRL:
      if (hk_.onCtrl && p.plen > 0) hk_.onCtrl(hk_.user, p.h.chan, p.h.sender, p.payload, p.plen);
      break;
    default: break;                                    // file packets: handled by FileEngine
  }
  return true;
}

void Engine::onData(uint32_t now, const Plain& p) {
  Peer* peer = findPeer(p.h.chan, p.h.sender, false, now);
  if (!peer || p.plen == 0) return;

  uint8_t doneCnt;
  if (isDone(*peer, p.h.msgid, &doneCnt)) {
    stats.duplicates++;
    scheduleAck(p.h.chan, p.h.sender, p.h.msgid, fullMask(doneCnt), now + 60 + rnd(100));
    return;
  }

  Rx* slot = nullptr;
  for (auto& r : rx_) {
    if (r.used && r.chan == p.h.chan && r.sender == p.h.sender && r.msgid == p.h.msgid) { slot = &r; break; }
  }
  if (!slot) {
    for (auto& r : rx_) {
      if (!r.used) { slot = &r; break; }
    }
    if (!slot) {                                         // evict the oldest reassembly
      slot = &rx_[0];
      for (auto& r : rx_) {
        if ((int32_t)(slot->born - r.born) > 0) slot = &r;
      }
      stats.lost++;
    }
    memset(slot, 0, sizeof(*slot));
    slot->used = true;
    slot->chan = p.h.chan;
    slot->sender = p.h.sender;
    slot->msgid = p.h.msgid;
    slot->cnt = p.h.cnt;
    slot->born = now;
  }
  if (slot->cnt != p.h.cnt) return;                      // inconsistent fragment count

  slot->len[p.h.idx] = p.plen;
  memcpy(slot->data[p.h.idx], p.payload, p.plen);
  slot->have |= (uint8_t)(1u << p.h.idx);

  if (slot->have != fullMask(slot->cnt)) {
    scheduleAck(p.h.chan, p.h.sender, p.h.msgid, slot->have, now + 350);
    return;
  }

  // complete: every fragment but the last must be full
  uint8_t text[MAX_TEXT + MAX_PAYLOAD];
  size_t total = 0;
  bool ok = true;
  for (uint8_t i = 0; i < slot->cnt; i++) {
    if (i + 1 < slot->cnt && slot->len[i] != MAX_PAYLOAD) ok = false;
    if (total + slot->len[i] > sizeof(text)) { ok = false; break; }
    memcpy(text + total, slot->data[i], slot->len[i]);
    total += slot->len[i];
  }
  uint8_t cnt = slot->cnt;
  slot->used = false;
  if (!ok || total == 0 || total > MAX_TEXT) return;

  Done& d = peer->done[peer->doneHead];
  d.msgid = p.h.msgid;
  d.cnt = cnt;
  peer->doneHead = (uint8_t)((peer->doneHead + 1) % 8);
  if (peer->doneCount < 8) peer->doneCount++;

  stats.received++;
  hk_.onDeliver(hk_.user, p.h.chan, p.h.sender, p.h.msgid, text, total);
  scheduleAck(p.h.chan, p.h.sender, p.h.msgid, fullMask(cnt), now + 40 + rnd(100));
}

void Engine::onAck(uint32_t now, const Plain& p) {
  (void)now;
  if (p.plen != 5 || get32(p.payload) != self_) return;
  for (auto& o : out_) {
    if (!o.used || o.chan != p.h.chan || o.msgid != p.h.msgid) continue;
    uint8_t mask = (uint8_t)(p.payload[4] & fullMask(o.cnt));
    if (p.h.sender == o.ackPeer || __builtin_popcount(mask) >= __builtin_popcount(o.acked)) {
      o.acked = mask;
      o.ackPeer = p.h.sender;
    }
    if (o.acked == fullMask(o.cnt)) {
      stats.delivered++;
      hk_.onStatus(hk_.user, o.handle, ST_DELIVERED, R_NONE);
      o.used = false;
    } else if (o.need == 0) {                            // round finished: fast retransmit of the gaps
      if (o.tries >= MAX_TRIES) failOut(o, R_RETRIES);
      else startRound(o);
    }
    return;
  }
}

// ---------------------------------------------------------------------------
size_t Engine::exportPeers(uint8_t* buf, size_t max) const {
  size_t n = 0;
  for (const auto& p : peers_) {
    if (!p.used || !p.seen || n + PEER_RECORD > max) continue;
    put32(buf + n, p.chan);
    put32(buf + n + 4, p.sender);
    put32(buf + n + 8, p.hi);
    n += PEER_RECORD;
  }
  return n;
}

void Engine::importPeers(const uint8_t* buf, size_t len) {
  for (size_t off = 0; off + PEER_RECORD <= len; off += PEER_RECORD) {
    Peer* p = findPeer(get32(buf + off), get32(buf + off + 4), true, 0);
    p->seen = true;
    p->hi = get32(buf + off + 8);
    p->bitmap = 0xFFFFFFFFu;         // after a reboot everything up to `hi` counts as seen
  }
}

}  // namespace rcp
