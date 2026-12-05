#!/bin/sh
# Compiles every firmware source file (syntax and types only, -fsyntax-only) on the PC for all three boards,
# against the REAL headers of ArduinoJson, ESPAsyncWebServer, RadioLib, mbedtls 2.28 and the Arduino-ESP32 core.
# Things that need the ESP-IDF toolchain (lwip, WiFi, display drivers, FreeRTOS) are replaced by the small declarations in
# test/compile/stubs, whose prototypes were copied from the real headers.
#
#   sh test/compile/fetch_deps.sh && sh test/compile/check.sh
#
# What this proves: names, signatures and types in our code match those libraries. What it does NOT prove: that the code links
# for xtensa, fits in RAM / flash, or behaves correctly on hardware (see docs/HARDWARE_TEST.md).
set -e
cd "$(dirname "$0")/../.."
DEPS="${RC_DEPS:-$PWD/.deps}"
A="$DEPS/arduino-esp32"
for d in ArduinoJson RadioLib ESPAsyncWebServer mbedtls arduino-esp32; do
  [ -d "$DEPS/$d" ] || { echo "missing $DEPS/$d: run sh test/compile/fetch_deps.sh" >&2; exit 2; }
done
fail=0
for board in RC_BOARD_TEMBED RC_BOARD_STICKS3 RC_BOARD_STICKC_PLUS2; do
  for f in firmware/src/*.cpp; do
    out=$(g++ -std=gnu++17 -fsyntax-only -Wall -Wextra -Wno-unused-parameter \
      -Itest/compile/stubs -I"$A/cores/esp32" -I"$A/libraries/FS/src" -I"$A/libraries/LittleFS/src" -I"$A/libraries/Preferences/src" \
      -I"$DEPS/ArduinoJson/src" -I"$DEPS/ESPAsyncWebServer/src" -I"$DEPS/RadioLib/src" -I"$DEPS/mbedtls/include" \
      -Ifirmware/src -DARDUINO=10812 -DARDUINO_ARCH_ESP32 -DESP32 -DHOST \
      -D"$board"=1 -DRC_FW_VERSION='"0.0.0-check"' -DCORE_DEBUG_LEVEL=0 \
      "$f" 2>&1) || true
    # Only diagnostics located in firmware/src count; warnings inside third-party headers are not ours.
    mine=$(printf '%s\n' "$out" | grep -E '^(firmware/src|test/compile).*(error|warning):|fatal error' || true)
    if [ -n "$mine" ]; then
      echo "== $board $f"; printf '%s\n' "$mine"; fail=1
    fi
  done
  echo "$board: checked $(ls firmware/src/*.cpp | wc -l) files"
done
[ "$fail" = 0 ] && echo "ALL COMPILED" || { echo "FAILED" >&2; exit 1; }
