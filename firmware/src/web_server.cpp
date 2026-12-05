#include "web_server.h"

#include <ArduinoJson.h>
#include <ESPAsyncWebServer.h>
#include <LittleFS.h>

#include "board_config.h"
#include "captive_portal.h"
#include "files.h"
#include "state.h"
#include "storage.h"
#include "websocket.h"

static AsyncWebServer s_server(80);

// Shown when LittleFS holds no web UI yet (firmware flashed, `uploadfs` not run).
static const char FALLBACK_HTML[] =
  "<!doctype html><html lang=\"ru\"><head><meta charset=\"utf-8\">"
  "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">"
  "<title>RadioChat</title></head><body style=\"font-family:sans-serif;padding:16px\">"
  "<h2>RadioChat</h2>"
  "<p>Прошивка работает, но веб-интерфейс не загружен в память устройства.</p>"
  "<p>Выполните на компьютере: <code>pio run -e &lt;env&gt; -t uploadfs</code></p>"
  "</body></html>";

static void sendFile(AsyncWebServerRequest* request, const char* path, const char* mime) {
  if (!LittleFS.exists(path)) {
    request->send(200, "text/html; charset=utf-8", FALLBACK_HTML);
    return;
  }
  AsyncWebServerResponse* r = request->beginResponse(LittleFS, path, mime);
  r->addHeader("Cache-Control", "no-cache");
  request->send(r);
}

void webBegin() {
  wsAttach(s_server);
  captiveRegister(s_server);
  filesHttpRegister(s_server);

  s_server.on("/", HTTP_GET, [](AsyncWebServerRequest* request) {
    if (captiveIsForeignHost(request)) {
      request->redirect(RC_PORTAL_URL);
      return;
    }
    sendFile(request, "/index.html", "text/html");
  });

  s_server.on("/portal", HTTP_GET, [](AsyncWebServerRequest* request) {
    sendFile(request, "/portal.html", "text/html");
  });

  s_server.on("/api/info", HTTP_GET, [](AsyncWebServerRequest* request) {
    JsonDocument d;
    {
      Lock l;
      d["fw"] = RC_FW_VERSION;
      d["board"] = RC_BOARD_ID;
      d["id"] = g_state.deviceId;
      d["ssid"] = g_state.ssid;
    }
    d["fs"] = storageFsOk();
    d["url"] = RC_HOME_URL;
    String s;
    serializeJson(d, s);
    request->send(200, "application/json", s);
  });

  // Only the UI assets are exposed (not the whole file system: later stages keep
  // message history and files in LittleFS, and those must never be served by URL).
  static const char* const ASSETS[] = {"/app.js", "/chat.js", "/i18n.js", "/emoji.js", "/lang-en.js", "/lang-de.js", "/qr.js", "/media.js", "/style.css", "/manifest.json", "/icon.svg"};
  for (size_t i = 0; i < sizeof(ASSETS) / sizeof(ASSETS[0]); i++) {
    s_server.serveStatic(ASSETS[i], LittleFS, ASSETS[i]).setCacheControl("no-cache");
  }

  s_server.onNotFound([](AsyncWebServerRequest* request) {
    if (captiveIsForeignHost(request)) {
      request->redirect(RC_PORTAL_URL);
    } else {
      request->send(404, "text/plain", "Not found");
    }
  });

  s_server.begin();
}
