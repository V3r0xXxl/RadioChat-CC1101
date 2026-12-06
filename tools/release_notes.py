#!/usr/bin/env python3
"""Prints the CHANGELOG.md section of one version (without its heading) plus the flashing hint; used for GitHub Releases.

    python3 tools/release_notes.py 0.4.0
"""
import os
import re
import sys

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')

FOOTER = """
---
**Как прошить** (подробно — раздел «Прошивка» в README репозитория): скачайте **один файл для своей платы**,
`radiochat-<версия>-<плата>.bin`, и запишите его по адресу `0x0`:
`esptool.py --chip esp32s3 write_flash 0x0 <файл>` (для StickC Plus2 — `--chip esp32`).
В файле всё: загрузчик, таблица разделов, прошивка и веб-интерфейс. Запись сбрасывает настройки, каналы и историю.
Контрольную сумму SHA-256 GitHub показывает рядом с каждым файлом.

Прошивка не была проверена на железе автором до этого релиза: если запустите, пожалуйста, пришлите отчёт
(шаблон «Hardware test report» в разделе Issues).
"""


def main():
    if len(sys.argv) != 2:
        sys.exit('usage: release_notes.py <version>')
    ver = sys.argv[1]
    with open(os.path.join(ROOT, 'CHANGELOG.md'), encoding='utf-8') as f:
        text = f.read()
    m = re.search(r'^## \[%s\][^\n]*\n(.*?)(?=^## \[|^\[[^\]]+\]: |\Z)' % re.escape(ver), text, re.M | re.S)
    if not m:
        sys.exit('version %s not found in CHANGELOG.md' % ver)
    print(m.group(1).strip())
    print(FOOTER)


if __name__ == '__main__':
    main()
