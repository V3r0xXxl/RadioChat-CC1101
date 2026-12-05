# Сторонние компоненты / Third-party notices

Код RadioChat распространяется под лицензией MIT (см. [LICENSE](LICENSE)). Прошивка при сборке подключает сторонние
библиотеки; их исходный код **не** входит в этот репозиторий, PlatformIO скачивает их при сборке (`lib_deps` в `platformio.ini`).
Данные о лицензиях сверены с репозиториями библиотек на момент создания файла; перед распространением собранных
образов проверьте актуальные условия сами.

| Компонент | Откуда | Лицензия | Где используется |
|---|---|---|---|
| Arduino-ESP32 (core 2.0.17) и ESP-IDF 4.4, включая mbedtls 2.28 | Espressif (через `platform = espressif32@6.12.0`) | LGPL-2.1 (Arduino-ESP32), Apache-2.0 (ESP-IDF), Apache-2.0 (mbedtls 2.x) | все платы; AES-GCM, PBKDF2, SHA-256 |
| ESP32Async/AsyncTCP | github.com/ESP32Async/AsyncTCP | **LGPL-3.0** | HTTP и WebSocket сервер |
| ESP32Async/ESPAsyncWebServer | github.com/ESP32Async/ESPAsyncWebServer | **LGPL-3.0** | HTTP и WebSocket сервер |
| ArduinoJson 7 | github.com/bblanchon/ArduinoJson | MIT | протокол WebSocket, история |
| RadioLib | github.com/jgromes/RadioLib | MIT | драйвер CC1101 |
| TFT_eSPI (только T-Embed CC1101) | github.com/Bodmer/TFT_eSPI | смешанная: BSD-подобная (Bodmer) и MIT (код Adafruit), см. `license.txt` библиотеки | экран T-Embed |
| M5Unified 0.2.29 / M5GFX 0.2.36 (только платы M5) | github.com/m5stack/M5Unified, github.com/m5stack/M5GFX | MIT | экран, кнопки, питание на платах M5 |

Веб-интерфейс (`firmware/data`) не использует внешних библиотек и не обращается к интернету: генератор QR-кодов
(`qr.js`), кодек голоса и сжатие фото (`media.js`) написаны для проекта.

Инструменты тестов (в прошивку не входят): OpenSSL (Apache-2.0), Playwright (Apache-2.0), NumPy (BSD-3-Clause),
OpenCV (Apache-2.0).

## LGPL и бинарные образы

AsyncTCP и ESPAsyncWebServer распространяются под LGPL-3.0, а прошивка линкуется с ними статически. Если вы
раздаёте собранные образы (в том числе релизы этого репозитория), LGPL требует: сообщить о библиотеке и её лицензии
(этот файл), предоставить текст лицензии и **дать получателю возможность пересобрать прошивку с изменённой версией
библиотеки**. Это обеспечивается тем, что полный исходный код RadioChat и `platformio.ini` с точными зависимостями
публичны, а сборка воспроизводима командой `pio run`. Если вы форкаете проект и закрываете исходники, это условие
нарушается — не делайте так для образов с этими библиотеками. Это не юридическая консультация.

## Названия и товарные знаки

LilyGO, M5Stack, M5StickC, StickS3, Texas Instruments CC1101, Espressif, ESP32 — названия и товарные знаки их
владельцев; проект с ними не связан и не одобрен ими.
