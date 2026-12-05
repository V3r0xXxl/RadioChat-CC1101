// radio.h - CC1101 driver on top of RadioLib 7.x: tuning, non-blocking TX/RX, listen-before-talk
// and a duty-cycle limiter per licence-exempt sub-band.
//
// Modulation: 2-FSK, 32-bit preamble, 16-bit sync word 0xE53A, data whitening, hardware CRC-16,
// variable length packets of at most 63 bytes (the CC1101 FIFO is 64 bytes).
#pragma once

#include <Arduino.h>

struct RadioProfile {
  uint32_t freqKHz;
  uint32_t rate;       // bit/s: 1200, 4800, 9600 or 38400
  int8_t   power;      // dBm
};

enum RadioEvent : uint8_t { EV_NONE = 0, EV_RX = 1, EV_TXDONE = 2 };

constexpr int RC_LBT_DBM = -85;          // channel counts as busy above this RSSI

bool radioBegin();                        // false: no CC1101 found / init failed (g_state.radio.err)
bool radioReady();
bool radioTune(const RadioProfile& p);    // no-op if unchanged; refused while transmitting
const RadioProfile& radioProfile();
bool radioChannelBusy();                  // listen before talk
bool radioStartTx(const uint8_t* data, size_t len);   // non-blocking, books the air time
bool radioTxActive();
RadioEvent radioPoll(uint8_t* buf, size_t& len, int16_t& rssi, uint8_t& lqi);   // buf >= 64 bytes
uint32_t radioAirMs(size_t wireLen);      // time on air of a packet at the current rate

// Duty cycle of the sub-band the radio is tuned to (rolling one hour).
bool radioDutyAllows(uint32_t airMs, uint32_t* retryAfterMs);
void radioDutyStats();                    // refresh g_state.radio.dutyUsed / dutyBudget
