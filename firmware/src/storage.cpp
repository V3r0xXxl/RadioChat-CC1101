#include "storage.h"

#include <LittleFS.h>
#include <Preferences.h>

#include "board_config.h"
#include "channels.h"
#include "history.h"
#include "state.h"

static bool s_fsOk = false;
static Preferences s_prefs;
static bool s_open = false;

bool storageFsOk() { return s_fsOk; }

void storageBegin() {
  // true = format the partition if it holds no valid LittleFS yet (first boot).
  s_fsOk = LittleFS.begin(true);

  uint64_t mac = ESP.getEfuseMac();               // mac[0] is the least significant byte
  Lock l;
  snprintf(g_state.deviceId, sizeof(g_state.deviceId), "%08x", (unsigned)(uint32_t)(mac >> 16));
  snprintf(g_state.ssid, sizeof(g_state.ssid), "RadioChat-%02X%02X",
           (unsigned)(uint8_t)(mac >> 32), (unsigned)(uint8_t)(mac >> 40));

  s_open = s_prefs.begin("rc", false);
  char defName[RC_MAX_NAME + 1];
  snprintf(defName, sizeof(defName), "RC-%.4s", g_state.deviceId + 4);

  if (s_open) {
    String n = s_prefs.getString("name", defName);
    strlcpy(g_state.name, n.c_str(), sizeof(g_state.name));
    String pw = s_prefs.getString("appw", "");
    strlcpy(g_state.apPass, pw.c_str(), sizeof(g_state.apPass));
    g_state.region = s_prefs.getUChar("region", 0);
    g_state.setupDone = s_prefs.getBool("setup", false);
  } else {
    strlcpy(g_state.name, defName, sizeof(g_state.name));
  }
  if (g_state.region >= regionCount()) g_state.region = 0;
  if (!textValid(g_state.name, RC_MAX_NAME, false)) strlcpy(g_state.name, defName, sizeof(g_state.name));
  g_state.radioReady = false;
}

void storageSaveConfig() {
  Lock l;
  if (!s_open) return;
  s_prefs.putString("name", g_state.name);
  s_prefs.putString("appw", g_state.apPass);
  s_prefs.putUChar("region", g_state.region);
  s_prefs.putBool("setup", g_state.setupDone);
}

void storageFactoryReset() {
  Lock l;
  if (s_open) s_prefs.clear();
  channelsWipe();
  historyWipe();
}
