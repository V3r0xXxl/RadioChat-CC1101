#!/usr/bin/env python3
"""Checks firmware/data: every local file referenced from the HTML pages exists, and the whole directory fits LittleFS.

The pages are served from LittleFS by the device, so a missing .js / .css would only show up on the hardware.
"""
import os
import re
import sys

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
DATA = os.path.join(ROOT, 'firmware', 'data')
# Smallest `spiffs` partition of the three boards (partitions_8MB.csv: 0x4F0000); keep 25 % headroom for history and files.
LIMIT = 0x4F0000 * 3 // 4


def main():
    bad = []
    for page in ('index.html', 'portal.html'):
        with open(os.path.join(DATA, page), encoding='utf-8') as f:
            html = f.read()
        for m in re.finditer(r'(?:src|href)\s*=\s*"([^"#?]+)', html):
            ref = m.group(1)
            if re.match(r'^(?:[a-z]+:|//|/dl|/up)', ref):
                if re.match(r'^(?:https?:)?//', ref) and not ref.startswith('http://192.168.4.1'):
                    bad.append('%s references an external resource: %s (the device has no internet)' % (page, ref))
                continue
            if not os.path.isfile(os.path.join(DATA, ref.lstrip('/'))):
                bad.append('%s references a missing file: %s' % (page, ref))
    total = 0
    for name in sorted(os.listdir(DATA)):
        size = os.path.getsize(os.path.join(DATA, name))
        total += size
        print('%8d  %s' % (size, name))
    print('%8d  total (limit %d)' % (total, LIMIT))
    if total > LIMIT:
        bad.append('firmware/data is %d B, more than %d B' % (total, LIMIT))
    for b in bad:
        print('ERROR:', b, file=sys.stderr)
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
