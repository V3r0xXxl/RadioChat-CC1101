# Публикация и сопровождение репозитория (для владельца)

## Первая публикация

1. Создайте на GitHub **пустой** репозиторий `RadioChat` (без README, .gitignore и лицензии: они уже есть в проекте).
2. Подставьте своё имя пользователя или организацию вместо `OWNER` (ссылки на CI-бейдж, релизы, advisories):

   ```sh
   grep -rIl 'V3r0xXxl/RadioChat-CC1101' . | xargs sed -i 's#V3r0xXxl/RadioChat-CC1101#ВАШ_ЛОГИН/RadioChat#g'
   grep -rIn 'OWNER' .        # ничего не должно остаться
   ```

   На macOS: `sed -i ''` вместо `sed -i`.
3. В `LICENSE` строка `Copyright (c) 2026 RadioChat contributors`: при желании замените на своё имя.
4. Локальный репозиторий и первый push:

   ```sh
   git init -b main
   git add -A
   git status                 # проверьте список: нет .pio, __pycache__, архивов, паролей
   git commit -m "RadioChat 0.4.0"
   git remote add origin git@github.com:ВАШ_ЛОГИН/RadioChat.git
   git push -u origin main
   ```
5. Откройте вкладку **Actions**: должен пройти workflow `CI`. Задания `Repository checks`, `Protocol, files, crypto`,
   `Web UI in Chromium` и `Firmware type-check` проверены локально и должны быть зелёными сразу. Задания `Firmware (×3)` — первая
   настоящая сборка под xtensa. Если она упадёт, исправляйте по логу (вероятнее всего: линковка, нехватка RAM / flash, размеры стеков,
   отличия реальных ESP-IDF-заголовков от заглушек в `test/compile/stubs`). После первого зелёного запуска зафиксируйте версии
   остальных библиотек из шага «Resolved library versions» в `platformio.ini` и уберите из README фразу о неподтверждённой сборке.

## Настройки репозитория (Settings)

- **About**: описание «Offline radio messenger: phone → Wi-Fi → ESP32 → CC1101 → radio. T-Embed CC1101, M5 StickS3, M5StickC Plus2»;
  topics: `esp32`, `esp32-s3`, `cc1101`, `platformio`, `lora-alternative`, `radio`, `offline-messenger`, `m5stack`, `lilygo`, `sub-ghz`, `aes-gcm`.
- **Security → Private vulnerability reporting**: включить (на нём держится `SECURITY.md`).
- **Actions → General → Workflow permissions**: достаточно «Read repository contents»; релизный workflow сам запрашивает `contents: write`.
- **Branches**: защита `main` (pull request + обязательные проверки `CI`), по желанию.
- **Issues → Labels**: создать `hardware-report`, `bug`, `enhancement` (шаблоны на них ссылаются; без метки issue всё равно создаётся).
- **Dependabot**: обновляет версии действий GitHub раз в месяц (`.github/dependabot.yml`).

## Выпуск версии

1. Обновите версию в `platformio.ini` (`RC_FW_VERSION`), `firmware/src/board_config.h` и заголовке `CHANGELOG.md`; `python3 tools/check_version.py` должен пройти.
2. Влейте в `main`, дождитесь зелёного CI.
3. `git tag v0.3.1 && git push origin v0.3.1`. Workflow `Release` соберёт по одному образу `radiochat-<версия>-<плата>.bin` для каждой платы из `platformio.ini` (список берётся оттуда автоматически, `tools/release_images.py --list-envs`) и создаст релиз из раздела CHANGELOG. Новая плата: добавьте `[env:...]` с `custom_chip` и `custom_boot_offset`. Теги с дефисом (`v0.4.0-rc1`) публикуются как pre-release.
4. Скачайте один образ и прошейте его на плате до объявления релиза. Скрипт `tools/release_images.py` ни разу не запускался на реальном выводе PlatformIO: если `merge_bin` на CI упадёт, это первое место для проверки (параметры esptool зависят от его версии).

## Обновление скриншотов

```sh
python3 -m pip install -r requirements-dev.txt && python3 -m playwright install chromium
python3 tools/screenshots.py      # перезапишет docs/img/*.png
```
