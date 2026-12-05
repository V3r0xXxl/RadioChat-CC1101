#include "files.h"

#include <LittleFS.h>

#include "crypto.h"
#include "storage.h"

bool filesValidFid(const char* s) {
  if (!s || strlen(s) != 8) return false;
  for (int i = 0; i < 8; i++) {
    char c = s[i];
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
  }
  return true;
}

void filesFid(uint32_t chan, uint32_t owner, uint16_t tid, const uint8_t hash[32], char out[9]) {
  uint8_t buf[4 + 4 + 2];
  for (int i = 0; i < 4; i++) {
    buf[i] = (uint8_t)(chan >> (24 - 8 * i));
    buf[4 + i] = (uint8_t)(owner >> (24 - 8 * i));
  }
  buf[8] = (uint8_t)(tid >> 8);
  buf[9] = (uint8_t)tid;
  Sha256 sh;
  sh.update(buf, sizeof(buf));
  sh.update(hash, 32);
  uint8_t d[32];
  sh.finish(d);
  hexEncode(d, 4, out);
}

void filesPath(const char* fid, const char* ext, char* out, size_t n) {
  snprintf(out, n, "/f/%s.%s", fid, ext);
}

void filesRemove(const char* fid) {
  if (!storageFsOk() || !filesValidFid(fid)) return;
  static const char* const EXT[] = {"bin", "part", "st"};
  for (const char* e : EXT) {
    char p[24];
    filesPath(fid, e, p, sizeof(p));
    if (LittleFS.exists(p)) LittleFS.remove(p);
  }
}

static void removeMatching(bool all) {
  if (!storageFsOk()) return;
  File dir = LittleFS.open("/f");
  if (!dir) return;
  String names[24];
  size_t n = 0;
  File e = dir.openNextFile();
  while (e && n < 24) {
    String nm = e.name();
    if (all || nm.endsWith(".tmp")) names[n++] = String("/f/") + nm;
    e = dir.openNextFile();
  }
  dir.close();
  for (size_t i = 0; i < n; i++) LittleFS.remove(names[i]);
}

void filesBegin() {
  if (!storageFsOk()) return;
  if (!LittleFS.exists("/f")) LittleFS.mkdir("/f");
  removeMatching(false);
}

void filesWipe() {
  for (int round = 0; round < 8; round++) removeMatching(true);     // 24 names per pass
}

uint32_t filesFreeBytes() {
  if (!storageFsOk()) return 0;
  size_t total = LittleFS.totalBytes(), used = LittleFS.usedBytes();
  if (total <= used + FILES_RESERVE) return 0;
  return (uint32_t)(total - used - FILES_RESERVE);
}
