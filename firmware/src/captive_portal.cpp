#include "captive_portal.h"

#include <DNSServer.h>
#include <ESPAsyncWebServer.h>

static DNSServer s_dns;

// URLs that Android, iOS / macOS, Windows and Firefox request to detect a captive portal.
static const char* const PROBE_PATHS[] = {
  "/generate_204",            // Android
  "/gen_204",                 // Android / Chrome
  "/hotspot-detect.html",     // iOS / macOS
  "/library/test/success.html",
  "/success.txt",             // Firefox / some Linux
  "/canonical.html",          // Firefox
  "/connecttest.txt",         // Windows 10/11
  "/ncsi.txt",                // Windows
  "/redirect",                // Windows
  "/fwlink",                  // Windows
};

void captiveBegin(IPAddress apIp) {
  s_dns.setErrorReplyCode(DNSReplyCode::NoError);
  s_dns.start(53, "*", apIp);          // every name resolves to us
}

void captiveLoop() {
  s_dns.processNextRequest();
}

void captiveRegister(AsyncWebServer& server) {
  for (size_t i = 0; i < sizeof(PROBE_PATHS) / sizeof(PROBE_PATHS[0]); i++) {
    server.on(PROBE_PATHS[i], HTTP_ANY, [](AsyncWebServerRequest* request) {
      request->redirect(RC_PORTAL_URL);
    });
  }
}

bool captiveIsForeignHost(AsyncWebServerRequest* request) {
  String host = request->host();
  return !(host == "192.168.4.1" || host.startsWith("192.168.4.1:"));
}
