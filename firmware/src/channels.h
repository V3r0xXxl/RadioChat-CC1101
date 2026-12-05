// channels.h - radio regions (legal limits) and the channel list.
//
// A channel is a set of public radio parameters plus an id. Channel passwords and
// message encryption arrive in stage 2; stage 1 channels are therefore open.
#pragma once

#include <Arduino.h>
#include <ArduinoJson.h>
#include "state.h"

// One licence-exempt sub-band. Frequencies in kHz, duty in permille (10 = 1 %).
struct Band {
  uint32_t minKHz;
  uint32_t maxKHz;
  uint16_t dutyPermille;
  int8_t   maxDbm;        // legal ERP limit capped to what the CC1101 can deliver
};

struct Region {
  const char* id;
  const char* name;
  const Band* bands;
  uint8_t     nBands;
};

// Key material of a channel. `salt` and `kcv` are public (they go into the share code);
// `key` is the derived AES-256 key and never leaves the device.
struct ChannelSecret {
  bool    hasPass;
  uint8_t salt[16];
  uint8_t key[32];
  uint8_t kcv[4];
};

struct Channel {
  char     id[9];                 // 8 lowercase hex chars
  char     name[RC_MAX_NAME + 1];
  uint32_t freqKHz;
  uint32_t rate;                  // bit/s
  int8_t   power;                 // dBm at the CC1101 output
  bool     hasPass;               // false: key derived from the public id, readable by anyone
  uint8_t  salt[16];
  uint8_t  key[32];
  uint8_t  kcv[4];
  bool     dm;                    // personal (two-person) chat: created from a QR / link, shown as a person, not a channel
  bool     rcpt;                  // send and show "read" markers (local choice, not part of the share code)
  bool     typ;                   // send and show "typing..." (local choice)
};

// Local choices made when a channel is created / joined. nullptr = defaults: a personal chat has both on,
// a group channel has both off (every extra packet costs air time that is limited by law).
struct ChannelFlags {
  bool dm;
  bool rcpt;
  bool typ;
};

constexpr uint32_t RC_BAND_MARGIN_KHZ = 75;   // keep the carrier + modulation inside the band

uint8_t       regionCount();
const Region* regionAt(uint8_t idx);
int           regionIndex(const char* id);          // -1 if unknown
bool          regionIs433(uint8_t idx);

uint8_t       rateCount();
uint32_t      rateAt(uint8_t i);
uint8_t       powerCount();
int8_t        powerAt(uint8_t i);

const Band*   bandFind(uint8_t region, uint32_t freqKHz);   // nullptr if outside every sub-band
uint32_t      channelIdNum(const char* id);                  // 8 hex chars -> number (0 if invalid)

// nullptr when valid, otherwise a short error code (see ERR table in app.js).
const char*   channelParamsCheck(uint8_t region, uint32_t freqKHz, uint32_t rate, int power);
// true when every stored channel is legal in the given region.
bool          channelsFitRegion(uint8_t region);

// UTF-8 text check: valid encoding, no control characters (except \n if allowed),
// at least one non-space character, at most maxBytes bytes.
bool          textValid(const char* s, size_t maxBytes, bool allowNewline);

void          channelsBegin();
void          channelsWipe();                       // factory reset
uint8_t       channelsCount();
bool          channelCopy(uint8_t index, Channel& out);
bool          channelFindCopy(const char* id, Channel& out);
bool          channelFindNum(uint32_t idNum, Channel& out);
// `sec` = nullptr (or hasPass == false) creates an open channel.
const char*   channelCreate(const char* name, uint32_t freqKHz, uint32_t rate, int power,
                            const ChannelSecret* sec, char* outId, bool dm = false);
const char*   channelJoin(const char* id, const char* name, uint32_t freqKHz, uint32_t rate, int power,
                          const ChannelSecret* sec, bool dm = false);
const char*   channelSetFlags(const char* id, bool rcpt, bool typ);
const char*   channelDelete(const char* id);
const char*   channelSelect(const char* id);
void          channelSelectNext();
void          channelsToJson(JsonArray arr);
