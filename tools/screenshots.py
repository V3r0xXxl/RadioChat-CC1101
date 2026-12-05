#!/usr/bin/env python3
"""Renders the screenshots used in README.md (docs/img/*.png) from the real web UI in firmware/data.

The UI talks to a scripted fake device (a replacement WebSocket), so no hardware is needed:
    python3 -m pip install -r requirements-dev.txt && python3 -m playwright install chromium
    python3 tools/screenshots.py
All names, messages and numbers on the pictures are demo data.
"""
import functools
import http.server
import json
import os
import threading

import cv2
import numpy as np
from playwright.sync_api import sync_playwright

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
DATA = os.path.join(ROOT, 'firmware', 'data')
OUT = os.path.join(ROOT, 'docs', 'img')



class Quiet(http.server.SimpleHTTPRequestHandler):
    def log_message(self, *args, **kwargs):
        pass


handler = functools.partial(Quiet, directory=DATA)
srv = http.server.ThreadingHTTPServer(('127.0.0.1', 0), handler)
threading.Thread(target=srv.serve_forever, daemon=True).start()
URL = 'http://127.0.0.1:%d/index.html' % srv.server_address[1]

FAKE = r"""
(() => {
  const NOW = new Date(); NOW.setHours(15, 40, 0, 0); const T0 = NOW.getTime();
  const min = (n) => T0 - n * 60000;
  const FAM = { id: '1a2b3c4d', name: 'Семья', freq: 869500, rate: 4800, power: 10, lock: true, salt: '00112233445566778899aabbccddeeff', kcv: 'a1b2c3d4', dm: false, rcpt: false, typ: false };
  const ANYA = { id: 'd1d1d1d1', name: 'Аня', freq: 869500, rate: 4800, power: 10, lock: true, salt: '00112233445566778899aabbccddeeff', kcv: 'a1b2c3d4', dm: true, rcpt: true, typ: true };
  const HIKE = { id: '5e6f7a8b', name: 'Поход', freq: 869500, rate: 4800, power: 10, lock: true, salt: 'ffeeddccbbaa99887766554433221100', kcv: 'deadbeef', dm: false, rcpt: false, typ: false };
  const OPEN = { id: '33333333', name: 'Открытый 868', freq: 868100, rate: 1200, power: 10, lock: false, kcv: 'cafebabe', dm: false, rcpt: false, typ: false };
  const hist = { '1a2b3c4d': [
    { i: 1, d: 'i', f: '00000a01', n: 'Борис', t: 'Мы на перевале, связь есть', ts: min(95), s: 0, mid: 4, rx: { 'abcd1234': 1, '00000a02': 8 } },
    { i: 2, d: 'o', n: 'RC-1', t: 'Отлично, ждём к шести', ts: min(90), s: 2, c: 'a1', mid: 7, rd: 2, rf: { f: '00000a01', m: 4 } },
    { i: 3, d: 'i', f: '00000a02', n: 'Вера', t: 'Захватите хлеб', ts: min(60), s: 0, mid: 9, rx: { '00000a01': 3, 'abcd1234': 3, '00000a03': 3 } },
    { i: 4, d: 'i', f: '00000a01', n: 'Борис', t: '', ts: min(40), s: 5, fl: { f: 'aaaaaaa1', n: 'view.jpg', z: 7200, k: 1, x: 5 }, u: 1 },
    { i: 5, d: 'i', f: '00000a02', n: 'Вера', t: 'Хлеб куплю. Выходим в 17:00', ts: min(5), s: 0, mid: 12, rf: { f: '00000a03', m: 3 }, u: 1 } ],
    'd1d1d1d1': [
      { i: 1, d: 'i', f: '00000b01', n: 'Аня', t: 'Ты дома?', ts: min(30), s: 0, mid: 2 },
      { i: 2, d: 'o', n: 'RC-1', t: 'Да, только пришёл', ts: min(29), s: 2, c: 'b1', mid: 5, rd: 1 },
      { i: 3, d: 'i', f: '00000b01', n: 'Аня', t: 'Отлично, скоро буду 🙂', ts: min(25), s: 0, mid: 3 },
      { i: 4, d: 'o', n: 'RC-1', t: 'Жду. Поставлю чайник', ts: min(24), s: 2, c: 'b2', mid: 6, rd: 0 } ],
    '5e6f7a8b': [ { i: 1, d: 'i', f: '00000c01', n: 'Макс', t: 'Встречаемся у моста', ts: min(300), s: 0, mid: 1 } ],
    '33333333': [ { i: 1, d: 'o', n: 'RC-1', t: 'Проверка связи', ts: min(1500), s: 2, c: 'o1', mid: 2 } ] };
  window.__socks = [];
  const regions = [{ id: 'eu868', name: 'Европа 868 МГц', bands: [{ min: 868000, max: 868600, duty: 10, dbm: 14 }, { min: 868700, max: 869200, duty: 1, dbm: 14 }, { min: 869400, max: 869650, duty: 100, dbm: 27 }] }];
  const state = () => ({ t: 'state', fw: '0.4.0', board: 'tembed_cc1101', boardName: 'LilyGO T-Embed CC1101', stage: 4, proto: 2, id: 'abcd1234', ssid: 'RadioChat-ABCD', name: 'RC-1',
    region: 'eu868', setupDone: true, radioReady: true, radioErr: 0, sel: FAM.id, maxText: 199, maxReply: 193, reactCount: 12, fileMax: 32768, fileChunk: 37, fsFree: 3000000, fileBusy: false,
    regions, margin: 75, rates: [1200, 4800, 9600, 38400], powers: [-15, -10, 0, 5, 7, 10], channels: [FAM, ANYA, HIKE, OPEN] });
  class FakeWS {
    constructor() { window.__socks.push(this); setTimeout(() => { this.readyState = 1; this.onopen && this.onopen(); }, 5); }
    get OPEN() { return 1; }
    close() { this.readyState = 3; }
    recv(o) { this.onmessage && this.onmessage({ data: JSON.stringify(o) }); }
    send(d) {
      const m = JSON.parse(d);
      if (m.t === 'hello') {
        this.recv(state());
        this.recv({ t: 'status', up: 5400, heap: 168000, clients: 2, radio: { ready: true, err: 0, freq: 869500, rssi: -97, lqi: 82, sent: 41, recv: 37, lost: 2, crc: 5, auth: 0, replays: 1, retries: 9, dutyUsed: 21000, dutyBudget: 360000 } });
      } else if (m.t === 'hist.get') this.recv({ t: 'hist', ch: m.ch, msgs: hist[m.ch] || [] });
      else if (m.t === 'peers.get') this.recv({ t: 'peers', peers: [
        { ch: 'd1d1d1d1', from: '00000b01', name: 'Аня', ago: 45 }, { ch: '1a2b3c4d', from: '00000a01', name: 'Борис', ago: 120 },
        { ch: '1a2b3c4d', from: '00000a02', name: 'Вера', ago: 700 }, { ch: '5e6f7a8b', from: '00000c01', name: 'Макс', ago: 9000 } ] });
    }
  }
  window.WebSocket = FakeWS;
})();
"""


def jpeg_demo():
    h, w = 240, 320
    yy, xx = np.mgrid[0:h, 0:w]
    sky = np.stack([180 - yy * 0.3, 205 - yy * 0.2, 240 - yy * 0.1], axis=-1)
    img = sky.astype(np.uint8)
    pts = np.array([[0, h], [0, 170], [70, 110], [120, 150], [190, 80], [260, 140], [w, 120], [w, h]], np.int32)
    cv2.fillPoly(img, [pts], (60, 90, 70))
    cv2.circle(img, (250, 45), 20, (120, 220, 250), -1)
    return cv2.imencode('.jpg', img, [cv2.IMWRITE_JPEG_QUALITY, 70])[1].tobytes()


def push(page, obj):
    page.evaluate("o => window.__socks[window.__socks.length-1].recv(o)", obj)


def shot(page, name):
    page.wait_for_timeout(350)
    path = os.path.join(OUT, name)
    page.screenshot(path=path)
    print('wrote', os.path.relpath(path, ROOT))


def main():
    os.makedirs(OUT, exist_ok=True)
    photo = jpeg_demo()
    with sync_playwright() as p:
        br = p.chromium.launch()
        for theme in ('light', 'dark'):
            ctx = br.new_context(viewport={'width': 390, 'height': 780}, device_scale_factor=2, color_scheme=theme,
                                 locale='ru-RU', timezone_id='Europe/Berlin')
            ctx.add_init_script(FAKE)
            ctx.add_init_script("try{localStorage.setItem('rc.theme','%s');localStorage.setItem('rc.prefs',JSON.stringify({pins:['1a2b3c4d'],drafts:{'5e6f7a8b':'Буду через час'},mutes:['33333333']}))}catch(e){}" % theme)
            ctx.route('**/dl?id=*', lambda route: route.fulfill(status=200, content_type='image/jpeg', body=photo))
            page = ctx.new_page()
            page.goto(URL + '#/chats')
            page.wait_for_selector('.row')
            page.wait_for_timeout(500)
            push(page, {'t': 'typing', 'ch': 'd1d1d1d1', 'from': '00000b01', 'name': 'Аня'})
            shot(page, 'chats-%s.png' % theme)
            if theme == 'light':
                page.goto(URL + '#/chat/1a2b3c4d')
                page.wait_for_selector('#msgs .msg')
                page.wait_for_timeout(500)
                shot(page, 'chat-light.png')
                page.locator('#msgs .msg:has-text("Захватите хлеб") .mt').dispatch_event('contextmenu')
                page.wait_for_selector('.reactrow')
                shot(page, 'menu-light.png')
                page.mouse.click(10, 10)
                page.wait_for_timeout(300)
                page.click('button[aria-label="Эмодзи"]')
                page.wait_for_timeout(500)
                shot(page, 'emoji-light.png')
                page.goto(URL + '#/contacts')
                page.wait_for_selector('#contacts .row')
                shot(page, 'contacts-light.png')
                page.goto(URL + '#/new')
                page.wait_for_selector('text=Создать канал')
                shot(page, 'new-channel.png')
                page.goto(URL + '#/radio')
                page.wait_for_timeout(300)
                shot(page, 'radio.png')
            else:
                page.goto(URL + '#/chat/d1d1d1d1')
                page.wait_for_selector('#msgs .msg')
                page.wait_for_timeout(400)
                push(page, {'t': 'typing', 'ch': 'd1d1d1d1', 'from': '00000b01', 'name': 'Аня'})
                shot(page, 'chat-dark.png')
            ctx.close()
        for lang, loc in (('de', 'de-DE'), ('en', 'en-GB')):
            ctx = br.new_context(viewport={'width': 390, 'height': 780}, device_scale_factor=2, locale=loc, timezone_id='Europe/Berlin')
            ctx.add_init_script(FAKE)
            page = ctx.new_page()
            page.goto(URL + '#/chat/1a2b3c4d')
            page.wait_for_selector('#msgs .msg')
            page.wait_for_timeout(500)
            shot(page, 'chat-%s.png' % lang)
            ctx.close()
        br.close()


if __name__ == '__main__':
    main()
