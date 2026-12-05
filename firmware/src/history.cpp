#include "history.h"

#include <LittleFS.h>
#include <esp_system.h>

#include "channels.h"
#include "files.h"
#include "state.h"
#include "storage.h"

static const size_t COMPACT_BYTES = 24 * 1024;
static const size_t KEEP_MESSAGES = 40;
static int64_t s_timeOffset = 0;         // phone epoch ms minus millis()
static bool s_timeKnown = false;

void historySyncTime(int64_t phoneNowMs) {
  if (phoneNowMs < 1000000000000LL) return;          // not a plausible epoch in ms
  s_timeOffset = phoneNowMs - (int64_t)millis();
  s_timeKnown = true;
}

int64_t historyNowMs() {
  return s_timeKnown ? s_timeOffset + (int64_t)millis() : 0;
}

static bool pathFor(const char* chId, char* out, size_t n) {
  if (channelIdNum(chId) == 0) return false;         // only valid channel ids reach the file system
  snprintf(out, n, "/h/%s.jsonl", chId);
  return true;
}

void historyBegin() {
  if (storageFsOk() && !LittleFS.exists("/h")) LittleFS.mkdir("/h");
}

static void appendLine(const char* chId, JsonDocument& doc) {
  if (!storageFsOk()) return;
  char path[32];
  if (!pathFor(chId, path, sizeof(path))) return;
  String line;
  serializeJson(doc, line);
  line += '\n';
  File f = LittleFS.open(path, FILE_APPEND);
  if (!f) return;
  f.print(line);
  f.close();
}

static void hex8(uint32_t v, char* out) { snprintf(out, 9, "%08x", (unsigned)v); }

// What a fold learns besides the messages themselves (needed to rewrite the file).
struct FoldMeta {
  uint32_t by[8];          // readers and the message each of them has read up to
  uint16_t mid[8];
  uint8_t  n;
  bool     hasSeen;
  uint32_t seenId;
};

static uint32_t parseHex(const char* s) { return (uint32_t)strtoul(s ? s : "0", nullptr, 16); }

// Read the file, apply status updates, reactions, read markers; keep the newest `keep` messages.
static void fold(const char* chId, JsonDocument& result, size_t keep, bool purge = false, FoldMeta* fm = nullptr) {
  JsonArray arr = result.to<JsonArray>();
  FoldMeta local;
  if (!fm) fm = &local;
  memset(fm, 0, sizeof(*fm));
  if (!storageFsOk()) return;
  char path[32];
  if (!pathFor(chId, path, sizeof(path))) return;
  File f = LittleFS.open(path, FILE_READ);
  if (!f) return;
  while (f.available()) {
    String line = f.readStringUntil('\n');
    if (line.length() < 8) continue;
    JsonDocument d;
    if (deserializeJson(d, line)) continue;
    const char* k = d["k"] | "";
    if (!strcmp(k, "m")) {
      JsonObject o = arr.add<JsonObject>();
      o["i"] = d["i"];
      o["d"] = d["d"];
      o["n"] = d["n"];
      o["t"] = d["t"];
      o["ts"] = d["ts"];
      o["s"] = d["s"] | 0;
      if (d["c"].is<const char*>()) o["c"] = d["c"];
      if (d["fl"].is<JsonObject>()) o["fl"] = d["fl"];
      if (d["f"].is<const char*>()) o["f"] = d["f"];
      if (d["mid"].is<unsigned int>()) o["mid"] = d["mid"];
      if (d["rf"].is<JsonObject>()) o["rf"] = d["rf"];
      if (arr.size() > keep) {
        if (purge) filesRemove(arr[0]["fl"]["f"] | "");        // a message that falls out of the history takes its file along
        arr.remove(0);
      }
    } else if (!strcmp(k, "s") || !strcmp(k, "mi")) {
      uint32_t id = d["i"] | 0u;
      for (JsonObject o : arr) {
        if ((uint32_t)(o["i"] | 0u) == id) {
          if (k[0] == 's' && !k[1]) o["s"] = d["s"] | 0;
          else o["mid"] = d["mid"] | 0;
          break;
        }
      }
    } else if (!strcmp(k, "r")) {
      uint32_t tf = parseHex(d["f"] | "");
      uint16_t tm = (uint16_t)(d["m"] | 0);
      const char* by = d["b"] | "";
      uint8_t code = (uint8_t)(d["e"] | 0);
      for (size_t i = arr.size(); i > 0; i--) {
        JsonObject o = arr[i - 1];
        if ((uint16_t)(o["mid"] | 0) != tm || parseHex(o["f"] | "") != tf || tm == 0) continue;
        if (code == 0) {
          o["rx"].remove(by);
          if (o["rx"].is<JsonObject>() && o["rx"].size() == 0) o.remove("rx");
        } else {
          o["rx"][by] = code;
        }
        break;
      }
    } else if (!strcmp(k, "rd")) {
      uint32_t by = parseHex(d["b"] | "");
      uint16_t mid = (uint16_t)(d["m"] | 0);
      uint8_t slot = fm->n;
      for (uint8_t i = 0; i < fm->n; i++) {
        if (fm->by[i] == by) { slot = i; break; }
      }
      if (slot == fm->n) {
        if (fm->n < 8) fm->n++;
        else slot = 0;
      }
      fm->by[slot] = by;
      fm->mid[slot] = mid;
    } else if (!strcmp(k, "lr")) {
      fm->hasSeen = true;
      fm->seenId = d["i"] | 0u;
    }
  }
  f.close();

  // read markers: a reader who has read our message N has read every message of ours before it
  const size_t total = arr.size();
  for (uint8_t r = 0; r < fm->n; r++) {
    if (fm->mid[r] == 0) continue;
    int at = -1;
    for (size_t i = 0; i < total; i++) {
      JsonObject o = arr[i];
      if (!strcmp(o["d"] | "", "o") && (uint16_t)(o["mid"] | 0) == fm->mid[r]) at = (int)i;
    }
    for (int i = 0; i <= at; i++) {
      JsonObject o = arr[i];
      if (!strcmp(o["d"] | "", "o")) o["rd"] = (int)(o["rd"] | 0) + 1;
    }
  }
  // unread: incoming messages after the last one the user has seen (all of them if there is no such message)
  int seenAt = -1;
  if (fm->hasSeen) {
    for (size_t i = 0; i < total; i++) {
      if ((uint32_t)(arr[i]["i"] | 0u) == fm->seenId) seenAt = (int)i;
    }
  }
  for (size_t i = 0; i < total; i++) {
    JsonObject o = arr[i];
    if ((int)i > seenAt && !strcmp(o["d"] | "", "i")) o["u"] = 1;
  }
}

static void putMsgRecord(JsonDocument& rec, JsonObject o) {
  rec["k"] = "m";
  rec["i"] = o["i"];
  rec["d"] = o["d"];
  rec["n"] = o["n"];
  rec["t"] = o["t"];
  rec["ts"] = o["ts"];
  rec["s"] = o["s"];
  if (o["c"].is<const char*>()) rec["c"] = o["c"];
  if (o["fl"].is<JsonObject>()) rec["fl"] = o["fl"];
  if (o["f"].is<const char*>()) rec["f"] = o["f"];
  if (o["mid"].is<unsigned int>()) rec["mid"] = o["mid"];
  if (o["rf"].is<JsonObject>()) rec["rf"] = o["rf"];
}

static void compactIfNeeded(const char* chId) {
  if (!storageFsOk()) return;
  char path[32];
  if (!pathFor(chId, path, sizeof(path))) return;
  File f = LittleFS.open(path, FILE_READ);
  if (!f) return;
  size_t size = f.size();
  f.close();
  if (size < COMPACT_BYTES) return;

  JsonDocument folded;
  FoldMeta fm;
  fold(chId, folded, KEEP_MESSAGES, true, &fm);
  char tmp[40];
  snprintf(tmp, sizeof(tmp), "%s.tmp", path);
  File w = LittleFS.open(tmp, FILE_WRITE);
  if (!w) return;
  auto emit = [&](JsonDocument& rec) {
    String line;
    serializeJson(rec, line);
    w.print(line);
    w.print('\n');
  };
  bool seenKept = false;
  for (JsonObject o : folded.as<JsonArray>()) {
    JsonDocument rec;
    putMsgRecord(rec, o);
    emit(rec);
    if (fm.hasSeen && (uint32_t)(o["i"] | 0u) == fm.seenId) seenKept = true;
    if (o["rx"].is<JsonObject>()) {
      for (JsonPair kv : o["rx"].as<JsonObject>()) {
        JsonDocument r;
        r["k"] = "r";
        r["f"] = o["f"];
        r["m"] = o["mid"];
        r["b"] = kv.key().c_str();
        r["e"] = kv.value();
        emit(r);
      }
    }
  }
  for (uint8_t i = 0; i < fm.n; i++) {
    JsonDocument r;
    char hx[9];
    hex8(fm.by[i], hx);
    r["k"] = "rd";
    r["b"] = hx;
    r["m"] = fm.mid[i];
    emit(r);
  }
  if (seenKept) {
    JsonDocument r;
    r["k"] = "lr";
    r["i"] = fm.seenId;
    emit(r);
  }
  w.close();
  LittleFS.remove(path);
  LittleFS.rename(tmp, path);
}

static void putMeta(JsonDocument& d, const MsgMeta* m) {
  if (!m) return;
  char hx[9];
  hex8(m->from, hx);
  d["f"] = hx;
  if (m->mid) d["mid"] = m->mid;
  if (m->hasReply) {
    char rh[9];
    hex8(m->replyFrom, rh);
    d["rf"]["f"] = rh;
    d["rf"]["m"] = m->replyMid;
  }
}

uint32_t historyAddOut(const char* chId, const char* name, const char* text, const char* cid, int64_t tsMs,
                       const MsgMeta* meta) {
  Lock l;
  uint32_t id = esp_random() | 1u;
  JsonDocument d;
  d["k"] = "m";
  d["i"] = id;
  d["d"] = "o";
  d["n"] = name;
  d["t"] = text;
  d["ts"] = tsMs;
  d["s"] = (int)HS_QUEUED;
  if (cid && cid[0]) d["c"] = cid;
  putMeta(d, meta);
  appendLine(chId, d);
  compactIfNeeded(chId);
  return id;
}

uint32_t historyAddIn(const char* chId, const char* name, const char* text, int64_t tsMs, const MsgMeta* meta) {
  Lock l;
  uint32_t id = esp_random() | 1u;
  JsonDocument d;
  d["k"] = "m";
  d["i"] = id;
  d["d"] = "i";
  d["n"] = name;
  d["t"] = text;
  d["ts"] = tsMs;
  d["s"] = 0;
  putMeta(d, meta);
  appendLine(chId, d);
  compactIfNeeded(chId);
  return id;
}

static void putFileRef(JsonDocument& d, const FileRef& f) {
  JsonObject o = d["fl"].to<JsonObject>();
  o["f"] = f.fid;
  o["n"] = f.name;
  o["z"] = f.size;
  o["k"] = f.kind;
  o["x"] = f.tid;
}

static uint32_t addFile(const char* chId, const char* dir, const char* name, const FileRef& f, const char* cid,
                        int64_t tsMs, HistStatus st) {
  Lock l;
  uint32_t id = esp_random() | 1u;
  JsonDocument d;
  d["k"] = "m";
  d["i"] = id;
  d["d"] = dir;
  d["n"] = name;
  d["t"] = "";
  d["ts"] = tsMs;
  d["s"] = (int)st;
  if (cid && cid[0]) d["c"] = cid;
  putFileRef(d, f);
  appendLine(chId, d);
  compactIfNeeded(chId);
  return id;
}

uint32_t historyAddOutFile(const char* chId, const char* name, const FileRef& f, const char* cid, int64_t tsMs) {
  return addFile(chId, "o", name, f, cid, tsMs, HS_QUEUED);
}

uint32_t historyAddInFile(const char* chId, const char* name, const FileRef& f, int64_t tsMs, HistStatus st) {
  return addFile(chId, "i", name, f, nullptr, tsMs, st);
}

bool historyFindFile(const char* chId, const char* fid, uint32_t& id, bool& outgoing, FileRef& ref) {
  Lock l;
  if (!storageFsOk()) return false;
  char path[32];
  if (!pathFor(chId, path, sizeof(path))) return false;
  File f = LittleFS.open(path, FILE_READ);
  if (!f) return false;
  bool found = false;
  while (f.available()) {
    String line = f.readStringUntil('\n');
    if (line.length() < 8 || line.indexOf("\"fl\"") < 0) continue;
    JsonDocument d;
    if (deserializeJson(d, line)) continue;
    if (strcmp(d["k"] | "", "m") || strcmp(d["fl"]["f"] | "", fid)) continue;
    id = d["i"] | 0u;
    outgoing = !strcmp(d["d"] | "", "o");
    memset(&ref, 0, sizeof(ref));
    strlcpy(ref.fid, d["fl"]["f"] | "", sizeof(ref.fid));
    strlcpy(ref.name, d["fl"]["n"] | "", sizeof(ref.name));
    ref.size = d["fl"]["z"] | 0u;
    ref.kind = d["fl"]["k"] | 0;
    ref.tid = d["fl"]["x"] | 0;
    found = true;
  }
  f.close();
  return found;
}

// Remove the files of every message in a history file (before the history itself is deleted).
static void purgeFilesOf(const char* chId) {
  if (!storageFsOk()) return;
  char path[32];
  if (!pathFor(chId, path, sizeof(path))) return;
  File f = LittleFS.open(path, FILE_READ);
  if (!f) return;
  String fids[48];
  size_t n = 0;
  while (f.available() && n < 48) {
    String line = f.readStringUntil('\n');
    if (line.length() < 8 || line.indexOf("\"fl\"") < 0) continue;
    JsonDocument d;
    if (deserializeJson(d, line)) continue;
    const char* fid = d["fl"]["f"] | "";
    if (filesValidFid(fid)) fids[n++] = fid;
  }
  f.close();
  for (size_t i = 0; i < n; i++) filesRemove(fids[i].c_str());
}

void historySetStatus(const char* chId, uint32_t id, HistStatus st) {
  Lock l;
  JsonDocument d;
  d["k"] = "s";
  d["i"] = id;
  d["s"] = (int)st;
  appendLine(chId, d);
}

void historySetMid(const char* chId, uint32_t id, uint16_t mid) {
  Lock l;
  JsonDocument d;
  d["k"] = "mi";
  d["i"] = id;
  d["mid"] = mid;
  appendLine(chId, d);
}

void historyAddReaction(const char* chId, uint32_t targetFrom, uint16_t targetMid, uint32_t by, uint8_t code) {
  Lock l;
  char tf[9], b[9];
  hex8(targetFrom, tf);
  hex8(by, b);
  JsonDocument d;
  d["k"] = "r";
  d["f"] = tf;
  d["m"] = targetMid;
  d["b"] = b;
  d["e"] = code;
  appendLine(chId, d);
  compactIfNeeded(chId);
}

void historyAddRead(const char* chId, uint32_t by, uint16_t mid) {
  Lock l;
  char b[9];
  hex8(by, b);
  JsonDocument d;
  d["k"] = "rd";
  d["b"] = b;
  d["m"] = mid;
  appendLine(chId, d);
  compactIfNeeded(chId);
}

void historySetSeen(const char* chId, uint32_t id) {
  Lock l;
  JsonDocument d;
  d["k"] = "lr";
  d["i"] = id;
  appendLine(chId, d);
}

void historyToJson(const char* chId, JsonArray out, size_t maxMessages) {
  Lock l;
  JsonDocument folded;
  fold(chId, folded, maxMessages);
  for (JsonObject o : folded.as<JsonArray>()) out.add(o);
}

void historyDelete(const char* chId) {
  Lock l;
  char path[32];
  purgeFilesOf(chId);
  if (storageFsOk() && pathFor(chId, path, sizeof(path))) LittleFS.remove(path);
}

void historyWipe() {
  Lock l;
  if (!storageFsOk()) return;
  File dir = LittleFS.open("/h");
  if (!dir) return;
  String names[16];
  size_t n = 0;
  File e = dir.openNextFile();
  while (e && n < 16) {
    names[n++] = String("/h/") + e.name();
    e = dir.openNextFile();
  }
  dir.close();
  for (size_t i = 0; i < n; i++) LittleFS.remove(names[i]);
  filesWipe();
}
