"""UI test: serves firmware/data, replaces WebSocket with a scripted fake device, drives the page in Chromium.
Run: python3 test/ui/ui_test.py   (needs playwright + opencv-python for the QR check)"""
import http.server, threading, json, sys, os, functools, tempfile, re
from playwright.sync_api import sync_playwright
import cv2, numpy as np

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'firmware', 'data')
handler = functools.partial(http.server.SimpleHTTPRequestHandler, directory=ROOT)
handler.log_message = lambda *a, **k: None
srv = http.server.ThreadingHTTPServer(('127.0.0.1', 0), handler)
threading.Thread(target=srv.serve_forever, daemon=True).start()
URL = 'http://127.0.0.1:%d/index.html' % srv.server_address[1]

FAKE = r"""
(() => {
  const CH = { id: '1a2b3c4d', name: 'Семья', freq: 869500, rate: 4800, power: 10, lock: true, salt: '00112233445566778899aabbccddeeff', kcv: 'a1b2c3d4' };
  const CH2 = { id: '5e6f7a8b', name: 'Открытый', freq: 868100, rate: 4800, power: 10, lock: false, kcv: 'deadbeef' };
  const cfg = window.__cfg = { setupDone: true, radioReady: true, radioErr: 0, hist: [
    { i: 11, d: 'i', n: 'Аня', t: 'привет <b>всем</b>', ts: 1760000000000, s: 0 },
    { i: 12, d: 'o', n: 'RC-1', t: 'старое', ts: 1760000060000, s: 2, c: 'c-old' },
    { i: 13, d: 'o', n: 'RC-1', t: 'зависло', ts: 1760000070000, s: 0, c: 'c-lost' } ] };
  window.__sent = [];
  window.__socks = [];
  const regions = [{ id: 'eu868', name: 'Европа 868 МГц', bands: [{ min: 868000, max: 868600, duty: 10, dbm: 14 }, { min: 869400, max: 869650, duty: 100, dbm: 10 }] }];
  const state = () => ({ t: 'state', fw: '0.2.0', board: 'tembed_cc1101', boardName: 'T-Embed', stage: 2, id: 'abcd1234', ssid: 'RadioChat-ABCD', name: 'RC-1',
    region: 'eu868', setupDone: cfg.setupDone, radioReady: cfg.radioReady, radioErr: cfg.radioErr, sel: CH.id, maxText: 200, regions, margin: 75,
    rates: [1200, 4800, 9600, 38400], powers: [-15, -10, 0, 5, 7, 10], channels: [CH, CH2] });
  class FakeWS {
    constructor(url) { this.url = url; window.__socks.push(this); setTimeout(() => { this.readyState = 1; this.onopen && this.onopen(); }, 5); }
    get OPEN() { return 1; }
    close() { this.readyState = 3; }
    recv(o) { this.onmessage && this.onmessage({ data: JSON.stringify(o) }); }
    send(d) {
      const m = JSON.parse(d); window.__sent.push(m);
      if (m.t === 'hello') { this.recv(state()); this.recv({ t: 'status', up: 3700, heap: 150000, clients: 1, radio: { ready: cfg.radioReady, err: cfg.radioErr, freq: 869500, rssi: -92, lqi: 70, sent: 12, recv: 9, lost: 1, crc: 3, auth: 2, replays: 1, retries: 4, dutyUsed: 7200, dutyBudget: 360000 } }); }
      else if (m.t === 'hist.get') this.recv({ t: 'hist', ch: m.ch, msgs: m.ch === CH.id ? cfg.hist : [] });
      else if (m.t === 'msg.send') this.recv({ t: 'msg.status', cid: m.cid, st: 'queued', via: 'radio' });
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

with sync_playwright() as p:
    br = p.chromium.launch()
    ctx = br.new_context(viewport={'width': 390, 'height': 800}, device_scale_factor=2, locale='ru-RU')
    page = ctx.new_page()
    errors = []
    page.on('pageerror', lambda e: errors.append(str(e)))
    page.on('console', lambda m: errors.append(m.text) if m.type == 'error' else None)
    page.add_init_script(FAKE)
    page.goto(URL + '#/chat/1a2b3c4d')
    page.wait_for_selector('#msgs .msg')

    # --- history from the device ---
    hello = last_sent(page, 'hello')
    check('hello carries the phone clock', hello and isinstance(hello.get('now'), (int, float)) and hello['now'] > 1.7e12)
    check('hist.get requested', last_sent(page, 'hist.get') is not None)
    texts = page.eval_on_selector_all('#msgs .msg', 'els => els.map(e => e.innerText)')
    check('history shows 3 messages', len(texts) == 3, texts)
    check('XSS: markup shown as text', page.locator('#msgs b').count() == 0 and any('<b>всем</b>' in t for t in texts))
    check('delivered shows ✓✓', any('старое' in t and '✓✓' in t for t in texts), texts)
    check('queued-but-lost shows failure reason', any('зависло' in t and 'потеряно при перезапуске' in t for t in texts), texts)

    # --- sending, status transitions ---
    page.fill('textarea', 'Проверка связи')
    page.click('#sendbtn')
    msg = last_sent(page, 'msg.send')
    check('msg.send sent', msg and msg['ch'] == '1a2b3c4d' and msg['text'] == 'Проверка связи' and msg['cid'])
    page.wait_for_function("document.querySelectorAll('#msgs .msg.out').length === 3")
    check('status queued shown (clock)', '🕓' in page.inner_text('#msgs .msg.out:last-child'))
    push(page, {'t': 'msg.status', 'cid': msg['cid'], 'st': 'sent', 'via': 'radio'})
    check('status sent -> ✓', page.inner_text('#msgs .msg.out:last-child').strip().endswith('✓'))
    push(page, {'t': 'msg.status', 'cid': msg['cid'], 'st': 'delivered', 'via': 'radio'})
    check('status delivered -> ✓✓', '✓✓' in page.inner_text('#msgs .msg.out:last-child'))
    page.fill('textarea', 'вторая')
    page.click('#sendbtn')
    msg2 = last_sent(page, 'msg.send')
    push(page, {'t': 'msg.status', 'cid': msg2['cid'], 'st': 'failed', 'via': 'radio', 'reason': 'retries'})
    check('failure reason retries', 'нет подтверждения · повторить' in page.inner_text('#msgs .msg.out:last-child'))
    page.click('#msgs .msg.out:last-child .meta button')
    msg3 = last_sent(page, 'msg.send')
    check('retry sends a NEW message id', msg3['cid'] != msg2['cid'] and msg3['text'] == 'вторая')
    push(page, {'t': 'msg.status', 'cid': msg3['cid'], 'st': 'failed', 'via': 'radio', 'reason': 'no_radio'})
    check('no_radio reason', 'радио не работает' in page.inner_text('#msgs .msg.out:last-child'))

    # --- incoming, with hostile name ---
    push(page, {'t': 'msg.in', 'ch': '1a2b3c4d', 'from': '00000001', 'name': '<img src=x onerror=alert(1)>', 'text': '<script>window.__x=1</script>', 'id': 99, 'ts': 0})
    page.wait_for_function("document.querySelectorAll('#msgs .msg.in').length === 2")
    check('incoming hostile content is inert', page.locator('#msgs img').count() == 0 and page.evaluate('window.__x') is None)
    push(page, {'t': 'msg.in', 'ch': '1a2b3c4d', 'from': '00000001', 'name': 'x', 'text': 'dup', 'id': 99, 'ts': 0})
    check('duplicate history id ignored', page.locator('#msgs .msg.in').count() == 2)
    push(page, {'t': 'msg.in', 'ch': '1a2b3c4d', 'from': 'abcd1234', 'name': 'RC-1', 'text': 'с другого телефона', 'id': 100, 'ts': 0, 'own': True, 'cid': 'zz9'})
    check('own message from another phone shown as outgoing', page.locator('#msgs .msg.out', has_text='с другого телефона').count() == 1)
    push(page, {'t': 'msg.status', 'cid': 'zz9', 'st': 'delivered', 'via': 'radio'})
    check('...and its status follows', '✓✓' in page.locator('#msgs .msg.out', has_text='с другого телефона').inner_text())

    # --- share sheet + QR ---
    page.click('button[aria-label="Меню чата"]')
    page.click('text=Поделиться каналом (QR')
    page.wait_for_selector('.overlay:not(.closing) .sheet .qr svg')
    shot = os.path.join(tempfile.mkdtemp(), 'qr.png')
    page.locator('.overlay:not(.closing) .sheet .qr svg').screenshot(path=shot)
    img = cv2.imread(shot)
    val = ''
    for det in (cv2.QRCodeDetector(), cv2.QRCodeDetectorAruco()):
        val, _, _ = det.detectAndDecode(img)
        if val: break
    code_in_field = page.input_value('.overlay:not(.closing) .sheet input[readonly]')
    check('QR decodes to the join link', val == 'http://192.168.4.1/#/join/' + code_in_field, val[:60])
    check('code is rc2 and holds salt/kcv but no password', code_in_field.startswith('rc2.'))
    import base64
    dec = json.loads(base64.urlsafe_b64decode(code_in_field[4:] + '=' * (-len(code_in_field[4:]) % 4)).decode())
    check('share payload fields', dec == {'v': 2, 'i': '1a2b3c4d', 'n': 'Семья', 'f': 869500, 'r': 4800, 'p': 10, 'l': 1, 's': '00112233445566778899aabbccddeeff', 'k': 'a1b2c3d4'}, dec)
    check('share text warns that password is not inside', 'Пароля там нет' in page.inner_text('.overlay:not(.closing) .sheet'))
    if os.environ.get('SHOTS'): page.screenshot(path=os.environ['SHOTS'] + '/share.png')
    page.mouse.click(10, 10)

    # --- join via link from the QR ---
    link_code = code_in_field
    other = ctx.new_page()
    other.add_init_script(FAKE.replace("id: '5e6f7a8b'", "id: '99999999'").replace("id: '1a2b3c4d'", "id: '88888888'"))
    other.goto(URL + '#/join/' + link_code)
    other.wait_for_selector('input[type=password]')
    check('join page asks for the password of a locked channel', other.locator('input[type=password]').count() == 1)
    check('join page shows channel summary', 'Семья' in other.inner_text('.chosen') and 'с паролем' in other.inner_text('.chosen'))
    other.click('text=Войти в канал')
    check('short password rejected locally', last_sent(other, 'ch.join') is None)
    other.fill('input[type=password]', 'correct horse')
    other.click('text=Войти в канал')
    j = last_sent(other, 'ch.join')
    check('ch.join has salt, kcv, pass', j and j['salt'] == dec['s'] and j['kcv'] == dec['k'] and j['pass'] == 'correct horse' and j['id'] == '1a2b3c4d', j)
    check('join shows the busy state', 'Вычисляю ключ' in other.inner_text('.btn.block'))
    push(other, {'t': 'err', 'code': 'bad_password', 'for': 'ch.join'})
    other.wait_for_function("!document.body.innerText.includes('Вычисляю ключ')")
    check('wrong password -> toast and button free again', 'Неверный пароль' in other.inner_text('#toast'))
    # legacy rc1 code
    legacy = 'rc1.' + base64.urlsafe_b64encode(json.dumps({'v': 1, 'i': '12345678', 'n': 'Old', 'f': 868100, 'r': 4800, 'p': 10}).encode()).decode().rstrip('=')
    other.fill('textarea', legacy)
    check('rc1 code accepted as open channel', 'без пароля' in other.inner_text('.chosen') and other.locator('input[type=password]').count() == 0)
    other.close()

    # --- create with password ---
    page.goto(URL + '#/new')
    page.wait_for_selector('text=Создать канал')
    check('default frequency has the highest duty', page.eval_on_selector('select', 'e => e.value') == '869500')
    page.fill('input[placeholder*="Например"]', 'Тест')
    pw = page.locator('input[type=password]')
    pw.nth(0).fill('abc'); pw.nth(1).fill('abc')
    page.click('text=Создать канал')
    check('short password rejected', last_sent(page, 'ch.create') is None and 'не короче 8' in page.inner_text('#toast'))
    pw.nth(0).fill('longpassword'); pw.nth(1).fill('longpassworX')
    page.click('text=Создать канал')
    check('mismatch rejected', last_sent(page, 'ch.create') is None and 'не совпадают' in page.inner_text('#toast'))
    pw.nth(0).fill('longpassword'); pw.nth(1).fill('longpassword')
    page.click('text=Создать канал')
    c = last_sent(page, 'ch.create')
    check('ch.create carries the password', c and c['pass'] == 'longpassword' and c['name'] == 'Тест' and c['freq'] == 869500, c)
    push(page, {'t': 'ok', 'for': 'ch.create', 'id': '1a2b3c4d'})
    page.wait_for_function("location.hash === '#/chat/1a2b3c4d'")
    check('ok opens the new chat', True)
    if os.environ.get('SHOTS'): page.screenshot(path=os.environ['SHOTS'] + '/chat.png')
    # open channel needs a confirmation
    page.goto(URL + '#/new')
    page.wait_for_selector('text=Создать канал')
    page.fill('input[placeholder*="Например"]', 'Open')
    dialogs = []
    page.on('dialog', lambda d: (dialogs.append(d.message), d.dismiss()))
    page.click('text=Создать канал')
    check('open channel asks for confirmation', dialogs and 'не шифрует' in dialogs[0])
    check('declined -> not sent', (last_sent(page, 'ch.create') or {}).get('name') != 'Open')

    # --- radio page ---
    page.goto(URL + '#/radio')
    page.wait_for_selector('#radio-panel .card')
    txt = page.inner_text('#radio-panel')
    for needle in ['работает', 'AES-256-GCM', '869.500 МГц', '-92 дБм', '7.2 из 360 с', 'Не прошли CRC', 'Не прошли проверку подлинности', 'Как читать галочки']:
        check('radio page has "%s"' % needle, needle in txt)
    if os.environ.get('SHOTS'): page.screenshot(path=os.environ['SHOTS'] + '/radio.png', full_page=True)
    check('meter drawn', page.locator('.meter i').count() == 1)

    # --- radio failure banner ---
    page.evaluate("window.__cfg.radioReady = false; window.__cfg.radioErr = -2")
    page.goto(URL + '#/chats')
    page.wait_for_selector('.banner')
    check('radio error banner', 'CC1101 не запустился' in page.inner_text('.banner') and 'не отвечает' in page.inner_text('.banner'))

    # --- wizard with channel password ---
    w = ctx.new_page()
    w.add_init_script(FAKE.replace('setupDone: true', 'setupDone: false'))
    w.goto(URL)
    w.wait_for_selector('text=1. Как вас зовут?')
    for _ in range(3): w.click('text=Далее')
    w.wait_for_selector('text=4. Первый канал')
    pwf = w.locator('input[type=password]')
    pwf.nth(0).fill('wizardpass1'); pwf.nth(1).fill('wizardpass1')
    w.click('text=Готово')
    sf = last_sent(w, 'setup.finish')
    check('setup.finish carries channel password', sf and sf['channel'].get('pass') == 'wizardpass1' and sf['channel']['freq'] == 869500, sf)
    check('wizard shows busy', 'Вычисляю ключ' in w.inner_text('.btns'))

    check('no JS errors', not errors, errors)
    br.close()

print('\n%d failed' % len(fails) if fails else '\nALL UI CHECKS PASSED')
sys.exit(1 if fails else 0)
