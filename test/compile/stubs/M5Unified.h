// Subset of M5Unified 0.2.29 / M5GFX 0.2.36; names checked against M5Unified.hpp, Button_Class.hpp and LGFXBase.hpp.
#pragma once
#include "Arduino.h"
namespace m5 {
struct Button_Class {
  bool wasClicked(void) const;
  bool wasHold(void) const;
};
struct M5GFX {
  int32_t width(void) const;
  int32_t height(void) const;
  void setRotation(uint_fast8_t r);
  void fillScreen(uint32_t color);
  void fillRect(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t color);
  void setTextSize(float size);
  void setBrightness(uint8_t brightness);
  void setTextColor(uint32_t fgcolor, uint32_t bgcolor);
  size_t drawString(const char* string, int32_t x, int32_t y);
};
struct M5Unified {
  struct config_t {
    uint32_t serial_baudrate = 0;
    bool clear_display = true;
    bool output_power = true;
    bool internal_imu = true;
    bool internal_rtc = true;
    bool internal_mic = true;
    bool internal_spk = true;
  };
  static config_t config(void);
  void begin(const config_t& cfg);
  void update(void);
  Button_Class BtnA, BtnB;
  M5GFX Display;
};
}  // namespace m5
extern m5::M5Unified M5;
