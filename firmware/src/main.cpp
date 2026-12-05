// RadioChat - offline radio messenger.
// phone <-Wi-Fi-> this device <-CC1101 radio-> another device <-Wi-Fi-> phone, no internet needed.
#include <Arduino.h>

#include "board_config.h"
#include "captive_portal.h"
#include "channels.h"
#include "crypto.h"
#include "display.h"
#include "files.h"
#include "history.h"
#include "protocol.h"
#include "radio.h"
#include "state.h"
#include "storage.h"
#include "web_server.h"
#include "websocket.h"
#include "wifi_manager.h"

void setup() {
  rcBoardEarlyInit();                    // power rails, CS lines idle high, RF path
  Serial.begin(115200);
  stateInit();
  displayBegin();                        // M5.begin() on the M5 boards, TFT_eSPI on the T-Embed
  storageBegin();
  channelsBegin();
  historyBegin();
  filesBegin();
  rcBoardSelectBand(regionIs433(g_state.region));
  radioBegin();                          // a failure is shown on the screen and in the web UI, the rest still runs
  protocolBegin();
  wifiBegin();
  captiveBegin(wifiApIp());
  webBegin();
  Serial.printf("[boot] %s fw %s, id %s, LittleFS %s, setup %s\n", RC_BOARD_NAME, RC_FW_VERSION,
                g_state.deviceId, storageFsOk() ? "ok" : "FAILED", g_state.setupDone ? "done" : "pending");
}

void loop() {
  uint32_t now = millis();
  captiveLoop();
  wsLoop(now);
  displayLoop(now);
  protocolLoop(now);                     // before the flag below: it also reacts to channel changes
  if (g_channelsChanged) {
    g_channelsChanged = false;
    wsBroadcastChannels();
  }
  if (stateRestartDue()) {
    Serial.println("[boot] restarting");
    ESP.restart();
  }
  vTaskDelay(pdMS_TO_TICKS(1));          // yield to the Wi-Fi / AsyncTCP tasks, never delay()
}
