// Minimal Arduino-ESP32 2.0.17 surface for syntax-checking the firmware on a PC (see test/compile/README.md).
// Print / Stream / String / IPAddress / FS / Preferences come from the REAL core headers; only what depends on ESP-IDF is stubbed.
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <stdarg.h>
#include <inttypes.h>
#include <algorithm>
#include <functional>
#include <memory>
#include "WString.h"
#include "Print.h"
#include "Stream.h"
#include "IPAddress.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#define LSBFIRST 0
#define MSBFIRST 1

#define HIGH 0x1
#define LOW 0x0
#define INPUT 0x01
#define OUTPUT 0x03
#define INPUT_PULLUP 0x05
#define INPUT_PULLDOWN 0x09
#define PI 3.1415926535897932384626433832795
using std::min;   // Arduino-ESP32 exposes the std templates, not macros
using std::max;
#define IRAM_ATTR
#define DRAM_ATTR
#define ICACHE_RAM_ATTR
typedef bool boolean;
typedef uint8_t byte;

unsigned long millis();
unsigned long micros();
void delay(uint32_t ms);
void delayMicroseconds(uint32_t us);
void pinMode(uint8_t pin, uint8_t mode);
void digitalWrite(uint8_t pin, uint8_t val);
int digitalRead(uint8_t pin);
void yield();
typedef void (*voidFuncPtr)(void);
void attachInterrupt(uint8_t pin, voidFuncPtr handler, int mode);
#define digitalPinToInterrupt(p) (((p) < 49) ? (p) : -1)
#define CHANGE 0x03
#define RISING 0x01
#define FALLING 0x02

uint32_t esp_random();

class HardwareSerial : public Stream {
 public:
  void begin(unsigned long baud);
  void end();
  int available() override;
  int read() override;
  int peek() override;
  void flush() override;
  size_t write(uint8_t) override;
  size_t write(const uint8_t* buf, size_t len) override;
  using Print::write;
  size_t printf(const char* format, ...) __attribute__((format(printf, 2, 3)));
  operator bool() const;
};
extern HardwareSerial Serial;

class EspClass {
 public:
  void restart();
  uint32_t getFreeHeap();
  uint64_t getEfuseMac();
};
extern EspClass ESP;
