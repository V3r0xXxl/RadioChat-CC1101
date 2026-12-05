#!/usr/bin/env python3
"""Checks the UI translations (firmware/data/lang-*.js).

The source language is Russian: the Russian sentence is the key (see firmware/data/i18n.js).
For every language file this checks that
  * every key used as _('...') or N_('...') in the scripts has a translation,
  * the translation has exactly the same {0}, {1} ... placeholders as the key,
  * the file has no keys that the scripts no longer use (they would silently rot),
  * no translation is empty and none still contains Cyrillic letters (an untranslated copy).
Run:  python3 tools/check_i18n.py            (exit code 1 on any problem)
      python3 tools/check_i18n.py --list     (print all keys)
"""
import json
import os
import re
import subprocess
import sys

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
DATA = os.path.join(ROOT, 'firmware', 'data')
SCRIPTS = ['app.js', 'chat.js', 'media.js', 'qr.js', 'emoji.js']
LANGS = ['en', 'de']
CALL = re.compile(r"(?<![\w$.])(?:_|N_)\(\s*'")


def read_literal(src, i):
    """src[i] is just after the opening quote. Returns (decoded string, index after closing quote)."""
    out = []
    n = len(src)
    while i < n:
        c = src[i]
        if c == '\\':
            d = src[i + 1]
            if d == 'n':
                out.append('\n')
            elif d == 'u':
                out.append(chr(int(src[i + 2:i + 6], 16)))
                i += 4
            else:
                out.append(d)
            i += 2
            continue
        if c == "'":
            return ''.join(out), i + 1
        out.append(c)
        i += 1
    raise ValueError('unterminated string literal')


def used_keys():
    keys = {}
    for name in SCRIPTS:
        path = os.path.join(DATA, name)
        if not os.path.isfile(path):
            continue
        with open(path, encoding='utf-8') as f:
            src = f.read()
        for m in CALL.finditer(src):
            key, _end = read_literal(src, m.end())
            keys.setdefault(key, name)
    return keys


def load_dict(lang):
    path = os.path.join(DATA, 'lang-%s.js' % lang)
    if not os.path.isfile(path):
        return None
    js = ("global.window={RCI18n:{add:function(l,d){console.log(JSON.stringify({l:l,d:d}));}}};"
          "require(process.argv[1]);")
    out = subprocess.run(['node', '-e', js, path], capture_output=True, text=True)
    if out.returncode != 0:
        raise SystemExit('cannot load %s: %s' % (path, out.stderr.strip()))
    o = json.loads(out.stdout.strip().splitlines()[-1])
    if o['l'] != lang:
        raise SystemExit('%s registers language %r' % (path, o['l']))
    return o['d']


def ph(s):
    return sorted(re.findall(r'\{(\d+)\}', s))


def main():
    keys = used_keys()
    if '--list' in sys.argv:
        for k in keys:
            print(k)
        return 0
    bad = []
    print('%d translatable strings in the scripts' % len(keys))
    for lang in LANGS:
        d = load_dict(lang)
        if d is None:
            bad.append('lang-%s.js is missing' % lang)
            continue
        miss = [k for k in keys if k not in d]
        extra = [k for k in d if k not in keys]
        for k in miss:
            bad.append('lang-%s.js: no translation for: %s' % (lang, k))
        for k in extra:
            bad.append('lang-%s.js: unused key: %s' % (lang, k))
        for k, v in d.items():
            if not isinstance(v, str) or not v.strip():
                bad.append('lang-%s.js: empty translation for: %s' % (lang, k))
            elif ph(k) != ph(v):
                bad.append('lang-%s.js: placeholders differ: %r -> %r' % (lang, k, v))
            elif re.search('[А-Яа-яЁё]', v):
                bad.append('lang-%s.js: translation still contains Russian letters: %r' % (lang, v))
        print('lang-%s.js: %d keys, %d missing, %d unused' % (lang, len(d), len(miss), len(extra)))
    for b in bad:
        print('ERROR:', b, file=sys.stderr)
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
