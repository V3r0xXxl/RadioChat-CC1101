// Subset of TFT_eSPI 2.5.x; every prototype below was checked against TFT_eSPI.h of the v2.5.33 tag.
#pragma once
#include "Arduino.h"
class TFT_eSPI {
 public:
  TFT_eSPI(int16_t w = 170, int16_t h = 320);
  void init(uint8_t tc = 0), begin(uint8_t tc = 0);
  int16_t height(void), width(void);
  void setRotation(uint8_t r);
  void fillScreen(uint32_t color);
  void fillRect(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t color);
  int16_t drawString(const char* string, int32_t x, int32_t y);
  int16_t drawString(const String& string, int32_t x, int32_t y);
  void setTextColor(uint16_t color), setTextColor(uint16_t fgcolor, uint16_t bgcolor, bool bgfill = false), setTextSize(uint8_t size);
};
