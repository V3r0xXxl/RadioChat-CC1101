// Subset of the Arduino-ESP32 2.0.17 SPI API (libraries/SPI/src/SPI.h).
#pragma once
#include "Arduino.h"
#define SPI_MODE0 0
// Values from cores/esp32/esp32-hal-spi.h (ESP32-S3 vs classic ESP32).
#if defined(RC_BOARD_STICKC_PLUS2)
#define FSPI 1
#define HSPI 2
#define VSPI 3
#else
#define FSPI 0
#define HSPI 1
#endif
class SPISettings {
 public:
  SPISettings() {}
  SPISettings(uint32_t clock, uint8_t bitOrder, uint8_t dataMode) {}
};
class SPIClass {
 public:
  SPIClass(uint8_t spi_bus = HSPI);
  void begin(int8_t sck = -1, int8_t miso = -1, int8_t mosi = -1, int8_t ss = -1);
  void end();
};
extern SPIClass SPI;
