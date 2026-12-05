#!/usr/bin/env python3
"""Collects the flashable images of one PlatformIO environment into a directory (used by .github/workflows/release.yml).

Run after `pio run -e <env>` and `pio run -e <env> -t buildfs`:

    python3 tools/release_images.py --env tembed_cc1101 --version 0.4.0 --out dist

Produces, for <env>:
  radiochat-<ver>-<env>-full.bin      bootloader + partition table + boot_app0 + firmware + LittleFS in ONE image.
                                      Flash at 0x0. It also overwrites NVS, so settings and channels are reset.
  radiochat-<ver>-<env>-firmware.bin  the application only. Flash at 0x10000: settings, channels and history survive.
  radiochat-<ver>-<env>-littlefs.bin  the web UI image (firmware/data). Flash at the `spiffs` partition offset
                                      from partitions_*.csv; it also erases history and received files, not settings.
  radiochat-<ver>-<env>-flash.txt     the exact esptool commands with the offsets that were used.

The merge uses `esptool merge_bin` with flash mode / frequency / size kept from the bootloader header that
the build produced, so no flash parameter is guessed here.
"""
import argparse
import glob
import os
import shutil
import subprocess
import sys

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')

# First-stage bootloader offset per chip family (ESP32: 0x1000, ESP32-S3: 0x0).
BOOTLOADER_OFFSET = {'tembed_cc1101': 0x0, 'm5sticks3': 0x0, 'm5stickc_plus2': 0x1000}
PARTITIONS = {'tembed_cc1101': 'partitions_16MB.csv', 'm5sticks3': 'partitions_8MB.csv', 'm5stickc_plus2': 'partitions_8MB.csv'}
CHIP = {'tembed_cc1101': 'esp32s3', 'm5sticks3': 'esp32s3', 'm5stickc_plus2': 'esp32'}
PARTITION_TABLE_OFFSET = 0x8000
BOOT_APP0_OFFSET = 0xE000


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
    ap = argparse.ArgumentParser()
    ap.add_argument('--env', required=True, choices=sorted(BOOTLOADER_OFFSET))
    ap.add_argument('--version', required=True)
    ap.add_argument('--out', default='dist')
    ap.add_argument('--build-dir', help='default: .pio/build/<env>')
    args = ap.parse_args()

    build = args.build_dir or os.path.join(ROOT, '.pio', 'build', args.env)
    out = os.path.abspath(args.out)
    os.makedirs(out, exist_ok=True)

    parts = parse_partitions(os.path.join(ROOT, PARTITIONS[args.env]))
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

    base = 'radiochat-%s-%s' % (args.version, args.env)
    full = os.path.join(out, base + '-full.bin')
    boot_off = BOOTLOADER_OFFSET[args.env]
    cmd = [sys.executable, find_esptool(), '--chip', CHIP[args.env], 'merge_bin', '-o', full,
           '--flash_mode', 'keep', '--flash_freq', 'keep', '--flash_size', 'keep',
           '0x%x' % boot_off, src['boot'],
           '0x%x' % PARTITION_TABLE_OFFSET, src['table'],
           '0x%x' % BOOT_APP0_OFFSET, src['boot_app0'],
           '0x%x' % app_off, src['app'],
           '0x%x' % fs_off, src['fs']]
    print(' '.join(cmd))
    subprocess.run(cmd, check=True)

    shutil.copyfile(src['app'], os.path.join(out, base + '-firmware.bin'))
    shutil.copyfile(src['fs'], os.path.join(out, base + '-littlefs.bin'))

    with open(os.path.join(out, base + '-flash.txt'), 'w', encoding='utf-8') as f:
        f.write('RadioChat %s, %s (%s)\n\n' % (args.version, args.env, CHIP[args.env]))
        f.write('Fresh install (resets settings, channels, history):\n')
        f.write('  esptool.py --chip %s write_flash 0x0 %s\n\n' % (CHIP[args.env], os.path.basename(full)))
        f.write('Update the firmware only (settings, channels and history are kept):\n')
        f.write('  esptool.py --chip %s write_flash 0x%x %s-firmware.bin\n\n' % (CHIP[args.env], app_off, base))
        f.write('Update the web UI only (erases history and received files, keeps settings):\n')
        f.write('  esptool.py --chip %s write_flash 0x%x %s-littlefs.bin\n' % (CHIP[args.env], fs_off, base))
    print('images written to', out)


if __name__ == '__main__':
    main()
