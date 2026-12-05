# Проверка прошивки на ПК (синтаксис и типы)

PlatformIO и компилятор xtensa не нужны. Скрипт компилирует каждый `firmware/src/*.cpp` режимом `-fsyntax-only` для трёх плат
(`RC_BOARD_TEMBED`, `RC_BOARD_STICKS3`, `RC_BOARD_STICKC_PLUS2`) против **настоящих заголовков** библиотек:

| Библиотека | Версия | Как используется |
|---|---|---|
| ArduinoJson | 7.4.3 | настоящие заголовки |
| RadioLib | 7.8.1 | настоящие заголовки (драйвер CC1101, `Module`, `SPIClass`) |
| ESPAsyncWebServer | 3.12.1 | настоящие заголовки |
| mbedtls | 2.28.8 | настоящие заголовки (в ESP-IDF 4.4 — ветка 2.28) |
| Arduino-ESP32 core | 2.0.17 | настоящие `String`, `Print`, `Stream`, `IPAddress`, `FS`, `LittleFS`, `Preferences` |

Всё, что требует тулчейна ESP-IDF, заменено короткими объявлениями в `stubs/` (`Arduino.h`, `WiFi.h`, `DNSServer.h`, `SPI.h`,
FreeRTOS, `AsyncTCP.h`, `TFT_eSPI.h`, `M5Unified.h`). Их прототипы скопированы из реальных заголовков; у `TFT_eSPI.h` и
`M5Unified.h` они сверены с TFT_eSPI v2.5.33 и M5Unified 0.2.29 / M5GFX 0.2.36.

```sh
sh test/compile/fetch_deps.sh   # ~5 с, около 60 МБ в .deps/ (git-ignored)
sh test/compile/check.sh
```

**Что это доказывает:** имена, сигнатуры и типы в нашем коде совпадают с этими версиями библиотек (проверка поймала бы,
например, переименованный метод RadioLib).
**Чего не доказывает:** что код линкуется под xtensa, помещается в память, не падает и работает на железе; всё это — шаги
сборки `pio run` и [проверки на платах](../../docs/HARDWARE_TEST.md). Заглушки сами могут расходиться с реальными библиотеками
(например, если ESP-IDF поменяет сигнатуру): тогда ошибку покажет `pio run`.
