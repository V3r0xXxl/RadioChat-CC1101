// storage.h - persistent configuration (NVS) and the LittleFS mount.
//
// NVS namespace "rc"   : name, appw (Wi-Fi AP password), region, setup
// NVS namespace "rcch" : channel list (see channels.cpp)
// `pio run -t uploadfs` rewrites LittleFS only; NVS (settings, channels) survives it.
#pragma once

#include <Arduino.h>

void storageBegin();                 // mount LittleFS, load config into g_state, derive SSID / id
bool storageFsOk();
void storageSaveConfig();            // persist name / AP password / region / setup flag
void storageFactoryReset();          // erase config and channels (caller restarts)
