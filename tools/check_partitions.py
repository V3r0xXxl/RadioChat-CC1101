#!/usr/bin/env python3
"""Checks partitions_*.csv: no overlaps, everything inside the flash size that platformio.ini declares, app at 0x10000,
and each environment points to a table that exists."""
import configparser
import os
import re
import sys

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from release_images import parse_partitions  # noqa: E402


def size_of(text):
    m = re.fullmatch(r'(\d+)MB', text.strip())
    if not m:
        raise ValueError('unexpected flash size %r' % text)
    return int(m.group(1)) * 1024 * 1024


def main():
    cp = configparser.RawConfigParser(strict=False, interpolation=None)
    cp.read(os.path.join(ROOT, 'platformio.ini'), encoding='utf-8')
    errors = []
    for sec in cp.sections():
        if not sec.startswith('env:'):
            continue
        csv = cp.get(sec, 'board_build.partitions')
        flash = size_of(cp.get(sec, 'board_upload.flash_size'))
        path = os.path.join(ROOT, csv)
        if not os.path.isfile(path):
            errors.append('%s: %s does not exist' % (sec, csv))
            continue
        parts = parse_partitions(path)
        spans = sorted((off, off + size, name) for name, (off, size) in parts.items())
        prev_end, prev_name = 0x9000, 'partition table'
        for start, end, name in spans:
            if start < prev_end:
                errors.append('%s: %s overlaps %s' % (csv, name, prev_name))
            if end > flash:
                errors.append('%s: %s ends at 0x%x, beyond the %d MB flash of %s' % (csv, name, end, flash >> 20, sec))
            prev_end, prev_name = end, name
        if parts['factory'][0] != 0x10000:
            errors.append('%s: factory app must start at 0x10000' % csv)
        print('%-22s %-20s last byte used: 0x%x of 0x%x' % (sec, csv, spans[-1][1], flash))
    for e in errors:
        print('ERROR:', e, file=sys.stderr)
    return 1 if errors else 0


if __name__ == '__main__':
    sys.exit(main())
