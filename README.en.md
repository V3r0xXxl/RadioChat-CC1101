# RadioChat

[![CI](https://github.com/V3r0xXxl/RadioChat-CC1101/actions/workflows/ci.yml/badge.svg)](https://github.com/V3r0xXxl/RadioChat-CC1101/actions/workflows/ci.yml)
[![License: MIT](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)
![Platform: ESP32](https://img.shields.io/badge/platform-ESP32%20%7C%20ESP32--S3-informational)
![Status: not tested on hardware yet](https://img.shields.io/badge/hardware-not%20tested%20yet-orange)

[Русский](README.md) · **English**

An offline messenger over sub-GHz radio. No internet, no cellular network:

```
Android ──Wi-Fi──> device A ──CC1101 (radio)──> device B ──Wi-Fi──> Android
```

One PlatformIO code base, three boards:

| env              | Board                              | CC1101                          |
|------------------|------------------------------------|---------------------------------|
| `tembed_cc1101`  | LilyGO T-Embed CC1101 (ESP32-S3)   | built in                        |
| `m5sticks3`      | M5Stack StickS3 (ESP32-S3)         | external module on the Hat2-Bus |
| `m5stickc_plus2` | M5StickC Plus2 (ESP32)             | external module on the header   |

<p align="center">
  <img src="docs/img/chats-light.png" width="23%" alt="Chat list: pinned, typing, draft, muted">
  <img src="docs/img/chat-en.png" width="23%" alt="Chat: reply quote, reactions, blue double ticks, photo">
  <img src="docs/img/chat-dark.png" width="23%" alt="Personal chat, dark theme (Russian UI)">
  <img src="docs/img/menu-light.png" width="23%" alt="Message menu: 12 reactions, reply, copy, details">
</p>

The screenshots come from the real web UI driven by a scripted fake device (`tools/screenshots.py`); all data is demo data.

> This is a short English edition. The Russian [README.md](README.md) is the complete reference (limits, air-time tables, protocol, WebSocket API); if they disagree, the Russian one wins.

## Status

**Version 0.4.0. Not tested on real hardware yet.** 0.4 changes the radio protocol (packet version 2): devices running 0.3 and 0.4 do not understand each other, update all of them.

- **Tested automatically (CI):** the text protocol state machine (14 scenarios, including the "read" / "typing" control packets and rejection of version-1 packets), the message envelope format and the file-transfer state machine (13 scenarios) on a lossy simulated radio with real AES-256-GCM / SHA-256 (OpenSSL); `crypto.cpp` against real mbedtls 2.28 (the version in ESP-IDF 4.4); the web UI in Chromium against a fake device (about 190 checks: chats, replies, reactions, read marks, typing, search, drafts, languages, files); the voice codec and time estimates in node; the QR generator with an independent decoder (OpenCV).
- **All firmware sources (19 files × 3 boards) are type-checked on the PC against the real headers** of ArduinoJson 7.4.3, RadioLib 7.8.1, ESPAsyncWebServer 3.12.1, mbedtls 2.28.8 and the Arduino-ESP32 2.0.17 core ([test/compile](test/compile/README.md)). This catches wrong names and signatures; it is not a build.
- **The real xtensa build** is set up in CI but not confirmed until the first green run (see the CI badge): the firmware was written without access to PlatformIO or the boards.
- **Not tested:** the new 0.4 glue (reactions, read marks, typing and the history folding in `history.cpp` / `websocket.cpp` / `protocol.cpp`) is only type-checked, nobody has executed its logic on a PC, and the UI is tested against a fake device written by the same author; everything that touches hardware (`radio.cpp`, `display.cpp`, `protocol.cpp`, `filexfer.cpp`, `files_http.cpp`, `websocket.cpp`, `history.cpp`), linking, RAM / flash use, task stack sizes, CC1101 behaviour, range, real file-transfer speed, interference. If you run it, please send a report: [docs/HARDWARE_TEST.md](docs/HARDWARE_TEST.md) and the "Hardware test report" issue template.

## Features

- Wi-Fi access point `RadioChat-XXXX` with DNS and a captive portal. Android often (not always) opens the page itself; otherwise open `http://192.168.4.1` in a browser.
- Web UI stored in LittleFS: chat list, chat, create / join channel, profile, radio diagnostics, settings, first-run wizard; WebSocket with auto-reconnect; light and dark themes. No internet, no external libraries.
- **Messenger features (0.4):** channels, personal chats (a private channel for two with read marks and typing on by default) and contacts; replies with a quote, 12 emoji reactions, "read" (blue ✓✓) and "typing…", emoji panel, search (list and inside a chat), pin, mute, drafts, swipe to reply, message menu and details, day separators and an "unread" line; smooth CSS animations (off in Settings and with "reduce motion"); UI in **Русский / English / Deutsch**, switchable without reload, strings kept in `firmware/data/lang-*.js` and checked by `tools/check_i18n.py`. Message texts and names are never translated. The English and German translations were written by the author without native-speaker review.
- **Deliberately impossible over this radio link:** voice/video calls, video, stickers and GIFs (emoji are plain text and work), edit and "delete for everyone" (a recall cannot be guaranteed to reach every station), cloud sync, push notifications with the page closed (no Service Worker on `http://`). "Read" and "typing…" are extra radio packets (31 B and 25 B, about 67 ms and 57 ms at 4800 bit/s, 267 / 227 ms at 1200): they use the legal duty cycle and show on air *that* a station is typing or has read something (the content stays encrypted), so they are off in channels and on in personal chats; each chat has switches. "Read" and "typing" are fire-and-forget: they may get lost.
- Channels with a QR code / link of the public parameters (**never the password**).
- Delivery status: ✓ sent, ✓✓ delivered (ACK); retries, fragmentation, deduplication, replay protection.
- Photos (compressed in the browser to 4 / 8 / 16 KB), voice messages (IMA ADPCM, 8–16 s), any file up to 32 KB; progress, speed, ETA, resume after a break, SHA-256 verification. Video is deliberately not supported (one second of tiny video is about 20 KB).
- AES-256-GCM (mbedtls), key = PBKDF2-HMAC-SHA256 of the channel password with a random salt, unique nonce per packet, 8-byte truncated tag. The password is never sent over the air and never stored. This is **not** "unbreakable": see [SECURITY.md](SECURITY.md) for limits.
- Legal parameters only: default region EU 868 MHz sub-bands with duty-cycle accounting. You are responsible for following your local radio rules (and local rules about encryption).

Browser limits are stated honestly: on `http://192.168.4.1` there is no Service Worker/PWA and no `getUserMedia`/`MediaRecorder`; photos and voice use `<input type="file" accept="image/*|audio/* capture">`, and "Add to home screen" replaces the PWA.

## Wiring

All pin numbers come from the manufacturers' documentation and are repeated in comments in [`firmware/src/board_config.h`](firmware/src/board_config.h): [T-Embed-CC1101 README](https://github.com/Xinyuan-LilyGO/T-Embed-CC1101), [StickS3 docs](https://docs.m5stack.com/en/core/StickS3), [StickC-Plus2 docs](https://docs.m5stack.com/en/core/StickC-Plus2). M5Stack publishes no official CC1101 wiring, so the pins below are picked from the ones the manufacturer lists as free. Use a **3.3 V** module for the right band (433 or 868/915 MHz) and **never transmit without an antenna**.

**T-Embed CC1101:** nothing to wire (CC1101, display and encoder are on the board).

**StickS3 (Hat2-Bus header):**

| CC1101 | Hat2-Bus pin | GPIO |
|---|---|---|
| VCC (3.3 V) | 13 (3V3_L2) | — |
| GND | 1 | — |
| SCK | 2 | G5 |
| SO / MISO | 4 | G4 |
| SI / MOSI | 6 | G6 |
| CSN | 14 | G2 |
| GDO0 | 16 | G3 |
| GDO2 (optional) | 7 | G1 |

Do not use pin 5 (G0, shared with power control). Still free: pins 8 (G7), 9 (G8), 10 (G43), 12 (G44). Pins 3, 11, 15 are power rails: do not connect them to the CC1101.

**StickC Plus2:**

| CC1101 | StickC Plus2 | Note |
|---|---|---|
| VCC (3.3 V) | 3V3 on the 8-pin header | **verify the pin on the manufacturer's schematic** |
| GND | GND | |
| SCK | G32 | Grove |
| SO / MISO | G36 | input only, fine for MISO |
| SI / MOSI | G33 | Grove |
| CSN | G0 | idle high so it does not disturb boot; the built-in microphone is off in firmware |
| GDO0 | G26 | |
| GDO2 | not connected | |

No free pins remain on the StickC Plus2 (G36 and G25 share a pad, so G25 stays a floating input). The firmware keeps HOLD (G4) high so the device stays on when running from the battery.

## Install

### From a release (no PlatformIO)

Download the images for your board from [Releases](https://github.com/V3r0xXxl/RadioChat-CC1101/releases) and flash them with [esptool](https://docs.espressif.com/projects/esptool/) (`pip install esptool`):

| File | Contents | Address |
|---|---|---|
| `radiochat-<ver>-<env>-full.bin` | everything (fresh install; **resets settings, channels and history**) | `0x0` |
| `…-firmware.bin` | application only; settings, channels and history are kept | `0x10000` |
| `…-littlefs.bin` | web UI only; erases history and received files, keeps settings | `0x310000` (StickS3, StickC Plus2) / `0x410000` (T-Embed) |

```bash
esptool.py --chip esp32s3 --port /dev/ttyACM0 write_flash 0x0 radiochat-0.4.0-tembed_cc1101-full.bin   # T-Embed, StickS3
esptool.py --chip esp32   --port /dev/ttyUSB0 write_flash 0x0 radiochat-0.4.0-m5stickc_plus2-full.bin   # StickC Plus2
```

Verify with `sha256sum -c SHA256SUMS --ignore-missing`. Each release also ships a `…-flash.txt` with the exact commands.

### From source

```bash
git clone https://github.com/V3r0xXxl/RadioChat-CC1101.git && cd RadioChat
pio run -e tembed_cc1101 -t upload      # or m5sticks3, m5stickc_plus2
pio run -e tembed_cc1101 -t uploadfs    # web UI (firmware/data -> LittleFS)
pio device monitor                      # 115200
```

Platform `espressif32@6.12.0` (Arduino-ESP32 2.0.17). M5Unified 0.2.29 and M5GFX 0.2.36 are pinned, the other libraries are version ranges (`^`); CI prints the exact resolved versions ("Resolved library versions" step). If a build breaks after a library update, pin the version from the last green CI run and open an issue.

## First use

1. On first boot the device creates the Wi-Fi network `RadioChat-XXXX` with a random 10-character password shown on its screen and on Serial.
2. Join it from the phone (Android will say there is no internet: stay connected). Open the captive portal page or `http://192.168.4.1`.
3. Complete the wizard (name → Wi-Fi password → region → first channel).
4. Create a channel with a password (8+ characters), then on the second device join via the QR code or link and enter the password, which you give separately. An empty password makes an **open, unencrypted** channel.

## Limits worth knowing

- Text up to 199 bytes (193 in a reply); reactions are a separate short message; "read" and "typing" are unacknowledged control packets; files up to 32 KB; one outgoing file at a time. Radio packets are at most 63 bytes (CC1101 FIFO), so the payload is 39 bytes per packet.
- Files need a channel in the 869.4–869.65 MHz sub-band (10 % duty cycle) at 4800 bit/s or faster; at 1 % duty cycle even a small photo takes hours. See the time table in the Russian README.
- Reliable file transfer works to **one** receiver; other stations on a group channel receive best-effort and drop the file if the hash does not match.
- No forward secrecy, one shared key per channel (senders are not authenticated against each other), traffic metadata is visible on air. Details: [SECURITY.md](SECURITY.md).

## Development

```bash
RC_REQUIRE_MBEDTLS=1 sh test/host/run.sh     # g++ libssl-dev libmbedtls-dev
python3 -m pip install -r requirements-dev.txt && python3 -m playwright install chromium
python3 -I test/ui/ui_test.py && python3 -I test/ui/ui_files_test.py && python3 -I test/ui/ui_chat_test.py
python3 tools/check_i18n.py
node test/ui/media_test.js
sh test/compile/fetch_deps.sh && sh test/compile/check.sh   # firmware vs real library headers, g++ only
python3 tools/check_version.py && python3 tools/check_web_assets.py && python3 tools/check_partitions.py
```

See [CONTRIBUTING.md](CONTRIBUTING.md), [CHANGELOG.md](CHANGELOG.md), [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) (note the LGPL-3.0 libraries linked into the firmware), and the [code of conduct](CODE_OF_CONDUCT.md).

## License

MIT, see [LICENSE](LICENSE). Dependency licenses: [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
