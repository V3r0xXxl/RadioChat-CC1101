#include "protocol.h"

#include <Preferences.h>
#include <esp_system.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

#include "channels.h"
#include "crypto.h"
#include "envelope.h"
#include "filexfer.h"
#include "history.h"
#include "proto_core.h"
#include "radio.h"
#include "state.h"
#include "websocket.h"

namespace {

constexpr uint8_t  MAX_PENDING = 12;
constexpr uint8_t  MAX_NAMES = 16;
constexpr uint8_t  LBT_MAX_TRIES = 10;
constexpr uint32_t COUNTER_STEP = 256;
constexpr uint32_t SAVE_PEERS_MS = 30000;
constexpr uint32_t TYPING_MIN_GAP_MS = 10000;    // at most one "typing" per channel in this time
constexpr uint32_t TYPING_TTL_MS = 4000;         // a "typing" that could not go out in time is dropped
constexpr uint32_t READ_TTL_MS = 60000;
constexpr uint32_t TYPING_DUTY_LIMIT_PERCENT = 50;   // no "typing" when more than half of the legal air time is used

struct SubmitReq {
  char chId[9];
  char cid[17];
  uint8_t data[rcp::MAX_TEXT];        // envelope + text (see envelope.h)
  uint8_t len;
  bool react;                         // a reaction: no history entry, no per-message status for the phone
  uint32_t reactFrom;
  uint16_t reactMid;
  uint32_t clientId;
  uint32_t histId;
};

enum CtlType : uint8_t { CTL_DROP_CHANNEL, CTL_ANNOUNCE, CTL_READ, CTL_TYPING };
struct CtlReq {
  CtlType type;
  uint32_t chan;
  uint32_t author;                    // READ
  uint16_t mid;
};

struct Pending {
  bool used;
  bool react;
  uint32_t handle;
  uint32_t histId;
  uint32_t reactFrom;
  uint16_t reactMid;
  char chId[9];
  char cid[17];
};

struct PeerName {
  bool used;
  uint32_t chan, sender;
  uint32_t heard;                     // millis() of the last packet from this station
  char name[rcp::MAX_NAME + 1];       // "" until the station announced itself
};

rcp::Engine s_eng;
QueueHandle_t s_subQ = nullptr;
QueueHandle_t s_ctlQ = nullptr;
Preferences s_prefs;
bool s_prefsOpen = false;
bool s_begun = false;

Pending s_pend[MAX_PENDING];
PeerName s_names[MAX_NAMES];                   // guarded by Lock: also read by the WebSocket task (contacts)
uint32_t s_typingSent[RC_MAX_CHANNELS];
uint32_t s_typingChan[RC_MAX_CHANNELS];
uint32_t s_handleSeq = 1;
uint32_t s_counter = 0;
uint32_t s_counterHwm = 0;
uint8_t s_lbtTries = 0;
uint32_t s_lastTick = 0;
uint32_t s_lastChan = 0;
uint32_t s_lastSave = 0;
uint32_t s_lastMirror = 0;
bool s_counterExhausted = false;

// ---------------------------------------------------------------------------
void chanHex(uint32_t num, char out[9]) { snprintf(out, 9, "%08x", (unsigned)num); }

uint32_t nextCounter() {
  if (s_counter >= 0xFFFFFF00UL) {          // never wrap: a repeated counter would repeat a nonce
    s_counterExhausted = true;
    return 0;
  }
  if (s_counter >= s_counterHwm) {
    s_counterHwm = s_counter + COUNTER_STEP;
    if (s_prefsOpen) s_prefs.putUInt("ctr", s_counterHwm);   // reserved ahead: survives power loss
  }
  return ++s_counter;
}

// A device that restarts continues from the reserved high-water mark, so no counter (= no
// AES-GCM nonce) is ever used twice with the same key.
void loadCounter() {
  s_counter = s_prefsOpen ? s_prefs.getUInt("ctr", 0) : 0;
  s_counterHwm = s_counter;
}

bool profileOf(const Channel& c, RadioProfile& p) {
  p.freqKHz = c.freqKHz;
  p.rate = c.rate;
  p.power = c.power;
  return true;
}

bool sameProfile(const RadioProfile& a, const RadioProfile& b) {
  return a.freqKHz == b.freqKHz && a.rate == b.rate && a.power == b.power;
}

// Copies the name into `out`; the short id when the station has not announced itself.
void copySenderName(uint32_t chan, uint32_t sender, char* out, size_t n) {
  Lock l;
  for (auto& e : s_names) {
    if (e.used && e.chan == chan && e.sender == sender && e.name[0]) {
      strlcpy(out, e.name, n);
      return;
    }
  }
  snprintf(out, n, "%04x", (unsigned)(sender & 0xFFFF));
}

PeerName* peerSlot(uint32_t chan, uint32_t sender) {       // caller holds the Lock
  PeerName* free_ = nullptr;
  PeerName* oldest = nullptr;
  for (auto& e : s_names) {
    if (e.used && e.chan == chan && e.sender == sender) return &e;
    if (!e.used) { if (!free_) free_ = &e; }
    else if (!oldest || (int32_t)(oldest->heard - e.heard) > 0) oldest = &e;
  }
  PeerName* s = free_ ? free_ : oldest;
  memset(s, 0, sizeof(*s));
  s->used = true;
  s->chan = chan;
  s->sender = sender;
  return s;
}

void touchPeer(uint32_t chan, uint32_t sender) {
  Lock l;
  peerSlot(chan, sender)->heard = millis();
}

bool channelFlags(uint32_t chan, bool& rcpt, bool& typ, bool& dm) {
  Channel c;
  if (!channelFindNum(chan, c)) return false;
  rcpt = c.rcpt;
  typ = c.typ;
  dm = c.dm;
  return true;
}

uint32_t selfId() {
  Lock l;
  return (uint32_t)strtoul(g_state.deviceId, nullptr, 16);
}

// ---------------------------------------------------------------------------
// engine hooks
// ---------------------------------------------------------------------------
uint32_t hkRandom(void*) { return esp_random(); }
uint32_t hkAirMs(void*, size_t wire) { return radioAirMs(wire); }

void hkDeliver(void*, uint32_t chan, uint32_t sender, uint16_t mid, const uint8_t* data, size_t len) {
  rcp::Envelope e;
  if (!rcp::envParse(data, len, e)) return;                      // authenticated, but not a message of ours: drop
  touchPeer(chan, sender);
  char chId[9];
  chanHex(chan, chId);
  char name[rcp::MAX_NAME + 1];
  copySenderName(chan, sender, name, sizeof(name));
  char from[9];
  chanHex(sender, from);

  if (e.kind == rcp::EK_REACT) {
    bool rcpt, typ, dm;
    if (!channelFlags(chan, rcpt, typ, dm)) return;
    historyAddReaction(chId, e.refSender, e.refMid, sender, e.code);
    char tf[9];
    chanHex(e.refSender, tf);
    wsNotifyReaction(chId, tf, e.refMid, from, name, e.code);
    return;
  }

  char msg[rcp::MAX_TEXT + 1];
  memcpy(msg, e.text, e.textLen);
  msg[e.textLen] = 0;
  if (!textValid(msg, rcp::MAX_TEXT, true)) return;              // authenticated, but not valid text: drop
  MsgMeta meta;
  memset(&meta, 0, sizeof(meta));
  meta.from = sender;
  meta.mid = mid;
  meta.hasReply = e.hasRef;
  meta.replyFrom = e.refSender;
  meta.replyMid = e.refMid;
  int64_t ts = historyNowMs();
  uint32_t id = historyAddIn(chId, name, msg, ts, &meta);
  stateSetLast(name, msg);
  char rf[9] = {0};
  if (e.hasRef) chanHex(e.refSender, rf);
  wsNotifyIncoming(chId, from, name, msg, id, ts, mid, e.hasRef ? rf : nullptr, e.refMid);
}

void hkCtrl(void*, uint32_t chan, uint32_t sender, const uint8_t* data, size_t len) {
  rcp::Ctrl c;
  if (!rcp::ctrlParse(data, len, c)) return;
  bool rcpt, typ, dm;
  if (!channelFlags(chan, rcpt, typ, dm)) return;
  touchPeer(chan, sender);
  char chId[9], from[9], name[rcp::MAX_NAME + 1];
  chanHex(chan, chId);
  chanHex(sender, from);
  copySenderName(chan, sender, name, sizeof(name));
  if (c.sub == rcp::CS_READ) {
    if (!rcpt || c.author != selfId()) return;                   // receipts are off here, or it is about somebody else's message
    historyAddRead(chId, sender, c.mid);
    wsNotifyRead(chId, from, c.mid);
  } else if (c.sub == rcp::CS_TYPING) {
    if (!typ) return;
    wsNotifyTyping(chId, from, name);
  }
}

void hkStatus(void*, uint32_t handle, rcp::Status st, rcp::Reason why) {
  for (auto& p : s_pend) {
    if (!p.used || p.handle != handle) continue;
    if (p.react) {
      if (st == rcp::ST_FAILED) wsNotifyReactFailed(p.chId, p.reactFrom, p.reactMid);
      if (st != rcp::ST_SENT) p.used = false;
      return;
    }
    const char* s = st == rcp::ST_SENT ? "sent" : (st == rcp::ST_DELIVERED ? "delivered" : "failed");
    const char* r = "";
    if (st == rcp::ST_FAILED) r = why == rcp::R_RETRIES ? "retries" : (why == rcp::R_AGE ? "age" : "channel");
    historySetStatus(p.chId, p.histId,
                     st == rcp::ST_SENT ? HS_SENT : (st == rcp::ST_DELIVERED ? HS_DELIVERED : HS_FAILED));
    wsNotifyStatus(p.cid, s, "radio", r);
    if (st != rcp::ST_SENT) p.used = false;
    return;
  }
}

void hkPeer(void*, uint32_t chan, uint32_t sender, const uint8_t* name, size_t len) {
  char buf[rcp::MAX_NAME + 1];
  if (len > rcp::MAX_NAME) return;
  memcpy(buf, name, len);
  buf[len] = 0;
  if (!textValid(buf, rcp::MAX_NAME, false)) return;
  Lock l;
  PeerName* slot = peerSlot(chan, sender);
  slot->heard = millis();
  strlcpy(slot->name, buf, sizeof(slot->name));
}

size_t hkName(void*, uint8_t* buf, size_t max) {
  Lock l;
  size_t n = strlen(g_state.name);
  if (n == 0 || n > max) return 0;
  memcpy(buf, g_state.name, n);
  return n;
}

// ---------------------------------------------------------------------------
// channel / profile management
// ---------------------------------------------------------------------------
bool desiredProfile(RadioProfile& out) {
  uint32_t chan;
  Channel c;
  if ((s_eng.pendingChannel(chan) || fxPendingChannel(chan)) && channelFindNum(chan, c)) return profileOf(c, out);
  char sel[9];
  {
    Lock l;
    strlcpy(sel, g_state.selId, sizeof(sel));
  }
  if (sel[0] && channelFindCopy(sel, c)) return profileOf(c, out);
  return false;
}

void refreshChannels(uint32_t now) {
  uint32_t ids[RC_MAX_CHANNELS];
  bool active[RC_MAX_CHANNELS];
  uint8_t n = 0;
  const RadioProfile& cur = radioProfile();
  for (uint8_t i = 0; i < channelsCount() && n < RC_MAX_CHANNELS; i++) {
    Channel c;
    if (!channelCopy(i, c)) continue;
    RadioProfile p;
    profileOf(c, p);
    ids[n] = channelIdNum(c.id);
    active[n] = sameProfile(p, cur);
    n++;
  }
  s_eng.setChannels(ids, active, n, now);
}

void savePeers() {
  if (!s_prefsOpen || !s_eng.peersDirty()) return;
  uint8_t buf[rcp::MAX_PEERS * rcp::PEER_RECORD];
  size_t n = s_eng.exportPeers(buf, sizeof(buf));
  s_prefs.putBytes("peers", buf, n);
  s_eng.clearPeersDirty();
}

void handleRx(uint32_t now, const uint8_t* buf, size_t len, int16_t rssi, uint8_t lqi) {
  rcp::Header h;
  if (!rcp::parseHeader(buf, len, h)) return;                    // not ours at all
  Channel c;
  if (!channelFindNum(h.chan, c)) return;                        // a channel we are not in
  rcp::Plain p;
  if (!cryptoOpen(buf, len, c.key, p)) {
    Lock l;
    g_state.radio.auth++;
    return;
  }
  {
    Lock l;
    g_state.radio.rssi = rssi;
    g_state.radio.lqi = lqi;
  }
  if (s_eng.onRx(now, p) && p.h.type >= rcp::T_FOFFER && p.h.type <= rcp::T_FACK) fxOnRx(now, p);   // file packets: replay-checked above
}

bool dutyHeadroom(uint32_t percentLimit) {
  Lock l;
  return g_state.radio.dutyBudget == 0 ||
         (uint64_t)g_state.radio.dutyUsed * 100 <= (uint64_t)g_state.radio.dutyBudget * percentLimit;
}

void sendCtrlRead(uint32_t now, const CtlReq& r) {
  uint8_t buf[rcp::CTRL_READ_LEN];
  size_t n = rcp::ctrlBuildRead(buf, sizeof(buf), r.author, r.mid);
  if (n) s_eng.submitCtrl(r.chan, buf, n, 0, READ_TTL_MS, now);      // a full queue just drops it: the next marker covers it
}

void sendCtrlTyping(uint32_t now, uint32_t chan) {
  Channel c;
  if (!channelFindNum(chan, c)) return;
  RadioProfile want;
  profileOf(c, want);
  if (!sameProfile(want, radioProfile())) return;                    // never retune the radio just to say "typing"
  if (!dutyHeadroom(TYPING_DUTY_LIMIT_PERCENT)) return;
  uint8_t slot = RC_MAX_CHANNELS;
  for (uint8_t i = 0; i < RC_MAX_CHANNELS; i++) {
    if (s_typingChan[i] == chan) { slot = i; break; }
  }
  if (slot == RC_MAX_CHANNELS) {
    slot = 0;
    for (uint8_t i = 0; i < RC_MAX_CHANNELS; i++) {
      if ((int32_t)(s_typingSent[slot] - s_typingSent[i]) > 0) slot = i;
    }
    s_typingChan[slot] = chan;
    s_typingSent[slot] = now - TYPING_MIN_GAP_MS;
  }
  if (now - s_typingSent[slot] < TYPING_MIN_GAP_MS) return;
  uint8_t buf[rcp::CTRL_TYPING_LEN];
  size_t n = rcp::ctrlBuildTyping(buf, sizeof(buf));
  if (n && s_eng.submitCtrl(chan, buf, n, rcp::CS_TYPING, TYPING_TTL_MS, now) == 0) s_typingSent[slot] = now;
}

void drainControl(uint32_t now) {
  CtlReq r;
  while (xQueueReceive(s_ctlQ, &r, 0) == pdTRUE) {
    if (r.type == CTL_DROP_CHANNEL) {
      s_eng.dropChannel(r.chan, now);
      fxDropChannel(r.chan, now);
    }
    else if (r.type == CTL_ANNOUNCE) s_eng.requestAnnounce(now);
    else if (r.type == CTL_READ) sendCtrlRead(now, r);
    else if (r.type == CTL_TYPING) sendCtrlTyping(now, r.chan);
  }
}

void feedQueue(uint32_t now) {
  SubmitReq r;
  while (xQueuePeek(s_subQ, &r, 0) == pdTRUE) {
    uint32_t chan = channelIdNum(r.chId);
    uint32_t handle = s_handleSeq++;
    uint16_t mid = 0;
    int res = s_eng.submit(chan, r.data, r.len, handle, now, &mid);
    if (res == -1) {                                              // engine full: try again later
      s_handleSeq--;
      return;
    }
    xQueueReceive(s_subQ, &r, 0);
    if (res != 0) {
      if (!r.react) {
        historySetStatus(r.chId, r.histId, HS_FAILED);
        wsNotifyStatus(r.cid, "failed", "radio", "bad_text");
      } else {
        wsNotifyReactFailed(r.chId, r.reactFrom, r.reactMid);
      }
      continue;
    }
    if (!r.react) {
      historySetMid(r.chId, r.histId, mid);
      wsNotifyMid(r.cid, mid);
    }
    for (auto& p : s_pend) {
      if (p.used) continue;
      p.used = true;
      p.react = r.react;
      p.handle = handle;
      p.histId = r.histId;
      p.reactFrom = r.reactFrom;
      p.reactMid = r.reactMid;
      strlcpy(p.chId, r.chId, sizeof(p.chId));
      strlcpy(p.cid, r.cid, sizeof(p.cid));
      break;
    }
  }
}

void transmitStep(uint32_t now) {
  if (radioTxActive() || s_counterExhausted) return;
  rcp::Plain p;
  bool fromFile = false;
  if (!s_eng.peek(now, p)) {                                      // texts and acknowledgements first
    if (!fxPeek(now, p, s_eng.idle())) return;                    // file data only while no text is waiting
    fromFile = true;
  }
  auto defer = [&](uint32_t until) {
    if (fromFile) fxDefer(until);
    else s_eng.defer(until);
  };

  Channel c;
  if (!channelFindNum(p.h.chan, c)) {                             // channel deleted meanwhile
    s_eng.dropChannel(p.h.chan, now);
    fxDropChannel(p.h.chan, now);
    return;
  }
  RadioProfile want;
  profileOf(c, want);
  if (!sameProfile(want, radioProfile())) {                       // wait until the radio is retuned
    defer(now + 100);
    return;
  }
  size_t wire = rcp::wireLength(p.plen);
  uint32_t air = radioAirMs(wire);
  uint32_t retry = 0;
  if (!radioDutyAllows(air, &retry)) {                            // legal duty cycle exhausted
    if (fromFile) fxDutyWait(true);
    defer(now + (retry > 30000 ? 30000 : retry));
    return;
  }
  if (radioChannelBusy() && s_lbtTries < LBT_MAX_TRIES) {         // listen before talk
    s_lbtTries++;
    defer(now + 30 + (esp_random() % 300));
    return;
  }
  p.h.counter = nextCounter();
  uint8_t out[rcp::MAX_PACKET];
  size_t outLen = 0;
  if (p.h.counter == 0 || !cryptoSeal(p, c.key, out, &outLen) || !radioStartTx(out, outLen)) {
    defer(now + 200);
    return;
  }
  s_lbtTries = 0;
  if (fromFile) fxCommit(now);
  else s_eng.commit(now);
}

void mirrorStats(uint32_t now) {
  if (now - s_lastMirror < 500) return;
  s_lastMirror = now;
  radioDutyStats();
  Lock l;
  g_state.radio.sent = s_eng.stats.txPackets;
  g_state.radio.recv = s_eng.stats.rxPackets;
  g_state.radio.lost = s_eng.stats.lost;
  g_state.radio.replays = s_eng.stats.replays;
  g_state.radio.retries = s_eng.stats.retries;
}

}  // namespace

// ---------------------------------------------------------------------------
const char* protocolPeerName(uint32_t chan, uint32_t sender, char* fallback, size_t n) {
  copySenderName(chan, sender, fallback, n);
  return fallback;
}

void protocolPeersToJson(JsonArray out) {
  Lock l;
  uint32_t now = millis();
  for (auto& e : s_names) {
    if (!e.used) continue;
    char ch[9], from[9];
    chanHex(e.chan, ch);
    chanHex(e.sender, from);
    JsonObject o = out.add<JsonObject>();
    o["ch"] = ch;
    o["from"] = from;
    if (e.name[0]) o["name"] = e.name;
    o["ago"] = (now - e.heard) / 1000;
  }
}

void protocolBegin() {
  s_subQ = xQueueCreate(6, sizeof(SubmitReq));
  s_ctlQ = xQueueCreate(12, sizeof(CtlReq));
  s_prefsOpen = s_prefs.begin("rcp", false);      // NOT erased by a factory reset: counters must never go back
  loadCounter();

  rcp::Hooks hk{};
  hk.user = nullptr;
  hk.random = hkRandom;
  hk.airMs = hkAirMs;
  hk.onDeliver = hkDeliver;
  hk.onCtrl = hkCtrl;
  hk.onStatus = hkStatus;
  hk.onPeer = hkPeer;
  hk.getName = hkName;
  uint32_t self;
  {
    Lock l;
    self = (uint32_t)strtoul(g_state.deviceId, nullptr, 16);
  }
  s_eng.init(hk, self);
  fxBegin(self);
  if (s_prefsOpen) {
    uint8_t buf[rcp::MAX_PEERS * rcp::PEER_RECORD];
    size_t n = s_prefs.getBytes("peers", buf, sizeof(buf));
    s_eng.importPeers(buf, n);
  }
  s_begun = true;
  refreshChannels(millis());
}

const char* protocolSubmit(const char* chId, const char* text, const char* cid, uint32_t clientId,
                           uint32_t histId, uint32_t replyFrom, uint16_t replyMid) {
  if (!s_begun || !radioReady()) return "no_radio";
  if (channelIdNum(chId) == 0) return "no_channel";
  bool reply = replyFrom != 0 && replyMid != 0;
  size_t limit = reply ? rcp::ENV_TEXT_MAX_REPLY : rcp::ENV_TEXT_MAX;
  if (!text || !textValid(text, limit, true)) return "bad_text";
  SubmitReq r;
  memset(&r, 0, sizeof(r));
  strlcpy(r.chId, chId, sizeof(r.chId));
  strlcpy(r.cid, cid ? cid : "", sizeof(r.cid));
  r.len = (uint8_t)rcp::envBuildText(r.data, sizeof(r.data), (const uint8_t*)text, strlen(text), reply, replyFrom, replyMid);
  if (r.len == 0) return "bad_text";
  r.clientId = clientId;
  r.histId = histId;
  return xQueueSend(s_subQ, &r, 0) == pdTRUE ? nullptr : "busy";
}

const char* protocolReact(const char* chId, uint32_t targetFrom, uint16_t targetMid, uint8_t code) {
  if (!s_begun || !radioReady()) return "no_radio";
  if (channelIdNum(chId) == 0) return "no_channel";
  if (targetFrom == 0 || targetMid == 0 || code > rcp::REACT_COUNT) return "bad_json";
  SubmitReq r;
  memset(&r, 0, sizeof(r));
  strlcpy(r.chId, chId, sizeof(r.chId));
  r.len = (uint8_t)rcp::envBuildReact(r.data, sizeof(r.data), targetFrom, targetMid, code);
  r.react = true;
  r.reactFrom = targetFrom;
  r.reactMid = targetMid;
  return xQueueSend(s_subQ, &r, 0) == pdTRUE ? nullptr : "busy";
}

const char* protocolSendRead(const char* chId, uint32_t author, uint16_t mid) {
  if (!s_begun || !radioReady()) return "no_radio";
  Channel c;
  if (!channelFindCopy(chId, c)) return "no_channel";
  if (!c.rcpt) return nullptr;                                   // receipts are switched off: silently nothing
  if (author == 0 || mid == 0) return "bad_json";
  CtlReq r{CTL_READ, channelIdNum(chId), author, mid};
  return xQueueSend(s_ctlQ, &r, 0) == pdTRUE ? nullptr : "busy";
}

const char* protocolSendTyping(const char* chId) {
  if (!s_begun || !radioReady()) return "no_radio";
  Channel c;
  if (!channelFindCopy(chId, c)) return "no_channel";
  if (!c.typ) return nullptr;
  CtlReq r{CTL_TYPING, channelIdNum(chId), 0, 0};
  return xQueueSend(s_ctlQ, &r, 0) == pdTRUE ? nullptr : "busy";
}

void protocolChannelRemoved(const char* chId) {
  if (!s_begun) return;
  CtlReq r{CTL_DROP_CHANNEL, channelIdNum(chId), 0, 0};
  xQueueSend(s_ctlQ, &r, 0);
}

void protocolNameChanged() {
  if (!s_begun) return;
  CtlReq r{CTL_ANNOUNCE, 0, 0, 0};
  xQueueSend(s_ctlQ, &r, 0);
}

void protocolLoop(uint32_t now) {
  if (!s_begun) return;

  // 1. radio events
  if (radioReady()) {
    for (uint8_t guard = 0; guard < 4; guard++) {
      uint8_t buf[64];
      size_t len = 0;
      int16_t rssi = 0;
      uint8_t lqi = 0;
      RadioEvent ev = radioPoll(buf, len, rssi, lqi);
      if (ev == EV_NONE) break;
      if (ev == EV_RX) handleRx(now, buf, len, rssi, lqi);
    }
  }

  // 2. commands from other tasks, then new outgoing messages
  drainControl(now);
  feedQueue(now);

  // 3. timers, channel list, radio profile
  if (now - s_lastTick >= 50) {
    s_lastTick = now;
    s_eng.tick(now);
    fxLoop(now);
  }
  if (g_channelsChanged || now - s_lastChan >= 1000) {
    s_lastChan = now;
    RadioProfile want;
    if (radioReady() && desiredProfile(want) && !radioTxActive()) radioTune(want);
    refreshChannels(now);
  }

  // 4. transmit
  if (radioReady()) transmitStep(now);

  // 5. housekeeping
  if (now - s_lastSave >= SAVE_PEERS_MS) {
    s_lastSave = now;
    savePeers();
  }
  mirrorStats(now);
}
