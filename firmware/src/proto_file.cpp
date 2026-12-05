#include "proto_file.h"

#include <string.h>

namespace rcp {

static inline bool due(uint32_t now, uint32_t t) { return (int32_t)(now - t) >= 0; }
static inline void put16(uint8_t* p, uint16_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static inline uint16_t get16(const uint8_t* p) { return (uint16_t)((p[0] << 8) | p[1]); }
static inline void put32(uint8_t* p, uint32_t v) {
  p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v;
}
static inline uint32_t get32(const uint8_t* p) {
  return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}
static inline bool bitGet(const uint8_t* b, uint16_t i) { return (b[i >> 3] >> (i & 7)) & 1; }
static inline void bitSet(uint8_t* b, uint16_t i) { b[i >> 3] |= (uint8_t)(1u << (i & 7)); }
static inline uint16_t chunksFor(uint32_t size) { return (uint16_t)((size + FILE_CHUNK - 1) / FILE_CHUNK); }
static inline size_t chunkLen(uint32_t size, uint16_t idx) {
  uint32_t rest = size - (uint32_t)idx * FILE_CHUNK;
  return rest > FILE_CHUNK ? FILE_CHUNK : rest;
}
// bytes covered by `count` chunks, `lastIn` telling whether the (shorter) last chunk is one of them
static inline uint32_t bytesOf(uint32_t size, uint16_t n, uint16_t count, bool lastIn) {
  uint32_t b = (uint32_t)count * FILE_CHUNK;
  if (lastIn && n > 0) b -= FILE_CHUNK - chunkLen(size, (uint16_t)(n - 1));
  return b > size ? size : b;
}

static const uint8_t OFFER_LEN = 1 + 4 + FILE_HASH;
static const uint8_t FACK_LEN = 11;
static const uint32_t OFFER_ACK_DELAY = 900;      // META normally arrives first and brings the answer forward

void FileEngine::init(const FileHooks& hooks, uint32_t selfId) {
  hk_ = hooks;
  self_ = selfId;
  memset(&out_, 0, sizeof(out_));
  memset(in_, 0, sizeof(in_));
  memset(facks_, 0, sizeof(facks_));
  memset(done_, 0, sizeof(done_));
  doneNext_ = 0;
  lastKind_ = K_NONE;
  hold_ = false;
}

// ---------------------------------------------------------------------------
// sender
// ---------------------------------------------------------------------------
uint32_t FileEngine::outBytes() const {
  return bytesOf(out_.size, out_.nchunks, out_.ackedCount, out_.nchunks > 0 && bitGet(out_.acked, (uint16_t)(out_.nchunks - 1)));
}

void FileEngine::emitOut(FileEvent ev, FileReason why) {
  FileOutInfo i;
  i.tid = out_.tid;
  i.chan = out_.chan;
  i.ev = ev;
  i.why = why;
  i.done = ev == FE_DONE ? out_.size : outBytes();
  i.size = out_.size;
  i.linked = out_.partner != 0;
  hk_.onOut(hk_.user, i);
}

void FileEngine::failOut(FileReason why) {
  emitOut(FE_FAILED, why);
  out_.used = false;
}

int FileEngine::submit(uint32_t chan, uint16_t tid, uint8_t kind, uint32_t size, const uint8_t hash[FILE_HASH],
                       const char* name, size_t nameLen, uint32_t now) {
  if (out_.used) return -1;
  if (tid == 0 || kind > FK_VOICE || size == 0 || size > FILE_MAX || nameLen == 0 || nameLen > FILE_NAME_MAX) return -2;
  memset(&out_, 0, sizeof(out_));
  out_.used = true;
  out_.state = OS_OFFER;
  out_.chan = chan;
  out_.tid = tid;
  out_.kind = kind;
  out_.size = size;
  out_.nchunks = chunksFor(size);
  memcpy(out_.hash, hash, FILE_HASH);
  memcpy(out_.name, name, nameLen);
  out_.nameLen = (uint8_t)nameLen;
  out_.born = now;
  emitOut(FE_PROGRESS, FR_NONE);
  return 0;
}

void FileEngine::cancelOut(uint16_t tid, uint32_t) {
  if (out_.used && out_.tid == tid) failOut(FR_CANCELLED);
}

// Stations that answer at the same time cannot hear each other: spread the answers over a few packet times.
uint32_t FileEngine::ackDelay() {
  return 40 + rnd(120 + 3 * hk_.airMs(hk_.user, wireLength(FACK_LEN)));
}

uint32_t FileEngine::ackTimeout(uint8_t tries) {
  uint32_t t = hk_.airMs(hk_.user, wireLength(FACK_LEN)) + 600 + rnd(400);
  t <<= (tries > 3 ? 3 : tries);
  return t > 20000 ? 20000 : t;
}

void FileEngine::planWindow() {
  Out& o = out_;
  while (o.base < o.nchunks && bitGet(o.acked, o.base)) o.base++;
  o.winLen = 0;
  o.winPos = 0;
  for (uint16_t i = o.base; i < o.nchunks && o.winLen < FILE_WINDOW; i++) {
    if (!bitGet(o.acked, i)) o.win[o.winLen++] = i;
  }
  if (o.winLen == 0) {                                   // everything acknowledged but no "complete" yet: poll again
    o.win[0] = (uint16_t)(o.nchunks - 1);
    o.winLen = 1;
  }
  o.state = OS_WINDOW;
}

// ---------------------------------------------------------------------------
// transmit side
// ---------------------------------------------------------------------------
bool FileEngine::buildFack(const Fack& f, Plain& out) const {
  uint16_t base = 0;
  uint32_t bitmap = 0;
  uint8_t status = f.status;
  if (f.slot >= 0) {
    const In& in = in_[f.slot];
    if (!in.used || in.chan != f.chan || in.sender != f.owner || in.tid != f.tid) return false;
    status = in.complete ? 1 : (in.failed ? 2 : 0);
    base = in.base;
    for (uint8_t k = 0; k < 32; k++) {
      uint32_t idx = (uint32_t)base + 1 + k;
      if (idx < in.nchunks && bitGet(in.have, (uint16_t)idx)) bitmap |= 1UL << k;
    }
  }
  out.h.type = T_FACK;
  out.h.chan = f.chan;
  out.h.sender = self_;
  out.h.msgid = f.tid;
  out.h.idx = 0;
  out.h.cnt = 1;
  put32(out.payload, f.owner);
  put16(out.payload + 4, base);
  put32(out.payload + 6, bitmap);
  out.payload[10] = status;
  out.plen = FACK_LEN;
  return true;
}

bool FileEngine::peek(uint32_t now, Plain& out, bool allowData) {
  lastKind_ = K_NONE;
  if (hold_) {
    if (!due(now, holdUntil_)) return false;
    hold_ = false;
  }
  memset(&out, 0, sizeof(out));

  for (uint8_t guard = 0; guard < MAX_FACKS; guard++) {              // 1. answers first
    int best = -1;
    for (uint8_t i = 0; i < MAX_FACKS; i++) {
      if (facks_[i].used && due(now, facks_[i].due) && (best < 0 || (int32_t)(facks_[best].due - facks_[i].due) > 0)) best = i;
    }
    if (best < 0) break;
    if (buildFack(facks_[best], out)) {
      lastKind_ = K_ACK;
      lastIdx_ = (uint8_t)best;
      return true;
    }
    facks_[best].used = false;                                       // the transfer is gone
  }

  if (!allowData || !out_.used) return false;                        // 2. our own file
  Out& o = out_;
  out.h.chan = o.chan;
  out.h.sender = self_;
  out.h.msgid = o.tid;
  out.h.idx = 0;
  out.h.cnt = 1;
  switch (o.state) {
    case OS_OFFER:
      out.h.type = T_FOFFER;
      out.payload[0] = o.kind;
      put32(out.payload + 1, o.size);
      memcpy(out.payload + 5, o.hash, FILE_HASH);
      out.plen = OFFER_LEN;
      lastKind_ = K_OFFER;
      break;
    case OS_META:
      out.h.type = T_FMETA;
      memcpy(out.payload, o.name, o.nameLen);
      out.plen = o.nameLen;
      lastKind_ = K_META;
      break;
    case OS_WINDOW: {
      uint16_t idx = o.win[o.winPos];
      size_t len = chunkLen(o.size, idx);
      out.h.type = T_FDATA;
      put16(out.payload, (uint16_t)(idx | (o.winPos + 1 == o.winLen ? 0x8000 : 0)));
      if (hk_.readOut(hk_.user, o.tid, (uint32_t)idx * FILE_CHUNK, out.payload + 2, len) != len) {
        failOut(FR_STORAGE);
        return false;
      }
      out.plen = (uint8_t)(2 + len);
      lastKind_ = K_CHUNK;
      break;
    }
    default:
      return false;
  }
  o.lastWire = wireLength(out.plen);
  return true;
}

void FileEngine::commit(uint32_t now) {
  Out& o = out_;
  switch (lastKind_) {
    case K_ACK: {
      Fack& f = facks_[lastIdx_];
      if (f.slot >= 0 && in_[f.slot].used) in_[f.slot].dirty = true;
      f.used = false;
      break;
    }
    case K_OFFER:
      o.state = OS_META;
      break;
    case K_META:
      o.state = OS_WAIT_OFFER;
      o.deadline = now + hk_.airMs(hk_.user, o.lastWire) + ackTimeout(o.tries);
      break;
    case K_CHUNK:
      o.winPos++;
      if (o.winPos >= o.winLen) {
        o.state = OS_WAIT_ACK;
        o.deadline = now + hk_.airMs(hk_.user, o.lastWire) + ackTimeout(o.tries);
      }
      break;
    default:
      break;
  }
  lastKind_ = K_NONE;
}

void FileEngine::defer(uint32_t until) {
  hold_ = true;
  holdUntil_ = until;
}

bool FileEngine::pendingChannel(uint32_t& chan) const {
  for (const auto& f : facks_) {
    if (f.used) { chan = f.chan; return true; }
  }
  if (out_.used) { chan = out_.chan; return true; }
  return false;
}

// ---------------------------------------------------------------------------
// answers (FACK scheduling)
// ---------------------------------------------------------------------------
void FileEngine::scheduleFack(int8_t slot, uint32_t chan, uint32_t owner, uint16_t tid, uint8_t status, uint32_t dueAt) {
  Fack* hit = nullptr;
  Fack* freeF = nullptr;
  for (auto& f : facks_) {
    if (f.used && f.chan == chan && f.owner == owner && f.tid == tid) hit = &f;
    else if (!f.used && !freeF) freeF = &f;
  }
  if (hit) {
    if ((int32_t)(hit->due - dueAt) > 0) hit->due = dueAt;           // never later than what is already planned
    hit->slot = slot;
    hit->status = status;
    return;
  }
  if (!freeF) freeF = &facks_[0];                                    // table full: the oldest answer is not worth keeping
  freeF->used = true;
  freeF->slot = slot;
  freeF->chan = chan;
  freeF->owner = owner;
  freeF->tid = tid;
  freeF->status = status;
  freeF->due = dueAt;
}

void FileEngine::cancelFack(uint32_t chan, uint32_t owner, uint16_t tid) {
  for (auto& f : facks_) {
    if (f.used && f.chan == chan && f.owner == owner && f.tid == tid) f.used = false;
  }
}

// ---------------------------------------------------------------------------
// receiver
// ---------------------------------------------------------------------------
void FileEngine::emitIn(uint8_t slot, FileEvent ev, FileReason why) {
  const In& in = in_[slot];
  FileInInfo i;
  memset(&i, 0, sizeof(i));
  i.slot = slot;
  i.chan = in.chan;
  i.sender = in.sender;
  i.tid = in.tid;
  i.kind = in.kind;
  i.size = in.size;
  i.done = in.complete ? in.size : bytesOf(in.size, in.nchunks, in.haveCount, in.nchunks > 0 && bitGet(in.have, (uint16_t)(in.nchunks - 1)));
  memcpy(i.name, in.name, sizeof(i.name));
  i.ev = ev;
  i.why = why;
  i.passive = in.passive;
  hk_.onIn(hk_.user, i);
}

int FileEngine::findIn(uint32_t chan, uint32_t sender, uint16_t tid) const {
  for (uint8_t i = 0; i < FILE_MAX_IN; i++) {
    if (in_[i].used && in_[i].chan == chan && in_[i].sender == sender && in_[i].tid == tid) return i;
  }
  return -1;
}

void FileEngine::releaseIn(uint8_t slot, FileReason why) {
  In& in = in_[slot];
  if (!in.used) return;
  if (!in.complete && !in.failed && why != FR_NONE) emitIn(slot, FE_FAILED, why);
  for (auto& f : facks_) {
    if (f.used && f.slot == (int8_t)slot) f.used = false;
  }
  in.used = false;
}

int FileEngine::freeSlot(uint32_t) {
  for (uint8_t i = 0; i < FILE_MAX_IN; i++) {
    if (!in_[i].used) return i;
  }
  int pick = -1;                                                     // finished transfers go first, then the oldest
  for (uint8_t i = 0; i < FILE_MAX_IN; i++) {
    bool fin = in_[i].complete || in_[i].failed;
    bool pickFin = pick >= 0 && (in_[pick].complete || in_[pick].failed);
    if (pick < 0 || (fin && !pickFin) || (fin == pickFin && (int32_t)(in_[pick].lastRx - in_[i].lastRx) > 0)) pick = i;
  }
  releaseIn((uint8_t)pick, FR_AGE);
  return pick;
}

void FileEngine::rememberDone(const In& in) {
  Done& d = done_[doneNext_++ % 4];
  d.used = true;
  d.chan = in.chan;
  d.owner = in.sender;
  d.tid = in.tid;
  memcpy(d.hash4, in.hash, 4);
}

bool FileEngine::wasDone(uint32_t chan, uint32_t owner, uint16_t tid, const uint8_t* hash) const {
  for (const auto& d : done_) {
    if (d.used && d.chan == chan && d.owner == owner && d.tid == tid && (!hash || memcmp(d.hash4, hash, 4) == 0)) return true;
  }
  return false;
}

void FileEngine::onRx(uint32_t now, const Plain& p) {
  switch (p.h.type) {
    case T_FOFFER: onOffer(now, p); break;
    case T_FMETA: onMeta(now, p); break;
    case T_FDATA: onData(now, p); break;
    case T_FACK: onFack(now, p); break;
    default: break;
  }
}

void FileEngine::onOffer(uint32_t now, const Plain& p) {
  if (p.plen != OFFER_LEN) return;
  uint8_t kind = p.payload[0];
  uint32_t size = get32(p.payload + 1);
  const uint8_t* hash = p.payload + 5;
  if (kind > FK_VOICE || size == 0 || size > FILE_MAX) return;
  uint32_t chan = p.h.chan, owner = p.h.sender;
  uint16_t tid = p.h.msgid;

  int s = findIn(chan, owner, tid);
  if (s >= 0) {
    In& in = in_[s];
    if (memcmp(in.hash, hash, FILE_HASH) == 0 && in.size == size && !in.failed) {
      in.lastRx = now;
      in.passive = false;                       // an offer is only repeated while the sender has no partner
      scheduleFack((int8_t)s, chan, owner, tid, 0, now + OFFER_ACK_DELAY);
      return;
    }
    releaseIn((uint8_t)s, in.failed ? FR_NONE : FR_CANCELLED);     // same id, other file (or a corrupt one): start over
  }
  if (wasDone(chan, owner, tid, hash)) {
    scheduleFack(-1, chan, owner, tid, 1, now + OFFER_ACK_DELAY);
    return;
  }
  int slot = freeSlot(now);
  In& in = in_[slot];
  memset(&in, 0, sizeof(in));
  in.used = true;
  in.chan = chan;
  in.sender = owner;
  in.tid = tid;
  in.kind = kind;
  in.size = size;
  in.nchunks = chunksFor(size);
  memcpy(in.hash, hash, FILE_HASH);
  in.lastRx = now;
  if (!hk_.accept(hk_.user, (uint8_t)slot, chan, owner, tid, kind, size, hash)) {
    in.used = false;
    scheduleFack(-1, chan, owner, tid, 3, now + OFFER_ACK_DELAY);
    return;
  }
  scheduleFack((int8_t)slot, chan, owner, tid, 0, now + OFFER_ACK_DELAY);
}

void FileEngine::onMeta(uint32_t now, const Plain& p) {
  if (p.plen == 0 || p.plen > FILE_NAME_MAX) return;
  uint32_t chan = p.h.chan, owner = p.h.sender;
  uint16_t tid = p.h.msgid;
  uint32_t soon = now + ackDelay();
  for (auto& f : facks_) {                                           // the offer is complete: answer now
    if (f.used && f.chan == chan && f.owner == owner && f.tid == tid && (int32_t)(f.due - soon) > 0) f.due = soon;
  }
  int s = findIn(chan, owner, tid);
  if (s < 0) return;
  In& in = in_[s];
  in.lastRx = now;
  if (in.metaSeen) return;
  in.metaSeen = true;
  memcpy(in.name, p.payload, p.plen);
  in.name[p.plen] = 0;
  if (!in.started) {
    in.started = true;
    emitIn((uint8_t)s, FE_START, FR_NONE);
  }
}

void FileEngine::onData(uint32_t now, const Plain& p) {
  if (p.plen < 3 || p.plen > MAX_PAYLOAD) return;
  uint32_t chan = p.h.chan, owner = p.h.sender;
  uint16_t tid = p.h.msgid;
  uint16_t raw = get16(p.payload);
  bool poll = (raw & 0x8000) != 0;
  uint16_t idx = raw & 0x7FFF;

  int s = findIn(chan, owner, tid);
  if (s < 0) {
    if (poll && wasDone(chan, owner, tid, nullptr)) scheduleFack(-1, chan, owner, tid, 1, now + ackDelay());
    return;
  }
  In& in = in_[s];
  in.lastRx = now;
  if (in.complete || in.failed) {                                    // finished: repeat the verdict when asked
    if (poll) scheduleFack((int8_t)s, chan, owner, tid, 0, now + ackDelay());
    return;
  }
  if (idx >= in.nchunks || (size_t)(p.plen - 2) != chunkLen(in.size, idx)) return;

  if (!bitGet(in.have, idx)) {
    if (!hk_.writeIn(hk_.user, (uint8_t)s, (uint32_t)idx * FILE_CHUNK, p.payload + 2, p.plen - 2u)) {
      emitIn((uint8_t)s, FE_FAILED, FR_STORAGE);
      in.failed = true;
      scheduleFack(-1, chan, owner, tid, 3, now + ackDelay());
      releaseIn((uint8_t)s, FR_NONE);
      return;
    }
    bitSet(in.have, idx);
    in.haveCount++;
    while (in.base < in.nchunks && bitGet(in.have, in.base)) in.base++;
    if (!in.started) {
      in.started = true;
      emitIn((uint8_t)s, FE_START, FR_NONE);
    }
    if (in.haveCount == in.nchunks) {
      if (hk_.verifyIn(hk_.user, (uint8_t)s, in.hash)) {
        in.complete = true;
        rememberDone(in);
        emitIn((uint8_t)s, FE_DONE, FR_NONE);
      } else {
        in.failed = true;
        emitIn((uint8_t)s, FE_FAILED, FR_CORRUPT);
      }
      if (!in.passive) scheduleFack((int8_t)s, chan, owner, tid, 0, now + ackDelay());
      return;
    }
    emitIn((uint8_t)s, FE_PROGRESS, FR_NONE);
  }
  if (poll && !in.passive) scheduleFack((int8_t)s, chan, owner, tid, 0, now + ackDelay());
}

void FileEngine::onFack(uint32_t, const Plain& p) {
  if (p.plen != FACK_LEN) return;
  uint32_t owner = get32(p.payload);
  uint16_t base = get16(p.payload + 4);
  uint32_t bitmap = get32(p.payload + 6);
  uint8_t status = p.payload[10];
  uint16_t tid = p.h.msgid;

  if (owner != self_) {                                              // someone else's transfer: we overheard the answer
    int s = findIn(p.h.chan, owner, tid);
    if (s >= 0) in_[s].passive = true;                               // the partner exists: stay silent
    cancelFack(p.h.chan, owner, tid);
    return;
  }

  Out& o = out_;
  if (!o.used || o.tid != tid || o.chan != p.h.chan) return;
  if (o.partner != 0 && o.partner != p.h.sender) return;
  o.partner = p.h.sender;                                            // the first station that answers is the partner
  if (status == 1) {
    o.ackedCount = o.nchunks;
    emitOut(FE_DONE, FR_NONE);
    o.used = false;
    return;
  }
  if (status == 2) { failOut(FR_CORRUPT); return; }
  if (status == 3) { failOut(FR_REJECTED); return; }
  if (status != 0 || base > o.nchunks) return;

  // the receiver is the authority on what it holds: rebuild the picture from its report
  memset(o.acked, 0, sizeof(o.acked));
  o.ackedCount = 0;
  for (uint16_t i = 0; i < base; i++) { bitSet(o.acked, i); o.ackedCount++; }
  for (uint8_t k = 0; k < 32; k++) {
    uint32_t idx = (uint32_t)base + 1 + k;
    if (((bitmap >> k) & 1) && idx < o.nchunks) { bitSet(o.acked, (uint16_t)idx); o.ackedCount++; }
  }
  o.base = base;
  o.tries = 0;
  emitOut(FE_PROGRESS, FR_NONE);
  planWindow();
}

// ---------------------------------------------------------------------------
void FileEngine::tick(uint32_t now) {
  Out& o = out_;
  if (o.used) {
    if (now - o.born > FILE_MAX_AGE_MS) {
      failOut(FR_AGE);
    } else if ((o.state == OS_WAIT_OFFER || o.state == OS_WAIT_ACK) && due(now, o.deadline)) {
      if (++o.tries > FILE_TRIES) {
        failOut(FR_RETRIES);
      } else if (o.state == OS_WAIT_OFFER) {
        o.state = OS_OFFER;                                          // nobody answered: offer again
      } else if (o.tries >= 2 && o.partner != 0) {                   // the partner is silent (it may have heard another station
        o.partner = 0;                                               // answer first and stepped back): offer again, anyone may answer
        o.state = OS_OFFER;
      } else {                                                       // no answer to the window: probe with the first missing chunk
        o.win[0] = o.base < o.nchunks ? o.base : (uint16_t)(o.nchunks - 1);
        o.winLen = 1;
        o.winPos = 0;
        o.state = OS_WINDOW;
      }
    }
  }
  for (uint8_t i = 0; i < FILE_MAX_IN; i++) {
    if (in_[i].used && !in_[i].complete && !in_[i].failed && now - in_[i].lastRx > FILE_IN_IDLE_MS) releaseIn(i, FR_AGE);
  }
}

void FileEngine::dropChannel(uint32_t chan, uint32_t) {
  if (out_.used && out_.chan == chan) failOut(FR_CANCELLED);
  for (uint8_t i = 0; i < FILE_MAX_IN; i++) {
    if (in_[i].used && in_[i].chan == chan) releaseIn(i, FR_CANCELLED);
  }
  for (auto& f : facks_) {
    if (f.used && f.chan == chan) f.used = false;
  }
}

// ---------------------------------------------------------------------------
// persistence of partial incoming transfers
// ---------------------------------------------------------------------------
bool FileEngine::takeDirty(uint8_t& slot) {
  for (uint8_t i = 0; i < FILE_MAX_IN; i++) {
    if (in_[i].used && in_[i].dirty) {
      in_[i].dirty = false;
      slot = i;
      return true;
    }
  }
  return false;
}

size_t FileEngine::exportIn(uint8_t slot, uint8_t* buf, size_t max) const {
  if (slot >= FILE_MAX_IN) return 0;
  const In& in = in_[slot];
  if (!in.used || in.complete || in.failed || !in.metaSeen) return 0;
  size_t nameLen = strlen(in.name);
  size_t bm = (in.nchunks + 7u) / 8u;
  size_t need = 1 + 4 + 4 + 2 + 1 + 4 + FILE_HASH + 1 + nameLen + bm;
  if (max < need) return 0;
  size_t o = 0;
  buf[o++] = 1;                                                      // format version
  put32(buf + o, in.chan); o += 4;
  put32(buf + o, in.sender); o += 4;
  put16(buf + o, in.tid); o += 2;
  buf[o++] = in.kind;
  put32(buf + o, in.size); o += 4;
  memcpy(buf + o, in.hash, FILE_HASH); o += FILE_HASH;
  buf[o++] = (uint8_t)nameLen;
  memcpy(buf + o, in.name, nameLen); o += nameLen;
  memcpy(buf + o, in.have, bm); o += bm;
  return o;
}

bool FileEngine::importIn(const uint8_t* buf, size_t len, uint8_t& slotOut) {
  const size_t fixed = 1 + 4 + 4 + 2 + 1 + 4 + FILE_HASH + 1;
  if (len < fixed || buf[0] != 1) return false;
  size_t o = 1;
  uint32_t chan = get32(buf + o); o += 4;
  uint32_t sender = get32(buf + o); o += 4;
  uint16_t tid = get16(buf + o); o += 2;
  uint8_t kind = buf[o++];
  uint32_t size = get32(buf + o); o += 4;
  const uint8_t* hash = buf + o; o += FILE_HASH;
  size_t nameLen = buf[o++];
  if (kind > FK_VOICE || size == 0 || size > FILE_MAX || nameLen == 0 || nameLen > FILE_NAME_MAX) return false;
  uint16_t n = chunksFor(size);
  size_t bm = (n + 7u) / 8u;
  if (len != fixed + nameLen + bm) return false;

  int slot = findIn(chan, sender, tid);
  if (slot < 0) slot = freeSlot(0);
  In& in = in_[slot];
  memset(&in, 0, sizeof(in));
  in.used = true;
  in.metaSeen = true;
  in.started = true;
  in.chan = chan;
  in.sender = sender;
  in.tid = tid;
  in.kind = kind;
  in.size = size;
  in.nchunks = n;
  memcpy(in.hash, hash, FILE_HASH);
  memcpy(in.name, buf + o, nameLen); o += nameLen;
  in.name[nameLen] = 0;
  memcpy(in.have, buf + o, bm);
  for (uint16_t i = n; i < bm * 8; i++) in.have[i >> 3] &= (uint8_t)~(1u << (i & 7));      // ignore stray bits
  for (uint16_t i = 0; i < n; i++) if (bitGet(in.have, i)) in.haveCount++;
  while (in.base < n && bitGet(in.have, in.base)) in.base++;
  if (in.haveCount == n) {                                           // cannot be a partial transfer
    in.used = false;
    return false;
  }
  slotOut = (uint8_t)slot;
  return true;
}

}  // namespace rcp
