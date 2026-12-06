/* RadioChat web UI. Vanilla JS, no dependencies, no network except the device itself.
 * Security note: everything that comes from the radio side (names, texts) is untrusted.
 * It is ONLY ever put into the page with textContent / createTextNode, never as HTML. */
'use strict';
(() => {

const _ = window.RC_T;          // translation function (i18n.js); the Russian sentence is the key

// ---------------------------------------------------------------------------
// small helpers
// ---------------------------------------------------------------------------
const $ = (s, r) => (r || document).querySelector(s);

const store = {
  get(k, d) { try { const v = localStorage.getItem(k); return v === null ? d : JSON.parse(v); } catch (e) { return d; } },
  set(k, v) { try { localStorage.setItem(k, JSON.stringify(v)); } catch (e) { /* storage unavailable: UI still works */ } },
  del(k) { try { localStorage.removeItem(k); } catch (e) { /* ignore */ } }
};

function add(el, kids) {
  for (const k of kids) {
    if (k === null || k === undefined || k === false) continue;
    if (Array.isArray(k)) add(el, k);
    else if (k instanceof Node) el.appendChild(k);
    else el.appendChild(document.createTextNode(String(k)));
  }
}

function h(tag, attrs, ...kids) {
  const el = document.createElement(tag);
  if (attrs) {
    for (const k of Object.keys(attrs)) {
      const v = attrs[k];
      if (v === null || v === undefined || v === false) continue;
      if (k === 'class') el.className = v;
      else if (k.startsWith('on') && typeof v === 'function') el.addEventListener(k.slice(2), v);
      else if (k === 'value') el.value = v;
      else el.setAttribute(k, v === true ? '' : v);
    }
  }
  add(el, kids);
  return el;
}

const ICONS = {
  chat: '<path d="M4 5h16v11H9l-5 4z"/>',
  radio: '<path d="M5 9a10 10 0 0 1 14 0M8 12.5a6 6 0 0 1 8 0"/><circle cx="12" cy="16" r="1.6"/><path d="M9 20h6"/>',
  user: '<circle cx="12" cy="8" r="4"/><path d="M4 21c1-4.5 4.5-6 8-6s7 1.5 8 6"/>',
  gear: '<circle cx="12" cy="12" r="3"/><path d="M12 3v3M12 18v3M3 12h3M18 12h3M5.6 5.6l2.1 2.1M16.3 16.3l2.1 2.1M18.4 5.6l-2.1 2.1M7.7 16.3l-2.1 2.1"/>',
  plus: '<path d="M12 5v14M5 12h14"/>',
  send: '<path d="M4 12l16-8-6 16-3-7z"/>',
  back: '<path d="M15 5l-7 7 7 7"/>',
  more: '<circle cx="12" cy="5" r="1.4"/><circle cx="12" cy="12" r="1.4"/><circle cx="12" cy="19" r="1.4"/>',
  clip: '<path d="M8 12.5l6.5-6.5a3 3 0 0 1 4.2 4.2l-8 8a5 5 0 0 1-7-7l7-7"/>',
  users: '<circle cx="9" cy="8" r="3.4"/><path d="M2.5 20c.8-4 3.4-5.5 6.5-5.5s5.7 1.5 6.5 5.5"/><circle cx="17" cy="9" r="2.6"/><path d="M17 14.2c2.4.2 4 1.7 4.5 5"/>',
  search: '<circle cx="11" cy="11" r="6.5"/><path d="M16 16l4.5 4.5"/>',
  reply: '<path d="M10 7L4 12l6 5v-3.2c5 0 8.2 1.4 10 5.2-.6-5.6-3.6-9-10-9.4z"/>',
  pin: '<path d="M9 3h6l-1 6 3 3v2H7v-2l3-3zM12 14v7"/>',
  mute: '<path d="M4 9v6h4l5 4V5L8 9zM17 9l4 6M21 9l-4 6"/>',
  smile: '<circle cx="12" cy="12" r="9"/><path d="M8.5 14c.9 1.4 2.2 2.1 3.5 2.1s2.6-.7 3.5-2.1"/><circle cx="9" cy="10" r=".6"/><circle cx="15" cy="10" r=".6"/>',
  down: '<path d="M6 9l6 6 6-6"/>',
  up: '<path d="M6 15l6-6 6 6"/>',
  close: '<path d="M6 6l12 12M18 6L6 18"/>',
  copy: '<rect x="8" y="8" width="12" height="12" rx="2"/><path d="M16 8V6a2 2 0 0 0-2-2H6a2 2 0 0 0-2 2v8a2 2 0 0 0 2 2h2"/>',
  info: '<circle cx="12" cy="12" r="9"/><path d="M12 11v5M12 8v.2"/>',
  retry: '<path d="M20 12a8 8 0 1 1-2.5-5.8M20 4v4h-4"/>',
  lock: '<rect x="5" y="11" width="14" height="9" rx="2"/><path d="M8 11V8a4 4 0 0 1 8 0v3"/>',
  edit: '<path d="M4 20h4L19 9l-4-4L4 16zM13 7l4 4"/>',
  trash: '<path d="M5 7h14M10 7V4h4v3M7 7l1 13h8l1-13"/>',
  share: '<circle cx="6" cy="12" r="2.4"/><circle cx="18" cy="6" r="2.4"/><circle cx="18" cy="18" r="2.4"/><path d="M8.2 11l7.6-4M8.2 13l7.6 4"/>',
  sliders: '<path d="M4 7h10M18 7h2M4 17h2M10 17h10"/><circle cx="16" cy="7" r="2"/><circle cx="8" cy="17" r="2"/>'
};
function icon(name) {
  const s = h('span', { class: 'ic' });
  s.innerHTML = '<svg viewBox="0 0 24 24" aria-hidden="true">' + ICONS[name] + '</svg>';   // constant markup only
  return s;
}

let toastTimer = 0;
function toast(msg) {
  const t = $('#toast');
  t.textContent = msg;
  t.classList.add('show');
  clearTimeout(toastTimer);
  toastTimer = setTimeout(() => t.classList.remove('show'), 3200);
}

function copyText(text) {
  try {
    if (navigator.clipboard && window.isSecureContext) {
      navigator.clipboard.writeText(text).then(() => toast(_('Скопировано')), () => toast(_('Не удалось скопировать')));
      return;
    }
  } catch (e) { /* fall through */ }
  // http://192.168.4.1 is not a secure context: navigator.clipboard is unavailable there.
  const ta = h('textarea', { readonly: true, style: 'position:fixed;opacity:0;left:-1000px' });
  ta.value = text;
  document.body.appendChild(ta);
  ta.select();
  ta.setSelectionRange(0, text.length);
  let ok = false;
  try { ok = document.execCommand('copy'); } catch (e) { ok = false; }
  ta.remove();
  toast(ok ? _('Скопировано') : _('Выделите текст и скопируйте вручную'));
}

const byteLen = (s) => new TextEncoder().encode(s).length;
const fmtMHz = (k) => (k / 1000).toFixed(3);
const pad2 = (n) => (n < 10 ? '0' : '') + n;
function fmtTime(ts) { if (!ts) return ''; const d = new Date(ts); return pad2(d.getHours()) + ':' + pad2(d.getMinutes()); }
function fmtUp(sec) {
  const d = Math.floor(sec / 86400), hh = Math.floor(sec % 86400 / 3600), m = Math.floor(sec % 3600 / 60);
  return [d ? _('{0} д', d) : '', hh ? _('{0} ч', hh) : '', _('{0} мин', m)].filter(Boolean).join(' ');
}
function parseMHz(s) {
  const v = parseFloat(String(s).replace(',', '.'));
  return isFinite(v) ? Math.round(v * 1000) : NaN;
}
function hue(str) {
  let x = 0;
  for (let i = 0; i < str.length; i++) x = (x * 31 + str.charCodeAt(i)) >>> 0;
  return x % 360;
}
function rid() { return Math.random().toString(36).slice(2, 8) + Date.now().toString(36).slice(-4); }

const b64u = {
  enc(str) {
    const bytes = new TextEncoder().encode(str);
    let bin = '';
    bytes.forEach((b) => { bin += String.fromCharCode(b); });
    return btoa(bin).replace(/\+/g, '-').replace(/\//g, '_').replace(/=+$/, '');
  },
  dec(s) {
    s = s.replace(/-/g, '+').replace(/_/g, '/');
    while (s.length % 4) s += '=';
    const bin = atob(s);
    return new TextDecoder('utf-8', { fatal: true }).decode(Uint8Array.from(bin, (c) => c.charCodeAt(0)));
  }
};

const N_ = (s) => s;              // marks a string for the translation tables; it is translated where it is shown
const whyText = (code) => (WHY[code] ? _(WHY[code]) : _('не доставлено'));
const errText = (code) => (ERR[code] ? _(ERR[code]) : _('Ошибка: {0}', code));
const ERR = {
  bad_json: N_('Некорректный запрос'),
  too_big: N_('Слишком большой запрос'),
  bad_type: N_('Неизвестная команда'),
  bad_name: N_('Недопустимое имя: 1–32 байта, без управляющих символов'),
  bad_freq: N_('Частота вне разрешённых поддиапазонов региона'),
  bad_rate: N_('Недопустимая скорость'),
  bad_power: N_('Мощность выше допустимой для этого поддиапазона'),
  bad_region: N_('Неизвестный регион'),
  region_conflict: N_('Есть каналы, недопустимые в новом регионе: сначала удалите их'),
  no_channel: N_('Канал не найден'),
  exists: N_('Такой канал уже есть'),
  limit: N_('Достигнут лимит каналов (8)'),
  bad_text: N_('Недопустимый текст: 1–200 байт'),
  bad_pass: N_('Пароль Wi-Fi: 8–32 печатных символа ASCII без пробелов'),
  bad_id: N_('Неверный ID канала'),
  no_radio: N_('Радиомодуль не работает: сообщение не отправлено'),
  busy: N_('Устройство занято, повторите через несколько секунд'),
  bad_password: N_('Неверный пароль канала'),
  weak_pass: N_('Пароль канала: от 8 символов, не больше 64 байт'),
  need_pass: N_('Для этого канала нужен пароль'),
  bad_salt: N_('Код канала повреждён'),
  kdf_failed: N_('Не удалось вычислить ключ из пароля'),
  nospace: N_('На устройстве нет места: удалите старые файлы (меню сообщения → «Удалить файл»)'),
  no_file: N_('Файл не найден на устройстве'),
  bad_file: N_('Недопустимый файл'),
  forbidden: N_('Запрос отклонён'),
  storage: N_('Ошибка памяти устройства')
};

// why a file transfer ended (codes from the device)
const WHYF = {
  retries: N_('получатель не отвечает'),
  rejected: N_('получатель отказался (нет места)'),
  corrupt: N_('файл повреждён при передаче (хеш не совпал)'),
  cancelled: N_('отменено'),
  age: N_('время вышло (6 ч)'),
  storage: N_('ошибка памяти устройства')
};

// why a message was not confirmed (the device sends these codes with a "failed" status)
const WHY = {
  retries: N_('нет подтверждения'),
  age: N_('не удалось отправить вовремя'),
  channel: N_('канал удалён'),
  no_radio: N_('радио не работает'),
  busy: N_('очередь переполнена'),
  lost: N_('потеряно при перезапуске'),
  bad_text: N_('недопустимый текст'),
  no_channel: N_('канал не найден')
};

// ---------------------------------------------------------------------------
// state
// ---------------------------------------------------------------------------
function newForm() {
  return { tab: 'create', name: '', freqSel: '', freqCustom: '', rate: 4800, power: 10, code: '', pass: '', pass2: '', jpass: '' };
}
const S = {
  dev: null,            // last "state" message from the device
  status: null,         // last "status" message
  sig: '',              // signature of the last state / channel list (skip identical re-renders)
  msgs: {},             // channelId -> [message]
  unread: {},           // channelId -> number of incoming messages the user has not seen (computed from the history)
  form: newForm(),
  busy: '',             // name of a request that is waiting for the device (key derivation takes seconds)
  histOk: {},           // channelId -> history already requested on this connection
  prog: {},             // file id -> live transfer progress (see onProg)
  wiz: null,
  selSent: '',
  restarting: false,
  reconnected: false,
  theme: store.get('rc.theme', 'auto')
};

// Settings and small per-chat choices that live in this browser only (not on the device).
const PREF_DEFAULT = { lang: 'auto', anim: true, sound: true, vibrate: true, pins: [], mutes: [], drafts: {}, alias: {}, nick: {}, filter: 'all' };
const prefs = Object.assign({}, PREF_DEFAULT, store.get('rc.prefs', {}));
function savePrefs() { store.set('rc.prefs', prefs); }
function setPref(k, v) { prefs[k] = v; savePrefs(); }

const WS = { sock: null, open: false, tries: 0, timer: 0, lastRx: 0 };

function applyTheme(t) {
  const root = document.documentElement;
  if (t === 'light' || t === 'dark') root.setAttribute('data-theme', t);
  else root.removeAttribute('data-theme');
  const bar = getComputedStyle(root).getPropertyValue('--bar').trim();
  const meta = $('meta[name="theme-color"]');
  if (meta && bar) meta.setAttribute('content', bar);
}

// The device keeps the history (hist.get); localStorage on the phone is only a cache of it.
const saveTimers = {};
function loadMsgs(id) {
  if (!S.msgs[id]) {
    const a = store.get('rc.m.' + id, []);
    S.msgs[id] = Array.isArray(a) ? a.filter((x) => x && x.st !== 'uploading') : [];     // an upload does not survive a page reload
  }
  return S.msgs[id];
}
function saveMsgs(id) {
  clearTimeout(saveTimers[id]);
  saveTimers[id] = setTimeout(() => {
    const a = loadMsgs(id);
    if (a.length > 200) a.splice(0, a.length - 200);
    store.set('rc.m.' + id, a);
  }, 300);
}

const chById = (id) => (S.dev ? S.dev.channels.find((c) => c.id === id) : null);
const regionOf = (id) => (S.dev ? S.dev.regions.find((r) => r.id === id) : null);

// ---------------------------------------------------------------------------
// radio parameter helpers (mirror of the checks in firmware/channels.cpp)
// ---------------------------------------------------------------------------
function bandFor(region, f) {
  const m = S.dev.margin;
  return region.bands.find((b) => f >= b.min + m && f + m <= b.max) || null;
}
function freqOptions(region) {
  const m = S.dev.margin, out = [];
  region.bands.forEach((b) => {
    for (let f = Math.ceil((b.min + m) / 100) * 100; f + m <= b.max; f += 200) out.push({ f, duty: b.duty, dbm: b.dbm });
  });
  return out;
}
function checkChannel(region, f, rate, power) {
  if (!isFinite(f)) return _('Введите частоту в МГц');
  const b = bandFor(region, f);
  if (!b) return _('Частота {0} МГц вне разрешённых поддиапазонов региона', fmtMHz(f));
  if (!S.dev.rates.includes(rate)) return errText('bad_rate');
  if (!S.dev.powers.includes(power) || power > b.dbm) return _('Для этого поддиапазона максимум {0} дБм', b.dbm);
  return null;
}
function dutyText(duty) {
  const pct = duty / 10;
  const secPerHour = 3600 * duty / 1000;
  return _('{0} % времени в эфире (≈ {1} с в час)', pct, (secPerHour < 10 ? secPerHour.toFixed(1) : Math.round(secPerHour)));
}

const isHex = (v, n) => typeof v === 'string' && v.length === n && /^[0-9a-f]+$/.test(v);
function shareCode(c) {
  const o = { v: 2, i: c.id, n: c.name, f: c.freq, r: c.rate, p: c.power, l: c.lock ? 1 : 0 };
  if (c.dm) o.d = 1;                                   // a personal chat: the other side opens it as a person, not as a channel
  if (c.lock) { o.s = c.salt; o.k = c.kcv; }
  return 'rc2.' + b64u.enc(JSON.stringify(o));
}
// The code may be pasted on its own or inside the link from a QR code.
function parseCode(text) {
  try {
    const m = String(text).match(/rc[12]\.[A-Za-z0-9_-]+/);
    if (!m) return null;
    const code = m[0];
    const ver = code.charAt(2) === '2' ? 2 : 1;
    const o = JSON.parse(b64u.dec(code.slice(4)));
    if (o.v !== ver || !isHex(o.i, 8) || typeof o.n !== 'string') return null;
    if (!Number.isInteger(o.f) || !Number.isInteger(o.r) || !Number.isInteger(o.p)) return null;
    const res = { id: o.i, name: o.n, freq: o.f, rate: o.r, power: o.p, lock: false, salt: '', kcv: '', dm: ver === 2 && o.d === 1 };
    if (ver === 2 && o.l === 1) {
      if (!isHex(o.s, 32) || !isHex(o.k, 8)) return null;
      res.lock = true; res.salt = o.s; res.kcv = o.k;
    }
    return res;
  } catch (e) { return null; }
}
const joinLink = (c) => 'http://192.168.4.1/#/join/' + shareCode(c);
const passLen = (p) => Array.from(p).length;
// '' = fine; otherwise the message to show
function passProblem(p, p2) {
  if (passLen(p) < 8) return _('Пароль канала: не короче 8 символов');
  if (byteLen(p) > 64) return _('Пароль канала: не больше 64 байт');
  if (p !== p2) return _('Пароли не совпадают');
  return '';
}

// ---------------------------------------------------------------------------
// WebSocket with auto-reconnect
// ---------------------------------------------------------------------------
function send(obj) {
  if (!WS.open) return false;
  try { WS.sock.send(JSON.stringify(obj)); return true; } catch (e) { return false; }
}

function setOnline(on) {
  document.querySelectorAll('.conn').forEach((el) => {
    el.classList.toggle('on', on);
    el.lastChild.textContent = on ? _('в сети') : _('нет связи');
  });
}

function schedule() {
  clearTimeout(WS.timer);
  const delay = Math.min(5000, Math.round(400 * Math.pow(1.6, WS.tries++)));
  WS.timer = setTimeout(wsConnect, delay);
}

function dropSocket() {
  const s = WS.sock;
  WS.sock = null;
  WS.open = false;
  if (s) { s.onopen = s.onmessage = s.onclose = s.onerror = null; try { s.close(); } catch (e) { /* ignore */ } }
  setOnline(false);
  failSending();
  schedule();
}

function wsConnect() {
  clearTimeout(WS.timer);
  let s;
  try { s = new WebSocket('ws://' + location.host + '/ws'); } catch (e) { schedule(); return; }
  WS.sock = s;
  s.onopen = () => {
    WS.open = true;
    WS.tries = 0;
    WS.lastRx = Date.now();
    S.connAt = Date.now();
    if (S.restarting) S.reconnected = true;
    S.selSent = '';
    S.histOk = {};
    setOnline(true);
    send({ t: 'hello', v: 2, now: Date.now() });
    flushQueue();
  };
  s.onmessage = (ev) => {
    WS.lastRx = Date.now();
    let m;
    try { m = JSON.parse(ev.data); } catch (e) { return; }
    if (m && typeof m.t === 'string') onMsg(m);
  };
  s.onclose = () => { if (WS.sock === s) dropSocket(); };
  s.onerror = () => { if (WS.sock === s) dropSocket(); };
}

setInterval(() => {
  if (!WS.open) return;
  if (Date.now() - WS.lastRx > 20000) dropSocket();
  else send({ t: 'ping' });
}, 7000);

function refreshMsgs() { if (RC.chat) RC.chat.redraw(); }
const drawMsgs = refreshMsgs;
function ensureHist() { if (RC.chat) RC.chat.ensureHist(); }

// a file the device stopped reporting turns into "interrupted, continue" (redraw only when that flips)
setInterval(() => {
  const r = route();
  if (r.name !== 'chat' || !WS.open) return;
  let flip = false;
  loadMsgs(r.arg).forEach((x) => { if (x.fl) { const now = stalled(x); if (now !== !!x._st) { x._st = now; flip = true; } } });
  if (flip) refreshMsgs();
}, 2000);

document.addEventListener('visibilitychange', () => {
  if (document.visibilityState === 'visible' && !WS.open) { WS.tries = 0; wsConnect(); }
});

function failSending() {
  Object.keys(S.msgs).forEach((id) => {
    let ch = false;
    S.msgs[id].forEach((m) => { if (m.dir === 'out' && m.st === 'sending') { m.st = 'failed'; ch = true; } });
    if (ch) saveMsgs(id);
  });
  refreshMsgs();
}
function flushQueue() {
  Object.keys(S.msgs).forEach((id) => {
    S.msgs[id].forEach((m) => {
      if (m.dir === 'out' && m.st === 'queued') {
        const req = { t: 'msg.send', ch: id, text: m.text, cid: m.id };
        if (m.rf) req.rt = m.rf;
        if (send(req)) m.st = 'sending';
      }
    });
    saveMsgs(id);
  });
  refreshMsgs();
}

// ---------------------------------------------------------------------------
// incoming messages
// ---------------------------------------------------------------------------
function onMsg(m) {
  switch (m.t) {
    case 'pong': break;
    case 'state': {
      const sig = JSON.stringify(m);
      S.dev = m;
      if (S.restarting && S.reconnected) hideRestart();
      if (sig !== S.sig) { S.sig = sig; render(); }
      ensureHist();
      break;
    }
    case 'ch.list': {
      if (!S.dev) break;
      const sig = JSON.stringify([m.sel, m.channels]);
      S.dev.channels = m.channels;
      S.dev.sel = m.sel;
      if (sig !== S.sig2) { S.sig2 = sig; render(); }
      break;
    }
    case 'status':
      S.status = m;
      updateLive();
      break;
    case 'file.prog': onProg(m); break;
    case 'ok': onOk(m); break;
    case 'err':
      if (m.for !== 'typing' && m.for !== 'chat.read') toast(errText(m.code));
      if (m.for === 'ch.create' || m.for === 'ch.join') { S.busy = ''; S.pendingAlias = ''; render(); }
      if (m.for === 'cfg.set') render();
      if (m.for === 'setup.finish' && S.wiz) { S.wiz.busy = false; render(); }
      break;
    default:
      if (RC.on[m.t]) RC.on[m.t](m);          // chat events (chat.js): hist, msg.in, msg.status, msg.react, typing ...
      break;
  }
}

function onOk(m) {
  if (m.for === 'ch.create' || m.for === 'ch.join') S.busy = '';
  if (m.for === 'setup.finish') {
    // the "state" broadcast follows this reply; mark the setup as done right away so that
    // the router does not send us back into the wizard
    S.dev.setupDone = true;
    S.wiz = null;
  }
  if (m.restart) { showRestart(m.for === 'factory.reset'); return; }
  if (m.for === 'ch.create' || m.for === 'ch.join') {
    if (S.pendingAlias && m.for === 'ch.create') { prefs.alias[m.id] = S.pendingAlias; savePrefs(); }
    if (m.for === 'ch.create' && S.form.tab === 'dm') S.openShare = m.id;    // show the invitation right away
    S.pendingAlias = '';
    S.form = newForm();
    location.hash = '#/chat/' + m.id;
  } else if (m.for === 'cfg.set') {
    toast(_('Сохранено'));
  } else if (m.for === 'file.resume' || m.for === 'file.delete') {
    if (m.id) { S.histOk[m.id] = false; ensureHist(); }
  } else if (m.for === 'hist.clear') {
    toast(_('История канала очищена на устройстве'));
  } else if (m.for === 'ch.delete') {
    location.hash = '#/chats';
  } else if (m.for === 'setup.finish') {
    location.hash = '#/chats';
  }
}

function showRestart(factory) {
  S.restarting = true;
  S.reconnected = false;
  hideRestart(true);
  document.body.appendChild(h('div', { class: 'full', id: 'restart' },
    h('h2', null, _('Устройство перезапускается')),
    h('p', null, factory ? _('Настройки сброшены. После перезапуска откроется мастер первого запуска.')
      : _('Если вы сменили пароль Wi-Fi, подключитесь к сети заново с новым паролем. На Android может понадобиться сначала выбрать «Забыть сеть».')),
    h('p', null, _('Страница переподключится сама.'))));
}
function hideRestart(keepFlags) {
  const el = $('#restart');
  if (el) el.remove();
  if (!keepFlags) { S.restarting = false; S.reconnected = false; }
}

// ---------------------------------------------------------------------------
// routing and layout
// ---------------------------------------------------------------------------
function route() {
  const p = location.hash.replace(/^#\/?/, '').split('/');
  return { name: p[0] || 'chats', arg: p[1] || '' };
}

function connPill() {
  return h('span', { class: 'pill conn' + (WS.open ? ' on' : '') }, h('i', { class: 'dot' }), WS.open ? _('в сети') : _('нет связи'));
}

function setBar(o) {
  const bar = $('#bar');
  bar.textContent = '';
  if (o.back) bar.appendChild(h('a', { class: 'iconbtn', href: o.back, 'aria-label': _('Назад') }, icon('back')));
  if (o.avatar) bar.appendChild(o.avatar);
  bar.appendChild(h('div', { class: 'title' }, h('b', null, o.title), o.sub !== undefined && o.sub !== null && o.sub !== '' ? h('small', null, o.sub) : null));
  if (o.extra) bar.appendChild(o.extra);
  bar.appendChild(connPill());
}

function totalUnread() {
  let n = 0;
  Object.keys(S.unread).forEach((id) => { if (!prefs.mutes.includes(id)) n += S.unread[id] || 0; });
  return n;
}

function setTabs(active) {
  const nav = $('#tabs');
  nav.textContent = '';
  if (!active) { nav.style.display = 'none'; return; }
  nav.style.display = '';
  const un = totalUnread();
  [['chats', 'chat', _('Чаты')], ['contacts', 'users', _('Контакты')], ['radio', 'radio', _('Радио')], ['profile', 'user', _('Профиль')], ['settings', 'gear', _('Настройки')]].forEach((t) => {
    const a = h('a', { href: '#/' + t[0], class: active === t[0] ? 'on' : '' }, h('span', { class: 'tabic' }, icon(t[1]), t[0] === 'chats' && un ? h('i', { class: 'tabbadge' }, un > 99 ? '99+' : un) : null), t[2]);
    nav.appendChild(a);
  });
  document.title = (un ? '(' + un + ') ' : '') + 'RadioChat';
}

function setView(...nodes) {
  const v = $('#view');
  v.textContent = '';
  add(v, nodes);
  v.scrollTop = 0;
}

function radioBanner() {
  if (!S.dev || S.dev.radioReady) return null;
  const e = S.dev.radioErr;
  const tail = _('Пока это так, сообщения по радио не уходят. Перезагрузите устройство после исправления.');
  return h('div', { class: 'banner' }, e === -2
    ? _('Радиомодуль CC1101 не запустился (код RadioLib {0}). Чип не отвечает: проверьте проводку SPI, питание и CS модуля. {1}', e, tail)
    : _('Радиомодуль CC1101 не запустился (код RadioLib {0}). Проверьте проводку и питание модуля. {1}', e, tail));
}

const RC = window.RC = { views: {}, on: {}, chat: null };

function render() {
  if (!S.dev) {
    setBar({ title: 'RadioChat' });
    setTabs(null);
    setView(h('div', { class: 'empty' }, h('h2', null, _('Подключение…')), h('p', null, _('Ожидаю ответа устройства.'))));
    return;
  }
  const r = route();
  if (!S.dev.setupDone && r.name !== 'setup') { location.replace('#/setup'); return; }
  if (S.dev.setupDone && r.name === 'setup' && !S.wiz) { location.replace('#/chats'); return; }
  if (RC.views[r.name]) { RC.views[r.name](r.arg); return; }       // chats, chat, contacts (chat.js)
  switch (r.name) {
    case 'new': viewNew(); break;
    case 'join': {
      S.form.tab = 'join';
      try { S.form.code = decodeURIComponent(r.arg); } catch (e) { S.form.code = r.arg; }
      location.replace('#/new');
      break;
    }
    case 'profile': viewProfile(); break;
    case 'radio': viewRadio(); break;
    case 'settings': viewSettings(); break;
    case 'setup': viewSetup(); break;
    default: location.replace('#/chats'); break;
  }
}

// ---------------------------------------------------------------------------
// form helpers
// ---------------------------------------------------------------------------
function field(label, input, hint) {
  return h('label', { class: 'field' }, h('span', null, label), input, hint ? h('div', { class: 'hint' }, hint) : null);
}
function textInput(obj, key, attrs) {
  return h('input', Object.assign({ type: 'text', value: obj[key], autocomplete: 'off', oninput: (e) => { obj[key] = e.target.value; } }, attrs || {}));
}
function selectInput(options, value, onchange) {
  const sel = h('select', { onchange: (e) => onchange(e.target.value) });
  options.forEach((o) => {
    const opt = h('option', { value: o.value }, o.label);
    if (String(o.value) === String(value)) opt.setAttribute('selected', '');
    sel.appendChild(opt);
  });
  return sel;
}
const animOn = () => prefs.anim !== false && !(window.matchMedia && matchMedia('(prefers-reduced-motion: reduce)').matches);
// An overlay that was closed stays in the page for the length of its exit animation; `alive` tells it apart.
const alive = (ov) => ov.isConnected && !ov.closing;
function makeClosable(ov) {
  const real = ov.remove.bind(ov);
  ov.remove = () => {
    if (ov.closing || !ov.isConnected) return;
    ov.closing = true;
    if (!animOn()) { real(); return; }
    ov.classList.add('closing');
    setTimeout(real, 190);
  };
  return ov;
}
function sheet(title, nodes) {
  const ov = makeClosable(h('div', { class: 'overlay', onclick: (e) => { if (e.target === ov) ov.remove(); } },
    h('div', { class: 'sheet' }, h('h3', null, title), nodes)));
  document.body.appendChild(ov);
  return ov;
}

// Frequency / rate / power block shared by "new channel" and the setup wizard.
function radioFields(model, regionId, onChange) {
  const region = regionOf(regionId);
  const opts = freqOptions(region);
  if (!opts.some((o) => String(o.f) === String(model.freqSel)) && model.freqSel !== 'custom') model.freqSel = String(opts.reduce((a, o) => (o.duty > a.duty ? o : a), opts[0]).f);
  const wrap = h('div');
  const freqOpts = opts.map((o) => ({ value: o.f, label: _('{0} МГц · {1} %', fmtMHz(o.f), (o.duty / 10)) }));
  freqOpts.push({ value: 'custom', label: _('Другая частота…') });
  const customBox = h('div');
  const info = h('div', { class: 'hint' });

  function refresh() {
    customBox.textContent = '';
    if (model.freqSel === 'custom') {
      customBox.appendChild(field(_('Частота, МГц'), h('input', {
        type: 'text', inputmode: 'decimal', value: model.freqCustom, placeholder: '868.300', autocomplete: 'off',
        oninput: (e) => { model.freqCustom = e.target.value; refreshInfo(); }
      })));
    }
    refreshInfo();
  }
  function curFreq() { return model.freqSel === 'custom' ? parseMHz(model.freqCustom) : Number(model.freqSel); }
  function refreshInfo() {
    const b = isFinite(curFreq()) ? bandFor(region, curFreq()) : null;
    info.textContent = b ? _('Лимит: {0}, не более {1} дБм.', dutyText(b.duty), b.dbm) : _('Частота должна лежать внутри разрешённого поддиапазона региона.');
  }
  wrap.appendChild(field(_('Частота'), selectInput(freqOpts, model.freqSel, (v) => { model.freqSel = v; refresh(); if (onChange) onChange(); })));
  wrap.appendChild(customBox);
  wrap.appendChild(info);
  wrap.appendChild(field(_('Скорость'), selectInput(S.dev.rates.map((r) => ({ value: r, label: _('{0} бит/с', r) })), model.rate, (v) => { model.rate = Number(v); }),
    _('Ниже скорость — больше дальность и дольше пакет в эфире.')));
  wrap.appendChild(field(_('Мощность'), selectInput(S.dev.powers.map((p) => ({ value: p, label: _('{0} дБм', p) })), model.power, (v) => { model.power = Number(v); }),
    _('Мощность на выходе CC1101; ЭИИМ зависит от антенны.')));
  refresh();
  wrap.getParams = () => ({ freq: curFreq(), rate: Number(model.rate), power: Number(model.power) });
  return wrap;
}

// ---------------------------------------------------------------------------
// view: chat list
// ---------------------------------------------------------------------------
function avatar(c) {
  const a = h('div', { class: 'avatar' }, (Array.from(c.name)[0] || '?').toUpperCase());
  a.style.background = 'hsl(' + hue(c.id) + ',45%,38%)';
  return a;
}

// ---------------------------------------------------------------------------
// files: photo, voice, any small file (sent over the radio in 37-byte pieces, see README)
// ---------------------------------------------------------------------------
const MED = window.RCMedia;
const fileMax = () => (S.dev && S.dev.fileMax) || 32768;
const okFid = (v) => isHex(v, 8);
S.local = {};            // message id -> object URL of the photo we just sent (shown without asking the device)
S.audio = {};            // file id -> object URL of the decoded voice message

// at most 32 bytes, no path characters: the same rule the device applies
function cutName(name) {
  let out = '';
  for (const ch of Array.from(String(name).replace(/[\u0000-\u001f\u007f/\\:"<>]/g, '_'))) {
    if (byteLen(out + ch) > 32) break;
    out += ch;
  }
  return out || 'file';
}

function fileLabel(m) {
  const k = m.fl.kind;
  return k === 1 ? _('Фото') : (k === 2 ? _('Голосовое сообщение') : _('Файл {0}', m.fl.name));
}

function findByFid(fid) {
  const ids = Object.keys(S.msgs);
  for (const id of ids) {
    const m = S.msgs[id].find((x) => x.fl && x.fl.fid === fid);
    if (m) return { chId: id, m };
  }
  return null;
}

function estimateFor(c, bytes) {
  const region = regionOf(S.dev.region);
  const band = region ? bandFor(region, c.freq) : null;
  const duty = band ? band.duty : 10;
  const r = S.status && S.status.radio;
  const used = r && r.freq === c.freq ? r.dutyUsed : 0;
  return Object.assign({ duty }, MED.estimate(bytes, c.rate, duty, 3600000 * duty / 1000, used));
}

function estimateNode(c, bytes) {
  const e = estimateFor(c, bytes);
  const box = h('div', { class: 'est' },
    h('div', null, _('Размер: {0} · {1} пакетов по {2} Б', MED.fmtBytes(bytes), e.chunks, MED.FILE_CHUNK)),
    h('div', null, _('Время передачи: ≈ {0} (оценка для {1} бит/с, при потерях дольше)', MED.fmtDuration(e.totalMs), c.rate)));
  if (e.dutyLimited) {
    box.appendChild(h('div', { class: 'hint' }, _('Лимит эфира на этой частоте {0} % ({1} с передачи в час) растягивает отправку. Это закон, а не ошибка.', (e.duty / 10), Math.round(3600 * e.duty / 1000))));
  }
  if (!e.ok) {
    box.appendChild(h('div', { class: 'warnbox' }, _('Так долго устройство передачу не начнёт (предел 6 ч). Выберите вариант поменьше, канал с более высокой скоростью или частоту с большим лимитом эфира (лимит указан в списке частот при создании канала).')));
  }
  return { node: box, ok: e.ok };
}

function pickFile(opts, cb) {
  const old = $('#picker');
  if (old) old.remove();
  const attrs = { type: 'file', id: 'picker', style: 'display:none', 'aria-hidden': 'true' };
  if (opts.accept) attrs.accept = opts.accept;
  if (opts.capture) attrs.capture = opts.capture;
  const inp = h('input', attrs);
  inp.addEventListener('change', () => {
    const f = inp.files && inp.files[0];
    inp.remove();
    if (f) cb(f);
  });
  document.body.appendChild(inp);
  inp.click();                                         // inside the tap handler: browsers require a user gesture
}

function attachSheet(chId) {
  const item = (label, fn) => h('button', { class: 'menuitem', type: 'button', onclick: () => { ov.remove(); fn(); } }, label);
  const ov = sheet(_('Отправить'), [
    item(_('Снять фото'), () => pickFile({ accept: 'image/*', capture: 'environment' }, (f) => photoFlow(chId, f))),
    item(_('Фото из галереи'), () => pickFile({ accept: 'image/*' }, (f) => photoFlow(chId, f))),
    item(_('Записать голос'), () => pickFile({ accept: 'audio/*', capture: 'user' }, (f) => voiceFlow(chId, f))),
    item(_('Аудиофайл'), () => pickFile({ accept: 'audio/*' }, (f) => voiceFlow(chId, f))),
    item(_('Любой файл (до {0})', MED.fmtBytes(fileMax())), () => pickFile({}, (f) => fileFlow(chId, f))),
    h('p', { class: 'hint' }, _('Радиоканал медленный: фото сжимается до 4–16 КБ, голос — до ~2–4 КБ в секунду, любой файл — не больше {0}. Видео не поддерживается: даже 1 секунда видео больше предела. Перед отправкой показываем время передачи.', MED.fmtBytes(fileMax())))
  ]);
}

function previewButtons(ov, sendLabel, onSend, canSend) {
  const send = h('button', { class: 'btn', type: 'button', onclick: onSend }, sendLabel);
  if (!canSend) send.disabled = true;
  return h('div', { class: 'btns' }, h('button', { class: 'btn ghost', type: 'button', onclick: () => ov.remove() }, _('Отмена')), send);
}

async function photoFlow(chId, file) {
  const c = chById(chId);
  if (!c) return;
  const body = h('div');
  const ov = sheet(_('Фото'), body);
  const st = { preset: MED.PHOTO_PRESETS[1], url: '' };
  const draw = async () => {
    body.textContent = '';
    body.appendChild(h('p', { class: 'hint' }, _('Сжимаю фото…')));
    let res;
    try { res = await MED.compressImage(file, st.preset); } catch (e) { ov.remove(); toast(_('Не удалось открыть это изображение')); return; }
    if (!alive(ov)) return;
    if (st.url) URL.revokeObjectURL(st.url);
    st.url = URL.createObjectURL(res.blob);
    const est = estimateNode(c, res.blob.size);
    const fits = res.blob.size <= fileMax();
    body.textContent = '';
    body.appendChild(h('div', { class: 'seg' }, MED.PHOTO_PRESETS.map((p) =>
      h('button', { type: 'button', class: p === st.preset ? 'on' : '', onclick: () => { st.preset = p; draw(); } }, _('{0} · {1} КБ', _(p.label), Math.round(p.target / 1024))))));
    body.appendChild(h('div', { class: 'pv' }, h('img', { src: st.url, alt: _('Предпросмотр фото') })));
    body.appendChild(h('div', { class: 'hint' }, _('{0}×{1} px, JPEG, качество {2} %', res.w, res.h, Math.round(res.q * 100))));
    body.appendChild(est.node);
    if (!fits) body.appendChild(h('div', { class: 'warnbox' }, _('Не удалось сжать фото до допустимого размера.')));
    body.appendChild(previewButtons(ov, _('Отправить'), () => { ov.remove(); uploadFile(chId, res.blob, 1, 'photo.jpg', st.url); }, fits && est.ok));
  };
  draw();
}

function voiceVariant(dec, rate) {
  const maxSec = Math.floor(2 * (fileMax() - MED.RCV_HEADER) / rate);
  const truncated = dec.seconds > maxSec;
  const clip = truncated ? dec.samples.subarray(0, Math.floor(maxSec * dec.rate)) : dec.samples;
  const pcm = MED.resampleMono(clip, dec.rate, rate, true);
  const bytes = MED.adpcmEncode(pcm, rate);
  const back = MED.adpcmDecode(bytes);
  return { rate, bytes, truncated, maxSec, seconds: pcm.length / rate, wav: new Blob([MED.wavBytes(back.samples, rate)], { type: 'audio/wav' }) };
}

const VOICE_Q = [{ rate: 4000, label: N_('Рация') }, { rate: 6000, label: N_('Обычное') }, { rate: 8000, label: N_('Лучше') }];

async function voiceFlow(chId, file) {
  const c = chById(chId);
  if (!c) return;
  if (file.size > 12e6) { toast(_('Аудиофайл слишком большой для обработки (больше 12 МБ)')); return; }
  const body = h('div', null, h('p', { class: 'hint' }, _('Обрабатываю запись…')));
  const ov = sheet(_('Голосовое сообщение'), body);
  let dec;
  try { dec = await MED.decodeAudioFile(file); } catch (e) { ov.remove(); toast(_('Этот браузер не смог прочитать запись. Попробуйте «Любой файл» или другой формат.')); return; }
  if (!alive(ov)) return;
  if (dec.seconds < 0.3) { ov.remove(); toast(_('Запись слишком короткая')); return; }
  // the best quality that fits without cutting and takes at most ~5 minutes; otherwise the lowest one
  let q = VOICE_Q[0];
  for (let i = VOICE_Q.length - 1; i >= 0; i--) {
    const v = voiceVariant(dec, VOICE_Q[i].rate);
    if (!v.truncated && estimateFor(c, v.bytes.length).totalMs <= 300000) { q = VOICE_Q[i]; break; }
  }
  let url = '';
  const draw = () => {
    const v = voiceVariant(dec, q.rate);
    if (url) URL.revokeObjectURL(url);
    url = URL.createObjectURL(v.wav);
    const est = estimateNode(c, v.bytes.length);
    body.textContent = '';
    body.appendChild(h('div', { class: 'seg' }, VOICE_Q.map((o) =>
      h('button', { type: 'button', class: o === q ? 'on' : '', onclick: () => { q = o; draw(); } }, _('{0} · {1} кГц', _(o.label), (o.rate / 1000))))));
    body.appendChild(h('audio', { controls: true, src: url, class: 'pvaudio' }));
    body.appendChild(h('div', { class: 'hint' }, _('Так услышит получатель. Длительность {0} с, 4 бита на отсчёт (ADPCM), речь без музыки.', v.seconds.toFixed(1))));
    body.appendChild(est.node);
    if (v.truncated) {
      body.appendChild(h('div', { class: 'warnbox' }, _('Запись длиннее {0} с — при этом качестве она не поместится в {1}. Отправится только первые {2} с. Выберите качество «Рация», чтобы вместить больше.', v.maxSec, MED.fmtBytes(fileMax()), v.maxSec)));
    }
    body.appendChild(previewButtons(ov, v.truncated ? _('Обрезать и отправить') : _('Отправить'), () => { ov.remove(); uploadFile(chId, v.bytes, 2, 'voice.rcv', ''); }, est.ok));
  };
  draw();
}

function fileFlow(chId, file) {
  const c = chById(chId);
  if (!c) return;
  if (file.size === 0) { toast(_('Файл пустой')); return; }
  if (file.size > fileMax()) {
    toast(_('Файл {0} больше предела {1}. Для радиоканала нужно меньше: сожмите или разрежьте файл.', MED.fmtBytes(file.size), MED.fmtBytes(fileMax())));
    return;
  }
  const est = estimateNode(c, file.size);
  const body = h('div', null, h('div', { class: 'kv' }, h('span', null, _('Имя')), h('span', null, cutName(file.name))), est.node);
  const ov = sheet(_('Файл'), body);
  body.appendChild(previewButtons(ov, _('Отправить'), () => { ov.remove(); uploadFile(chId, file, 0, cutName(file.name), ''); }, est.ok));
}

// POST the bytes to the device (phone -> device over Wi-Fi is fast); the radio transfer then reports through the WebSocket.
function uploadFile(chId, data, kind, name, localUrl) {
  const blob = data instanceof Blob ? data : new Blob([data]);
  const m = { id: rid(), dir: 'out', name: S.dev.name, text: '', ts: Date.now(), st: 'uploading', up: 0, fl: { fid: '', name, size: blob.size, kind, tid: 0 } };
  if (localUrl) S.local[m.id] = localUrl;
  loadMsgs(chId).push(m);
  drawMsgs();
  const drop = (why) => {
    const a = loadMsgs(chId), i = a.indexOf(m);
    if (i >= 0) a.splice(i, 1);
    if (S.local[m.id]) { URL.revokeObjectURL(S.local[m.id]); delete S.local[m.id]; }
    saveMsgs(chId);
    drawMsgs();
    toast(why);
  };
  const x = new XMLHttpRequest();
  x.open('POST', '/up?ch=' + chId + '&kind=' + kind + '&name=' + encodeURIComponent(name) + '&cid=' + m.id);
  x.setRequestHeader('Content-Type', 'application/octet-stream');
  x.upload.onprogress = (e) => { if (e.lengthComputable) { m.up = e.loaded / e.total; updateProg(m); } };
  x.onerror = () => drop(_('Не удалось передать файл на устройство: нет связи'));
  x.ontimeout = x.onerror;
  x.timeout = 60000;
  x.onload = () => {
    let j = null;
    try { j = JSON.parse(x.responseText); } catch (e) { /* not json */ }
    if (x.status !== 200 || !j || !j.ok || !okFid(j.fid)) { drop(j && ERR[j.err] ? errText(j.err) : _('Устройство не приняло файл')); return; }
    m.fl.fid = j.fid;
    m.fl.tid = j.tid | 0;
    m.did = j.id;
    m.st = j.queued === false ? 'failed' : 'queued';
    if (m.st === 'failed') m.why = 'storage';
    // a file.prog may arrive over the WebSocket before this HTTP answer: catch up with what it already said
    const early = S.prog[j.fid];
    if (early && m.st === 'queued') {
      if (early.st === 'run') m.st = 'sent';
      else if (early.st === 'done') { m.st = 'delivered'; delete S.prog[j.fid]; }
      else if (early.st === 'failed') { m.st = 'failed'; m.why = early.why; delete S.prog[j.fid]; }
    }
    saveMsgs(chId);
    drawMsgs();
  };
  x.send(blob);
}

// ---- progress -------------------------------------------------------------
function onProg(m) {
  if (!okFid(m.fid)) return;
  const now = Date.now();
  let p = S.prog[m.fid];
  if (!p) p = S.prog[m.fid] = { done: 0, total: m.total, speed: 0, n: 0, lastT: now, lastDone: Number(m.done) || 0 };
  const done = Number(m.done) || 0;
  const dt = (now - p.lastT) / 1000;
  if (p.n > 0 && dt >= 0.4) {
    const inst = Math.max(0, done - p.lastDone) / dt;
    p.speed = p.n === 1 ? inst : p.speed * 0.75 + inst * 0.25;
    p.lastT = now;
    p.lastDone = done;
  } else if (p.n === 0) { p.lastT = now; p.lastDone = done; }
  p.n++;
  p.done = done;
  p.total = Number(m.total) || p.total;
  p.st = m.st;
  p.why = m.st === 'failed' ? String(m.why || '') : '';
  p.w = !!m.w;
  p.t = now;
  const hit = findByFid(m.fid);
  if (!hit) return;
  const x = hit.m;
  let next = x.st;
  if (m.dir === 'o') next = m.st === 'wait' ? 'queued' : (m.st === 'run' ? 'sent' : (m.st === 'done' ? 'delivered' : 'failed'));
  else next = m.st === 'done' ? 'received' : (m.st === 'failed' ? 'failed' : 'receiving');
  const whyNew = m.st === 'failed' ? String(m.why || '') : '';
  if (next !== x.st || (whyNew && whyNew !== x.why)) {
    x.st = next;
    if (whyNew) x.why = whyNew;
    saveMsgs(hit.chId);
    if (m.st === 'done' || m.st === 'failed') delete S.prog[m.fid];
    refreshMsgs();
  } else {
    updateProg(x);
  }
}

function progLine(m) {
  const p = m.fl.fid ? S.prog[m.fl.fid] : null;
  const total = m.fl.size;
  if (m.st === 'uploading') return _('загрузка на устройство {0} %', Math.round((m.up || 0) * 100));
  if (!p) return m.dir === 'out' ? _('ожидание получателя…') : _('получение…');
  if (p.st === 'wait') return _('ожидание получателя… (запрос в эфире)');
  let t = MED.fmtBytes(p.done) + ' / ' + MED.fmtBytes(total) + ' · ' + (total ? Math.floor(100 * p.done / total) : 0) + ' %';
  if (p.speed >= 1) t += _(' · {0}/с', MED.fmtBytes(Math.round(p.speed)));
  if (p.w) t += _(' · ждёт лимит эфира');
  else if (p.speed >= 1 && total > p.done) t += _(' · осталось ≈ {0}', MED.fmtDuration((total - p.done) / p.speed * 1000));
  return t;
}
function progPct(m) {
  if (m.st === 'uploading') return Math.round((m.up || 0) * 100);
  const p = m.fl.fid ? S.prog[m.fl.fid] : null;
  return p && m.fl.size ? Math.min(100, Math.floor(100 * p.done / m.fl.size)) : 0;
}

function updateProg(m) {
  const sel = m.fl.fid ? '[data-fid="' + m.fl.fid + '"]' : '[data-cid="' + m.id + '"]';
  document.querySelectorAll('.fstat' + sel).forEach((el) => {
    const t = el.querySelector('.ftext'), b = el.querySelector('.fbar > i');
    if (t) t.textContent = progLine(m);
    if (b) b.style.width = progPct(m) + '%';
  });
}

// a transfer that the device no longer reports (restart, power loss) can be continued: same transfer id, only missing chunks
function stalled(m) {
  if (m.dir !== 'out' || !m.fl || !m.fl.fid || (m.st !== 'queued' && m.st !== 'sent')) return false;
  if (!WS.open || Date.now() - (S.connAt || 0) < 5000) return false;
  const p = S.prog[m.fl.fid];
  return !p || Date.now() - p.t > 8000;
}

function resumeFile(chId, m) {
  if (!send({ t: 'file.resume', ch: chId, fid: m.fl.fid })) { toast(_('Нет связи с устройством')); return; }
  m.st = 'queued';
  m.why = '';
  delete S.prog[m.fl.fid];
  saveMsgs(chId);
  refreshMsgs();
}

function deleteFile(chId, m) {
  if (!confirm(_('Удалить файл «{0}» с устройства? Сообщение останется в истории.', m.fl.name))) return;
  if (send({ t: 'file.delete', ch: chId, fid: m.fl.fid })) { m.st = 'deleted'; saveMsgs(chId); refreshMsgs(); }
}

async function playVoice(fid) {
  try {
    const r = await fetch('/dl?id=' + fid);
    if (!r.ok) throw new Error('http');
    const dec = MED.adpcmDecode(new Uint8Array(await r.arrayBuffer()));
    if (!dec) throw new Error('format');
    S.audio[fid] = URL.createObjectURL(new Blob([MED.wavBytes(dec.samples, dec.rate)], { type: 'audio/wav' }));
    refreshMsgs();
    const a = document.querySelector('audio[data-fid="' + fid + '"]');
    if (a) a.play().catch(() => { /* the user can press play */ });
  } catch (e) { toast(_('Не удалось открыть голосовое сообщение')); }
}

function viewPhoto(src) {
  const ov = makeClosable(h('div', { class: 'overlay viewer', onclick: () => ov.remove() }, h('img', { src, alt: _('Фото') })));
  document.body.appendChild(ov);
}

// the body of a message that carries a file; names come from the radio and are only ever set as text
function fileBody(chId, m) {
  const fl = m.fl;
  const box = h('div', { class: 'fbody' });
  const have = okFid(fl.fid) && m.st !== 'deleted' && (m.dir === 'out' || m.st === 'received');
  if (fl.kind === 1) {
    const src = S.local[m.id] || (have ? '/dl?id=' + fl.fid : '');
    if (src) {
      const img = h('img', { class: 'fimg', src, alt: _('Фото'), loading: 'lazy', onclick: () => viewPhoto(src) });
      box.appendChild(img);
    } else {
      box.appendChild(h('div', { class: 'fph' }, _('Фото · {0}', MED.fmtBytes(fl.size))));
    }
  } else if (fl.kind === 2) {
    if (have && S.audio[fl.fid]) box.appendChild(h('audio', { controls: true, src: S.audio[fl.fid], 'data-fid': fl.fid, class: 'faudio' }));
    else if (have) box.appendChild(h('button', { type: 'button', class: 'btn ghost play', onclick: () => playVoice(fl.fid) }, _('▶ Голосовое · {0}', MED.fmtBytes(fl.size))));
    else box.appendChild(h('div', { class: 'fph' }, _('Голосовое · {0}', MED.fmtBytes(fl.size))));
  } else {
    const row = h('div', { class: 'ffile' }, h('span', { class: 'fico' }, icon('clip')),
      h('span', { class: 'fname' }, fl.name || _('файл')), h('span', { class: 'fsize' }, MED.fmtBytes(fl.size)));
    box.appendChild(row);
    if (have && (m.st === 'delivered' || m.st === 'received' || m.dir === 'out')) {
      box.appendChild(h('a', { class: 'flink', href: '/dl?id=' + fl.fid, download: cutName(fl.name) }, _('Сохранить')));
    }
  }
  return box;
}

function fileStatus(chId, m) {
  const wrap = h('div', { class: 'fstat', 'data-fid': m.fl.fid || '', 'data-cid': m.id });
  const live = (m.st === 'uploading' || m.st === 'receiving' || ((m.st === 'queued' || m.st === 'sent') && !stalled(m)));
  if (live) {
    wrap.appendChild(h('div', { class: 'fbar' }, h('i', { style: 'width:' + progPct(m) + '%' })));
    wrap.appendChild(h('div', { class: 'ftext' }, progLine(m)));
  } else if (m.st === 'delivered') {
    wrap.appendChild(h('div', { class: 'ftext' }, _('доставлено ✓✓')));
  } else if (m.st === 'received') {
    wrap.appendChild(h('div', { class: 'ftext' }, _('получено')));
  } else if (m.st === 'deleted') {
    wrap.appendChild(h('div', { class: 'ftext' }, _('файл удалён с устройства')));
  } else if (m.st === 'failed' || stalled(m)) {
    const why = m.st === 'failed' ? (WHYF[m.why] ? _(WHYF[m.why]) : (m.dir === 'in' ? _('приём не завершён') : _('не доставлено'))) : _('передача прервана');
    wrap.appendChild(h('div', { class: 'ftext bad' }, why));
    if (m.dir === 'out' && okFid(m.fl.fid) && m.why !== 'corrupt') {
      wrap.appendChild(h('button', { type: 'button', class: 'linkbtn', onclick: () => resumeFile(chId, m) }, _('продолжить передачу')));
    }
  }
  if (okFid(m.fl.fid) && (m.st === 'delivered' || m.st === 'received' || (m.dir === 'out' && m.st === 'failed'))) {
    wrap.appendChild(h('button', { type: 'button', class: 'linkbtn', onclick: () => deleteFile(chId, m) }, _('удалить файл')));
  }
  return wrap;
}

function shareSheet(c) {
  const code = shareCode(c);
  const link = joinLink(c);
  const input = h('input', { type: 'text', readonly: true, value: code, onclick: (e) => e.target.select() });
  const qr = h('div', { class: 'qr' });
  try { qr.appendChild(window.RCQR.toSvg(link)); } catch (e) { qr.appendChild(h('p', { class: 'hint' }, _('QR-код не построился, используйте код ниже.'))); }
  sheet(_('Поделиться каналом'), [
    qr,
    h('p', { class: 'hint' }, _('Новый участник подключает телефон к Wi-Fi своего устройства RadioChat и наводит на QR камеру: откроется страница входа. Если ссылка не открылась, скопируйте код и вставьте его в «Войти по коду».')),
    h('p', { class: 'hint' }, c.lock ? _('В QR и коде только открытые параметры: ID, имя, частота, скорость, мощность, соль и контрольное значение пароля. Пароля там нет: передайте его отдельно (лично или другим каналом связи). Контрольное значение позволяет подбирать пароль офлайн, поэтому слабый пароль защищает слабо.')
      : _('В QR и коде только открытые параметры: ID, имя, частота, скорость, мощность. Пароля там нет: передайте его отдельно (лично или другим каналом связи). Канал без пароля не шифрует: прочитать сообщения может любой, кто знает ID и параметры.')),
    field(_('Код канала'), input),
    h('div', { class: 'btns' }, h('button', { class: 'btn', type: 'button', onclick: () => copyText(code) }, _('Копировать код')),
      h('button', { class: 'btn ghost', type: 'button', onclick: () => copyText(link) }, _('Копировать ссылку')))
  ]);
}

// ---------------------------------------------------------------------------
// view: create / join channel
// ---------------------------------------------------------------------------
function passFields(model, keyA, keyB, hint) {
  return [
    field(_('Пароль канала'), h('input', { type: 'password', autocomplete: 'new-password', placeholder: _('от 8 символов или пусто'), value: model[keyA],
      oninput: (e) => { model[keyA] = e.target.value; } }), hint),
    field(_('Повторите пароль'), h('input', { type: 'password', autocomplete: 'new-password', value: model[keyB],
      oninput: (e) => { model[keyB] = e.target.value; } }))
  ];
}
// '' = ok; null = the user declined the open channel; otherwise an error text
function passCheckCreate(model, keyA, keyB) {
  if (!model[keyA] && !model[keyB]) {
    return confirm(_('Канал без пароля не шифрует сообщения: их прочитает любой, кто знает ID и радиопараметры. Создать открытый канал?')) ? '' : null;
  }
  return passProblem(model[keyA], model[keyB]);
}
const BUSY_TEXT = N_('Вычисляю ключ… (до ~10 с)');

function viewNew() {
  setBar({ title: S.form.tab === 'dm' ? _('Личный чат') : _('Новый канал'), back: '#/chats' });
  setTabs(null);
  const f = S.form;
  const region = regionOf(S.dev.region);
  const tabBtn = (id, label) => h('button', { type: 'button', class: f.tab === id ? 'on' : '', onclick: () => { f.tab = id; render(); } }, label);
  const seg = h('div', { class: 'seg' }, tabBtn('create', _('Канал')), tabBtn('dm', _('Личный чат')), tabBtn('join', _('Войти по коду')));
  const body = h('div');
  const busy = S.busy === 'ch.create' || S.busy === 'ch.join';
  const armBusy = (name) => { S.busy = name; render(); setTimeout(() => { if (S.busy === name) { S.busy = ''; render(); } }, 40000); };

  if (f.tab === 'create' || f.tab === 'dm') {
    const dm = f.tab === 'dm';
    const rf = radioFields(f, S.dev.region);
    body.appendChild(h('div', { class: 'card' },
      dm ? h('p', null, _('Личный чат — закрытый канал для двоих со своим паролем: в нём по умолчанию включены «прочитано» и «печатает…». Создайте его, покажите собеседнику QR и назовите пароль лично.')) : null,
      field(dm ? _('Имя собеседника') : _('Название'), textInput(f, 'name', { maxlength: 32, placeholder: dm ? _('Например, Аня') : _('Например, Семья') }),
        dm ? _('Видно только вам, на этом телефоне. Собеседник увидит в списке ваше имя.') : null),
      rf,
      passFields(f, 'pass', 'pass2', _('Из пароля делается ключ шифрования AES-256. Пароль по радио не передаётся и на устройстве не хранится; восстановить его нельзя.')),
      h('p', null, _('Регион: {0}', region.name))));
    body.appendChild(h('button', { class: 'btn block', type: 'button', disabled: busy, onclick: () => {
      const name = f.name.trim();
      if (!name || byteLen(name) > 32) { toast(errText('bad_name')); return; }
      const p = rf.getParams();
      const err = checkChannel(region, p.freq, p.rate, p.power);
      if (err) { toast(err); return; }
      let pc;
      if (dm) pc = f.pass || f.pass2 ? passProblem(f.pass, f.pass2) : _('Личный чат нужен с паролем: без него его прочитает любой, кто знает ID и параметры.');
      else pc = passCheckCreate(f, 'pass', 'pass2');
      if (pc === null) return;
      if (pc) { toast(pc); return; }
      // a personal chat is named after ME on the wire (the other side sees who invited them); the name typed here stays on this phone
      const req = { t: 'ch.create', name: dm ? (S.dev.name || 'RadioChat') : name, freq: p.freq, rate: p.rate, power: p.power };
      if (dm) req.dm = true;
      if (f.pass) req.pass = f.pass;
      if (send(req)) { S.pendingAlias = dm ? name : ''; if (f.pass) armBusy('ch.create'); } else toast(_('Нет связи с устройством'));
    } }, busy ? _(BUSY_TEXT) : (dm ? _('Создать личный чат') : _('Создать канал'))));
  } else {
    const info = h('div');
    const refreshJoin = () => {
      info.textContent = '';
      const o = parseCode(f.code);
      if (!o) { if (f.code.trim()) info.appendChild(h('p', { class: 'hint' }, _('Код не распознан'))); return; }
      const pw = o.lock ? _('с паролем') : _('без пароля');
      info.appendChild(h('div', { class: 'chosen' }, o.dm ? _('Личный чат с «{0}» · {1} МГц · {2} бит/с · {3}', o.name, fmtMHz(o.freq), o.rate, pw)
        : _('Канал «{0}» · {1} МГц · {2} бит/с · {3}', o.name, fmtMHz(o.freq), o.rate, pw)));
      if (o.lock) {
        info.appendChild(field(_('Пароль канала'), h('input', { type: 'password', autocomplete: 'off', value: f.jpass, oninput: (e) => { f.jpass = e.target.value; } }),
          _('Пароль вам сообщает тот, кто создал канал.')));
      }
    };
    body.appendChild(h('div', { class: 'card' },
      field(_('Код канала'), h('textarea', { rows: 4, placeholder: 'rc2.…', oninput: (e) => { f.code = e.target.value; refreshJoin(); }, value: f.code }),
        _('Код (или ссылку из QR) присылает тот, кто создал канал. Пароля в нём нет.')),
      info));
    refreshJoin();
    body.appendChild(h('button', { class: 'btn block', type: 'button', disabled: busy, onclick: () => {
      const o = parseCode(f.code);
      if (!o) { toast(_('Код не распознан')); return; }
      if (!textOk(o.name)) { toast(errText('bad_name')); return; }
      const req = { t: 'ch.join', id: o.id, name: o.name, freq: o.freq, rate: o.rate, power: o.power };
      if (o.dm) req.dm = true;
      if (o.lock) {
        if (passLen(f.jpass) < 8 || byteLen(f.jpass) > 64) { toast(errText('weak_pass')); return; }
        req.salt = o.salt; req.kcv = o.kcv; req.pass = f.jpass;
      }
      if (send(req)) { if (o.lock) armBusy('ch.join'); } else toast(_('Нет связи с устройством'));
    } }, busy ? _(BUSY_TEXT) : _('Войти в канал')));
  }
  setView(h('div', { class: 'page' }, seg, body));
}
function textOk(s) { return s.trim().length > 0 && byteLen(s) <= 32 && !/[\u0000-\u001f\u007f]/.test(s); }

// ---------------------------------------------------------------------------
// view: profile
// ---------------------------------------------------------------------------
function viewProfile() {
  setBar({ title: _('Профиль') });
  setTabs('profile');
  const m = { name: S.dev.name };
  const av = h('div', { class: 'avatar' }, (Array.from(S.dev.name)[0] || '?').toUpperCase());
  av.style.background = 'hsl(' + hue(S.dev.id) + ',45%,38%)';
  av.style.margin = '0 auto 8px';
  av.style.width = av.style.height = '72px';
  av.style.fontSize = '30px';
  setView(h('div', { class: 'page' },
    h('div', { class: 'card' }, av,
      field(_('Имя'), textInput(m, 'name', { maxlength: 32 }), _('Так вас видят другие участники каналов.')),
      h('button', { class: 'btn block', type: 'button', onclick: () => {
        const n = m.name.trim();
        if (!textOk(n)) { toast(errText('bad_name')); return; }
        send({ t: 'cfg.set', name: n });
      } }, _('Сохранить'))),
    h('div', { class: 'card' }, h('h3', null, _('Устройство')),
      kv(_('ID устройства'), S.dev.id), kv('Wi-Fi', S.dev.ssid), kv(_('Плата'), S.dev.boardName), kv(_('Прошивка'), S.dev.fw))));
}
function kv(k, v) { return h('div', { class: 'kv' }, h('span', null, k), h('span', null, v)); }

// ---------------------------------------------------------------------------
// view: radio diagnostics
// ---------------------------------------------------------------------------
function radioPanel() {
  const st = S.status;
  const rd = st && st.radio ? st.radio : null;
  const ready = !!(rd && rd.ready);
  const c = chById(S.dev.sel);
  const dash = '—';
  const heard = !!(rd && (rd.rssi !== 0 || rd.lqi !== 0));
  const used = rd ? rd.dutyUsed : 0, budget = rd ? rd.dutyBudget : 0;
  const pct = budget ? Math.min(100, Math.round(used / budget * 100)) : 0;
  const meter = h('div', { class: 'meter', role: 'img', 'aria-label': _('Занятость эфира за час: {0} %', pct) }, h('i', { class: pct >= 80 ? 'hot' : '', style: 'width:' + pct + '%' }));
  const panel = h('div');
  panel.appendChild(h('div', { class: 'card' }, h('h3', null, _('Радиоканал')),
    kv(_('Радиомодуль'), ready ? _('работает') : (rd ? _('ошибка {0}', rd.err) : dash)),
    kv(_('Канал'), c ? c.name : dash),
    kv(_('Шифрование'), c ? (c.lock ? _('AES-256-GCM, пароль') : _('нет пароля (открытый)')) : dash),
    kv(_('Частота'), ready ? _('{0} МГц', fmtMHz(rd.freq)) : (c ? _('{0} МГц', fmtMHz(c.freq)) : dash)),
    kv(_('Скорость'), c ? _('{0} бит/с', c.rate) : dash),
    kv(_('Мощность'), c ? _('{0} дБм', c.power) : dash),
    kv(_('RSSI последнего пакета'), ready && heard ? _('{0} дБм', rd.rssi) : dash),
    kv(_('LQI последнего пакета'), ready && heard ? String(rd.lqi) : dash),
    kv(_('Пакетов отправлено'), ready ? String(rd.sent) : dash),
    kv(_('Пакетов принято'), ready ? String(rd.recv) : dash),
    kv(_('Сообщений потеряно'), ready ? String(rd.lost) : dash),
    kv(_('Повторных передач'), ready ? String(rd.retries) : dash)));
  panel.appendChild(h('div', { class: 'card' }, h('h3', null, _('Эфирное время (лимит региона)')),
    kv(_('Использовано за час'), ready ? _('{0} из {1} с', (used / 1000).toFixed(1), Math.round(budget / 1000)) : dash),
    ready ? meter : null,
    h('p', null, _('Когда лимит выбран, устройство само откладывает передачу; сообщения ждут до 10 минут.'))));
  panel.appendChild(h('div', { class: 'card' }, h('h3', null, _('Отбракованные пакеты')),
    kv(_('Не прошли CRC (помехи)'), ready ? String(rd.crc) : dash),
    kv(_('Не прошли проверку подлинности'), ready ? String(rd.auth) : dash),
    kv(_('Отброшены как повторы'), ready ? String(rd.replays) : dash),
    h('p', null, _('Проверка подлинности не проходит у чужих сетей на той же частоте, при неверном пароле и у повреждённых пакетов.'))));
  panel.appendChild(h('div', { class: 'card' }, h('h3', null, _('Устройство')),
    kv(_('Аптайм'), st ? fmtUp(st.up) : dash),
    kv(_('Свободная память'), st ? _('{0} КБ', Math.round(st.heap / 1024)) : dash),
    kv(_('Телефонов в Wi-Fi'), st ? String(st.clients) : dash),
    kv(_('Регион'), (regionOf(S.dev.region) || { name: S.dev.region }).name)));
  panel.appendChild(h('div', { class: 'card' }, h('h3', null, _('Как читать галочки')),
    h('p', null, _('«✓» — все части сообщения переданы в эфир. Это ещё не доставка.')),
    h('p', null, _('«✓✓» — получатель прислал подтверждение (ACK). В канале с несколькими участниками это значит, что получил минимум один.')),
    h('p', null, _('Синие «✓✓» — получатель открыл чат (если в нём включены отметки «прочитано»). Такая отметка — отдельный короткий пакет, она может потеряться; тогда галочки остаются серыми, хотя сообщение прочитано.')),
    h('p', null, _('«нет подтверждения» — после нескольких повторов ответа нет. Сообщение при этом могло дойти, а потерялось только подтверждение.'))));
  return panel;
}
function viewRadio() {
  setBar({ title: _('Радио'), sub: _('диагностика') });
  setTabs('radio');
  const wrap = h('div', { class: 'page', id: 'radio-panel' });
  const b = radioBanner();
  if (b) { b.style.margin = '0 0 12px'; wrap.appendChild(b); }
  wrap.appendChild(radioPanel());
  setView(wrap);
}
function updateLive() {
  if (!S.dev) return;
  if (route().name !== 'radio') return;
  const w = $('#radio-panel');
  if (!w) return;
  const old = w.lastChild;
  const fresh = radioPanel();
  if (old) w.replaceChild(fresh, old); else w.appendChild(fresh);
}

// ---------------------------------------------------------------------------
// view: settings
// ---------------------------------------------------------------------------
function viewSettings() {
  setBar({ title: _('Настройки') });
  setTabs('settings');
  const pw = { v: '' };
  const themeBtn = (val, label) => h('button', { type: 'button', class: S.theme === val ? 'on' : '', onclick: () => {
    S.theme = val; store.set('rc.theme', val); applyTheme(val); render();
  } }, label);

  const onOff = (key, label, hint) => h('div', { class: 'switchrow' },
    h('div', null, h('div', null, label), hint ? h('div', { class: 'hint' }, hint) : null),
    h('button', { type: 'button', class: 'switch' + (prefs[key] ? ' on' : ''), role: 'switch', 'aria-checked': prefs[key] ? 'true' : 'false', 'aria-label': label,
      onclick: () => { setPref(key, !prefs[key]); if (key === 'anim') applyAnim(); render(); } }, h('i')));
  const langOpts = [{ value: 'auto', label: _('Как на телефоне') }].concat(window.RCI18n.LANGS.map((l) => ({ value: l.id, label: l.name })));

  setView(h('div', { class: 'page' },
    h('div', { class: 'card' }, h('h3', null, _('Язык')),
      field(_('Язык интерфейса'), selectInput(langOpts, prefs.lang, (v) => { setLanguage(v); }),
        _('Переключается сразу, без перезагрузки. Тексты сообщений и имена не переводятся: они приходят по радио как есть.'))),
    h('div', { class: 'card' }, h('h3', null, _('Тема')),
      h('div', { class: 'seg', style: 'margin:0' }, themeBtn('auto', _('Авто')), themeBtn('light', _('Светлая')), themeBtn('dark', _('Тёмная')))),
    h('div', { class: 'card' }, h('h3', null, _('Анимации и уведомления')),
      onOff('anim', _('Плавные анимации'), _('Отключаются сами, если в телефоне включено «уменьшить движение».')),
      onOff('sound', _('Звук нового сообщения'), _('Короткий сигнал, пока страница открыта.')),
      onOff('vibrate', _('Вибрация'), _('Системные уведомления браузера по http://192.168.4.1 невозможны: сигнал и вибрация работают только при открытой странице.'))),
    h('div', { class: 'card' }, h('h3', null, _('Приватность: «прочитано» и «печатает…»')),
      h('p', null, _('Это дополнительные радиопакеты. Они расходуют законный лимит эфира, а их наличие видно любому, кто слушает частоту (содержимое зашифровано, но факт «такая-то станция сейчас печатает или прочитала» — нет). Поэтому в каналах они выключены, а в личных чатах включены; меняется в меню каждого чата.'))),
    h('div', { class: 'card' }, h('h3', null, _('Радио-регион')),
      field(_('Регион'), selectInput(S.dev.regions.map((r) => ({ value: r.id, label: r.name })), S.dev.region, (v) => { send({ t: 'cfg.set', region: v }); })),
      h('p', null, _('Задаёт разрешённые поддиапазоны, мощность и лимит занятости эфира. Соблюдение законов вашей страны — ваша ответственность.'))),
    h('div', { class: 'card' }, h('h3', null, _('Пароль Wi-Fi точки доступа')),
      field(_('Новый пароль'), textInput(pw, 'v', { placeholder: _('8–32 символа'), maxlength: 32 }), _('Сейчас пароль показан на экране устройства (долгое нажатие).')),
      h('button', { class: 'btn block', type: 'button', onclick: () => {
        if (!/^[\x21-\x7e]{8,32}$/.test(pw.v)) { toast(errText('bad_pass')); return; }
        if (confirm(_('Устройство перезапустится, телефон отключится от сети. Продолжить?'))) send({ t: 'cfg.set', apPassword: pw.v });
      } }, _('Сменить и перезапустить'))),
    h('div', { class: 'card' }, h('h3', null, _('Ярлык на главном экране')),
      h('p', null, _('Это не PWA: Service Worker не работает по http://192.168.4.1, поэтому оффлайн-кэша и установки нет. Зато ярлык есть: в Chrome откройте меню ⋮ → «Добавить на главный экран» (или «Установить приложение»).'))),
    h('div', { class: 'card' }, h('h3', null, _('Данные')),
      h('button', { class: 'btn ghost block', type: 'button', onclick: () => {
        if (!confirm(_('Удалить историю сообщений, сохранённую в этом браузере? На устройстве она останется.'))) return;
        Object.keys(S.msgs).forEach((id) => { delete S.msgs[id]; });
        S.dev.channels.forEach((c) => store.del('rc.m.' + c.id));
        toast(_('История очищена'));
      } }, _('Очистить историю на телефоне')),
      h('div', { class: 'btns' }, h('button', { class: 'btn danger', type: 'button', onclick: () => {
        if (confirm(_('Сбросить устройство к заводским настройкам? Каналы, ключи, история и настройки будут удалены.'))) send({ t: 'factory.reset', confirm: true });
      } }, _('Сброс устройства')))),
    h('div', { class: 'card' }, h('h3', null, _('О программе')),
      kv('RadioChat', S.dev.fw), kv(_('Плата'), S.dev.boardName))));
}

// ---------------------------------------------------------------------------
// view: first run wizard
// ---------------------------------------------------------------------------
function viewSetup() {
  setBar({ title: _('Первый запуск') });
  setTabs(null);
  if (!S.wiz) {
    S.wiz = { step: 0, busy: false, name: S.dev.name, apw: '', region: S.dev.region,
      ch: { name: _('Основной'), freqSel: '', freqCustom: '', rate: 4800, power: 10, pass: '', pass2: '' } };
  }
  const w = S.wiz;
  const region = regionOf(w.region);
  const steps = h('div', { class: 'steps' }, [0, 1, 2, 3].map((i) => h('i', { class: i <= w.step ? 'on' : '' })));
  const body = h('div', { class: 'card' });
  let rf = null;

  if (w.step === 0) {
    body.append(h('h3', null, _('1. Как вас зовут?')), h('p', null, _('Имя увидят участники ваших каналов.')),
      field(_('Имя'), textInput(w, 'name', { maxlength: 32 })));
  } else if (w.step === 1) {
    body.append(h('h3', null, '2. Wi-Fi'), h('p', null, _('Сеть {0} защищена случайным паролем, он написан на экране устройства. Можно оставить его или задать свой — тогда устройство перезапустится.', S.dev.ssid)),
      field(_('Новый пароль (необязательно)'), textInput(w, 'apw', { maxlength: 32, placeholder: _('оставить текущий') }), _('8–32 символа, без пробелов.')));
  } else if (w.step === 2) {
    body.append(h('h3', null, _('3. Радио')), h('p', null, _('Выберите регион: от него зависят разрешённые частоты и мощность.')),
      field(_('Регион'), selectInput(S.dev.regions.map((r) => ({ value: r.id, label: r.name })), w.region, (v) => { w.region = v; w.ch.freqSel = ''; render(); })),
      h('p', null, _('Поддиапазоны: {0}.', region.bands.map((b) => _('{0}–{1} МГц ({2} %, ≤ {3} дБм)', fmtMHz(b.min), fmtMHz(b.max), (b.duty / 10), b.dbm)).join('; '))),
      h('p', null, _('Это моё прочтение ограничений ЕС, а не юридическая консультация: проверьте правила своей страны.')));
  } else {
    rf = radioFields(w.ch, w.region);
    body.append(h('h3', null, _('4. Первый канал')),
      field(_('Название'), textInput(w.ch, 'name', { maxlength: 32 })), rf,
      ...passFields(w.ch, 'pass', 'pass2', _('Пароль включает шифрование AES-256. Пустой пароль — открытый канал: его читает любой, кто знает ID и параметры.')));
  }

  const back = h('button', { class: 'btn ghost', type: 'button', disabled: w.step === 0, onclick: () => { w.step--; render(); } }, _('Назад'));
  const next = h('button', { class: 'btn', type: 'button', disabled: w.busy, onclick: () => {
    if (w.step === 0 && !textOk(w.name)) { toast(errText('bad_name')); return; }
    if (w.step === 1 && w.apw && !/^[\x21-\x7e]{8,32}$/.test(w.apw)) { toast(errText('bad_pass')); return; }
    if (w.step < 3) { w.step++; render(); return; }
    const p = rf.getParams();
    const cn = w.ch.name.trim();
    if (!textOk(cn)) { toast(errText('bad_name')); return; }
    const err = checkChannel(region, p.freq, p.rate, p.power);
    if (err) { toast(err); return; }
    const pc = passCheckCreate(w.ch, 'pass', 'pass2');
    if (pc === null) return;
    if (pc) { toast(pc); return; }
    const chan = { name: cn, freq: p.freq, rate: p.rate, power: p.power };
    if (w.ch.pass) chan.pass = w.ch.pass;
    w.busy = true;
    send({ t: 'setup.finish', name: w.name.trim(), region: w.region, apPassword: w.apw, channel: chan });
    render();
  } }, w.busy ? _(BUSY_TEXT) : (w.step < 3 ? _('Далее') : _('Готово')));
  setView(h('div', { class: 'page' }, steps, body, h('div', { class: 'btns' }, back, next)));
}

// ---------------------------------------------------------------------------
// language, animations, exports for chat.js, start
// ---------------------------------------------------------------------------
function applyAnim() { document.documentElement.setAttribute('data-anim', animOn() ? 'on' : 'off'); }

async function setLanguage(pref) {
  setPref('lang', pref);
  await window.RCI18n.use(pref);
  document.documentElement.classList.add('relang');            // a short cross-fade instead of a hard cut
  render();
  setOnline(WS.open);
  setTimeout(() => document.documentElement.classList.remove('relang'), 260);
}

Object.assign(RC, {
  S, WS, prefs, setPref, savePrefs, store, h, add, $, icon, toast, send, sheet, makeClosable, alive, animOn, field, kv, textInput, selectInput,
  chById, regionOf, loadMsgs, saveMsgs, route, render, setBar, setTabs, setView, radioBanner, avatar, hue, rid, byteLen, fmtMHz, fmtTime, copyText,
  errText, whyText, fileBody, fileStatus, fileLabel, attachSheet, shareSheet, stalled, resumeFile, deleteFile, totalUnread, pad2, MED
});

function start() {
  window.RCI18n.use(prefs.lang).then(() => {
    applyTheme(S.theme);
    applyAnim();
    window.addEventListener('hashchange', () => { $('#view').style.overflow = ''; render(); });
    render();
    wsConnect();
  });
}
if (document.readyState === 'loading') document.addEventListener('DOMContentLoaded', start); else start();

})();
