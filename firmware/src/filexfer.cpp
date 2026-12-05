#include "filexfer.h"

#include <LittleFS.h>
#include <atomic>
#include <esp_system.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

#include "channels.h"
#include "crypto.h"
#include "files.h"
#include "history.h"
#include "proto_file.h"
#include "protocol.h"
#include "radio.h"
#include "state.h"
#include "storage.h"
#include "websocket.h"

namespace {

constexpr uint32_t PROGRESS_MS = 500;          // UI updates at most twice a second
constexpr uint32_t KEEPALIVE_MS = 1500;        // ... and at least this often while sending (shows "waiting for duty cycle")

struct FxRequest {
  char chId[9];
  char fid[9];
  char name[rcp::FILE_NAME_MAX + 1];
  uint8_t hash[32];
  uint32_t size;
  uint32_t histId;
  uint16_t tid;
  uint8_t kind;
};

struct OutCtx {
  bool active;
  char chId[9];
  char fid[9];
  uint16_t tid;
  uint32_t histId;
  bool markedSent;
  uint32_t lastNotify;
  rcp::FileOutInfo last;
  File f;
};

struct InCtx {
  bool used;
  char fid[9];
  uint32_t lastNotify;
  File f;
};

rcp::FileEngine s_file;
QueueHandle_t s_q = nullptr;
std::atomic<bool> s_pending{false};
char s_activeFid[9] = "";                      // written by the loop task only; read racily by fxActiveFid (a stale answer is harmless)
OutCtx s_out;
InCtx s_in[rcp::FILE_MAX_IN];
bool s_dutyWait = false;
uint32_t s_lastTick = 0;
uint32_t s_self = 0;

void chanHex(uint32_t num, char out[9]) { snprintf(out, 9, "%08x", (unsigned)num); }
bool chanExists(uint32_t chan) {
  Channel c;
  return channelFindNum(chan, c);
}

const char* whyText(rcp::FileReason r) {
  switch (r) {
    case rcp::FR_RETRIES: return "retries";
    case rcp::FR_REJECTED: return "rejected";
    case rcp::FR_CORRUPT: return "corrupt";
    case rcp::FR_CANCELLED: return "cancelled";
    case rcp::FR_AGE: return "age";
    case rcp::FR_STORAGE: return "storage";
    default: return "";
  }
}

// ---------------------------------------------------------------------------
// sender side
// ---------------------------------------------------------------------------
void closeOut() {
  if (s_out.f) s_out.f.close();
  s_out.active = false;
  s_activeFid[0] = 0;
  s_pending = false;
}

void notifyOut(const rcp::FileOutInfo& i, const char* st) {
  wsNotifyFileProg(s_out.chId, s_out.fid, true, st, i.done, i.size, whyText(i.why), s_dutyWait);
  s_out.lastNotify = millis();
}

size_t hkReadOut(void*, uint16_t tid, uint32_t offset, uint8_t* buf, size_t len) {
  if (!s_out.active || tid != s_out.tid) return 0;
  if (!s_out.f) {
    char p[24];
    filesPath(s_out.fid, "bin", p, sizeof(p));
    s_out.f = LittleFS.open(p, FILE_READ);
    if (!s_out.f) return 0;
  }
  if (!s_out.f.seek(offset)) return 0;
  return s_out.f.read(buf, len) == len ? len : 0;
}

void hkOut(void*, const rcp::FileOutInfo& i) {
  if (!s_out.active) return;
  s_out.last = i;
  bool known = chanExists(i.chan);
  switch (i.ev) {
    case rcp::FE_START:
    case rcp::FE_PROGRESS:
      if (i.linked && !s_out.markedSent) {
        s_out.markedSent = true;
        if (known) historySetStatus(s_out.chId, s_out.histId, HS_SENT);
        notifyOut(i, "run");
      } else if (millis() - s_out.lastNotify >= PROGRESS_MS) {
        notifyOut(i, i.linked ? "run" : "wait");
      }
      break;
    case rcp::FE_DONE:
      if (known) historySetStatus(s_out.chId, s_out.histId, HS_DELIVERED);
      notifyOut(i, "done");
      closeOut();
      break;
    case rcp::FE_FAILED:
      if (known) historySetStatus(s_out.chId, s_out.histId, HS_FAILED);
      notifyOut(i, "failed");
      closeOut();
      break;
  }
}

void feedQueue(uint32_t now) {
  if (s_out.active) return;
  FxRequest r;
  if (xQueueReceive(s_q, &r, 0) != pdTRUE) return;
  uint32_t chan = channelIdNum(r.chId);
  if (chan == 0 || !chanExists(chan)) {
    s_pending = false;
    return;
  }
  s_out = OutCtx();
  s_out.active = true;
  strlcpy(s_out.chId, r.chId, sizeof(s_out.chId));
  strlcpy(s_out.fid, r.fid, sizeof(s_out.fid));
  s_out.tid = r.tid;
  s_out.histId = r.histId;
  strlcpy(s_activeFid, r.fid, sizeof(s_activeFid));
  int res = s_file.submit(chan, r.tid, r.kind, r.size, r.hash, r.name, strlen(r.name), now);
  if (res != 0) {
    historySetStatus(r.chId, r.histId, HS_FAILED);
    rcp::FileOutInfo i{};
    i.tid = r.tid;
    i.chan = chan;
    i.ev = rcp::FE_FAILED;
    i.why = rcp::FR_STORAGE;
    i.size = r.size;
    notifyOut(i, "failed");
    closeOut();
  }
}

// ---------------------------------------------------------------------------
// receiver side
// ---------------------------------------------------------------------------
void closeIn(uint8_t slot) {
  if (s_in[slot].f) s_in[slot].f.close();
}

void dropInFiles(uint8_t slot) {
  closeIn(slot);
  if (!filesValidFid(s_in[slot].fid)) return;
  char p[24];
  filesPath(s_in[slot].fid, "part", p, sizeof(p));
  LittleFS.remove(p);
  filesPath(s_in[slot].fid, "st", p, sizeof(p));
  LittleFS.remove(p);
}

bool hkAccept(void*, uint8_t slot, uint32_t chan, uint32_t sender, uint16_t tid, uint8_t, uint32_t size,
              const uint8_t hash[rcp::FILE_HASH]) {
  if (!storageFsOk() || slot >= rcp::FILE_MAX_IN || filesFreeBytes() < size) return false;
  closeIn(slot);
  s_in[slot].used = true;
  s_in[slot].lastNotify = 0;
  filesFid(chan, sender, tid, hash, s_in[slot].fid);
  char part[24];
  filesPath(s_in[slot].fid, "part", part, sizeof(part));
  filesPath(s_in[slot].fid, "st", part, sizeof(part));
  LittleFS.remove(part);
  filesPath(s_in[slot].fid, "part", part, sizeof(part));
  File f = LittleFS.open(part, FILE_WRITE);
  if (!f) return false;
  uint8_t zeros[128];
  memset(zeros, 0, sizeof(zeros));
  uint32_t left = size;
  while (left) {                                    // the file gets its final size at once: later writes only overwrite
    size_t n = left < sizeof(zeros) ? left : sizeof(zeros);
    if (f.write(zeros, n) != n) {
      f.close();
      LittleFS.remove(part);
      return false;
    }
    left -= n;
  }
  f.close();
  return true;
}

bool hkWriteIn(void*, uint8_t slot, uint32_t offset, const uint8_t* data, size_t len) {
  if (slot >= rcp::FILE_MAX_IN || !s_in[slot].used) return false;
  if (!s_in[slot].f) {
    char p[24];
    filesPath(s_in[slot].fid, "part", p, sizeof(p));
    s_in[slot].f = LittleFS.open(p, "r+");
    if (!s_in[slot].f) return false;
  }
  return s_in[slot].f.seek(offset) && s_in[slot].f.write(data, len) == len;
}

bool hkVerifyIn(void*, uint8_t slot, const uint8_t hash[rcp::FILE_HASH]) {
  closeIn(slot);                                    // flushes
  char part[24], bin[24], st[24];
  filesPath(s_in[slot].fid, "part", part, sizeof(part));
  filesPath(s_in[slot].fid, "bin", bin, sizeof(bin));
  filesPath(s_in[slot].fid, "st", st, sizeof(st));
  File f = LittleFS.open(part, FILE_READ);
  if (!f) return false;
  Sha256 sh;
  uint8_t buf[128];
  while (f.available()) {
    size_t n = f.read(buf, sizeof(buf));
    if (n == 0) break;
    sh.update(buf, n);
  }
  f.close();
  uint8_t got[32];
  sh.finish(got);
  bool ok = memcmp(got, hash, 32) == 0;
  LittleFS.remove(st);
  if (ok) {
    LittleFS.remove(bin);
    ok = LittleFS.rename(part, bin);
  }
  if (!ok) LittleFS.remove(part);                   // a corrupt file is not kept
  return ok;
}

void hkIn(void*, const rcp::FileInInfo& i) {
  uint8_t slot = i.slot;
  if (slot >= rcp::FILE_MAX_IN) return;
  char chId[9];
  chanHex(i.chan, chId);
  const char* fid = s_in[slot].fid;
  bool known = chanExists(i.chan);
  uint32_t histId = 0;
  bool outgoing = false;
  FileRef ref;
  bool have = known && historyFindFile(chId, fid, histId, outgoing, ref);

  switch (i.ev) {
    case rcp::FE_START: {
      if (!known) break;
      if (have) {
        historySetStatus(chId, histId, HS_RECEIVING);
      } else {
        memset(&ref, 0, sizeof(ref));
        strlcpy(ref.fid, fid, sizeof(ref.fid));
        strlcpy(ref.name, i.name, sizeof(ref.name));
        ref.size = i.size;
        ref.kind = i.kind;
        ref.tid = i.tid;
        char fb[8], from[9];
        char name[RC_MAX_NAME + 1];
        strlcpy(name, protocolPeerName(i.chan, i.sender, fb, sizeof(fb)), sizeof(name));
        int64_t ts = historyNowMs();
        histId = historyAddInFile(chId, name, ref, ts, HS_RECEIVING);
        chanHex(i.sender, from);
        const char* label = i.kind == rcp::FK_PHOTO ? "[photo]" : (i.kind == rcp::FK_VOICE ? "[voice]" : ref.name);
        stateSetLast(name, label);
        wsNotifyIncomingFile(chId, from, name, ref, histId, ts);
      }
      wsNotifyFileProg(chId, fid, false, "run", i.done, i.size, "", false);
      s_in[slot].lastNotify = millis();
      break;
    }
    case rcp::FE_PROGRESS:
      if (millis() - s_in[slot].lastNotify >= PROGRESS_MS) {
        s_in[slot].lastNotify = millis();
        wsNotifyFileProg(chId, fid, false, "run", i.done, i.size, "", false);
      }
      break;
    case rcp::FE_DONE:
      if (have) historySetStatus(chId, histId, HS_RECEIVED);
      wsNotifyFileProg(chId, fid, false, "done", i.size, i.size, "", false);
      closeIn(slot);
      s_in[slot].used = false;
      break;
    case rcp::FE_FAILED:
      if (have) historySetStatus(chId, histId, HS_FAILED);
      wsNotifyFileProg(chId, fid, false, "failed", i.done, i.size, whyText(i.why), false);
      dropInFiles(slot);
      s_in[slot].used = false;
      break;
  }
}

// ---------------------------------------------------------------------------
// state of unfinished incoming transfers
// ---------------------------------------------------------------------------
void saveState(uint8_t slot) {
  if (!s_in[slot].used || !filesValidFid(s_in[slot].fid)) return;
  uint8_t blob[rcp::FILE_STATE_MAX];
  size_t n = s_file.exportIn(slot, blob, sizeof(blob));
  if (n == 0) return;
  if (s_in[slot].f) s_in[slot].f.flush();           // data first, then the note that says it is there
  char p[24];
  filesPath(s_in[slot].fid, "st", p, sizeof(p));
  File f = LittleFS.open(p, FILE_WRITE);
  if (!f) return;
  f.write(blob, n);
  f.close();
}

void restoreStates() {
  if (!storageFsOk()) return;
  String names[16];
  size_t n = 0;
  File dir = LittleFS.open("/f");
  if (!dir) return;
  File e = dir.openNextFile();
  while (e && n < 16) {
    names[n++] = e.name();
    e = dir.openNextFile();
  }
  dir.close();
  uint8_t restored = 0;
  for (size_t k = 0; k < n; k++) {
    const String& nm = names[k];
    if (nm.length() != 12) continue;                // "xxxxxxxx.ext"
    String fid = nm.substring(0, 8);
    if (!filesValidFid(fid.c_str())) continue;
    char part[24], st[24];
    filesPath(fid.c_str(), "part", part, sizeof(part));
    filesPath(fid.c_str(), "st", st, sizeof(st));
    if (nm.endsWith(".part") || nm.endsWith(".st")) {
      if (!nm.endsWith(".st") && LittleFS.exists(st)) continue;      // handled with its state file
      if (nm.endsWith(".part")) {                                    // data without a state: nothing to resume
        LittleFS.remove(part);
        continue;
      }
    } else {
      continue;
    }
    bool ok = false;
    File f = LittleFS.open(st, FILE_READ);
    if (f && restored < rcp::FILE_MAX_IN && LittleFS.exists(part)) {
      uint8_t blob[rcp::FILE_STATE_MAX];
      size_t len = f.read(blob, sizeof(blob));
      uint8_t slot = 0;
      if (len > 0 && s_file.importIn(blob, len, slot)) {
        s_in[slot].used = true;
        strlcpy(s_in[slot].fid, fid.c_str(), sizeof(s_in[slot].fid));
        ok = true;
        restored++;
      }
    }
    if (f) f.close();
    if (!ok) {
      LittleFS.remove(st);
      LittleFS.remove(part);
    }
  }
}

}  // namespace

// ---------------------------------------------------------------------------
void fxBegin(uint32_t selfId) {
  s_self = selfId;
  s_q = xQueueCreate(1, sizeof(FxRequest));
  s_out = OutCtx();
  for (auto& c : s_in) c.used = false;
  rcp::FileHooks hk{};
  hk.user = nullptr;
  hk.random = [](void*) -> uint32_t { return esp_random(); };
  hk.airMs = [](void*, size_t w) -> uint32_t { return radioAirMs(w); };
  hk.readOut = hkReadOut;
  hk.onOut = hkOut;
  hk.accept = hkAccept;
  hk.writeIn = hkWriteIn;
  hk.verifyIn = hkVerifyIn;
  hk.onIn = hkIn;
  s_file.init(hk, selfId);
  restoreStates();
}

bool fxOnRx(uint32_t now, const rcp::Plain& p) {
  s_file.onRx(now, p);
  return true;
}

bool fxPeek(uint32_t now, rcp::Plain& out, bool allowData) { return s_file.peek(now, out, allowData); }
void fxCommit(uint32_t now) {
  s_file.commit(now);
  s_dutyWait = false;
}
void fxDefer(uint32_t until) { s_file.defer(until); }
bool fxPendingChannel(uint32_t& chan) { return s_file.pendingChannel(chan); }

void fxDropChannel(uint32_t chan, uint32_t now) { s_file.dropChannel(chan, now); }

void fxDutyWait(bool waiting) { s_dutyWait = waiting; }

void fxLoop(uint32_t now) {
  if (now - s_lastTick < 50) return;
  s_lastTick = now;
  s_file.tick(now);
  feedQueue(now);
  uint8_t slot;
  while (s_file.takeDirty(slot)) saveState(slot);
  if (s_out.active && now - s_out.lastNotify >= KEEPALIVE_MS) {
    notifyOut(s_out.last, s_out.last.linked ? "run" : "wait");
  }
}

// ---------------------------------------------------------------------------
const char* fxSubmit(const char* chId, const char* fid, uint16_t tid, uint8_t kind, uint32_t size,
                     const uint8_t hash[32], const char* name, uint32_t histId) {
  if (!s_q || channelIdNum(chId) == 0 || !filesValidFid(fid) || tid == 0) return "bad_file";
  bool expected = false;
  if (!s_pending.compare_exchange_strong(expected, true)) return "busy";
  FxRequest r;
  memset(&r, 0, sizeof(r));
  strlcpy(r.chId, chId, sizeof(r.chId));
  strlcpy(r.fid, fid, sizeof(r.fid));
  strlcpy(r.name, name, sizeof(r.name));
  memcpy(r.hash, hash, 32);
  r.size = size;
  r.histId = histId;
  r.tid = tid;
  r.kind = kind;
  if (xQueueSend(s_q, &r, 0) != pdTRUE) {
    s_pending = false;
    return "busy";
  }
  return nullptr;
}

const char* fxResume(const char* chId, const char* fid) {
  if (!filesValidFid(fid) || channelIdNum(chId) == 0) return "bad_file";
  uint32_t id = 0;
  bool outgoing = false;
  FileRef ref;
  if (!historyFindFile(chId, fid, id, outgoing, ref) || !outgoing) return "no_file";
  if (s_pending.load()) return "busy";
  char p[24];
  filesPath(fid, "bin", p, sizeof(p));
  File f = LittleFS.open(p, FILE_READ);
  if (!f || f.size() != ref.size) return "no_file";
  Sha256 sh;
  uint8_t buf[128];
  while (f.available()) {
    size_t n = f.read(buf, sizeof(buf));
    if (n == 0) break;
    sh.update(buf, n);
  }
  f.close();
  uint8_t hash[32];
  sh.finish(hash);
  historySetStatus(chId, id, HS_QUEUED);                    // before the loop task can report anything newer
  const char* err = fxSubmit(chId, fid, ref.tid, ref.kind, ref.size, hash, ref.name, id);
  if (err) historySetStatus(chId, id, HS_FAILED);
  return err;
}

bool fxBusy() { return s_pending.load(); }

bool fxActiveFid(const char* fid) {
  return s_pending.load() && s_activeFid[0] && !strcmp(s_activeFid, fid);
}
