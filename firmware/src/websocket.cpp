#include "websocket.h"

#include <ArduinoJson.h>
#include <ESPAsyncWebServer.h>
#include <WiFi.h>
#include <atomic>

#include "board_config.h"
#include "channels.h"
#include "crypto.h"
#include "filexfer.h"
#include "files.h"
#include "proto_core.h"
#include "proto_file.h"
#include "history.h"
#include "envelope.h"
#include "protocol.h"
#include "state.h"
#include "storage.h"
#include "wifi_manager.h"

static const size_t   WS_MAX_FRAME = 1200;
static const uint32_t STATUS_PERIOD_MS = 2000;
static const uint32_t RESTART_DELAY_MS = 1200;
static const size_t   HIST_MAX = 30;

static uint32_t selfIdNum() {
  Lock l;
  return (uint32_t)strtoul(g_state.deviceId, nullptr, 16);
}

static AsyncWebSocket s_ws("/ws");
static uint32_t s_ids[RC_MAX_WS];
static uint8_t  s_nIds = 0;
static uint32_t s_lastStatus = 0;

// ---------------------------------------------------------------------------
// client id bookkeeping
// ---------------------------------------------------------------------------
static bool idAdd(uint32_t id) {
  Lock l;
  if (s_nIds >= RC_MAX_WS) return false;
  s_ids[s_nIds++] = id;
  g_state.wsClients = s_nIds;
  return true;
}

static void idRemove(uint32_t id) {
  Lock l;
  for (uint8_t i = 0; i < s_nIds; i++) {
    if (s_ids[i] == id) {
      s_ids[i] = s_ids[--s_nIds];
      break;
    }
  }
  g_state.wsClients = s_nIds;
}

// ---------------------------------------------------------------------------
// sending helpers (never called while holding Lock)
// ---------------------------------------------------------------------------
static void sendTo(uint32_t id, JsonDocument& doc) {
  String s;
  serializeJson(doc, s);
  s_ws.text(id, s);
}

static void sendAll(JsonDocument& doc) {
  if (s_ws.count() == 0) return;
  String s;
  serializeJson(doc, s);
  s_ws.textAll(s);
}

static void sendErr(uint32_t id, const char* code, const char* forType) {
  JsonDocument d;
  d["t"] = "err";
  d["code"] = code;
  d["for"] = forType;
  sendTo(id, d);
}

static void sendOk(uint32_t id, const char* forType, const char* chId = nullptr, bool restart = false) {
  JsonDocument d;
  d["t"] = "ok";
  d["for"] = forType;
  if (chId) d["id"] = chId;
  if (restart) d["restart"] = true;
  sendTo(id, d);
}

static void buildState(JsonDocument& d) {
  Lock l;
  d["t"] = "state";
  d["fw"] = RC_FW_VERSION;
  d["board"] = RC_BOARD_ID;
  d["boardName"] = RC_BOARD_NAME;
  d["stage"] = 4;
  d["proto"] = rcp::VERSION;
  d["id"] = g_state.deviceId;
  d["ssid"] = g_state.ssid;
  d["name"] = g_state.name;
  d["region"] = regionAt(g_state.region)->id;
  d["setupDone"] = g_state.setupDone;
  d["radioReady"] = g_state.radioReady;
  d["radioErr"] = g_state.radio.err;
  d["sel"] = g_state.selId;
  d["maxText"] = rcp::ENV_TEXT_MAX;
  d["maxReply"] = rcp::ENV_TEXT_MAX_REPLY;
  d["reactCount"] = rcp::REACT_COUNT;
  d["fileMax"] = rcp::FILE_MAX;
  d["fileChunk"] = rcp::FILE_CHUNK;
  d["fsFree"] = filesFreeBytes();
  d["fileBusy"] = fxBusy();

  JsonArray regs = d["regions"].to<JsonArray>();
  for (uint8_t i = 0; i < regionCount(); i++) {
    const Region* r = regionAt(i);
    JsonObject ro = regs.add<JsonObject>();
    ro["id"] = r->id;
    ro["name"] = r->name;
    JsonArray bands = ro["bands"].to<JsonArray>();
    for (uint8_t b = 0; b < r->nBands; b++) {
      JsonObject bo = bands.add<JsonObject>();
      bo["min"] = r->bands[b].minKHz;
      bo["max"] = r->bands[b].maxKHz;
      bo["duty"] = r->bands[b].dutyPermille;
      bo["dbm"] = r->bands[b].maxDbm;
    }
  }
  d["margin"] = RC_BAND_MARGIN_KHZ;
  JsonArray rates = d["rates"].to<JsonArray>();
  for (uint8_t i = 0; i < rateCount(); i++) rates.add(rateAt(i));
  JsonArray powers = d["powers"].to<JsonArray>();
  for (uint8_t i = 0; i < powerCount(); i++) powers.add(powerAt(i));
  channelsToJson(d["channels"].to<JsonArray>());
}

void wsBroadcastState() {
  JsonDocument d;
  buildState(d);
  sendAll(d);
}

void wsBroadcastChannels() {
  JsonDocument d;
  d["t"] = "ch.list";
  {
    Lock l;
    d["sel"] = g_state.selId;
  }
  channelsToJson(d["channels"].to<JsonArray>());
  sendAll(d);
}

static void sendStatus() {
  JsonDocument d;
  d["t"] = "status";
  d["up"] = millis() / 1000;
  d["heap"] = ESP.getFreeHeap();
  d["clients"] = wifiStationCount();
  JsonObject r = d["radio"].to<JsonObject>();
  {
    Lock l;
    r["ready"] = g_state.radioReady;
    r["err"] = g_state.radio.err;
    r["freq"] = g_state.radio.freqKHz;
    r["rssi"] = g_state.radio.rssi;
    r["lqi"] = g_state.radio.lqi;
    r["sent"] = g_state.radio.sent;
    r["recv"] = g_state.radio.recv;
    r["lost"] = g_state.radio.lost;
    r["crc"] = g_state.radio.crc;
    r["auth"] = g_state.radio.auth;
    r["replays"] = g_state.radio.replays;
    r["retries"] = g_state.radio.retries;
    r["dutyUsed"] = g_state.radio.dutyUsed;
    r["dutyBudget"] = g_state.radio.dutyBudget;
  }
  sendAll(d);
}

void wsNotifyIncoming(const char* chId, const char* fromId, const char* name, const char* text,
                      uint32_t id, int64_t tsMs, uint16_t mid, const char* replyFrom, uint16_t replyMid) {
  JsonDocument d;
  d["t"] = "msg.in";
  d["ch"] = chId;
  d["from"] = fromId;
  d["name"] = name;
  d["text"] = text;
  d["id"] = id;
  d["ts"] = (double)tsMs;
  if (mid) d["mid"] = mid;
  if (replyFrom && replyFrom[0]) {
    d["rf"]["f"] = replyFrom;
    d["rf"]["m"] = replyMid;
  }
  sendAll(d);
}

void wsNotifyMid(const char* cid, uint16_t mid) {
  if (!cid || !cid[0]) return;
  JsonDocument d;
  d["t"] = "msg.mid";
  d["cid"] = cid;
  d["mid"] = mid;
  sendAll(d);
}

void wsNotifyReaction(const char* chId, const char* targetFrom, uint16_t targetMid, const char* byId,
                      const char* byName, uint8_t code) {
  if (s_ws.count() == 0) return;
  JsonDocument d;
  d["t"] = "msg.react";
  d["ch"] = chId;
  d["f"] = targetFrom;
  d["m"] = targetMid;
  d["by"] = byId;
  if (byName && byName[0]) d["name"] = byName;
  d["e"] = code;
  sendAll(d);
}

void wsNotifyRead(const char* chId, const char* byId, uint16_t mid) {
  if (s_ws.count() == 0) return;
  JsonDocument d;
  d["t"] = "msg.read";
  d["ch"] = chId;
  d["by"] = byId;
  d["m"] = mid;
  sendAll(d);
}

void wsNotifyTyping(const char* chId, const char* fromId, const char* name) {
  if (s_ws.count() == 0) return;
  JsonDocument d;
  d["t"] = "typing";
  d["ch"] = chId;
  d["from"] = fromId;
  d["name"] = name;
  sendAll(d);
}

void wsNotifyReactFailed(const char* chId, uint32_t targetFrom, uint16_t targetMid) {
  char tf[9];
  snprintf(tf, sizeof(tf), "%08x", (unsigned)targetFrom);
  // the reaction never reached anybody: take it back here as well, so the screen tells the truth
  historyAddReaction(chId, targetFrom, targetMid, selfIdNum(), 0);
  {
    char name[RC_MAX_NAME + 1], devId[9];
    {
      Lock l;
      strlcpy(name, g_state.name, sizeof(name));
      strlcpy(devId, g_state.deviceId, sizeof(devId));
    }
    wsNotifyReaction(chId, tf, targetMid, devId, name, 0);
  }
  if (s_ws.count() == 0) return;
  JsonDocument d;
  d["t"] = "react.fail";
  d["ch"] = chId;
  d["f"] = tf;
  d["m"] = targetMid;
  sendAll(d);
}

void wsNotifyIncomingFile(const char* chId, const char* fromId, const char* name, const FileRef& f,
                          uint32_t id, int64_t tsMs) {
  JsonDocument d;
  d["t"] = "msg.in";
  d["ch"] = chId;
  d["from"] = fromId;
  d["name"] = name;
  d["text"] = "";
  d["id"] = id;
  d["ts"] = (double)tsMs;
  JsonObject o = d["fl"].to<JsonObject>();
  o["f"] = f.fid;
  o["n"] = f.name;
  o["z"] = f.size;
  o["k"] = f.kind;
  o["x"] = f.tid;
  sendAll(d);
}

void wsNotifyFileProg(const char* chId, const char* fid, bool outgoing, const char* st, uint32_t done,
                      uint32_t total, const char* why, bool waiting) {
  if (s_ws.count() == 0) return;
  JsonDocument d;
  d["t"] = "file.prog";
  d["ch"] = chId;
  d["fid"] = fid;
  d["dir"] = outgoing ? "o" : "i";
  d["st"] = st;
  d["done"] = done;
  d["total"] = total;
  if (why && why[0]) d["why"] = why;
  if (waiting) d["w"] = 1;
  sendAll(d);
}

void wsNotifyStatus(const char* cid, const char* st, const char* via, const char* reason) {
  if (!cid || !cid[0]) return;
  JsonDocument d;
  d["t"] = "msg.status";
  d["cid"] = cid;
  d["st"] = st;
  d["via"] = via;
  if (reason && reason[0]) d["reason"] = reason;
  sendAll(d);
}

// ---------------------------------------------------------------------------
// request helpers
// ---------------------------------------------------------------------------
static bool getU32(JsonVariantConst v, uint32_t& out) {
  if (!v.is<uint32_t>()) return false;
  out = v.as<uint32_t>();
  return true;
}

static bool getInt(JsonVariantConst v, int& out) {
  if (!v.is<int>()) return false;
  out = v.as<int>();
  return true;
}

struct ChannelParams {
  const char* name;
  uint32_t freq;
  uint32_t rate;
  int power;
};

static bool readChannelParams(JsonVariantConst o, ChannelParams& p) {
  p.name = o["name"] | "";
  return getU32(o["freq"], p.freq) && getU32(o["rate"], p.rate) && getInt(o["power"], p.power);
}

static size_t utf8Chars(const char* s) {
  size_t n = 0;
  for (; *s; s++) {
    if (((uint8_t)*s & 0xC0) != 0x80) n++;
  }
  return n;
}

// Optional channel password. absent / "" -> open channel (*pass = nullptr).
// Returns nullptr or an error code.
static const char* readPass(JsonVariantConst o, const char** pass) {
  *pass = nullptr;
  if (o["pass"].isNull()) return nullptr;
  if (!o["pass"].is<const char*>()) return "bad_json";
  const char* p = o["pass"].as<const char*>();
  if (!p[0]) return nullptr;
  if (strlen(p) > CRYPTO_PASS_MAX || utf8Chars(p) < CRYPTO_PASS_MIN) return "weak_pass";
  *pass = p;
  return nullptr;
}

// ---------------------------------------------------------------------------
// channel passwords: the key derivation takes several seconds, so it runs in its own task and
// its result is picked up from wsLoop() (the loop task). Only one derivation at a time.
// ---------------------------------------------------------------------------
enum JobKind : uint8_t { J_CREATE, J_JOIN, J_SETUP };

struct KdfJob {
  JobKind kind;
  uint32_t client;
  char name[RC_MAX_NAME + 1];
  uint32_t freq, rate;
  int power;
  char id[9];                          // join
  uint8_t salt[CRYPTO_SALT_LEN];
  uint8_t kcvWant[CRYPTO_KCV_LEN];     // join: public check value from the share code
  bool dm;                             // create / join: a personal chat
  char devName[RC_MAX_NAME + 1];       // setup
  uint8_t region;
  char apPass[RC_AP_PASS_MAX + 1];
  uint8_t key[CRYPTO_KEY_LEN];
  bool ok;
};

static KdfJob s_job;
static std::atomic<uint8_t> s_jobState{0};     // 0 idle, 1 running, 2 finished

static void kdfDone(void*, bool ok, const uint8_t key[CRYPTO_KEY_LEN]) {
  s_job.ok = ok;
  if (ok) memcpy(s_job.key, key, CRYPTO_KEY_LEN);
  s_jobState.store(2);
}

// Returns false (and sends "busy") if another derivation is running.
static bool startJob(const char* password, const char* forType) {
  if (!cryptoDeriveAsync(password, s_job.salt, kdfDone, nullptr)) {
    sendErr(s_job.client, "busy", forType);
    memset(&s_job, 0, sizeof(s_job));
    s_jobState.store(0);
    return false;
  }
  return true;
}

// Apply the first-run wizard (device name, region, Wi-Fi password, first channel).
static void applySetup(uint32_t id, const char* devName, uint8_t regionIdx, const char* apPass,
                       const ChannelParams& cp, const ChannelSecret* sec) {
  bool restart = false;
  char chId[9] = {0};
  const char* e;
  {
    Lock l;
    strlcpy(g_state.name, devName, sizeof(g_state.name));
    g_state.region = regionIdx;
    if (apPass[0] && strcmp(apPass, g_state.apPass) != 0) {
      strlcpy(g_state.apPass, apPass, sizeof(g_state.apPass));
      restart = true;
    }
    e = channelCreate(cp.name, cp.freq, cp.rate, cp.power, sec, chId);
    if (!e) {
      g_state.setupDone = true;
      storageSaveConfig();
    }
  }
  if (e) return sendErr(id, e, "setup.finish");
  rcBoardSelectBand(regionIs433(regionIdx));
  protocolNameChanged();
  sendOk(id, "setup.finish", chId, restart);
  wsBroadcastState();
  if (restart) stateScheduleRestart(RESTART_DELAY_MS);
}

static void finishJob() {
  KdfJob& j = s_job;
  const char* type = j.kind == J_CREATE ? "ch.create" : (j.kind == J_JOIN ? "ch.join" : "setup.finish");
  if (!j.ok) {
    sendErr(j.client, "kdf_failed", type);
  } else {
    ChannelSecret sec;
    memset(&sec, 0, sizeof(sec));
    sec.hasPass = true;
    memcpy(sec.salt, j.salt, sizeof(sec.salt));
    memcpy(sec.key, j.key, sizeof(sec.key));
    cryptoKcv(sec.key, sec.kcv);
    ChannelParams cp{j.name, j.freq, j.rate, j.power};
    if (j.kind == J_JOIN) {
      // constant-time comparison is not needed: the check value is public
      if (memcmp(sec.kcv, j.kcvWant, sizeof(sec.kcv)) != 0) {
        sendErr(j.client, "bad_password", type);
      } else {
        const char* e = channelJoin(j.id, j.name, j.freq, j.rate, j.power, &sec, j.dm);
        if (e) sendErr(j.client, e, type);
        else sendOk(j.client, type, j.id);
      }
    } else if (j.kind == J_CREATE) {
      char chId[9] = {0};
      const char* e = channelCreate(j.name, j.freq, j.rate, j.power, &sec, chId, j.dm);
      if (e) sendErr(j.client, e, type);
      else sendOk(j.client, type, chId);
    } else {
      applySetup(j.client, j.devName, j.region, j.apPass, cp, &sec);
    }
    memset(&sec, 0, sizeof(sec));
  }
  memset(&s_job, 0, sizeof(s_job));
  s_jobState.store(0);
}

// ---------------------------------------------------------------------------
// request handlers
// ---------------------------------------------------------------------------
static void handleCfgSet(uint32_t id, JsonDocument& d) {
  const char* newName = d["name"].is<const char*>() ? d["name"].as<const char*>() : nullptr;
  const char* newRegion = d["region"].is<const char*>() ? d["region"].as<const char*>() : nullptr;
  const char* newPass = d["apPassword"].is<const char*>() ? d["apPassword"].as<const char*>() : nullptr;

  if (newName && !textValid(newName, RC_MAX_NAME, false)) return sendErr(id, "bad_name", "cfg.set");
  int regionIdx = -1;
  if (newRegion) {
    regionIdx = regionIndex(newRegion);
    if (regionIdx < 0) return sendErr(id, "bad_region", "cfg.set");
    if (!channelsFitRegion((uint8_t)regionIdx)) return sendErr(id, "region_conflict", "cfg.set");
  }
  if (newPass && !wifiApPasswordValid(newPass)) return sendErr(id, "bad_pass", "cfg.set");

  bool restart = false;
  {
    Lock l;
    if (newName) strlcpy(g_state.name, newName, sizeof(g_state.name));
    if (regionIdx >= 0) g_state.region = (uint8_t)regionIdx;
    if (newPass && strcmp(newPass, g_state.apPass) != 0) {
      strlcpy(g_state.apPass, newPass, sizeof(g_state.apPass));
      restart = true;
    }
    storageSaveConfig();
  }
  if (regionIdx >= 0) rcBoardSelectBand(regionIs433((uint8_t)regionIdx));
  if (newName) protocolNameChanged();
  sendOk(id, "cfg.set", nullptr, restart);
  wsBroadcastState();
  if (restart) stateScheduleRestart(RESTART_DELAY_MS);
}

static void handleSetupFinish(uint32_t id, JsonDocument& d) {
  const char* name = d["name"] | "";
  const char* regionId = d["region"] | "";
  const char* apPass = d["apPassword"].is<const char*>() ? d["apPassword"].as<const char*>() : "";
  ChannelParams cp;
  if (!d["channel"].is<JsonObjectConst>() || !readChannelParams(d["channel"].as<JsonVariantConst>(), cp)) {
    return sendErr(id, "bad_json", "setup.finish");
  }
  const char* chPass = nullptr;
  const char* pe = readPass(d["channel"].as<JsonVariantConst>(), &chPass);
  if (pe) return sendErr(id, pe, "setup.finish");
  if (!textValid(name, RC_MAX_NAME, false)) return sendErr(id, "bad_name", "setup.finish");
  int regionIdx = regionIndex(regionId);
  if (regionIdx < 0) return sendErr(id, "bad_region", "setup.finish");
  if (apPass[0] && !wifiApPasswordValid(apPass)) return sendErr(id, "bad_pass", "setup.finish");
  if (!textValid(cp.name, RC_MAX_NAME, false)) return sendErr(id, "bad_name", "setup.finish");
  const char* e = channelParamsCheck((uint8_t)regionIdx, cp.freq, cp.rate, cp.power);
  if (e) return sendErr(id, e, "setup.finish");
  if (!channelsFitRegion((uint8_t)regionIdx) && channelsCount() > 0) {
    return sendErr(id, "region_conflict", "setup.finish");
  }

  if (!chPass) {
    applySetup(id, name, (uint8_t)regionIdx, apPass, cp, nullptr);
    return;
  }
  uint8_t expect = 0;
  if (!s_jobState.compare_exchange_strong(expect, 1)) return sendErr(id, "busy", "setup.finish");
  memset(&s_job, 0, sizeof(s_job));
  s_job.kind = J_SETUP;
  s_job.client = id;
  strlcpy(s_job.name, cp.name, sizeof(s_job.name));
  s_job.freq = cp.freq;
  s_job.rate = cp.rate;
  s_job.power = cp.power;
  strlcpy(s_job.devName, name, sizeof(s_job.devName));
  s_job.region = (uint8_t)regionIdx;
  strlcpy(s_job.apPass, apPass, sizeof(s_job.apPass));
  cryptoRandom(s_job.salt, sizeof(s_job.salt));
  startJob(chPass, "setup.finish");
}

static void handleChCreate(uint32_t id, JsonDocument& d) {
  ChannelParams cp;
  if (!readChannelParams(d.as<JsonVariantConst>(), cp)) return sendErr(id, "bad_json", "ch.create");
  const char* pass = nullptr;
  const char* pe = readPass(d.as<JsonVariantConst>(), &pass);
  if (pe) return sendErr(id, pe, "ch.create");
  if (!pass) {
    char chId[9] = {0};
    const char* e = channelCreate(cp.name, cp.freq, cp.rate, cp.power, nullptr, chId, d["dm"] | false);
    if (e) return sendErr(id, e, "ch.create");
    return sendOk(id, "ch.create", chId);
  }
  // fail fast on bad parameters before spending seconds on the key derivation
  if (channelsCount() >= RC_MAX_CHANNELS) return sendErr(id, "limit", "ch.create");
  if (!textValid(cp.name, RC_MAX_NAME, false)) return sendErr(id, "bad_name", "ch.create");
  uint8_t region;
  {
    Lock l;
    region = g_state.region;
  }
  const char* e = channelParamsCheck(region, cp.freq, cp.rate, cp.power);
  if (e) return sendErr(id, e, "ch.create");

  uint8_t expect = 0;
  if (!s_jobState.compare_exchange_strong(expect, 1)) return sendErr(id, "busy", "ch.create");
  memset(&s_job, 0, sizeof(s_job));
  s_job.kind = J_CREATE;
  s_job.dm = d["dm"] | false;
  s_job.client = id;
  strlcpy(s_job.name, cp.name, sizeof(s_job.name));
  s_job.freq = cp.freq;
  s_job.rate = cp.rate;
  s_job.power = cp.power;
  cryptoRandom(s_job.salt, sizeof(s_job.salt));
  startJob(pass, "ch.create");
}

static void handleChJoin(uint32_t id, JsonDocument& d) {
  ChannelParams cp;
  const char* chId = d["id"] | "";
  if (!readChannelParams(d.as<JsonVariantConst>(), cp)) return sendErr(id, "bad_json", "ch.join");
  const char* pass = nullptr;
  const char* pe = readPass(d.as<JsonVariantConst>(), &pass);
  if (pe) return sendErr(id, pe, "ch.join");
  const char* saltHex = d["salt"].is<const char*>() ? d["salt"].as<const char*>() : nullptr;
  const char* kcvHex = d["kcv"].is<const char*>() ? d["kcv"].as<const char*>() : nullptr;

  if (!saltHex) {                                   // open channel
    const char* e = channelJoin(chId, cp.name, cp.freq, cp.rate, cp.power, nullptr, d["dm"] | false);
    if (e) return sendErr(id, e, "ch.join");
    return sendOk(id, "ch.join", chId);
  }

  uint8_t salt[CRYPTO_SALT_LEN];
  uint8_t kcv[CRYPTO_KCV_LEN];
  if (!hexDecode(saltHex, salt, sizeof(salt)) || !kcvHex || !hexDecode(kcvHex, kcv, sizeof(kcv))) {
    return sendErr(id, "bad_salt", "ch.join");
  }
  if (!pass) return sendErr(id, "need_pass", "ch.join");
  Channel dummy;
  if (channelIdNum(chId) == 0) return sendErr(id, "bad_id", "ch.join");
  if (channelFindCopy(chId, dummy)) return sendErr(id, "exists", "ch.join");
  if (channelsCount() >= RC_MAX_CHANNELS) return sendErr(id, "limit", "ch.join");
  if (!textValid(cp.name, RC_MAX_NAME, false)) return sendErr(id, "bad_name", "ch.join");
  uint8_t region;
  {
    Lock l;
    region = g_state.region;
  }
  const char* e = channelParamsCheck(region, cp.freq, cp.rate, cp.power);
  if (e) return sendErr(id, e, "ch.join");

  uint8_t expect = 0;
  if (!s_jobState.compare_exchange_strong(expect, 1)) return sendErr(id, "busy", "ch.join");
  memset(&s_job, 0, sizeof(s_job));
  s_job.kind = J_JOIN;
  s_job.dm = d["dm"] | false;
  s_job.client = id;
  strlcpy(s_job.name, cp.name, sizeof(s_job.name));
  strlcpy(s_job.id, chId, sizeof(s_job.id));
  s_job.freq = cp.freq;
  s_job.rate = cp.rate;
  s_job.power = cp.power;
  memcpy(s_job.salt, salt, sizeof(salt));
  memcpy(s_job.kcvWant, kcv, sizeof(kcv));
  startJob(pass, "ch.join");
}

static bool parseHexId(const char* s, uint32_t& out) {
  if (!s || strlen(s) != 8) return false;
  uint32_t v = 0;
  for (uint8_t i = 0; i < 8; i++) {
    char ch = s[i];
    if (ch >= '0' && ch <= '9') v = (v << 4) | (uint32_t)(ch - '0');
    else if (ch >= 'a' && ch <= 'f') v = (v << 4) | (uint32_t)(ch - 'a' + 10);
    else return false;
  }
  out = v;
  return v != 0;
}

// Send `doc` to every phone except `skip` (0xFFFFFFFF = nobody is skipped).
static void sendOthers(uint32_t skip, JsonDocument& doc) {
  uint32_t targets[RC_MAX_WS];
  uint8_t n = 0;
  {
    Lock l;
    for (uint8_t i = 0; i < s_nIds; i++) {
      if (s_ids[i] != skip) targets[n++] = s_ids[i];
    }
  }
  for (uint8_t i = 0; i < n; i++) sendTo(targets[i], doc);
}

static void handleMsgSend(uint32_t id, JsonDocument& d) {
  const char* ch = d["ch"] | "";
  const char* text = d["text"] | "";
  const char* cid = d["cid"] | "";
  size_t cidLen = strlen(cid);
  if (cidLen == 0 || cidLen > 16) return sendErr(id, "bad_json", "msg.send");
  Channel c;
  if (!channelFindCopy(ch, c)) return sendErr(id, "no_channel", "msg.send");

  uint32_t rFrom = 0;
  uint16_t rMid = 0;
  bool reply = false;
  if (!d["rt"].isNull()) {                                  // a reply: the target is (sender id, message id)
    if (!d["rt"].is<JsonObjectConst>() || !parseHexId(d["rt"]["f"] | "", rFrom) || !d["rt"]["m"].is<uint16_t>()) {
      return sendErr(id, "bad_json", "msg.send");
    }
    rMid = d["rt"]["m"].as<uint16_t>();
    if (rMid == 0) return sendErr(id, "bad_json", "msg.send");
    reply = true;
  }
  if (!textValid(text, reply ? rcp::ENV_TEXT_MAX_REPLY : rcp::ENV_TEXT_MAX, true)) return sendErr(id, "bad_text", "msg.send");

  char from[RC_MAX_NAME + 1];
  char devId[9];
  {
    Lock l;
    strlcpy(from, g_state.name, sizeof(from));
    strlcpy(devId, g_state.deviceId, sizeof(devId));
  }
  MsgMeta meta;
  memset(&meta, 0, sizeof(meta));
  meta.from = selfIdNum();
  meta.hasReply = reply;
  meta.replyFrom = rFrom;
  meta.replyMid = rMid;
  int64_t ts = historyNowMs();
  uint32_t histId = historyAddOut(c.id, from, text, cid, ts, &meta);
  const char* err = protocolSubmit(c.id, text, cid, id, histId, rFrom, rMid);
  JsonDocument st;
  st["t"] = "msg.status";
  st["cid"] = cid;
  st["via"] = "radio";
  if (err) {
    historySetStatus(c.id, histId, HS_FAILED);
    st["st"] = "failed";
    st["reason"] = err;
    sendTo(id, st);
    return;
  }
  stateSetLast(from, text);
  st["st"] = "queued";
  sendTo(id, st);

  // the other phones connected to this device see the message at once, as our own
  JsonDocument in;
  in["t"] = "msg.in";
  in["ch"] = c.id;
  in["from"] = devId;
  in["name"] = from;
  in["text"] = text;
  in["id"] = histId;
  in["ts"] = (double)ts;
  in["own"] = true;
  in["cid"] = cid;
  if (reply) {
    in["rf"]["f"] = d["rt"]["f"];
    in["rf"]["m"] = rMid;
  }
  sendOthers(id, in);
}

static void handleMsgReact(uint32_t id, JsonDocument& d) {
  Channel c;
  if (!channelFindCopy(d["ch"] | "", c)) return sendErr(id, "no_channel", "msg.react");
  uint32_t tf = 0;
  if (!parseHexId(d["f"] | "", tf) || !d["m"].is<uint16_t>() || !d["e"].is<uint8_t>()) return sendErr(id, "bad_json", "msg.react");
  uint16_t tm = d["m"].as<uint16_t>();
  uint8_t code = d["e"].as<uint8_t>();
  if (tm == 0 || code > rcp::REACT_COUNT) return sendErr(id, "bad_json", "msg.react");
  const char* err = protocolReact(c.id, tf, tm, code);
  if (err) return sendErr(id, err, "msg.react");
  uint32_t self = selfIdNum();
  historyAddReaction(c.id, tf, tm, self, code);
  char name[RC_MAX_NAME + 1], devId[9];
  {
    Lock l;
    strlcpy(name, g_state.name, sizeof(name));
    strlcpy(devId, g_state.deviceId, sizeof(devId));
  }
  wsNotifyReaction(c.id, d["f"] | "", tm, devId, name, code);       // every phone, the sender's too: it shows the reaction when this arrives
}

static void handleChatRead(uint32_t id, JsonDocument& d) {
  Channel c;
  if (!channelFindCopy(d["ch"] | "", c)) return sendErr(id, "no_channel", "chat.read");
  if (d["upTo"].is<uint32_t>()) historySetSeen(c.id, d["upTo"].as<uint32_t>());
  if (!c.rcpt || !d["marks"].is<JsonArrayConst>()) return;
  uint8_t n = 0;
  for (JsonObjectConst m : d["marks"].as<JsonArrayConst>()) {
    if (n++ >= 4) break;                                    // one marker per author is enough; bound the work
    uint32_t author = 0;
    if (!parseHexId(m["f"] | "", author) || !m["m"].is<uint16_t>()) continue;
    protocolSendRead(c.id, author, m["m"].as<uint16_t>());
  }
}

static void handleChSet(uint32_t id, JsonDocument& d) {
  if (!d["rcpt"].is<bool>() || !d["typ"].is<bool>()) return sendErr(id, "bad_json", "ch.set");
  const char* e = channelSetFlags(d["id"] | "", d["rcpt"].as<bool>(), d["typ"].as<bool>());
  if (e) return sendErr(id, e, "ch.set");
  sendOk(id, "ch.set", d["id"] | "");
}

static void handlePeersGet(uint32_t id) {
  JsonDocument out;
  out["t"] = "peers";
  protocolPeersToJson(out["peers"].to<JsonArray>());
  sendTo(id, out);
}

static void handleFileResume(uint32_t id, JsonDocument& d) {
  Channel c;
  if (!channelFindCopy(d["ch"] | "", c)) return sendErr(id, "no_channel", "file.resume");
  const char* e = fxResume(c.id, d["fid"] | "");
  if (e) return sendErr(id, e, "file.resume");
  sendOk(id, "file.resume", c.id);
}

static void handleFileDelete(uint32_t id, JsonDocument& d) {
  Channel c;
  if (!channelFindCopy(d["ch"] | "", c)) return sendErr(id, "no_channel", "file.delete");
  char fid[9];
  strlcpy(fid, d["fid"] | "", sizeof(fid));
  if (!filesValidFid(fid)) return sendErr(id, "bad_json", "file.delete");
  if (fxActiveFid(fid)) return sendErr(id, "busy", "file.delete");
  uint32_t hid = 0;
  bool outgoing = false;
  FileRef ref;
  if (!historyFindFile(c.id, fid, hid, outgoing, ref)) return sendErr(id, "no_file", "file.delete");
  filesRemove(fid);
  historySetStatus(c.id, hid, HS_DELETED);
  sendOk(id, "file.delete", c.id);
}

static void handleHistGet(uint32_t id, JsonDocument& d) {
  const char* ch = d["ch"] | "";
  Channel c;
  if (!channelFindCopy(ch, c)) return sendErr(id, "no_channel", "hist.get");
  JsonDocument out;
  out["t"] = "hist";
  out["ch"] = c.id;
  historyToJson(c.id, out["msgs"].to<JsonArray>(), HIST_MAX);
  sendTo(id, out);
}

static void onMessage(AsyncWebSocketClient* client, const char* data, size_t len) {
  uint32_t id = client->id();
  if (len == 0 || len > WS_MAX_FRAME) return sendErr(id, "too_big", "");
  JsonDocument d;
  if (deserializeJson(d, data, len)) return sendErr(id, "bad_json", "");
  const char* t = d["t"] | "";

  if (!strcmp(t, "ping")) {
    JsonDocument p;
    p["t"] = "pong";
    sendTo(id, p);
  } else if (!strcmp(t, "hello")) {
    if (d["now"].is<double>()) historySyncTime((int64_t)d["now"].as<double>());
    JsonDocument s;
    buildState(s);
    sendTo(id, s);
    sendStatus();
  } else if (!strcmp(t, "cfg.set")) {
    handleCfgSet(id, d);
  } else if (!strcmp(t, "setup.finish")) {
    handleSetupFinish(id, d);
  } else if (!strcmp(t, "ch.create")) {
    handleChCreate(id, d);
  } else if (!strcmp(t, "ch.join")) {
    handleChJoin(id, d);
  } else if (!strcmp(t, "ch.delete")) {
    const char* chId = d["id"] | "";
    char copy[9];
    strlcpy(copy, chId, sizeof(copy));
    const char* e = channelDelete(copy);
    if (e) return sendErr(id, e, t);
    historyDelete(copy);
    protocolChannelRemoved(copy);
    sendOk(id, t);
  } else if (!strcmp(t, "ch.select")) {
    const char* e = channelSelect(d["id"] | "");
    if (e) return sendErr(id, e, t);
  } else if (!strcmp(t, "msg.send")) {
    handleMsgSend(id, d);
  } else if (!strcmp(t, "msg.react")) {
    handleMsgReact(id, d);
  } else if (!strcmp(t, "chat.read")) {
    handleChatRead(id, d);
  } else if (!strcmp(t, "typing")) {
    const char* e = protocolSendTyping(d["ch"] | "");
    if (e) sendErr(id, e, t);
  } else if (!strcmp(t, "ch.set")) {
    handleChSet(id, d);
  } else if (!strcmp(t, "peers.get")) {
    handlePeersGet(id);
  } else if (!strcmp(t, "hist.get")) {
    handleHistGet(id, d);
  } else if (!strcmp(t, "file.resume")) {
    handleFileResume(id, d);
  } else if (!strcmp(t, "file.delete")) {
    handleFileDelete(id, d);
  } else if (!strcmp(t, "hist.clear")) {
    Channel c;
    if (!channelFindCopy(d["ch"] | "", c)) return sendErr(id, "no_channel", t);
    historyDelete(c.id);
    sendOk(id, t, c.id);
  } else if (!strcmp(t, "factory.reset")) {
    if (d["confirm"] | false) {
      storageFactoryReset();
      sendOk(id, t, nullptr, true);
      stateScheduleRestart(RESTART_DELAY_MS);
    } else {
      sendErr(id, "bad_json", t);
    }
  } else {
    sendErr(id, "bad_type", t);
  }
}

static void onEvent(AsyncWebSocket* server, AsyncWebSocketClient* client, AwsEventType type,
                    void* arg, uint8_t* data, size_t len) {
  (void)server;
  if (type == WS_EVT_CONNECT) {
    if (!idAdd(client->id())) client->close();
  } else if (type == WS_EVT_DISCONNECT) {
    idRemove(client->id());
  } else if (type == WS_EVT_DATA) {
    AwsFrameInfo* info = (AwsFrameInfo*)arg;
    // Only complete, single-frame text messages. Fragmented frames are ignored.
    if (info->final && info->index == 0 && info->len == len && info->opcode == WS_TEXT) {
      onMessage(client, (const char*)data, len);
    }
  }
}

void wsAttach(AsyncWebServer& server) {
  // Best-effort protection against a web page in the phone's browser opening a WebSocket to
  // the device: reject a foreign Origin when the server library kept that header.
  s_ws.setFilter([](AsyncWebServerRequest* request) {
    if (!request->hasHeader("Origin")) return true;
    String origin = request->header("Origin");
    return origin == "http://192.168.4.1";
  });
  s_ws.onEvent(onEvent);
  server.addHandler(&s_ws);
}

void wsLoop(uint32_t now) {
  static uint32_t lastClean = 0;
  if (s_jobState.load() == 2) finishJob();
  if (now - lastClean >= 1000) {
    lastClean = now;
    s_ws.cleanupClients(RC_MAX_WS);
  }
  if (now - s_lastStatus >= STATUS_PERIOD_MS) {
    s_lastStatus = now;
    sendStatus();
  }
}
