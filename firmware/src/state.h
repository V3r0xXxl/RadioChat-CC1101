// state.h - shared application state and the one lock that protects it.
//
// Threads: Arduino loop() and the AsyncTCP task (WebSocket / HTTP callbacks) run
// concurrently. Everything in g_state that is a string, and the channel list, is read
// and written only while holding a Lock.
#pragma once

#include <Arduino.h>

#define RC_MAX_WS        4      // simultaneous WebSocket clients (phones)
#define RC_MAX_CHANNELS  8
#define RC_MAX_NAME      32     // bytes, UTF-8, device / channel names
#define RC_MAX_TEXT      200    // bytes, UTF-8, one text message
#define RC_AP_PASS_MIN   8
#define RC_AP_PASS_MAX   32

struct RadioStats {
  uint32_t freqKHz;
  int16_t  rssi;        // dBm of the last received frame
  uint8_t  lqi;
  uint32_t sent;        // packets transmitted (retransmissions included)
  uint32_t recv;        // authenticated packets accepted
  uint32_t lost;        // messages that could not be sent / completed
  uint32_t crc;         // frames rejected by the CC1101 CRC check
  uint32_t auth;        // frames that failed authentication (other network, wrong key, damaged)
  uint32_t replays;     // authenticated packets rejected as replays
  uint32_t retries;     // retransmission rounds
  uint32_t dutyUsed;    // ms on air during the last hour in the current sub-band
  uint32_t dutyBudget;  // ms per hour allowed there
  int16_t  err;         // RadioLib code of the last init failure (0 = none)
};

struct AppState {
  char     deviceId[9];             // 8 hex chars, derived from the eFuse MAC
  char     ssid[24];                // RadioChat-XXXX
  char     name[RC_MAX_NAME + 1];   // user visible device / profile name
  char     apPass[RC_AP_PASS_MAX + 1];
  uint8_t  region;                  // index into the region table (channels.h)
  bool     setupDone;
  bool     radioReady;              // false until the radio driver exists (stage 2)
  char     selId[9];                // channel selected on the device screen ("" = none)
  RadioStats radio;
  bool     hasLast;                 // last message shown on the device screen
  char     lastFrom[RC_MAX_NAME + 1];
  char     lastText[RC_MAX_TEXT + 1];
  uint8_t  wsClients;
};

extern AppState g_state;
extern volatile bool g_channelsChanged;   // set by anyone, consumed by loop() -> broadcast

// RAII recursive lock.
class Lock {
 public:
  Lock();
  ~Lock();
  Lock(const Lock&) = delete;
  Lock& operator=(const Lock&) = delete;
};

void stateInit();
void stateSetLast(const char* from, const char* text);
void stateScheduleRestart(uint32_t inMs);
bool stateRestartDue();
