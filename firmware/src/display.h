// display.h - minimal on-device UI: status, RSSI, channel name, last message.
//
// Controls
//   T-Embed CC1101  : encoder rotate = next / previous screen, click = next channel,
//                     long press = show Wi-Fi password for 30 s
//   M5 boards       : BtnA click = next screen, BtnB click = next channel,
//                     BtnA hold = show Wi-Fi password for 30 s
#pragma once

#include <Arduino.h>

void displayBegin();                 // power / init the screen (and M5Unified on M5 boards)
void displayLoop(uint32_t now);      // poll inputs and redraw changed rows
