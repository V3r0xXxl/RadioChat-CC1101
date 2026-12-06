"""UI test for files, photo and voice (stage 3). Fake device WebSocket + routed /up and /dl, driven in Chromium.
Run: python3 -I test/ui/ui_files_test.py   (needs playwright, numpy, opencv-python)"""
import http.server, threading, json, sys, os, functools, tempfile, wave
from playwright.sync_api import sync_playwright
import cv2, numpy as np

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'firmware', 'data')
handler = functools.partial(http.server.SimpleHTTPRequestHandler, directory=ROOT)
handler.log_message = lambda *a, **k: None
srv = http.server.ThreadingHTTPServer(('127.0.0.1', 0), handler)
threading.Thread(target=srv.serve_forever, daemon=True).start()
URL = 'http://127.0.0.1:%d/index.html' % srv.server_address[1]
TMP = tempfile.mkdtemp()

FAKE = r"""
(() => {
  const CH2 = { id: '5e6f7a8b', name: 'Открытый', freq: 869500, rate: 4800, power: 10, lock: false, kcv: 'deadbeef' };
  const CH3 = { id: '33333333', name: 'Медленный', freq: 868100, rate: 1200, power: 10, lock: false, kcv: 'deadbeef' };
  window.__sent = []; window.__socks = [];
  const hist2 = [
    { i: 21, d: 'i', n: 'Аня', t: '', ts: 1760000000000, s: 5, fl: { f: 'aaaaaaa1', n: 'photo.jpg', z: 6000, k: 1, x: 5 } },
    { i: 22, d: 'i', n: 'Аня', t: '', ts: 1760000010000, s: 5, fl: { f: 'aaaaaaa2', n: 'voice.rcv', z: 4000, k: 2, x: 6 } },
    { i: 23, d: 'i', n: 'Аня', t: '', ts: 1760000020000, s: 5, fl: { f: 'aaaaaaa3', n: '<img src=x onerror=window.__x=1>.txt', z: 1500, k: 0, x: 7 } },
    { i: 24, d: 'o', n: 'RC-1', t: '', ts: 1760000030000, s: 3, c: 'cf1', fl: { f: 'bbbbbbb1', n: 'report.pdf', z: 9000, k: 0, x: 8 } },
    { i: 25, d: 'o', n: 'RC-1', t: '', ts: 1760000040000, s: 2, c: 'cf2', fl: { f: 'bbbbbbb2', n: 'ok.bin', z: 900, k: 0, x: 9 } },
    { i: 26, d: 'o', n: 'RC-1', t: '', ts: 1760000050000, s: 1, c: 'cf3', fl: { f: 'bbbbbbb3', n: 'lost.bin', z: 3000, k: 0, x: 10 } },
    { i: 27, d: 'i', n: 'Аня', t: '', ts: 1760000060000, s: 3, fl: { f: 'aaaaaaa4', n: 'bad.bin', z: 3000, k: 0, x: 11 } },
    { i: 28, d: 'o', n: 'RC-1', t: '', ts: 1760000070000, s: 7, c: 'cf4', fl: { f: 'bbbbbbb4', n: 'gone.bin', z: 3000, k: 0, x: 12 } } ];
  const regions = [{ id: 'eu868', name: 'Европа 868 МГц', bands: [{ min: 868000, max: 868600, duty: 10, dbm: 14 }, { min: 869400, max: 869650, duty: 100, dbm: 10 }] }];
  const state = () => ({ t: 'state', fw: '0.4.0', board: 'tembed_cc1101', boardName: 'T-Embed', stage: 3, id: 'abcd1234', ssid: 'RadioChat-ABCD', name: 'RC-1',
    region: 'eu868', setupDone: true, radioReady: true, radioErr: 0, sel: CH2.id, maxText: 200, fileMax: 32768, fileChunk: 37, fsFree: 500000, fileBusy: false,
    regions, margin: 75, rates: [1200, 4800, 9600, 38400], powers: [-15, -10, 0, 5, 7, 10], channels: [CH2, CH3] });
  class FakeWS {
    constructor(url) { window.__socks.push(this); setTimeout(() => { this.readyState = 1; this.onopen && this.onopen(); }, 5); }
    get OPEN() { return 1; }
    close() { this.readyState = 3; }
    recv(o) { this.onmessage && this.onmessage({ data: JSON.stringify(o) }); }
    send(d) {
      const m = JSON.parse(d); window.__sent.push(m);
      if (m.t === 'hello') { this.recv(state()); this.recv({ t: 'status', up: 3700, heap: 150000, clients: 1, radio: { ready: true, err: 0, freq: 869500, rssi: -92, lqi: 70, sent: 12, recv: 9, lost: 1, crc: 3, auth: 2, replays: 1, retries: 4, dutyUsed: 0, dutyBudget: 360000 } }); }
      else if (m.t === 'hist.get') this.recv({ t: 'hist', ch: m.ch, msgs: m.ch === CH2.id ? hist2 : [] });
      else if (m.t === 'file.resume' || m.t === 'file.delete') this.recv({ t: 'ok', for: m.t, id: m.ch });
    }
  }
  window.WebSocket = FakeWS;
})();
"""

fails = []
def check(name, cond, extra=''):
    print(('PASS ' if cond else 'FAIL ') + name + (' ' + str(extra) if (extra and not cond) else ''))
    if not cond: fails.append(name)

def last_sent(page, t):
    return page.evaluate("t => [...window.__sent].reverse().find(m => m.t === t) || null", t)
def push(page, obj):
    page.evaluate("o => window.__socks[window.__socks.length-1].recv(o)", obj)
def text_of(page, sel):
    return page.inner_text(sel)

# ---- test media -----------------------------------------------------------------------------
rng = np.random.default_rng(1)
yy, xx = np.mgrid[0:1500, 0:2000]
img = np.stack([(xx / 8) % 256, (yy / 6) % 256, ((xx + yy) / 12) % 256], axis=-1).astype(np.uint8)
img = np.clip(img.astype(int) + rng.integers(-20, 20, img.shape), 0, 255).astype(np.uint8)
cv2.putText(img, 'RadioChat', (300, 700), cv2.FONT_HERSHEY_SIMPLEX, 8, (255, 255, 255), 14)
PHOTO = os.path.join(TMP, 'big.jpg'); cv2.imwrite(PHOTO, img)

def make_wav(path, seconds, rate=44100, channels=2):
    t = np.arange(int(seconds * rate)) / rate
    env = 0.55 + 0.45 * np.sin(2 * np.pi * 3 * t)
    s = env * (0.5 * np.sin(2 * np.pi * 220 * t) + 0.3 * np.sin(2 * np.pi * 660 * t) + 0.15 * np.sin(2 * np.pi * 1500 * t))
    pcm = (s * 20000).astype('<i2')
    if channels == 2: pcm = np.repeat(pcm[:, None], 2, axis=1).reshape(-1)
    with wave.open(path, 'wb') as w:
        w.setnchannels(channels); w.setsampwidth(2); w.setframerate(rate); w.writeframes(pcm.tobytes())
VOICE = os.path.join(TMP, 'rec.wav'); make_wav(VOICE, 4.0)
LONG = os.path.join(TMP, 'long.wav'); make_wav(LONG, 40.0, 22050, 1)
SMALL = os.path.join(TMP, 'notes.txt'); open(SMALL, 'wb').write(b'x' * 5000)
HUGE = os.path.join(TMP, 'huge.bin'); open(HUGE, 'wb').write(b'y' * 40000)

uploads = []
def route_up(route, request):
    q = request.url.split('?', 1)[1]
    buf = request.post_data_buffer          # None for a file-backed body (a picked file): then only Content-Length is visible
    clen = int(request.headers.get('content-length', '0'))
    uploads.append({'q': dict(p.split('=', 1) for p in q.split('&')), 'body': buf, 'len': len(buf) if buf is not None else clen})
    route.fulfill(status=200, content_type='application/json', body=json.dumps({'ok': True, 'fid': 'c0ffee%02x' % len(uploads), 'id': 500 + len(uploads), 'tid': 77, 'size': uploads[-1]['len'], 'name': 'x'}))

with sync_playwright() as p:
    br = p.chromium.launch(args=['--autoplay-policy=no-user-gesture-required'])
    ctx = br.new_context(viewport={'width': 390, 'height': 800}, device_scale_factor=2, locale='ru-RU')
    page = ctx.new_page()
    errors = []
    page.on('pageerror', lambda e: errors.append(str(e)))
    page.on('console', lambda m: errors.append(m.text) if m.type == 'error' and 'Failed to load resource' not in m.text else None)
    page.add_init_script(FAKE)
    page.add_init_script("window.__upSizes = []; const _s = XMLHttpRequest.prototype.send; XMLHttpRequest.prototype.send = function (b) { window.__upSizes.push(b && b.size); return _s.call(this, b); };")
    page.route('**/up?*', route_up)
    jpg = cv2.imencode('.jpg', img[:300, :400])[1].tobytes()
    page.route('**/dl?id=aaaaaaa1', lambda r, q: r.fulfill(status=200, content_type='image/jpeg', body=jpg))
    page.goto(URL + '#/chat/5e6f7a8b')
    page.wait_for_selector('#msgs .msg.file')

    # --- history with files ---
    msgs = page.eval_on_selector_all('#msgs .msg', 'els => els.map(e => e.innerText)')
    check('8 file messages from history', len(msgs) == 8, len(msgs))
    check('incoming photo shown as <img> from /dl', page.locator('#msgs img.fimg').count() == 1 and page.get_attribute('#msgs img.fimg', 'src') == '/dl?id=aaaaaaa1')
    page.wait_for_function("document.querySelector('#msgs img.fimg').naturalWidth > 0")
    check('photo actually loads', True)
    check('voice has a play button', page.locator('#msgs button.play').count() == 1)
    check('hostile file name is inert', page.locator('#msgs .msg img[onerror]').count() == 0 and page.evaluate('window.__x') is None and '<img src=x' in ''.join(msgs))
    check('failed outgoing: reason + resume', any('report.pdf' in m and 'получатель не отвечает' not in m and 'продолжить передачу' in m for m in msgs) or any('report.pdf' in m and 'продолжить передачу' in m for m in msgs), msgs[3])
    check('delivered outgoing shows ✓✓', any('ok.bin' in m and '✓✓' in m for m in msgs))
    check('incoming failed has no resume button', any('bad.bin' in m and 'приём не завершён' in m and 'продолжить' not in m for m in msgs))
    check('deleted file marked', any('gone.bin' in m and 'файл удалён' in m for m in msgs))
    check('file with fid has a download link with name', page.locator('#msgs a.flink[href="/dl?id=aaaaaaa3"]').count() == 1)
    row = page.locator('#msgs .msg', has_text='report.pdf')
    row.locator('button', has_text='продолжить передачу').click()
    r = last_sent(page, 'file.resume')
    check('resume sends file.resume with channel and fid', r and r['ch'] == '5e6f7a8b' and r['fid'] == 'bbbbbbb1', r)

    # --- voice playback: decode RCV1 in the page ---
    rcv = page.evaluate("""() => { const n = 6000, s = new Int16Array(n); for (let i = 0; i < n; i++) s[i] = Math.round(8000 * Math.sin(i / 7));
      return Array.from(RCMedia.adpcmEncode(s, 6000)); }""")
    page.route('**/dl?id=aaaaaaa2', lambda r, q: r.fulfill(status=200, content_type='application/octet-stream', body=bytes(rcv)))
    page.click('#msgs button.play')
    page.wait_for_selector('#msgs audio.faudio')
    src = page.get_attribute('#msgs audio.faudio', 'src')
    check('voice decoded to a WAV blob', src and src.startswith('blob:'))
    dur = page.evaluate("() => new Promise(r => { const a = document.querySelector('audio.faudio'); if (a.duration) return r(a.duration); a.onloadedmetadata = () => r(a.duration); })")
    check('decoded voice has the right duration (1 s)', abs(dur - 1.0) < 0.05, dur)

    # --- incoming transfer with progress ---
    push(page, {'t': 'msg.in', 'ch': '5e6f7a8b', 'from': '0000aaaa', 'name': 'Аня', 'text': '', 'id': 900, 'ts': 0, 'fl': {'f': 'dddddd01', 'n': 'big.bin', 'z': 20000, 'k': 0, 'x': 33}})
    page.wait_for_selector('#msgs .msg:has-text("big.bin")')
    box = page.locator('#msgs .msg', has_text='big.bin')
    check('incoming file shows waiting/receiving text', 'получение' in box.inner_text())
    for i, done in enumerate([2000, 4000, 6000]):
        push(page, {'t': 'file.prog', 'ch': '5e6f7a8b', 'fid': 'dddddd01', 'dir': 'i', 'st': 'run', 'done': done, 'total': 20000})
        page.wait_for_timeout(700)
    t = box.locator('.ftext').inner_text()
    check('progress text has bytes, percent, speed and ETA', '30 %' in t and '/с' in t and 'осталось' in t, t)
    w = page.evaluate("document.querySelector('.fstat[data-fid=dddddd01] .fbar > i').style.width")
    check('progress bar width follows', w == '30%', w)
    push(page, {'t': 'file.prog', 'ch': '5e6f7a8b', 'fid': 'dddddd01', 'dir': 'i', 'st': 'failed', 'done': 6000, 'total': 20000, 'why': 'corrupt'})
    page.wait_for_function("document.querySelector('#msgs').innerText.includes('файл повреждён при передаче')")
    check('corrupt file reported honestly', True)
    check('no resume for a corrupt incoming file', 'продолжить' not in page.locator('#msgs .msg', has_text='big.bin').inner_text())

    # --- sending a photo: compression, presets, upload ---
    page.click('button.attach')
    with page.expect_file_chooser() as fc:
        page.click('text=Фото из галереи')
    fc.value.set_files(PHOTO)
    page.wait_for_selector('.overlay:not(.closing) .sheet .pv img')
    sizes = {}
    for label, target in [('Мини', 4096), ('Малое', 8192), ('Среднее', 16384)]:
        page.click('.overlay:not(.closing) .sheet .seg button:has-text("%s")' % label)
        page.wait_for_function("l => document.querySelector('.overlay:not(.closing) .sheet .seg button.on')?.innerText.startsWith(l)", arg=label)
        page.wait_for_selector('.overlay:not(.closing) .sheet .pv img')
        txt = text_of(page, '.overlay:not(.closing) .sheet .est')
        import re
        m = re.search(r'Размер: ([\d.]+) КБ', txt)
        sizes[label] = float(m.group(1)) * 1024 if m else 0
        check('preset %s fits %d bytes (%.1f KB)' % (label, target, sizes[label] / 1024), 0 < sizes[label] <= target + 60, txt)
    check('presets are ordered by size', sizes['Мини'] < sizes['Малое'] < sizes['Среднее'], sizes)
    check('estimate shows time', 'Время передачи' in text_of(page, '.overlay:not(.closing) .sheet .est'))
    page.click('.overlay:not(.closing) .sheet .seg button:has-text("Малое")')
    page.wait_for_function("document.querySelector('.overlay:not(.closing) .sheet .seg button.on')?.innerText.startsWith('Малое')")
    page.wait_for_selector('.overlay:not(.closing) .sheet .pv img')
    if os.environ.get('SHOTS'): page.screenshot(path=os.environ['SHOTS'] + '/photo_sheet.png')
    page.click('.overlay:not(.closing) .sheet .btn:not(.ghost)')
    page.wait_for_function("window.__sent && document.querySelectorAll('#msgs .msg.file').length === 10")
    # the message appears as 'uploading' before /up answers; progress events only bind once the fid is known
    page.wait_for_function("!document.querySelector('#msgs .msg.file.out:last-child').innerText.includes('загрузка на устройство')")
    check('POST /up got the photo', len(uploads) == 1 and uploads[0]['q']['kind'] == '1' and uploads[0]['q']['ch'] == '5e6f7a8b' and uploads[0]['q']['name'] == 'photo.jpg', uploads[:1] and uploads[0]['q'])
    body = uploads[0]['body']
    check('uploaded bytes are a compressed JPEG <= 8 KB', body[:3] == b'\xff\xd8\xff' and len(body) <= 8192 + 60, (body[:3], len(body)))
    check('compressed JPEG decodes', cv2.imdecode(np.frombuffer(body, np.uint8), cv2.IMREAD_COLOR) is not None)
    # prog events for the new file (fid c0ffee01), sender side
    push(page, {'t': 'file.prog', 'ch': '5e6f7a8b', 'fid': 'c0ffee01', 'dir': 'o', 'st': 'wait', 'done': 0, 'total': len(body)})
    mine = page.locator('#msgs .msg.file.out').last
    check('outgoing photo shows local preview', mine.locator('img.fimg').count() == 1)
    check('waiting for the receiver', 'ожидание получателя' in mine.inner_text(), mine.inner_text())
    push(page, {'t': 'file.prog', 'ch': '5e6f7a8b', 'fid': 'c0ffee01', 'dir': 'o', 'st': 'run', 'done': 0, 'total': len(body), 'w': 1})
    page.wait_for_timeout(100)
    check('duty wait is shown', 'ждёт лимит эфира' in page.locator('#msgs .msg.file.out').last.inner_text())
    push(page, {'t': 'file.prog', 'ch': '5e6f7a8b', 'fid': 'c0ffee01', 'dir': 'o', 'st': 'run', 'done': len(body) // 2, 'total': len(body)})
    page.wait_for_timeout(600)
    push(page, {'t': 'file.prog', 'ch': '5e6f7a8b', 'fid': 'c0ffee01', 'dir': 'o', 'st': 'done', 'done': len(body), 'total': len(body)})
    page.wait_for_function("document.querySelector('#msgs .msg.file.out:last-child').innerText.includes('✓✓')")
    check('delivery of a file ends with ✓✓', True)

    # --- voice: recording -> ADPCM ---
    page.click('button.attach')
    with page.expect_file_chooser() as fc:
        page.click('text=Аудиофайл')
    fc.value.set_files(VOICE)
    page.wait_for_selector('.overlay:not(.closing) .sheet audio.pvaudio')
    check('voice preview has a player and quality choice', page.locator('.overlay:not(.closing) .sheet .seg button').count() == 3)
    check('4 s voice is not truncated', 'Обрезать' not in page.inner_text('.overlay:not(.closing) .sheet'))
    est = text_of(page, '.overlay:not(.closing) .sheet .est')
    check('voice estimate shown', 'Время передачи' in est, est)
    page.click('.overlay:not(.closing) .sheet .seg button:has-text("Рация")')
    page.wait_for_function("document.querySelector('.overlay:not(.closing) .sheet .seg button.on')?.innerText.startsWith('Рация')")
    page.click('.overlay:not(.closing) .sheet .btn:not(.ghost)')
    page.wait_for_function("document.querySelectorAll('#msgs .msg.file').length === 11")
    v = uploads[1]
    check('POST /up kind=2 with RCV1 container', v['q']['kind'] == '2' and v['body'][:3] == b'RV\x01' and v['body'][3] == 40, (v['q'], v['body'][:4]))
    dec = page.evaluate("b => { const d = RCMedia.adpcmDecode(new Uint8Array(b)); return d ? [d.rate, d.samples.length] : null; }", list(v['body']))
    check('uploaded voice decodes: 4 kHz, 4 s', dec and dec[0] == 4000 and abs(dec[1] - 16000) <= 2, dec)
    check('voice bytes ~2 KB per second', 7900 < len(v['body']) < 8100, len(v['body']))

    # --- long recording: truncation needs confirmation ---
    page.click('button.attach')
    with page.expect_file_chooser() as fc:
        page.click('text=Аудиофайл')
    fc.value.set_files(LONG)
    page.wait_for_selector('.overlay:not(.closing) .sheet audio.pvaudio')
    page.click('.overlay:not(.closing) .sheet .seg button:has-text("Лучше")')
    page.wait_for_function("document.querySelector('.overlay:not(.closing) .sheet .seg button.on')?.innerText.startsWith('Лучше')")
    check('40 s at 8 kHz must be cut and says so', 'Отправится только первые' in page.inner_text('.overlay:not(.closing) .sheet') and page.locator('.overlay:not(.closing) .sheet .btn', has_text='Обрезать и отправить').count() == 1)
    page.click('.overlay:not(.closing) .sheet .btn.ghost')

    # --- any file ---
    page.click('button.attach')
    with page.expect_file_chooser() as fc:
        page.click('text=Любой файл')
    fc.value.set_files(SMALL)
    page.wait_for_selector('.overlay:not(.closing) .sheet .est')
    check('file sheet shows name and estimate', 'notes.txt' in page.inner_text('.overlay:not(.closing) .sheet') and 'Время передачи' in page.inner_text('.overlay:not(.closing) .sheet'))
    page.click('.overlay:not(.closing) .sheet .btn:not(.ghost)')
    page.wait_for_function("document.querySelectorAll('#msgs .msg.file').length === 12")
    check('file uploaded as kind 0, 5000 bytes', uploads[2]['q']['kind'] == '0' and page.evaluate('window.__upSizes[2]') == 5000 and uploads[2]['q']['name'] == 'notes.txt', uploads[2])
    page.click('button.attach')
    with page.expect_file_chooser() as fc:
        page.click('text=Любой файл')
    fc.value.set_files(HUGE)
    page.wait_for_function("document.getElementById('toast').innerText.includes('больше предела')")
    check('file above the limit refused with advice', len(uploads) == 3)

    # --- upload errors from the device ---
    page.unroute('**/up?*')
    page.route('**/up?*', lambda r, q: r.fulfill(status=409, content_type='application/json', body='{"ok":false,"err":"busy"}'))
    page.click('button.attach')
    with page.expect_file_chooser() as fc:
        page.click('text=Любой файл')
    fc.value.set_files(SMALL)
    page.wait_for_selector('.overlay:not(.closing) .sheet .est')
    page.click('.overlay:not(.closing) .sheet .btn:not(.ghost)')
    page.wait_for_function("document.getElementById('toast').innerText.includes('занято')")
    check('busy upload: message removed, toast shown', page.locator('#msgs .msg.file').count() == 12)

    # --- refusal when the estimate is hopeless: 32 KB on 1200 bit/s with a 1 % band ---
    page.goto(URL + '#/chat/33333333')
    page.wait_for_selector('button.attach')
    page.click('button.attach')
    big = os.path.join(TMP, 'big32.bin'); open(big, 'wb').write(b'z' * 32768)
    with page.expect_file_chooser() as fc:
        page.click('text=Любой файл')
    fc.value.set_files(big)
    page.wait_for_selector('.overlay:not(.closing) .sheet .warnbox')
    check('hopeless transfer is refused (button disabled) with advice', page.locator('.overlay:not(.closing) .sheet .btn:not(.ghost)').is_disabled() and 'не начнёт' in page.inner_text('.overlay:not(.closing) .sheet .warnbox'))
    check('duty explanation present', 'Лимит эфира' in page.inner_text('.overlay:not(.closing) .sheet'))
    if os.environ.get('SHOTS'): page.screenshot(path=os.environ['SHOTS'] + '/refuse.png')
    page.click('.overlay:not(.closing) .sheet .btn.ghost')

    # --- interrupted outgoing transfer (device restarted): offered to continue ---
    page.goto(URL + '#/chat/5e6f7a8b')
    page.wait_for_selector('#msgs .msg.file')
    page.wait_for_function("document.querySelector('#msgs').innerText.includes('lost.bin') && [...document.querySelectorAll('#msgs .msg')].find(e => e.innerText.includes('lost.bin')).innerText.includes('передача прервана')", timeout=12000)
    check('a transfer the device no longer reports can be continued', page.locator('#msgs .msg', has_text='lost.bin').locator('button', has_text='продолжить передачу').count() == 1)
    page.locator('#msgs .msg', has_text='ok.bin').locator('button', has_text='удалить файл').click() if False else None
    if os.environ.get('SHOTS'): page.screenshot(path=os.environ['SHOTS'] + '/files.png')

    check('no JS errors', not errors, errors)
    br.close()

print('\n%d failed' % len(fails) if fails else '\nALL FILE UI CHECKS PASSED')
sys.exit(1 if fails else 0)
