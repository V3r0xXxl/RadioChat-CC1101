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
**Как прошить** (подробно — раздел «Прошивка» в README репозитория):
`radiochat-<версия>-<плата>-full.bin` — чистая установка, записывается по адресу `0x0` и сбрасывает настройки;
`…-firmware.bin` — обновление прошивки (настройки и каналы сохраняются); `…-littlefs.bin` — обновление веб-интерфейса.
Точные команды и смещения — в файле `…-flash.txt` для вашей платы. Контрольные суммы — `SHA256SUMS`.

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
