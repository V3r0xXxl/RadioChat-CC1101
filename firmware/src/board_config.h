// board_config.h - per-board pins and display backend.
//
// Sources of every pin number (nothing here is guessed):
//   T-Embed CC1101 : https://github.com/Xinyuan-LilyGO/T-Embed-CC1101  (README, section "Pins")
//   StickS3        : https://docs.m5stack.com/en/core/StickS3          (section "PinMap")
//   StickC Plus2   : https://docs.m5stack.com/en/core/StickC-Plus2     (section "PinMap", "External Pins")
//
// For the two M5Stack boards the CC1101 is an EXTERNAL module. The pin assignment
// below is chosen by this project from the GPIOs that the manufacturer lists as
// free / exposed; M5Stack publishes no official CC1101 wiring for them.
#pragma once

#include <Arduino.h>

#ifndef RC_FW_VERSION
#define RC_FW_VERSION "0.4.0"
#endif

// ===========================================================================
#if defined(RC_BOARD_TEMBED)
// ===========================================================================
#define RC_BOARD_NAME        "T-Embed CC1101"
#define RC_BOARD_ID          "tembed"
#define RC_DISPLAY_TFTESPI   1          // TFT_eSPI, pins come from build_flags (TFT_*)
#define RC_SCREEN_ROTATION   1          // landscape 320x170
#define RC_PIN_TFT_BL        21         // DISPLAY_BL

// Power rail enable (BOARD_PWR_EN). Must be HIGH for the peripherals.
#define RC_PIN_PWR_EN        15

// Shared SPI bus: display + CC1101 + SD card (BOARD_SPI_*)
#define RC_PIN_SPI_SCK       11
#define RC_PIN_SPI_MISO      10
#define RC_PIN_SPI_MOSI      9
#define RC_PIN_SD_CS         13         // kept deselected, bus is shared

// On-board CC1101 (BOARD_LORA_*)
#define RC_RADIO_SPI_SHARED  1          // radio must use the global SPI object, same pins as TFT
#define RC_CC1101_SCK        RC_PIN_SPI_SCK
#define RC_CC1101_MISO       RC_PIN_SPI_MISO
#define RC_CC1101_MOSI       RC_PIN_SPI_MOSI
#define RC_CC1101_CS         12
#define RC_CC1101_GDO0       3          // BOARD_LORA_IO0
#define RC_CC1101_GDO2       38         // BOARD_LORA_IO2
// RF band switch (README): SW1=1,SW0=0 -> 315 MHz; SW1=0,SW0=1 -> 868/915 MHz; SW1=1,SW0=1 -> 434 MHz
#define RC_CC1101_SW1        47         // BOARD_LORA_SW1
#define RC_CC1101_SW0        48         // BOARD_LORA_SW0

// Rotary encoder (ENCODER_INA / INB / KEY)
#define RC_PIN_ENC_A         4
#define RC_PIN_ENC_B         5
#define RC_PIN_ENC_KEY       0
#define RC_ENC_STEPS         4          // quadrature edges per detent; set to 2 if one click skips 2 pages
#define RC_ENC_REVERSE       0          // 1 = swap rotation direction

// ===========================================================================
#elif defined(RC_BOARD_STICKS3)
// ===========================================================================
#define RC_BOARD_NAME        "M5StickS3"
#define RC_BOARD_ID          "sticks3"
#define RC_DISPLAY_M5        1          // M5Unified / M5GFX (ST7789P3 135x240, handled by the library)
#define RC_SCREEN_ROTATION   1          // landscape 240x135

// External CC1101 on the 16-pin Hat2-Bus (docs.m5stack.com StickS3 "Hat2-Bus" table):
//   pin 1 GND | pin 2 G5 | pin 3 EXT_5V | pin 4 G4 | pin 5 Boot | pin 6 G6 | pin 7 G1 | pin 8 G7
//   pin 9 G8  | pin 10 G43 | pin 11 BAT  | pin 12 G44 | pin 13 3V3_L2 | pin 14 G2 | pin 15 5V_IN | pin 16 G3
//
//   CC1101 module   StickS3 Hat2-Bus
//   VCC (3.3 V)  -> pin 13 (3V3_L2)
//   GND          -> pin 1  (GND)
//   SCK          -> pin 2  (G5)
//   SO / MISO    -> pin 4  (G4)
//   SI / MOSI    -> pin 6  (G6)
//   CSN          -> pin 14 (G2)
//   GDO0         -> pin 16 (G3)
//   GDO2         -> pin 7  (G1)   optional
// Do NOT use pin 5 "Boot" (G0): it is shared with the power-management IC.
#define RC_RADIO_SPI_SHARED  0          // radio gets its own SPI host
// M5GFX drives the StickS3 / StickC Plus2 LCD on SPI3 (VSPI); the radio takes SPI2 so the two
// never share a peripheral: FSPI is SPI2 on the ESP32-S3, HSPI is SPI2 on the classic ESP32.
#define RC_RADIO_SPI_BUS     FSPI
#define RC_CC1101_SCK        5
#define RC_CC1101_MISO       4
#define RC_CC1101_MOSI       6
#define RC_CC1101_CS         2
#define RC_CC1101_GDO0       3
#define RC_CC1101_GDO2       1

// ===========================================================================
#elif defined(RC_BOARD_STICKC_PLUS2)
// ===========================================================================
#define RC_BOARD_NAME        "M5StickC Plus2"
#define RC_BOARD_ID          "stickc_plus2"
#define RC_DISPLAY_M5        1          // ST7789V2 135x240, handled by M5GFX
#define RC_SCREEN_ROTATION   1          // landscape 240x135
#define RC_PIN_PWR_HOLD      4          // HOLD: must be HIGH or the device powers off on battery

// Free GPIOs according to M5Stack ("External Pins": G0, G25/G26, G36, G32, G33).
// G32 / G33 are also on the HY2.0-4P Grove port (Grove: GND, 5V, G32, G33).
// G36 and G25 share one header pad (M5Stack note for the StickC family): while G36 is
// used, G25 must be configured as floating input.
//
//   CC1101 module   StickC Plus2
//   VCC (3.3 V)  -> 3V3 of the 8-pin header   (check the pad on the schematic PDF)
//   GND          -> GND
//   SCK          -> G32
//   SO / MISO    -> G36   (input-only pin, perfect for MISO)
//   SI / MOSI    -> G33
//   CSN          -> G0    (idle level HIGH, so the boot-strap level of G0 is not disturbed)
//   GDO0         -> G26
//   GDO2         -> not connected
#define RC_RADIO_SPI_SHARED  0
#define RC_RADIO_SPI_BUS     HSPI       // SPI2 on the classic ESP32 (M5GFX uses SPI3)
#define RC_CC1101_SCK        32
#define RC_CC1101_MISO       36
#define RC_CC1101_MOSI       33
#define RC_CC1101_CS         0
#define RC_CC1101_GDO0       26
#define RC_CC1101_GDO2       (-1)
#define RC_PIN_G25_FLOAT     25

#else
#error "Select a board: define RC_BOARD_TEMBED, RC_BOARD_STICKS3 or RC_BOARD_STICKC_PLUS2 (see platformio.ini)"
#endif

// Selects the RF path for the band. Only the T-Embed has a switched antenna path
// (README: SW1=1,SW0=1 -> 434 MHz; SW1=0,SW0=1 -> 868/915 MHz). No-op on the M5 boards:
// the external CC1101 module there is a fixed-band module the user picks (433 or 868).
static inline void rcBoardSelectBand(bool band433) {
#if defined(RC_BOARD_TEMBED)
  digitalWrite(RC_CC1101_SW1, band433 ? HIGH : LOW);
  digitalWrite(RC_CC1101_SW0, HIGH);
#else
  (void)band433;
#endif
}

// Called first thing in setup(): power rails, chip-select lines idle HIGH, RF path.
static inline void rcBoardEarlyInit() {
#if defined(RC_BOARD_TEMBED)
  pinMode(RC_PIN_PWR_EN, OUTPUT);
  digitalWrite(RC_PIN_PWR_EN, HIGH);
  pinMode(RC_CC1101_SW1, OUTPUT);
  pinMode(RC_CC1101_SW0, OUTPUT);
  digitalWrite(RC_CC1101_SW1, LOW);     // SW1=0, SW0=1 -> 868/915 MHz path
  digitalWrite(RC_CC1101_SW0, HIGH);
  pinMode(RC_CC1101_CS, OUTPUT);
  digitalWrite(RC_CC1101_CS, HIGH);
  pinMode(RC_PIN_SD_CS, OUTPUT);
  digitalWrite(RC_PIN_SD_CS, HIGH);
  pinMode(RC_PIN_ENC_A, INPUT_PULLUP);
  pinMode(RC_PIN_ENC_B, INPUT_PULLUP);
  pinMode(RC_PIN_ENC_KEY, INPUT_PULLUP);
#elif defined(RC_BOARD_STICKS3)
  pinMode(RC_CC1101_CS, OUTPUT);
  digitalWrite(RC_CC1101_CS, HIGH);
#elif defined(RC_BOARD_STICKC_PLUS2)
  pinMode(RC_PIN_PWR_HOLD, OUTPUT);
  digitalWrite(RC_PIN_PWR_HOLD, HIGH);
  pinMode(RC_PIN_G25_FLOAT, INPUT);     // floating, G36 is used as MISO
  pinMode(RC_CC1101_CS, OUTPUT);
  digitalWrite(RC_CC1101_CS, HIGH);
#endif
}
