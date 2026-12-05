#include "wifi_manager.h"

#include <WiFi.h>
#include <esp_system.h>

#include "state.h"
#include "storage.h"

static const IPAddress AP_IP(192, 168, 4, 1);
static const IPAddress AP_MASK(255, 255, 255, 0);
static const uint8_t   AP_CHANNEL = 1;
static const uint8_t   AP_MAX_CLIENTS = RC_MAX_WS;

IPAddress wifiApIp() { return AP_IP; }

bool wifiApPasswordValid(const char* pass) {
  if (!pass) return false;
  size_t n = strlen(pass);
  if (n < RC_AP_PASS_MIN || n > RC_AP_PASS_MAX) return false;
  for (size_t i = 0; i < n; i++) {
    if ((uint8_t)pass[i] < 0x21 || (uint8_t)pass[i] > 0x7E) return false;   // printable, no spaces
  }
  return true;
}

// First boot: random password, 10 characters from an alphabet without look-alikes
// (31 symbols, about 49 bits). Called after the Wi-Fi driver is up, because the
// ESP32 hardware RNG is only a true random source while the RF subsystem runs.
static void ensureApPassword() {
  Lock l;
  if (wifiApPasswordValid(g_state.apPass)) return;
  static const char ALPHABET[] = "abcdefghjkmnpqrstuvwxyz23456789";
  const uint32_t n = sizeof(ALPHABET) - 1;
  for (uint8_t i = 0; i < 10; i++) {
    g_state.apPass[i] = ALPHABET[esp_random() % n];
  }
  g_state.apPass[10] = 0;
  storageSaveConfig();
}

void wifiBegin() {
  WiFi.persistent(false);              // never write SSID / password into the Wi-Fi NVS area
  WiFi.mode(WIFI_AP);
  ensureApPassword();
  WiFi.softAPConfig(AP_IP, AP_IP, AP_MASK);
  bool ok;
  {
    Lock l;
    ok = WiFi.softAP(g_state.ssid, g_state.apPass, AP_CHANNEL, 0, AP_MAX_CLIENTS);
    Serial.printf("[wifi] AP \"%s\" %s, ip %s\n", g_state.ssid, ok ? "started" : "FAILED",
                  WiFi.softAPIP().toString().c_str());
    Serial.printf("[wifi] password: %s\n", g_state.apPass);
  }
}

uint8_t wifiStationCount() { return WiFi.softAPgetStationNum(); }
