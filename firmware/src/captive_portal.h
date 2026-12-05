// captive_portal.h - wildcard DNS + redirects of the OS connectivity probes.
//
// Honest limits: Android opens the "Sign in to network" page only when its probe
// (http://connectivitycheck.gstatic.com/generate_204 and friends) gets something other
// than HTTP 204. Private DNS, a VPN, "Smart network switch", HTTPS-only probes and
// vendor skins can stop it. When it does not open, the user types http://192.168.4.1.
#pragma once

#include <Arduino.h>
#include <IPAddress.h>

class AsyncWebServer;
class AsyncWebServerRequest;

#define RC_PORTAL_URL "http://192.168.4.1/portal"
#define RC_HOME_URL   "http://192.168.4.1/"

void captiveBegin(IPAddress apIp);                  // start the DNS server (port 53)
void captiveLoop();                                 // call from loop()
void captiveRegister(AsyncWebServer& server);       // routes for the OS probe URLs
bool captiveIsForeignHost(AsyncWebServerRequest* request);   // Host header is not ours
