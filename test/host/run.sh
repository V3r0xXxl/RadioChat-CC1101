#!/bin/sh
# Host tests: protocol engine (needs OpenSSL), message envelope, file engine, crypto.cpp (needs libmbedcrypto 2.28 + OpenSSL).
# The ESP32 uses mbedtls 2.28 (ESP-IDF 4.4); test/host/stubs holds minimal Arduino / mbedtls declarations.
#
#   sh test/host/run.sh                     run everything that can run here
#   RC_REQUIRE_MBEDTLS=1 sh test/host/run.sh   fail (instead of skipping) when libmbedcrypto 2.28 is missing (used in CI)
#
# Debian / Ubuntu packages: g++ libssl-dev libmbedtls-dev
set -e
cd "$(dirname "$0")/../.."
OUT="${TMPDIR:-/tmp}/radiochat-host-tests.$$"
mkdir -p "$OUT"
trap 'rm -rf "$OUT"' EXIT

g++ -std=c++17 -O1 -Wall -Wextra -I firmware/src test/host/test_core.cpp firmware/src/proto_core.cpp -lcrypto -o "$OUT/core"
"$OUT/core" | tail -1
g++ -std=c++17 -O1 -Wall -Wextra -I firmware/src test/host/test_envelope.cpp firmware/src/envelope.cpp -o "$OUT/env"
"$OUT/env" | tail -1
g++ -std=c++17 -O1 -Wall -Wextra -I firmware/src test/host/test_file.cpp firmware/src/proto_core.cpp firmware/src/proto_file.cpp -lcrypto -o "$OUT/file"
"$OUT/file" | tail -1
MBED=$(ls /usr/lib/*/libmbedcrypto.so.2.28* /usr/lib/libmbedcrypto.so.2.28* 2>/dev/null | head -1 || true)
if [ -n "$MBED" ]; then
  g++ -std=c++17 -O1 -Wall -Wextra -I test/host/stubs -I firmware/src test/host/test_crypto.cpp firmware/src/crypto.cpp firmware/src/proto_core.cpp "$MBED" -lcrypto -o "$OUT/crypto"
  "$OUT/crypto" | tail -1
elif [ -n "$RC_REQUIRE_MBEDTLS" ]; then
  echo "libmbedcrypto 2.28 not found (install libmbedtls-dev): crypto test cannot run" >&2
  exit 1
else
  echo "libmbedcrypto 2.28 not found: crypto test skipped"
fi
