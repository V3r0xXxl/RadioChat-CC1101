# Участие в проекте / Contributing

Спасибо за интерес. Проект маленький, поэтому правила короткие.

## Самое нужное: проверка на железе

Прошивка написана без доступа к платам. Больше всего пользы приносит отчёт о запуске (шаблон «Hardware test report»
в Issues, чек-лист — [docs/HARDWARE_TEST.md](docs/HARDWARE_TEST.md)). Отчёт «не собралось» или «не заработало» — тоже ценен.

## Правила, которые нельзя нарушать

1. **Пины и параметры — только из первоисточников.** Распиновка платы, дисплея и CC1101 берётся из документации
   производителя или его официального репозитория. В pull request укажите ссылку. Предположения и «похоже, что так»
   не принимаются; если пин неизвестен, так и пишите.
2. **Законность эфира.** Частоты, мощность и ограничение занятости эфира (duty cycle) — по правилам региона из таблицы в README.
   Не добавляйте режимы, которые нарушают их «по умолчанию».
3. **Не блокировать основной цикл.** Без `delay()` в рабочем коде; сеть, экран и радио работают через состояния и таймеры.
4. **Криптография — только готовые примитивы mbedtls**, без собственных схем. Любое изменение формата пакета, nonce,
   вывода ключа или проверки повторов требует теста и записи в CHANGELOG. Слово «неломаемый» в документации не используем.
5. **Честность документации.** Если вы не запускали на железе, пишите «не проверено на железе».
6. **Данные из эфира и от телефона — недоверенные.** В веб-интерфейсе — только `textContent` / атрибуты, не `innerHTML`.

## Как предложить изменение

1. Форк → ветка от `main` → небольшой коммит с понятным сообщением (`proto: ...`, `ui: ...`, `docs: ...`, `ci: ...`).
2. Заполните шаблон pull request. CI должен быть зелёным: тесты на ПК, тесты интерфейса и сборка всех трёх плат.
3. Один pull request — одна тема.

## Локальная проверка

```sh
# Тесты протокола, файлов и криптографии (нужны g++, libssl-dev, libmbedtls-dev)
RC_REQUIRE_MBEDTLS=1 sh test/host/run.sh

# Тесты интерфейса в Chromium
python3 -m pip install -r requirements-dev.txt
python3 -m playwright install chromium
python3 -I test/ui/ui_test.py
python3 -I test/ui/ui_files_test.py
python3 -I test/ui/ui_chat_test.py
node test/ui/media_test.js

# Прошивка против настоящих заголовков библиотек (синтаксис и типы, нужен только g++)
sh test/compile/fetch_deps.sh
sh test/compile/check.sh

# Служебные проверки
python3 tools/check_version.py
python3 tools/check_web_assets.py
python3 tools/check_i18n.py   # после любого нового _('…') в интерфейсе добавьте перевод в lang-en.js и lang-de.js
python3 tools/check_partitions.py

# Сборка прошивки (нужен PlatformIO)
pio run -e tembed_cc1101
pio run -e m5sticks3
pio run -e m5stickc_plus2
```

Если вы меняете вызовы Arduino / ESP-IDF, которых нет в `test/compile/stubs`, добавьте в заглушку объявление, скопированное из
реального заголовка (с указанием версии).

Автомат протокола (`proto_core`, `proto_file`) и `crypto.cpp` не зависят от Arduino специально, чтобы их можно было
тестировать на ПК. Новую логику протокола добавляйте туда, а не в `protocol.cpp` / `filexfer.cpp`.

## Версии и релизы

Версия записана в `platformio.ini` (`RC_FW_VERSION`), `firmware/src/board_config.h` и заголовке `CHANGELOG.md`;
`tools/check_version.py` сверяет их. Релиз: обновить версию и CHANGELOG, влить в `main`, создать тег `vX.Y.Z` —
workflow `Release` соберёт образы для трёх плат и приложит их к релизу.

## English summary

Hardware reports (including failures) are the most valuable contribution: the firmware was written without access to the
boards. Pin numbers and radio parameters must come from official manufacturer documentation, never from guesses.
Keep the main loop non-blocking, use only mbedtls primitives for cryptography, treat all radio / phone input as untrusted,
and be explicit about what has not been tested on hardware. Run the checks listed above; CI runs them too.
