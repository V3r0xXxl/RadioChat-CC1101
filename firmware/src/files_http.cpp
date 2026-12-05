// POST /up : the phone sends a file (raw body, at most rcp::FILE_MAX bytes, one upload at a time).
// GET  /dl : the phone fetches a complete file. Only /f/<8 hex>.bin is ever served, never history or state.
#include <ArduinoJson.h>
#include <ESPAsyncWebServer.h>
#include <esp_system.h>
#include <LittleFS.h>

#include "channels.h"
#include "crypto.h"
#include "files.h"
#include "filexfer.h"
#include "history.h"
#include "proto_file.h"
#include "radio.h"
#include "state.h"
#include "storage.h"

namespace {

constexpr uint32_t UP_STALE_MS = 20000;

struct Upload {
  bool busy;
  AsyncWebServerRequest* owner;
  File f;
  Sha256* sha;
  uint32_t size, got, lastActivity;
  char chId[9];
  char cid[17];
  char name[rcp::FILE_NAME_MAX + 1];
  uint8_t kind;
  char err[12];           // "" while everything is fine
};

Upload s_up;

void upRelease() {
  if (s_up.f) s_up.f.close();
  delete s_up.sha;
  s_up.sha = nullptr;
  s_up.busy = false;
  s_up.owner = nullptr;
}

void upAbort() {
  if (!s_up.busy) return;
  upRelease();
  LittleFS.remove("/f/up.tmp");
}

// File names come from the phone and end up in the history and on other phones' screens: no path
// separators, no control characters, at most 32 bytes, never cut inside a UTF-8 sequence.
void cleanName(const char* in, uint8_t kind, char* out) {
  const uint8_t* p = (const uint8_t*)in;
  size_t n = 0;
  while (*p && n < rcp::FILE_NAME_MAX) {
    uint8_t c = *p;
    size_t len = c < 0x80 ? 1 : (c >= 0xF0 ? 4 : (c >= 0xE0 ? 3 : (c >= 0xC0 ? 2 : 0)));
    bool valid = len > 0;
    for (size_t k = 1; valid && k < len; k++) valid = (p[k] & 0xC0) == 0x80;    // the whole sequence must be there
    if (!valid) { out[n++] = '_'; p++; continue; }                              // stray or cut byte
    if (len == 1) {
      out[n++] = (c < 0x20 || c == 0x7f || c == '/' || c == '\\' || c == ':' || c == '"' || c == '<' || c == '>') ? '_' : (char)c;
      p++;
      continue;
    }
    if (n + len > rcp::FILE_NAME_MAX) break;                                    // never cut inside a sequence
    for (size_t k = 0; k < len; k++) out[n++] = (char)p[k];
    p += len;
  }
  out[n] = 0;
  if (n == 0) strlcpy(out, kind == rcp::FK_PHOTO ? "photo.jpg" : (kind == rcp::FK_VOICE ? "voice.rcv" : "file.bin"), rcp::FILE_NAME_MAX + 1);
}

bool sameOrigin(AsyncWebServerRequest* r) {
  if (!r->hasHeader("Origin")) return true;
  return r->header("Origin") == "http://192.168.4.1";
}

void sendJson(AsyncWebServerRequest* r, int code, JsonDocument& d) {
  String s;
  serializeJson(d, s);
  r->send(code, "application/json", s);
}

void sendErr(AsyncWebServerRequest* r, const char* e) {
  int code = 400;
  if (!strcmp(e, "busy")) code = 409;
  else if (!strcmp(e, "too_big")) code = 413;
  else if (!strcmp(e, "nospace")) code = 507;
  else if (!strcmp(e, "forbidden")) code = 403;
  JsonDocument d;
  d["ok"] = false;
  d["err"] = e;
  sendJson(r, code, d);
}

void onBody(AsyncWebServerRequest* req, uint8_t* data, size_t len, size_t index, size_t total) {
  if (index == 0) {
    if (s_up.busy && millis() - s_up.lastActivity > UP_STALE_MS) upAbort();      // a phone that vanished mid-upload
    if (s_up.busy) return;                                                        // answered "busy" in onRequest
    s_up = Upload();                                                              // (File is not trivially resettable: no memset)
    s_up.busy = true;
    s_up.owner = req;
    s_up.lastActivity = millis();
    req->onDisconnect([req]() {
      if (s_up.busy && s_up.owner == req) upAbort();
    });

    const char* err = nullptr;
    auto param = [&](const char* n) -> String { return req->hasParam(n) ? req->getParam(n)->value() : String(); };
    String ch = param("ch"), kind = param("kind"), name = param("name"), cid = param("cid");
    Channel c;
    if (!sameOrigin(req)) err = "forbidden";
    else if (total == 0 || total > rcp::FILE_MAX) err = "too_big";
    else if (!radioReady()) err = "no_radio";
    else if (!channelFindCopy(ch.c_str(), c)) err = "no_channel";
    else if (kind.length() != 1 || kind[0] < '0' || kind[0] > '2') err = "bad_json";
    else if (cid.length() == 0 || cid.length() > 16) err = "bad_json";
    else if (fxBusy()) err = "busy";
    else if (filesFreeBytes() < total) err = "nospace";
    if (!err) {
      s_up.kind = (uint8_t)(kind[0] - '0');
      strlcpy(s_up.chId, c.id, sizeof(s_up.chId));
      strlcpy(s_up.cid, cid.c_str(), sizeof(s_up.cid));
      cleanName(name.c_str(), s_up.kind, s_up.name);
      s_up.size = (uint32_t)total;
      s_up.f = LittleFS.open("/f/up.tmp", FILE_WRITE);
      s_up.sha = new Sha256();
      if (!s_up.f || !s_up.sha) err = "storage";
    }
    if (err) strlcpy(s_up.err, err, sizeof(s_up.err));
  }
  if (!s_up.busy || s_up.owner != req) return;
  s_up.lastActivity = millis();
  if (s_up.err[0]) return;                                       // rejected: the rest of the body is ignored
  if (s_up.got + len > s_up.size || s_up.f.write(data, len) != len) {
    strlcpy(s_up.err, "storage", sizeof(s_up.err));
    return;
  }
  s_up.sha->update(data, len);
  s_up.got += len;
}

void onRequest(AsyncWebServerRequest* req) {
  if (!s_up.busy || s_up.owner != req) {
    sendErr(req, req->contentLength() == 0 ? "bad_json" : "busy");
    return;
  }
  if (s_up.err[0]) {
    char e[12];
    strlcpy(e, s_up.err, sizeof(e));
    upAbort();
    sendErr(req, e);
    return;
  }
  if (s_up.got != s_up.size) {
    upAbort();
    sendErr(req, "bad_json");
    return;
  }
  s_up.f.close();
  uint8_t hash[32];
  s_up.sha->finish(hash);
  char chId[9], cid[17], name[rcp::FILE_NAME_MAX + 1];
  strlcpy(chId, s_up.chId, sizeof(chId));
  strlcpy(cid, s_up.cid, sizeof(cid));
  strlcpy(name, s_up.name, sizeof(name));
  uint32_t size = s_up.size;
  uint8_t kind = s_up.kind;
  upRelease();

  uint32_t self;
  char from[RC_MAX_NAME + 1];
  {
    Lock l;
    self = (uint32_t)strtoul(g_state.deviceId, nullptr, 16);
    strlcpy(from, g_state.name, sizeof(from));
  }
  uint16_t tid = (uint16_t)(esp_random() % 65535u) + 1;
  char fid[9];
  filesFid(channelIdNum(chId), self, tid, hash, fid);
  char bin[24];
  filesPath(fid, "bin", bin, sizeof(bin));
  LittleFS.remove(bin);
  if (!LittleFS.rename("/f/up.tmp", bin)) {
    LittleFS.remove("/f/up.tmp");
    sendErr(req, "storage");
    return;
  }
  FileRef ref;
  memset(&ref, 0, sizeof(ref));
  strlcpy(ref.fid, fid, sizeof(ref.fid));
  strlcpy(ref.name, name, sizeof(ref.name));
  ref.size = size;
  ref.kind = kind;
  ref.tid = tid;
  int64_t ts = historyNowMs();
  uint32_t histId = historyAddOutFile(chId, from, ref, cid, ts);
  const char* e = fxSubmit(chId, fid, tid, kind, size, hash, name, histId);
  if (e) {                                                       // lost a race for the transmitter: keep the file, offer "resume"
    historySetStatus(chId, histId, HS_FAILED);
  }
  stateSetLast(from, kind == rcp::FK_PHOTO ? "[photo]" : (kind == rcp::FK_VOICE ? "[voice]" : name));
  JsonDocument d;
  d["ok"] = true;
  d["fid"] = fid;
  d["id"] = histId;
  d["tid"] = tid;
  d["size"] = size;
  d["name"] = name;
  if (e) d["queued"] = false;
  sendJson(req, 200, d);
}

void onDownload(AsyncWebServerRequest* req) {
  if (!req->hasParam("id")) return sendErr(req, "bad_json");
  String id = req->getParam("id")->value();
  if (!filesValidFid(id.c_str())) return sendErr(req, "bad_json");
  char path[24];
  filesPath(id.c_str(), "bin", path, sizeof(path));
  File f = LittleFS.open(path, FILE_READ);
  if (!f) {
    req->send(404, "text/plain", "Not found");
    return;
  }
  uint8_t magic[3] = {0, 0, 0};
  f.read(magic, 3);
  f.close();
  bool jpeg = magic[0] == 0xFF && magic[1] == 0xD8 && magic[2] == 0xFF;
  AsyncWebServerResponse* r = req->beginResponse(LittleFS, path, jpeg ? "image/jpeg" : "application/octet-stream", !jpeg);
  r->addHeader("X-Content-Type-Options", "nosniff");
  r->addHeader("Content-Security-Policy", "sandbox");
  r->addHeader("Cache-Control", "private, max-age=3600");
  req->send(r);
}

}  // namespace

void filesHttpRegister(AsyncWebServer& server) {
  server.on("/up", HTTP_POST, onRequest, nullptr, onBody);
  server.on("/dl", HTTP_GET, onDownload);
}
