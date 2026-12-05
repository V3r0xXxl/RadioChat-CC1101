#include "radio.h"

#include <RadioLib.h>
#include <SPI.h>

#include "board_config.h"
#include "channels.h"
#include "state.h"

static const uint8_t SYNC_H = 0xE5;
static const uint8_t SYNC_L = 0x3A;
static const uint8_t PREAMBLE_BITS = 32;
static const uint8_t MAX_PKT = 63;

// FSK settings per bit rate. The receive bandwidth leaves room for the signal itself
// (rate + 2 * deviation) plus the frequency offset between two cheap crystals (about +-17 kHz
// at 868 MHz); these are engineering estimates, field-test them before relying on the range.
struct Mod {
  uint32_t rate;
  float br;        // kbit/s
  float dev;       // kHz
  float bw;        // kHz, must be one of the CC1101 steps
};
static const Mod MODS[] = {
  {1200, 1.2f, 5.2f, 81.0f},
  {4800, 4.8f, 12.0f, 102.0f},
  {9600, 9.6f, 20.0f, 116.0f},
  {38400, 38.4f, 20.0f, 135.0f},
};

static const Mod* modFor(uint32_t rate) {
  for (const auto& m : MODS) {
    if (m.rate == rate) return &m;
  }
  return nullptr;
}

#if !RC_RADIO_SPI_SHARED
static SPIClass s_spi(RC_RADIO_SPI_BUS);
#endif
static Module* s_mod = nullptr;
static CC1101* s_radio = nullptr;
static volatile bool s_irq = false;
static bool s_ready = false;
static bool s_txActive = false;
static uint32_t s_txStart = 0;
static uint32_t s_txTimeout = 0;
static RadioProfile s_prof = {0, 4800, 0};

static void IRAM_ATTR onIrq() { s_irq = true; }

bool radioReady() { return s_ready; }
const RadioProfile& radioProfile() { return s_prof; }
bool radioTxActive() { return s_txActive; }

uint32_t radioAirMs(size_t wireLen) {
  // preamble 4 + sync 2 + length 1 + packet + CRC 2 bytes
  uint32_t rate = s_prof.rate ? s_prof.rate : 4800;
  uint32_t bits = (uint32_t)(PREAMBLE_BITS / 8 + 2 + 1 + wireLen + 2) * 8;
  return (bits * 1000UL + rate - 1) / rate;
}

#define STEP(expr) do { if (st == RADIOLIB_ERR_NONE) st = (expr); } while (0)

bool radioBegin() {
  const bool band433 = regionIs433(g_state.region);
  const Mod* m = modFor(4800);
  float f = band433 ? 433.2f : 868.1f;

#if RC_RADIO_SPI_SHARED
  SPIClass& bus = SPI;                   // already started by TFT_eSPI with the same pins
#else
  s_spi.begin(RC_CC1101_SCK, RC_CC1101_MISO, RC_CC1101_MOSI, -1);   // CS is driven by RadioLib
  SPIClass& bus = s_spi;
#endif
  uint32_t gdo2 = RC_CC1101_GDO2 >= 0 ? (uint32_t)RC_CC1101_GDO2 : (uint32_t)RADIOLIB_NC;
  s_mod = new Module(RC_CC1101_CS, RC_CC1101_GDO0, RADIOLIB_NC, gdo2, bus);
  s_radio = new CC1101(s_mod);

  int16_t st = s_radio->begin(f, m->br, m->dev, m->bw, 0, PREAMBLE_BITS);
  STEP(s_radio->setSyncWord(SYNC_H, SYNC_L, 0, false));
  STEP(s_radio->setEncoding(RADIOLIB_ENCODING_WHITENING));
  STEP(s_radio->variablePacketLengthMode(MAX_PKT));
  if (st != RADIOLIB_ERR_NONE) {
    Lock l;
    g_state.radio.err = st;
    g_state.radioReady = false;
    Serial.printf("[radio] CC1101 init failed, RadioLib code %d (check wiring / module band)\n", (int)st);
    return false;
  }
  s_radio->setPacketReceivedAction(onIrq);
  s_radio->setPacketSentAction(onIrq);
  st = s_radio->startReceive();
  if (st != RADIOLIB_ERR_NONE) {
    Lock l;
    g_state.radio.err = st;
    g_state.radioReady = false;
    Serial.printf("[radio] startReceive failed, code %d\n", (int)st);
    return false;
  }
  s_ready = true;
  s_prof = {(uint32_t)(f * 1000.0f), 4800, 0};
  Lock l;
  g_state.radio.err = 0;
  g_state.radioReady = true;
  g_state.radio.freqKHz = s_prof.freqKHz;
  Serial.println("[radio] CC1101 ready");
  return true;
}

bool radioTune(const RadioProfile& p) {
  if (!s_ready) return false;
  if (p.freqKHz == s_prof.freqKHz && p.rate == s_prof.rate && p.power == s_prof.power) return true;
  if (s_txActive) return false;
  const Mod* m = modFor(p.rate);
  if (!m) return false;
  int16_t st = s_radio->standby();
  STEP(s_radio->setBitRate(m->br));
  STEP(s_radio->setFrequencyDeviation(m->dev));
  STEP(s_radio->setRxBandwidth(m->bw));
  STEP(s_radio->setFrequency((float)p.freqKHz / 1000.0f));
  STEP(s_radio->setOutputPower(p.power));
  STEP(s_radio->startReceive());
  s_irq = false;
  if (st != RADIOLIB_ERR_NONE) {
    Serial.printf("[radio] tune %lu kHz / %lu bit/s failed, code %d\n", (unsigned long)p.freqKHz, (unsigned long)p.rate, (int)st);
    s_radio->startReceive();
    return false;
  }
  s_prof = p;
  Lock l;
  g_state.radio.freqKHz = p.freqKHz;
  return true;
}

bool radioChannelBusy() {
  if (!s_ready || s_txActive) return true;
  return s_radio->getRSSI() > (float)RC_LBT_DBM;
}

// ---------------------------------------------------------------------------
// duty cycle: 60 one-minute bins of air time per sub-band
// ---------------------------------------------------------------------------
struct DutyBand {
  bool used;
  uint32_t bandMin;
  uint32_t lastMinute;
  uint32_t bins[60];
};
static DutyBand s_duty[4];

static DutyBand* dutyBand(const Band* b) {
  for (auto& d : s_duty) {
    if (d.used && d.bandMin == b->minKHz) return &d;
  }
  for (auto& d : s_duty) {
    if (!d.used) {
      memset(&d, 0, sizeof(d));
      d.used = true;
      d.bandMin = b->minKHz;
      d.lastMinute = millis() / 60000UL;
      return &d;
    }
  }
  return &s_duty[0];
}

static void dutyAdvance(DutyBand& d) {
  uint32_t nowMin = millis() / 60000UL;
  uint32_t diff = nowMin - d.lastMinute;
  if (diff >= 60) {
    memset(d.bins, 0, sizeof(d.bins));
  } else {
    for (uint32_t k = 1; k <= diff; k++) d.bins[(d.lastMinute + k) % 60] = 0;
  }
  d.lastMinute = nowMin;
}

static uint32_t dutySum(const DutyBand& d) {
  uint32_t s = 0;
  for (uint32_t v : d.bins) s += v;
  return s;
}

bool radioDutyAllows(uint32_t airMs, uint32_t* retryAfterMs) {
  const Band* b = bandFind(g_state.region, s_prof.freqKHz);
  if (!b) {
    if (retryAfterMs) *retryAfterMs = 60000;
    return false;                        // never transmit outside a known sub-band
  }
  DutyBand* d = dutyBand(b);
  dutyAdvance(*d);
  uint32_t budget = 3600UL * b->dutyPermille;
  if (dutySum(*d) + airMs <= budget) return true;
  if (retryAfterMs) *retryAfterMs = 60000UL - (millis() % 60000UL) + 500UL;   // bins roll over each minute
  return false;
}

void radioDutyStats() {
  const Band* b = bandFind(g_state.region, s_prof.freqKHz);
  Lock l;
  if (!b) {
    g_state.radio.dutyUsed = 0;
    g_state.radio.dutyBudget = 0;
    return;
  }
  DutyBand* d = dutyBand(b);
  dutyAdvance(*d);
  g_state.radio.dutyUsed = dutySum(*d);
  g_state.radio.dutyBudget = 3600UL * b->dutyPermille;
}

// ---------------------------------------------------------------------------
bool radioStartTx(const uint8_t* data, size_t len) {
  if (!s_ready || s_txActive || len == 0 || len > MAX_PKT) return false;
  const Band* b = bandFind(g_state.region, s_prof.freqKHz);
  if (!b) return false;
  s_irq = false;
  int16_t st = s_radio->startTransmit(data, len);
  if (st != RADIOLIB_ERR_NONE) {
    Serial.printf("[radio] startTransmit failed, code %d\n", (int)st);
    s_radio->startReceive();
    return false;
  }
  uint32_t air = radioAirMs(len);
  DutyBand* d = dutyBand(b);
  dutyAdvance(*d);
  d->bins[d->lastMinute % 60] += air;
  s_txActive = true;
  s_txStart = millis();
  s_txTimeout = air + 250;
  return true;
}

RadioEvent radioPoll(uint8_t* buf, size_t& len, int16_t& rssi, uint8_t& lqi) {
  if (!s_ready) return EV_NONE;

  if (s_txActive) {
    bool done = s_irq;
    if (!done && millis() - s_txStart > s_txTimeout) done = true;      // missed interrupt: recover
    if (!done) return EV_NONE;
    s_irq = false;
    s_radio->finishTransmit();
    s_txActive = false;
    s_radio->startReceive();
    return EV_TXDONE;
  }

  if (!s_irq) return EV_NONE;
  s_irq = false;
  size_t n = s_radio->getPacketLength();
  if (n == 0 || n > MAX_PKT) {
    s_radio->startReceive();
    return EV_NONE;
  }
  int16_t st = s_radio->readData(buf, n);
  rssi = (int16_t)s_radio->getRSSI();
  lqi = s_radio->getLQI();
  s_radio->startReceive();
  if (st == RADIOLIB_ERR_CRC_MISMATCH) {
    Lock l;
    g_state.radio.crc++;
    return EV_NONE;
  }
  if (st != RADIOLIB_ERR_NONE) return EV_NONE;
  len = n;
  return EV_RX;
}
