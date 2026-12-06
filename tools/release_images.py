#!/usr/bin/env python3
"""Builds ONE flashable image per board (used by .github/workflows/release.yml).

Run after `pio run -e <env>` and `pio run -e <env> -t buildfs`:

    python3 tools/release_images.py --env tembed_cc1101 --version 0.4.0 --out dist
    python3 tools/release_images.py --list-envs          # JSON list of boards, for the CI matrix

Produces, for <env>, a single file:
  radiochat-<ver>-<env>.bin   bootloader + partition table + boot_app0 + firmware + LittleFS in ONE image.
                              Flash it at 0x0 (esptool.py --chip <chip> write_flash 0x0 <file>).
                              It also overwrites NVS, so settings and channels are reset.

The boards are the [env:...] sections of platformio.ini that define `custom_chip`; the bootloader offset comes from
`custom_boot_offset` and the partition table from `board_build.partitions`. To add a board, add an env there.
The merge uses `esptool merge_bin` with flash mode / frequency / size kept from the bootloader header that
the build produced, so no flash parameter is guessed here.
"""
import argparse
import configparser
import glob
import json
import os
import subprocess
import sys

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
PARTITION_TABLE_OFFSET = 0x8000
BOOT_APP0_OFFSET = 0xE000


def load_boards():
    """{env: {'chip', 'boot_offset', 'partitions'}} from platformio.ini (environments without custom_chip are not releasable)."""
    cp = configparser.RawConfigParser(strict=False, interpolation=None)
    cp.read(os.path.join(ROOT, 'platformio.ini'), encoding='utf-8')
    boards = {}
    for sec in cp.sections():
        if sec.startswith('env:') and cp.has_option(sec, 'custom_chip'):
            boards[sec[4:]] = {
                'chip': cp.get(sec, 'custom_chip').strip(),
                'boot_offset': int(cp.get(sec, 'custom_boot_offset').strip(), 0),
                'partitions': cp.get(sec, 'board_build.partitions').strip(),
            }
    return boards


def parse_partitions(path):
    """Returns {name: (offset, size)} from an ESP-IDF partition CSV."""
    parts = {}
    with open(path, encoding='utf-8') as f:
        for line in f:
            line = line.split('#', 1)[0].strip()
            if not line:
                continue
            cols = [c.strip() for c in line.split(',')]
            if len(cols) < 5:
                raise ValueError('bad partition line: %r' % line)
            parts[cols[0]] = (int(cols[3], 0), int(cols[4], 0))
    return parts


def find_boot_app0():
    home = os.path.expanduser('~/.platformio/packages')
    hits = glob.glob(os.path.join(home, 'framework-arduinoespressif32*', 'tools', 'partitions', 'boot_app0.bin'))
    if not hits:
        sys.exit('boot_app0.bin not found in ~/.platformio/packages (build the environment first)')
    return sorted(hits)[0]


def find_esptool():
    hits = glob.glob(os.path.expanduser('~/.platformio/packages/tool-esptoolpy*/esptool.py'))
    if not hits:
        sys.exit('esptool.py not found in ~/.platformio/packages (build the environment first)')
    return sorted(hits)[0]


def main():
    boards = load_boards()
    ap = argparse.ArgumentParser()
    ap.add_argument('--env', choices=sorted(boards))
    ap.add_argument('--version')
    ap.add_argument('--out', default='dist')
    ap.add_argument('--build-dir', help='default: .pio/build/<env>')
    ap.add_argument('--list-envs', action='store_true', help='print the releasable boards as a JSON list and exit')
    args = ap.parse_args()
    if args.list_envs:
        print(json.dumps(sorted(boards)))
        return
    if not args.env or not args.version:
        ap.error('--env and --version are required')

    board = boards[args.env]
    build = args.build_dir or os.path.join(ROOT, '.pio', 'build', args.env)
    out = os.path.abspath(args.out)
    os.makedirs(out, exist_ok=True)

    parts = parse_partitions(os.path.join(ROOT, board['partitions']))
    app_off, app_size = parts['factory']
    fs_off, fs_size = parts['spiffs']          # PlatformIO uses the `spiffs` data partition for LittleFS as well

    src = {k: os.path.join(build, v) for k, v in
           (('boot', 'bootloader.bin'), ('table', 'partitions.bin'), ('app', 'firmware.bin'), ('fs', 'littlefs.bin'))}
    src['boot_app0'] = find_boot_app0()
    for k, p in src.items():
        if not os.path.isfile(p):
            sys.exit('missing %s: %s' % (k, p))

    app_len = os.path.getsize(src['app'])
    fs_len = os.path.getsize(src['fs'])
    if app_len > app_size:
        sys.exit('firmware.bin (%d B) does not fit the factory partition (%d B)' % (app_len, app_size))
    if fs_len > fs_size:
        sys.exit('littlefs.bin (%d B) does not fit the spiffs partition (%d B)' % (fs_len, fs_size))

    image = os.path.join(out, 'radiochat-%s-%s.bin' % (args.version, args.env))
    cmd = [sys.executable, find_esptool(), '--chip', board['chip'], 'merge_bin', '-o', image,
           '--flash_mode', 'keep', '--flash_freq', 'keep', '--flash_size', 'keep',
           '0x%x' % board['boot_offset'], src['boot'],
           '0x%x' % PARTITION_TABLE_OFFSET, src['table'],
           '0x%x' % BOOT_APP0_OFFSET, src['boot_app0'],
           '0x%x' % app_off, src['app'],
           '0x%x' % fs_off, src['fs']]
    print(' '.join(cmd))
    subprocess.run(cmd, check=True)
    print('image written:', image, '(%d bytes), flash at 0x0 with --chip %s' % (os.path.getsize(image), board['chip']))


if __name__ == '__main__':
    main()
