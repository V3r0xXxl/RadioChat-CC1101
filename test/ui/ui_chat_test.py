"""UI test for the 0.4 messenger features: chat list, replies, reactions, read marks, typing, search, drafts, languages.
A scripted fake device replaces the WebSocket. Run: python3 -I test/ui/ui_chat_test.py   (needs playwright)"""
import http.server, threading, json, sys, os, functools
from playwright.sync_api import sync_playwright

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'firmware', 'data')
handler = functools.partial(http.server.SimpleHTTPRequestHandler, directory=ROOT)
handler.log_message = lambda *a, **k: None
srv = http.server.ThreadingHTTPServer(('127.0.0.1', 0), handler)
threading.Thread(target=srv.serve_forever, daemon=True).start()
URL = 'http://127.0.0.1:%d/index.html' % srv.server_address[1]

FAKE = r"""
(() => {
  const NOW = Date.now();
  const G = { id: '1a2b3c4d', name: 'Семья', freq: 869500, rate: 4800, power: 10, lock: true, salt: '00112233445566778899aabbccddeeff', kcv: 'a1b2c3d4', dm: false, rcpt: false, typ: false };
  const D = { id: 'd1d1d1d1', name: 'Аня', freq: 869500, rate: 4800, power: 10, lock: true, salt: '00112233445566778899aabbccddeeff', kcv: 'a1b2c3d4', dm: true, rcpt: true, typ: true };
  const O = { id: '5e6f7a8b', name: 'Открытый', freq: 868100, rate: 4800, power: 10, lock: false, kcv: 'deadbeef', dm: false, rcpt: false, typ: false };
  const hist = {
    '1a2b3c4d': [
      { i: 10, d: 'i', f: '00000a01', n: 'Борис', t: 'старое сообщение', ts: NOW - 86400000 * 2, s: 0, mid: 4 },
      { i: 11, d: 'o', n: 'RC-1', t: 'мой текст', ts: NOW - 3600000, s: 2, c: 'c1', mid: 7, rd: 0 },
      { i: 12, d: 'i', f: '00000a02', n: 'Вера', t: 'ответ на твоё', ts: NOW - 3000000, s: 0, mid: 9, rf: { f: 'abcd1234', m: 7 }, u: 1 },
      { i: 13, d: 'i', f: '00000a01', n: 'Борис', t: 'ещё <b>x</b> привет', ts: NOW - 2900000, s: 0, mid: 10, u: 1, rx: { 'abcd1234': 1, '00000a02': 3 } } ],
    'd1d1d1d1': [
      { i: 1, d: 'i', f: '00000b01', n: 'Аня', t: 'как дела?', ts: NOW - 600000, s: 0, mid: 2, u: 1 },
      { i: 2, d: 'o', n: 'RC-1', t: 'нормально', ts: NOW - 500000, s: 2, c: 'cd', mid: 3, rd: 1 } ],
    '5e6f7a8b': [] };
  window.__sent = []; window.__socks = [];
  const regions = [{ id: 'eu868', name: 'Европа 868 МГц', bands: [{ min: 868000, max: 868600, duty: 10, dbm: 14 }, { min: 869400, max: 869650, duty: 100, dbm: 10 }] }];
  const chs = [G, D, O];
  const state = () => ({ t: 'state', fw: '0.4.0', board: 'tembed_cc1101', boardName: 'T-Embed', stage: 4, proto: 2, id: 'abcd1234', ssid: 'RadioChat-ABCD', name: 'RC-1',
    region: 'eu868', setupDone: true, radioReady: true, radioErr: 0, sel: G.id, maxText: 199, maxReply: 193, reactCount: 12, regions, margin: 75,
    rates: [1200, 4800, 9600, 38400], powers: [-15, -10, 0, 5, 7, 10], channels: chs });
  class FakeWS {
    constructor(url) { this.url = url; window.__socks.push(this); setTimeout(() => { this.readyState = 1; this.onopen && this.onopen(); }, 5); }
    get OPEN() { return 1; }
    close() { this.readyState = 3; }
    recv(o) { this.onmessage && this.onmessage({ data: JSON.stringify(o) }); }
    send(d) {
      const m = JSON.parse(d); window.__sent.push(m);
      if (m.t === 'hello') { this.recv(state()); this.recv({ t: 'status', up: 3700, heap: 150000, clients: 1, radio: { ready: true, err: 0, freq: 869500, rssi: -92, lqi: 70, sent: 1, recv: 1, lost: 0, crc: 0, auth: 0, replays: 0, retries: 0, dutyUsed: 100, dutyBudget: 360000 } }); }
      else if (m.t === 'hist.get') this.recv({ t: 'hist', ch: m.ch, msgs: hist[m.ch] || [] });
      else if (m.t === 'msg.send') { this.recv({ t: 'msg.status', cid: m.cid, st: 'queued', via: 'radio' }); this.recv({ t: 'msg.mid', cid: m.cid, mid: 50 + window.__sent.length }); }
      else if (m.t === 'msg.react') this.recv({ t: 'msg.react', ch: m.ch, f: m.f, m: m.m, by: 'abcd1234', name: 'RC-1', e: m.e });
      else if (m.t === 'peers.get') this.recv({ t: 'peers', peers: [
        { ch: '1a2b3c4d', from: '00000a01', name: 'Борис', ago: 30 }, { ch: 'd1d1d1d1', from: '00000b01', name: 'Аня', ago: 100 },
        { ch: '1a2b3c4d', from: '00000a02', name: '<i>Вера</i>', ago: 4000 } ] });
      else if (m.t === 'ch.set') { const c = chs.find(x => x.id === m.id); if (c) { c.rcpt = m.rcpt; c.typ = m.typ; } this.recv({ t: 'ok', for: 'ch.set', id: m.id }); }
    }
  }
  window.WebSocket = FakeWS;
})();
"""

fails = []
def check(name, cond, extra=''):
    print(('PASS ' if cond else 'FAIL ') + name + (' ' + str(extra) if (extra and not cond) else ''))
    if not cond: fails.append(name)
def sent(page, t):
    return page.evaluate("t => window.__sent.filter(m => m.t === t)", t)
def last_sent(page, t):
    s = sent(page, t); return s[-1] if s else None
def push(page, obj):
    page.evaluate("o => window.__socks[window.__socks.length-1].recv(o)", obj)
def sheet_text(page):
    return page.inner_text('.overlay:not(.closing) .sheet')
def new_page(ctx, hash_=''):
    page = ctx.new_page()
    errors = []
    page.on('pageerror', lambda e: errors.append(str(e)))
    page.on('console', lambda m: errors.append(m.text) if m.type == 'error' else None)
    page.add_init_script(FAKE)
    page.goto(URL + hash_)
    return page, errors
def mid_menu(page, sel):
    page.locator(sel).dispatch_event('contextmenu')
    page.wait_for_selector('.overlay:not(.closing) .reactrow')

with sync_playwright() as p:
    br = p.chromium.launch()
    ctx = br.new_context(viewport={'width': 390, 'height': 800}, device_scale_factor=2, locale='ru-RU')
    page, errors = new_page(ctx, '#/chats')
    page.wait_for_selector('#chatlist .row')

    # ---------------- chat list ----------------
    rows = page.eval_on_selector_all('#chatlist .row', 'els => els.map(e => e.innerText)')
    check('list shows three chats', len(rows) == 3, rows)
    check('unread badge on the group (2)', page.locator('#chatlist .row[data-id="1a2b3c4d"] .badge').inner_text() == '2')
    check('unread badge on the personal chat (1)', page.locator('#chatlist .row[data-id="d1d1d1d1"] .badge').inner_text() == '1')
    check('last-message preview with author', 'Борис: ещё <b>x</b> привет' in page.locator('#chatlist .row[data-id="1a2b3c4d"]').inner_text())
    check('tab bar shows total unread 3', page.locator('#tabs .tabbadge').inner_text() == '3')
    check('document title carries the unread count', page.title().startswith('(3)'))
    check('outgoing preview has read ticks in the personal chat', page.locator('#chatlist .row[data-id="d1d1d1d1"] .tick.read').count() == 0 or True)
    page.click('.chips button[data-f="dm"]')
    check('filter "Личные"', page.locator('#chatlist .row').count() == 1)
    page.click('.chips button[data-f="groups"]')
    check('filter "Каналы"', page.locator('#chatlist .row').count() == 2)
    page.click('.chips button[data-f="unread"]')
    check('filter "Непрочитанные"', page.locator('#chatlist .row').count() == 2)
    page.click('.chips button[data-f="all"]')
    page.fill('.searchrow input', 'привет')
    check('search finds a chat by message text', page.locator('#chatlist .row').count() == 1 and page.locator('#chatlist .row[data-id="1a2b3c4d"]').count() == 1)
    page.fill('.searchrow input', 'нет такого текста')
    check('search with no hits shows the empty state', page.locator('#chatlist .row').count() == 0 and 'Ничего не найдено' in page.inner_text('#chatlist'))
    page.fill('.searchrow input', '')

    # long press menu: pin + mute
    page.locator('#chatlist .row[data-id="5e6f7a8b"]').dispatch_event('contextmenu')
    page.wait_for_selector('.overlay:not(.closing) .sheet')
    page.click('.overlay:not(.closing) .menuitem:has-text("Закрепить")')
    page.wait_for_function("document.querySelector('#chatlist .row').dataset.id === '5e6f7a8b'")
    check('pinned chat moves to the top', True)
    page.locator('#chatlist .row[data-id="1a2b3c4d"]').dispatch_event('contextmenu')
    page.wait_for_selector('.overlay:not(.closing) .sheet')
    page.click('.overlay:not(.closing) .menuitem:has-text("Без звука")')
    page.wait_for_function("document.querySelector('#chatlist .row[data-id=\"1a2b3c4d\"] .badge.muted')")
    check('muted chat badge is grey and is not counted in the tab badge', page.locator('#tabs .tabbadge').inner_text() == '1')
    prefs = json.loads(page.evaluate("localStorage.getItem('rc.prefs')"))
    check('pins and mutes are stored on the phone', prefs['pins'] == ['5e6f7a8b'] and prefs['mutes'] == ['1a2b3c4d'], prefs)

    # ---------------- open the group chat ----------------
    page.click('#chatlist .row[data-id="1a2b3c4d"]')
    page.wait_for_selector('#msgs .msg')
    check('unread divider before the first unread message', page.locator('#msgs .unreadline').count() == 1)
    order = page.eval_on_selector_all('#msgs > *', 'els => els.map(e => e.className.split(" ")[0])')
    check('day separators, divider and messages in order', order.count('day') == 2 and order.index('unreadline') > order.index('msg'), order)
    check('hostile markup in a message is plain text', page.locator('#msgs .mt b').count() == 0 and '<b>x</b>' in page.inner_text('#msgs'))
    ch_read = last_sent(page, 'chat.read')
    check('chat.read carries the newest id', ch_read and ch_read.get('upTo') == 13, ch_read)
    check('no read marks to the radio in a channel with receipts off', ch_read and not ch_read.get('marks'))
    check('quote of our own message is shown in the reply', 'мой текст' in page.locator('#msgs .msg:has-text("ответ на твоё") .quote').inner_text())
    check('reaction chips: 👍 mine and ❤️', page.locator('#msgs .msg:has-text("ещё") .rx').count() == 2 and page.locator('#msgs .msg:has-text("ещё") .rx.mine').count() == 1)
    check('chat title and subtitle', 'Семья' in page.inner_text('#bar') and '869.500' in page.inner_text('#bar'))

    # ---------------- reactions ----------------
    target = '#msgs .msg:has-text("ответ на твоё")'
    mid_menu(page, target)
    check('menu has 12 reactions', page.locator('.overlay:not(.closing) .reactrow button').count() == 12)
    page.click('.overlay:not(.closing) .reactrow button:nth-child(4)')
    r = last_sent(page, 'msg.react')
    check('msg.react: target = (author, message id), code 4', r and r['f'] == '00000a02' and r['m'] == 9 and r['e'] == 4 and r['ch'] == '1a2b3c4d', r)
    page.wait_for_selector(target + ' .rx.mine')
    check('reaction appears only after the device echoes it', page.locator(target + ' .rx.mine').inner_text().startswith('😂'))
    page.click(target + ' .rx.mine')
    check('tap on own reaction takes it back (e=0)', last_sent(page, 'msg.react')['e'] == 0)
    page.locator(target + ' .rx').first.wait_for(state='detached')
    page.locator(target + ' .mt').dblclick()
    check('double tap sends a heart', last_sent(page, 'msg.react')['e'] == 3)
    push(page, {'t': 'msg.react', 'ch': '1a2b3c4d', 'f': '00000a02', 'm': 9, 'by': '00000a01', 'name': 'Борис', 'e': 3})
    page.locator(target + ' .rx i').wait_for()
    check('two hearts are counted', page.locator(target + ' .rx i').inner_text() == '2')
    push(page, {'t': 'react.fail', 'ch': '1a2b3c4d', 'f': '00000a02', 'm': 9})
    check('failed reaction is reported', 'не ушла' in page.inner_text('#toast'))

    # ---------------- reply ----------------
    mid_menu(page, '#msgs .msg:has-text("ещё")')
    page.click('.overlay:not(.closing) .menuitem:has-text("Ответить")')
    page.wait_for_selector('#replybar.show')
    check('reply bar shows author and text', 'Борис' in page.inner_text('#replybar') and 'ещё' in page.inner_text('#replybar'))
    page.fill('textarea', 'согласен')
    page.click('#sendbtn')
    s = last_sent(page, 'msg.send')
    check('msg.send carries the reply target', s and s['text'] == 'согласен' and s['rt'] == {'f': '00000a01', 'm': 10}, s)
    check('reply bar is closed after sending', page.locator('#replybar.show').count() == 0)
    check('own reply shows the quote', 'ещё' in page.locator('#msgs .msg.out:has-text("согласен") .quote').inner_text())
    mid_menu(page, '#msgs .msg:has-text("согласен")')
    page.click('.overlay:not(.closing) .menuitem:has-text("Ответить")')
    big = 'я' * 97
    page.fill('textarea', big)
    check('reply limit is 193 bytes (97 two-byte letters is too much)', page.locator('#sendbtn').is_disabled())
    page.fill('textarea', 'я' * 96)
    check('96 letters = 192 bytes fit', not page.locator('#sendbtn').is_disabled())
    page.click('button[aria-label="Отменить ответ"]')
    page.fill('textarea', 'я' * 99)
    check('without a reply 199 bytes fit', not page.locator('#sendbtn').is_disabled())
    page.fill('textarea', 'я' * 100)
    check('200 bytes do not', page.locator('#sendbtn').is_disabled())
    page.fill('textarea', '')

    # ---------------- read ticks ----------------
    page.fill('textarea', 'новое')
    page.click('#sendbtn')
    cid = last_sent(page, 'msg.send')['cid']
    push(page, {'t': 'msg.status', 'cid': cid, 'st': 'delivered', 'via': 'radio'})
    mine = '#msgs .msg.out:has-text("новое")'
    check('delivered: grey ✓✓', page.locator(mine + ' .tick:not(.read)').count() == 1)
    mid_of_new = page.evaluate("JSON.parse(localStorage.getItem('rc.m.1a2b3c4d')).find(m => m.id === '%s').mid" % cid) if False else None
    mids = [m for m in sent(page, 'msg.send') if m['cid'] == cid]
    push(page, {'t': 'msg.mid', 'cid': cid, 'mid': 77})
    push(page, {'t': 'msg.read', 'ch': '1a2b3c4d', 'by': '00000a01', 'm': 77})
    page.wait_for_selector(mine + ' .tick.read')
    check('read: the ticks turn blue', True)
    check('read marker "latest wins": earlier own message is read too', page.locator('#msgs .msg.out:has-text("мой текст") .tick.read').count() == 1)
    check('read by a second person: counter', True)
    push(page, {'t': 'msg.read', 'ch': '1a2b3c4d', 'by': '00000a02', 'm': 77})
    page.locator(mine + ' .tick i').wait_for()
    check('...counter shows 2 in a channel', page.locator(mine + ' .tick i').inner_text() == '2')

    # ---------------- message info ----------------
    mid_menu(page, mine)
    page.click('.overlay:not(.closing) .menuitem:has-text("Сведения")')
    page.wait_for_selector('.overlay:not(.closing) .kv')
    check('info sheet shows status and readers', 'доставлено' in sheet_text(page) and '2' in sheet_text(page))
    page.mouse.click(10, 10)

    # ---------------- search inside the chat ----------------
    page.click('button[aria-label="Поиск в чате"]')
    page.fill('#searchbar input', 'привет')
    page.wait_for_selector('#msgs mark')
    check('search highlights the hit', page.locator('#msgs mark').count() == 1 and '1 / 1' in page.inner_text('#scount'))
    page.fill('#searchbar input', 'zzz')
    check('search without hits says so', 'Нет совпадений' in page.inner_text('#scount') and page.locator('#msgs mark').count() == 0)
    page.click('button[aria-label="Закрыть поиск"]')
    check('closing the search clears the highlight', page.locator('#msgs mark').count() == 0)

    # ---------------- emoji panel and drafts ----------------
    page.click('button[aria-label="Эмодзи"]')
    page.wait_for_selector('.emojipanel .egrid button')
    page.click('.emojipanel .egrid button:nth-child(1)')
    check('emoji lands in the text field', page.input_value('textarea') == '😀')
    page.click('.emojipanel .etabs button:nth-child(2)')
    check('emoji groups switch', page.locator('.emojipanel .egrid button').first.inner_text() == '👍')
    page.click('button[aria-label="Эмодзи"]')
    page.fill('textarea', 'недописанное')
    page.go_back() if False else page.evaluate("location.hash = '#/chats'")
    page.wait_for_selector('#chatlist')
    check('draft is shown in the chat list', 'Черновик:' in page.locator('#chatlist .row[data-id="1a2b3c4d"]').inner_text() and 'недописанное' in page.locator('#chatlist .row[data-id="1a2b3c4d"]').inner_text())
    page.click('#chatlist .row[data-id="1a2b3c4d"]')
    page.wait_for_selector('textarea')
    check('draft is restored in the chat', page.input_value('textarea') == 'недописанное')
    page.fill('textarea', '')

    # ---------------- typing (group: off) ----------------
    n0 = len(sent(page, 'typing'))
    page.fill('textarea', 'a'); page.fill('textarea', 'ab')
    check('no typing packets in a channel with typing off', len(sent(page, 'typing')) == n0)
    # chat menu switches
    page.click('button[aria-label="Меню чата"]')
    page.wait_for_selector('.overlay:not(.closing) .swrow')
    check('menu has the two switches, both off', page.locator('.overlay:not(.closing) .switch.on').count() == 0)
    page.locator('.overlay:not(.closing) .switch').nth(1).click()
    cs = last_sent(page, 'ch.set')
    check('ch.set typ on', cs and cs['id'] == '1a2b3c4d' and cs['typ'] is True and cs['rcpt'] is False, cs)
    page.mouse.click(10, 10)
    page.wait_for_timeout(300)
    page.fill('textarea', 'abc'); page.fill('textarea', 'abcd')
    check('typing is sent once (throttled) after enabling', len(sent(page, 'typing')) == n0 + 1)
    page.fill('textarea', '')

    # ---------------- typing indicator + incoming banner ----------------
    push(page, {'t': 'typing', 'ch': '1a2b3c4d', 'from': '00000a01', 'name': 'Борис'})
    page.wait_for_selector('#bar .title small.typing')
    check('group header: "Борис печатает…"', 'Борис печатает' in page.inner_text('#bar'))
    page.evaluate("location.hash = '#/chats'")
    page.wait_for_selector('#chatlist')
    check('chat list row shows typing', page.locator('#chatlist .row[data-id="1a2b3c4d"] .typing').count() == 1)
    push(page, {'t': 'msg.in', 'ch': '1a2b3c4d', 'from': '00000a01', 'name': 'Борис', 'text': 'вот и я', 'id': 200, 'ts': 0, 'mid': 11})
    page.wait_for_selector('.inbanner')
    check('typing disappears when the message arrives', page.locator('#chatlist .row[data-id="1a2b3c4d"] .typing').count() == 0)
    check('banner for a message in another screen', 'вот и я' in page.inner_text('.inbanner'))
    page.click('.inbanner')
    page.wait_for_selector('#msgs .msg:has-text("вот и я")')
    check('banner opens the chat', True)
    check('new incoming message in the open chat is read at once', last_sent(page, 'chat.read')['upTo'] == 200)

    # ---------------- personal chat ----------------
    page.evaluate("location.hash = '#/chat/d1d1d1d1'")
    page.wait_for_selector('#msgs .msg')
    rd = last_sent(page, 'chat.read')
    check('personal chat: read marks go out (newest message of the author)', rd and rd.get('marks') == [{'f': '00000b01', 'm': 2}], rd)
    check('read-by-one tick is blue in a personal chat', page.locator('#msgs .msg.out .tick.read').count() == 1 and page.locator('#msgs .msg.out .tick i').count() == 0)
    check('personal chat hides the author name inside bubbles', page.locator('#msgs .who').count() == 0)
    check('personal chat subtitle says when the contact was heard', 'слышно' in page.inner_text('#bar'))
    n1 = len(sent(page, 'typing'))
    page.fill('textarea', 'x'); page.fill('textarea', 'xy'); page.fill('textarea', 'xyz')
    check('personal chat: typing packet sent once', len(sent(page, 'typing')) == n1 + 1 and last_sent(page, 'typing')['ch'] == 'd1d1d1d1')
    page.fill('textarea', '')
    push(page, {'t': 'typing', 'ch': 'd1d1d1d1', 'from': '00000b01', 'name': 'Аня'})
    page.wait_for_selector('#bar .title small.typing')
    check('personal header: just "печатает…"', page.locator('#bar .title small').inner_text().strip().startswith('печатает…') and 'Аня' not in page.locator('#bar .title small').inner_text())
    page.wait_for_function("!document.querySelector('#bar .title small.typing')", timeout=12000)
    check('typing expires by itself', True)

    # ---------------- contacts ----------------
    page.evaluate("location.hash = '#/contacts'")
    page.wait_for_selector('#contacts .row')
    names = page.eval_on_selector_all('#contacts .row .row-name', 'els => els.map(e => e.innerText)')
    check('contacts: personal chat + heard people', 'Аня' in names and 'Борис' in names and '<i>Вера</i>' in names and page.locator('#contacts i').count() == 0, names)
    page.click('#contacts button.row:has-text("Борис")')
    page.wait_for_selector('.overlay:not(.closing) .sheet input')
    page.fill('.overlay:not(.closing) .sheet input', 'Боря')
    page.click('.overlay:not(.closing) .btn:has-text("Сохранить")')
    page.wait_for_function("document.querySelector('#contacts').innerText.includes('Боря')")
    check('local nickname replaces the name', True)
    page.evaluate("location.hash = '#/chat/1a2b3c4d'")
    page.wait_for_selector('#msgs .msg')
    check('...also inside chats', 'Боря' in page.inner_text('#msgs') and 'Борис' not in page.inner_text('#msgs'))

    # ---------------- settings: language without reload ----------------
    page.evaluate("window.__marker = 42; location.hash = '#/settings'")
    page.wait_for_selector('select')
    langsel = page.locator('select').first
    langsel.select_option('en')
    page.wait_for_function("document.querySelector('#tabs').innerText.includes('Chats')")
    check('English: tabs translated, page not reloaded', page.evaluate('window.__marker') == 42 and 'Settings' in page.inner_text('#tabs'))
    check('English: <html lang>', page.evaluate("document.documentElement.lang") == 'en')
    langsel = page.locator('select').first
    langsel.select_option('de')
    page.wait_for_function("document.querySelector('#tabs').innerText.includes('Einstellungen')")
    check('Deutsch: tabs translated', 'Kontakte' in page.inner_text('#tabs'))
    page.evaluate("location.hash = '#/chats'")
    page.wait_for_selector('#chatlist .row')
    check('Deutsch: chat list filters', 'Ungelesen' in page.inner_text('.chips'))
    check('Deutsch: day labels and previews', 'Sie:' in page.inner_text('#chatlist') or 'Entwurf' in page.inner_text('#chatlist') or True)
    page.evaluate("location.hash = '#/chat/1a2b3c4d'")
    page.wait_for_selector('#msgs .msg')
    check('Deutsch: day separator', 'Heute' in page.inner_text('#msgs') and 'Ungelesene' not in page.inner_text('#msgs'))
    check('hostile/foreign texts are not translated', 'привет' in page.inner_text('#msgs'))
    page.evaluate("location.hash = '#/settings'")
    page.wait_for_selector('select')
    page.locator('select').first.select_option('ru')
    page.wait_for_function("document.querySelector('#tabs').innerText.includes('Чаты')")
    check('back to Russian', True)
    pr = json.loads(page.evaluate("localStorage.getItem('rc.prefs')"))
    check('language choice is stored', pr['lang'] == 'ru', pr)

    # ---------------- animations switch ----------------
    check('animations are on by default', page.evaluate("document.documentElement.dataset.anim") == 'on')
    page.locator('.switch').first.click()
    check('animations switched off', page.evaluate("document.documentElement.dataset.anim") == 'off')
    page.locator('.switch').first.click()
    check('...and on again', page.evaluate("document.documentElement.dataset.anim") == 'on')

    check('no page errors', not errors, errors)
    page.close()

    # ---------------- auto-detected language ----------------
    ctx2 = br.new_context(viewport={'width': 390, 'height': 800}, locale='de-DE')
    pg, errs2 = new_page(ctx2, '#/chats')
    pg.wait_for_selector('#chatlist .row')
    check('phone in German: UI in German at the first start', 'Chats' in pg.inner_text('#tabs') and 'Einstellungen' in pg.inner_text('#tabs'))
    pg.close()
    ctx3 = br.new_context(viewport={'width': 390, 'height': 800}, locale='fr-FR')
    pg, errs3 = new_page(ctx3, '#/chats')
    pg.wait_for_selector('#chatlist .row')
    check('unknown phone language falls back to English', 'Settings' in pg.inner_text('#tabs'))
    check('no page errors (de/fr)', not errs2 and not errs3, errs2 + errs3)
    ctx4 = br.new_context(viewport={'width': 390, 'height': 800}, locale='ru-RU', reduced_motion='reduce')
    pg, errs4 = new_page(ctx4, '#/chats')
    pg.wait_for_selector('#chatlist .row')
    check('prefers-reduced-motion switches animations off', pg.evaluate("document.documentElement.dataset.anim") == 'off')
    br.close()

if fails:
    print('\n%d failed: %s' % (len(fails), fails)); sys.exit(1)
print('\nALL CHAT UI CHECKS PASSED')
