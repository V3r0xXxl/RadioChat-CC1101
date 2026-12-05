#include "channels.h"

#include <Preferences.h>
#include <esp_system.h>

#include "crypto.h"

// ---------------------------------------------------------------------------
// Regions. Limits follow ETSI EN 300 220 / ERC Rec. 70-03 (EU SRD bands) as I read them;
// the law of your country decides, check it before transmitting (see README).
//   868.000-868.600 MHz : 1 %    duty, 25 mW ERP  (14 dBm)
//   868.700-869.200 MHz : 0.1 %  duty, 25 mW ERP  (14 dBm)
//   869.400-869.650 MHz : 10 %   duty, 500 mW ERP (capped here at the CC1101 max, 10 dBm)
//   433.050-434.790 MHz : 10 %   duty, 10 mW ERP  (10 dBm)
// ---------------------------------------------------------------------------
static const Band BANDS_EU868[] = {
  {868000, 868600,  10, 14},
  {868700, 869200,   1, 14},
  {869400, 869650, 100, 10},
};
static const Band BANDS_EU433[] = {
  {433050, 434790, 100, 10},
};
static const Region REGIONS[] = {
  {"eu868", "EU 868 MHz (SRD)", BANDS_EU868, sizeof(BANDS_EU868) / sizeof(BANDS_EU868[0])},
  {"eu433", "EU 433 MHz (ISM)", BANDS_EU433, sizeof(BANDS_EU433) / sizeof(BANDS_EU433[0])},
};
static const uint32_t RATES[] = {1200, 4800, 9600, 38400};
// Output powers accepted by RadioLib 7.8 CC1101::setOutputPower() (-30, -20, -15, -10, 0, 5, 7, 10 dBm),
// from -15 up to the CC1101 maximum of +10 dBm.
static const int8_t POWERS[] = {-15, -10, 0, 5, 7, 10};

uint8_t regionCount() { return sizeof(REGIONS) / sizeof(REGIONS[0]); }

const Region* regionAt(uint8_t idx) {
  return idx < regionCount() ? &REGIONS[idx] : &REGIONS[0];
}

int regionIndex(const char* id) {
  if (!id) return -1;
  for (uint8_t i = 0; i < regionCount(); i++) {
    if (strcmp(REGIONS[i].id, id) == 0) return i;
  }
  return -1;
}

bool regionIs433(uint8_t idx) { return strcmp(regionAt(idx)->id, "eu433") == 0; }

uint8_t rateCount() { return sizeof(RATES) / sizeof(RATES[0]); }
uint32_t rateAt(uint8_t i) { return RATES[i < rateCount() ? i : 0]; }
uint8_t powerCount() { return sizeof(POWERS) / sizeof(POWERS[0]); }
int8_t powerAt(uint8_t i) { return POWERS[i < powerCount() ? i : 0]; }

const Band* bandFind(uint8_t region, uint32_t freqKHz) {
  const Region* r = regionAt(region);
  for (uint8_t i = 0; i < r->nBands; i++) {
    const Band& b = r->bands[i];
    if (freqKHz >= b.minKHz + RC_BAND_MARGIN_KHZ && freqKHz + RC_BAND_MARGIN_KHZ <= b.maxKHz) return &b;
  }
  return nullptr;
}

const char* channelParamsCheck(uint8_t region, uint32_t freqKHz, uint32_t rate, int power) {
  const Band* band = bandFind(region, freqKHz);
  if (!band) return "bad_freq";
  bool rateOk = false;
  for (uint8_t i = 0; i < rateCount(); i++) rateOk |= (RATES[i] == rate);
  if (!rateOk) return "bad_rate";
  bool powerOk = false;
  for (uint8_t i = 0; i < powerCount(); i++) powerOk |= (POWERS[i] == power);
  if (!powerOk || power > band->maxDbm) return "bad_power";
  return nullptr;
}

bool textValid(const char* s, size_t maxBytes, bool allowNewline) {
  if (!s) return false;
  size_t n = 0;
  bool visible = false;
  const uint8_t* p = (const uint8_t*)s;
  while (*p) {
    uint8_t c = *p;
    size_t len;
    if (c < 0x80) {
      if (c == '\n') {
        if (!allowNewline) return false;
      } else if (c < 0x20 || c == 0x7F) {
        return false;
      } else if (c != ' ') {
        visible = true;
      }
      len = 1;
    } else if (c >= 0xC2 && c <= 0xDF) {
      len = 2;
      if ((p[1] & 0xC0) != 0x80) return false;
      if (c == 0xC2 && p[1] < 0xA0) return false;          // C1 control characters
      visible = true;
    } else if (c >= 0xE0 && c <= 0xEF) {
      len = 3;
      if ((p[1] & 0xC0) != 0x80 || p[1] == 0 || (p[2] & 0xC0) != 0x80) return false;
      if (c == 0xE0 && p[1] < 0xA0) return false;          // overlong
      if (c == 0xED && p[1] > 0x9F) return false;          // surrogates
      visible = true;
    } else if (c >= 0xF0 && c <= 0xF4) {
      len = 4;
      if ((p[1] & 0xC0) != 0x80 || (p[2] & 0xC0) != 0x80 || (p[3] & 0xC0) != 0x80) return false;
      if (c == 0xF0 && p[1] < 0x90) return false;          // overlong
      if (c == 0xF4 && p[1] > 0x8F) return false;          // > U+10FFFF
      visible = true;
    } else {
      return false;
    }
    n += len;
    if (n > maxBytes) return false;
    p += len;
  }
  return visible;
}

// ---------------------------------------------------------------------------
// Channel list (RAM copy guarded by Lock, persisted as one JSON string in NVS).
// ---------------------------------------------------------------------------
static Channel s_list[RC_MAX_CHANNELS];
static uint8_t s_count = 0;
static Preferences s_prefs;
static bool s_prefsOpen = false;

static bool validId(const char* id) {
  if (!id || strlen(id) != 8) return false;
  for (uint8_t i = 0; i < 8; i++) {
    char c = id[i];
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
  }
  return true;
}

static int findIndex(const char* id) {
  for (uint8_t i = 0; i < s_count; i++) {
    if (strcmp(s_list[i].id, id) == 0) return i;
  }
  return -1;
}

static void saveLocked() {
  if (!s_prefsOpen) return;
  JsonDocument doc;
  JsonArray arr = doc.to<JsonArray>();
  for (uint8_t i = 0; i < s_count; i++) {
    JsonObject o = arr.add<JsonObject>();
    o["i"] = s_list[i].id;
    o["n"] = s_list[i].name;
    o["f"] = s_list[i].freqKHz;
    o["r"] = s_list[i].rate;
    o["p"] = s_list[i].power;
    o["x"] = s_list[i].hasPass;
    char hx[65];
    hexEncode(s_list[i].salt, 16, hx);
    o["s"] = hx;
    hexEncode(s_list[i].key, 32, hx);
    o["k"] = hx;
    hexEncode(s_list[i].kcv, 4, hx);
    o["c"] = hx;
    if (s_list[i].dm) o["d"] = true;
    o["rc"] = s_list[i].rcpt;
    o["ty"] = s_list[i].typ;
  }
  String s;
  serializeJson(doc, s);
  s_prefs.putString("list", s);
  s_prefs.putString("sel", g_state.selId);
}

static void changedLocked() {
  saveLocked();
  g_channelsChanged = true;
}

void channelsBegin() {
  Lock l;
  s_prefsOpen = s_prefs.begin("rcch", false);
  s_count = 0;
  g_state.selId[0] = 0;
  if (!s_prefsOpen) return;

  String raw = s_prefs.getString("list", "");
  if (raw.length() > 0) {
    JsonDocument doc;
    if (!deserializeJson(doc, raw)) {
      for (JsonObjectConst o : doc.as<JsonArrayConst>()) {
        if (s_count >= RC_MAX_CHANNELS) break;
        const char* id = o["i"] | "";
        const char* nm = o["n"] | "";
        if (!validId(id) || !textValid(nm, RC_MAX_NAME, false)) continue;
        Channel& c = s_list[s_count];
        strlcpy(c.id, id, sizeof(c.id));
        strlcpy(c.name, nm, sizeof(c.name));
        c.freqKHz = o["f"] | 0u;
        c.rate = o["r"] | 0u;
        c.power = (int8_t)(o["p"] | 0);
        c.hasPass = o["x"] | false;
        c.dm = o["d"] | false;
        c.rcpt = o["rc"] | c.dm;
        c.typ = o["ty"] | c.dm;
        if (o["k"].is<const char*>()) {
          if (!hexDecode(o["s"] | "", c.salt, 16) || !hexDecode(o["k"] | "", c.key, 32) ||
              !hexDecode(o["c"] | "", c.kcv, 4)) {
            continue;                     // damaged record
          }
        } else {                          // a stage-1 record has no key material: it was an open channel
          c.hasPass = false;
          memset(c.salt, 0, sizeof(c.salt));
          cryptoOpenKey(channelIdNum(id), c.key);
          cryptoKcv(c.key, c.kcv);
        }
        s_count++;
      }
    }
  }
  String sel = s_prefs.getString("sel", "");
  if (findIndex(sel.c_str()) >= 0) {
    strlcpy(g_state.selId, sel.c_str(), sizeof(g_state.selId));
  } else if (s_count > 0) {
    strlcpy(g_state.selId, s_list[0].id, sizeof(g_state.selId));
  }
}

void channelsWipe() {
  Lock l;
  if (s_prefsOpen) s_prefs.clear();
  s_count = 0;
  g_state.selId[0] = 0;
  g_channelsChanged = true;
}

uint8_t channelsCount() {
  Lock l;
  return s_count;
}

bool channelCopy(uint8_t index, Channel& out) {
  Lock l;
  if (index >= s_count) return false;
  out = s_list[index];
  return true;
}

bool channelFindCopy(const char* id, Channel& out) {
  Lock l;
  int i = id ? findIndex(id) : -1;
  if (i < 0) return false;
  out = s_list[i];
  return true;
}

uint32_t channelIdNum(const char* id) {
  if (!validId(id)) return 0;
  uint32_t v = 0;
  for (uint8_t i = 0; i < 8; i++) {
    char ch = id[i];
    v = (v << 4) | (uint32_t)(ch <= '9' ? ch - '0' : ch - 'a' + 10);
  }
  return v;
}

bool channelFindNum(uint32_t idNum, Channel& out) {
  Lock l;
  for (uint8_t i = 0; i < s_count; i++) {
    if (channelIdNum(s_list[i].id) == idNum) {
      out = s_list[i];
      return true;
    }
  }
  return false;
}

bool channelsFitRegion(uint8_t region) {
  Lock l;
  for (uint8_t i = 0; i < s_count; i++) {
    if (channelParamsCheck(region, s_list[i].freqKHz, s_list[i].rate, s_list[i].power)) return false;
  }
  return true;
}

static const char* addLocked(const char* id, const char* name, uint32_t f, uint32_t r, int p,
                             const ChannelSecret* sec, bool dm) {
  if (s_count >= RC_MAX_CHANNELS) return "limit";
  if (!textValid(name, RC_MAX_NAME, false)) return "bad_name";
  const char* e = channelParamsCheck(g_state.region, f, r, p);
  if (e) return e;
  Channel& c = s_list[s_count];
  memset(&c, 0, sizeof(c));
  strlcpy(c.id, id, sizeof(c.id));
  strlcpy(c.name, name, sizeof(c.name));
  c.freqKHz = f;
  c.rate = r;
  c.power = (int8_t)p;
  c.dm = dm;
  c.rcpt = dm;                                   // personal chats: both on; groups: both off until the user turns them on
  c.typ = dm;
  if (sec && sec->hasPass) {
    c.hasPass = true;
    memcpy(c.salt, sec->salt, sizeof(c.salt));
    memcpy(c.key, sec->key, sizeof(c.key));
    memcpy(c.kcv, sec->kcv, sizeof(c.kcv));
  } else {
    cryptoOpenKey(channelIdNum(id), c.key);
    cryptoKcv(c.key, c.kcv);
  }
  s_count++;
  if (g_state.selId[0] == 0) strlcpy(g_state.selId, c.id, sizeof(g_state.selId));
  changedLocked();
  return nullptr;
}

const char* channelCreate(const char* name, uint32_t freqKHz, uint32_t rate, int power,
                          const ChannelSecret* sec, char* outId, bool dm) {
  Lock l;
  char id[9];
  do {
    snprintf(id, sizeof(id), "%08x", (unsigned)esp_random());
  } while (findIndex(id) >= 0 || channelIdNum(id) == 0);
  const char* e = addLocked(id, name, freqKHz, rate, power, sec, dm);
  if (!e && outId) strlcpy(outId, id, 9);
  return e;
}

const char* channelJoin(const char* id, const char* name, uint32_t freqKHz, uint32_t rate, int power,
                        const ChannelSecret* sec, bool dm) {
  Lock l;
  if (!validId(id) || channelIdNum(id) == 0) return "bad_id";
  if (findIndex(id) >= 0) return "exists";
  return addLocked(id, name, freqKHz, rate, power, sec, dm);
}

const char* channelSetFlags(const char* id, bool rcpt, bool typ) {
  Lock l;
  int i = id ? findIndex(id) : -1;
  if (i < 0) return "no_channel";
  s_list[i].rcpt = rcpt;
  s_list[i].typ = typ;
  changedLocked();
  return nullptr;
}

const char* channelDelete(const char* id) {
  Lock l;
  int i = id ? findIndex(id) : -1;
  if (i < 0) return "no_channel";
  for (uint8_t k = i; k + 1 < s_count; k++) s_list[k] = s_list[k + 1];
  s_count--;
  if (strcmp(g_state.selId, id) == 0) {
    g_state.selId[0] = 0;
    if (s_count > 0) strlcpy(g_state.selId, s_list[0].id, sizeof(g_state.selId));
  }
  changedLocked();
  return nullptr;
}

const char* channelSelect(const char* id) {
  Lock l;
  if (!id || findIndex(id) < 0) return "no_channel";
  if (strcmp(g_state.selId, id) != 0) {
    strlcpy(g_state.selId, id, sizeof(g_state.selId));
    changedLocked();
  }
  return nullptr;
}

void channelSelectNext() {
  Lock l;
  if (s_count == 0) return;
  int i = findIndex(g_state.selId);
  i = (i + 1) % s_count;
  strlcpy(g_state.selId, s_list[i].id, sizeof(g_state.selId));
  changedLocked();
}

void channelsToJson(JsonArray arr) {
  Lock l;
  for (uint8_t i = 0; i < s_count; i++) {
    JsonObject o = arr.add<JsonObject>();
    o["id"] = s_list[i].id;
    o["name"] = s_list[i].name;
    o["freq"] = s_list[i].freqKHz;
    o["rate"] = s_list[i].rate;
    o["power"] = s_list[i].power;
    o["lock"] = s_list[i].hasPass;
    o["dm"] = s_list[i].dm;
    o["rcpt"] = s_list[i].rcpt;
    o["typ"] = s_list[i].typ;
    char hx[33];
    hexEncode(s_list[i].kcv, 4, hx);
    o["kcv"] = hx;
    if (s_list[i].hasPass) {
      hexEncode(s_list[i].salt, 16, hx);
      o["salt"] = hx;
    }
  }
}
