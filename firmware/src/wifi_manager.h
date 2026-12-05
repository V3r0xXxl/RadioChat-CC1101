// wifi_manager.h - the Wi-Fi access point "RadioChat-XXXX" (WPA2, no internet uplink).
#pragma once

#include <Arduino.h>
#include <IPAddress.h>

IPAddress wifiApIp();                    // 192.168.4.1
void      wifiBegin();                   // generate the password on first boot, start the AP
uint8_t   wifiStationCount();            // phones associated with the AP
bool      wifiApPasswordValid(const char* pass);   // 8..32 printable ASCII characters
