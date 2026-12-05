#!/usr/bin/env python3
"""Checks that the firmware version is the same everywhere it is written down.

Sources: RC_FW_VERSION in platformio.ini, the fallback #define in firmware/src/board_config.h and the newest
numbered heading of CHANGELOG.md ("## [0.4.0] - 2026-12-03"). With --tag vX.Y.Z (a release tag) the tag must match too.
Exit code 0 = consistent, 1 = mismatch.
"""
import argparse
import os
import re
import sys

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')


def read(rel):
    with open(os.path.join(ROOT, rel), encoding='utf-8') as f:
        return f.read()


def find(pattern, text, what):
    m = re.search(pattern, text, re.M)
    if not m:
        sys.exit('version not found in %s' % what)
    return m.group(1)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--tag', help='release tag, for example v0.4.0')
    args = ap.parse_args()

    found = {
        'platformio.ini': find(r'-DRC_FW_VERSION=\\"([0-9]+\.[0-9]+\.[0-9]+[^"\\]*)\\"', read('platformio.ini'), 'platformio.ini'),
        'board_config.h': find(r'#define\s+RC_FW_VERSION\s+"([^"]+)"', read('firmware/src/board_config.h'), 'board_config.h'),
        'CHANGELOG.md': find(r'^## \[([0-9]+\.[0-9]+\.[0-9]+[^\]]*)\]', read('CHANGELOG.md'), 'CHANGELOG.md'),
    }
    if args.tag:
        found['tag'] = args.tag[1:] if args.tag.startswith('v') else args.tag
    for k, v in found.items():
        print('%-16s %s' % (k, v))
    if len(set(found.values())) != 1:
        print('MISMATCH: all places must carry the same version', file=sys.stderr)
        return 1
    print('version OK:', next(iter(found.values())))
    return 0


if __name__ == '__main__':
    sys.exit(main())
