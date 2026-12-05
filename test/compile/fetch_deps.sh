#!/bin/sh
# Downloads the library sources (exact tags) that check.sh compiles the firmware against.
# They are only read, never built: the target directory is .deps/ (git-ignored) unless RC_DEPS is set.
set -e
cd "$(dirname "$0")/../.."
DEPS="${RC_DEPS:-$PWD/.deps}"
mkdir -p "$DEPS"
get() {  # <github owner/repo> <tag> <dir>
  if [ -d "$DEPS/$3/.git" ]; then echo "have $3"; return; fi
  git clone -q -c advice.detachedHead=false --depth 1 --branch "$2" "https://github.com/$1.git" "$DEPS/$3"
  echo "got  $3 $2"
}
get bblanchon/ArduinoJson        v7.4.3   ArduinoJson
get jgromes/RadioLib             7.8.1    RadioLib
get ESP32Async/ESPAsyncWebServer v3.12.1  ESPAsyncWebServer
get Mbed-TLS/mbedtls             v2.28.8  mbedtls
# Arduino-ESP32 2.0.17: only cores/esp32 and three libraries/*/src directories are used; the full repository is ~1 GB
# (it contains the ESP-IDF binaries), so fetch just those directories.
if [ ! -d "$DEPS/arduino-esp32/.git" ]; then
  git clone -q -c advice.detachedHead=false --depth 1 --filter=blob:none --sparse --branch 2.0.17 https://github.com/espressif/arduino-esp32.git "$DEPS/arduino-esp32"
  git -C "$DEPS/arduino-esp32" sparse-checkout set cores/esp32 libraries/FS libraries/LittleFS libraries/Preferences
  echo "got  arduino-esp32 2.0.17 (sparse)"
else
  echo "have arduino-esp32"
fi
