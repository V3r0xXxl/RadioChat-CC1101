/* RadioChat chat screens: chat list, one chat, contacts. Needs app.js (window.RC), i18n.js and emoji.js.
 * What a chat can do is limited by the radio: no edit / delete for everybody, no calls, no video, no stickers or GIFs;
 * "read" and "typing" are optional radio packets (see firmware/src/envelope.h). */
'use strict';
(() => {
const RC = window.RC;
const _ = window.RC_T;
const { S, WS, prefs, setPref, savePrefs, h, $, icon, toast, send, sheet, alive, animOn, field, chById, loadMsgs, saveMsgs, route, render,
  setBar, setTabs, setView, radioBanner, hue, rid, byteLen, fmtMHz, fmtTime, copyText, whyText, fileBody, fileStatus, fileLabel, attachSheet, shareSheet,
  stalled, totalUnread } = RC;
const EMO = window.RCEmoji;

const TYPING_SHOW_MS = 6500;        // "typing" disappears this long after the last packet
const TYPING_SEND_MS = 3000;        // the phone asks the device at most this often; the device limits it further
const ST_MAP = ['queued', 'sent', 'delivered', 'failed', 'receiving', 'received', 'failed', 'deleted'];

// ---------------------------------------------------------------------------
// small helpers
// ---------------------------------------------------------------------------
const textLimit = (reply) => (reply ? (S.dev.maxReply || 193) : (S.dev.maxText || 199));
const chTitle = (c) => prefs.alias[c.id] || c.name;
const personName = (from, name) => prefs.nick[from] || name || String(from || '').slice(-4);
const isMuted = (id) => prefs.mutes.includes(id);
const isPinned = (id) => prefs.pins.includes(id);
const visible = () => document.visibilityState !== 'hidden';

function dayKey(ts) { const d = new Date(ts); return d.getFullYear() * 400 + d.getMonth() * 32 + d.getDate(); }
function dayLabel(ts) {
  const now = Date.now();
  if (dayKey(ts) === dayKey(now)) return _('Сегодня');
  if (dayKey(ts) === dayKey(now - 86400000)) return _('Вчера');
  const opt = new Date(ts).getFullYear() === new Date(now).getFullYear() ? { day: 'numeric', month: 'long' } : { day: 'numeric', month: 'long', year: 'numeric' };
  return new Date(ts).toLocaleDateString(window.RCI18n.locale(), opt);
}
function listTime(ts) {
  if (!ts) return '';
  if (dayKey(ts) === dayKey(Date.now())) return fmtTime(ts);
  if (dayKey(ts) === dayKey(Date.now() - 86400000)) return _('Вчера');
  return new Date(ts).toLocaleDateString(window.RCI18n.locale(), { day: 'numeric', month: 'short' });
}
function agoText(sec) {
  if (sec < 90) return _('слышно только что');
  if (sec < 5400) return _('слышно {0} мин назад', Math.round(sec / 60));
  if (sec < 172800) return _('слышно {0} ч назад', Math.round(sec / 3600));
  return _('слышно {0} д назад', Math.round(sec / 86400));
}
function snippet(m, n) {
  let t = m.fl ? fileLabel(m) : String(m.text || '').replace(/\s+/g, ' ');
  if (t.length > (n || 80)) t = t.slice(0, (n || 80) - 1) + '…';
  return t;
}

function avatarFor(c) {
  const a = h('div', { class: 'avatar' + (c.dm ? ' dm' : '') }, c.dm ? icon('user') : (Array.from(chTitle(c))[0] || '?').toUpperCase());
  a.style.background = 'hsl(' + hue(c.id) + ',45%,38%)';
  if (!c.dm) a.firstChild && 0;
  return a;
}
function avatarPerson(id, name) {
  const a = h('div', { class: 'avatar dm' }, (Array.from(personName(id, name))[0] || '?').toUpperCase());
  a.style.background = 'hsl(' + hue(id) + ',45%,38%)';
  return a;
}

// short beep + vibration for a new message while the page is open
let audioCtx = null;
function alertUser() {
  if (prefs.vibrate && navigator.vibrate) { try { navigator.vibrate(30); } catch (e) { /* ignored */ } }
  if (!prefs.sound) return;
  try {
    audioCtx = audioCtx || new (window.AudioContext || window.webkitAudioContext)();
    const o = audioCtx.createOscillator(), g = audioCtx.createGain();
    o.type = 'sine'; o.frequency.value = 880;
    g.gain.setValueAtTime(0.0001, audioCtx.currentTime);
    g.gain.exponentialRampToValueAtTime(0.12, audioCtx.currentTime + 0.02);
    g.gain.exponentialRampToValueAtTime(0.0001, audioCtx.currentTime + 0.18);
    o.connect(g); g.connect(audioCtx.destination);
    o.start(); o.stop(audioCtx.currentTime + 0.2);
  } catch (e) { /* the browser may block sound until the first tap */ }
}

// ---------------------------------------------------------------------------
// history from the device, incoming events
// ---------------------------------------------------------------------------
function recomputeUnread() {
  (S.dev ? S.dev.channels : []).forEach((c) => {
    S.unread[c.id] = loadMsgs(c.id).filter((m) => m.dir === 'in' && m.u).length;
  });
}

// Merge the device history into the phone's list. The device is the authority for what it knows;
// messages that are still on their way from this phone are kept.
function applyHist(chId, list) {
  const old = loadMsgs(chId);
  const byId = {};
  old.forEach((x) => { byId[x.id] = x; });
  const res = list.map((m) => {
    const out = m.d === 'o';
    const n = { id: out && m.c ? String(m.c) : 'd' + m.i, did: m.i, dir: out ? 'out' : 'in', from: out ? S.dev.id : String(m.f || ''), name: String(m.n || ''),
      text: String(m.t || ''), ts: m.ts > 0 ? m.ts : 0 };
    if (Number(m.mid) > 0) n.mid = Number(m.mid);
    if (m.rf && typeof m.rf === 'object' && m.rf.f && Number(m.rf.m) > 0) n.rf = { f: String(m.rf.f), m: Number(m.rf.m) };
    if (m.rx && typeof m.rx === 'object') {
      n.rx = {};
      Object.keys(m.rx).forEach((k) => { const v = Number(m.rx[k]); if (v >= 1 && v <= EMO.REACT.length) n.rx[k] = v; });
    }
    if (Number(m.rd) > 0) n.rd = Number(m.rd);
    if (!out && m.u) n.u = true;
    if (m.fl && typeof m.fl === 'object') n.fl = { fid: String(m.fl.f || ''), name: String(m.fl.n || ''), size: Number(m.fl.z) || 0, kind: Number(m.fl.k) || 0, tid: Number(m.fl.x) || 0 };
    const o = byId[n.id];
    if (n.fl) {
      n.st = ST_MAP[m.s] || (out ? 'sent' : 'received');
      if (o && o.why && n.st === 'failed') n.why = o.why;
      return n;
    }
    if (out) {
      n.st = ST_MAP[m.s] || 'sent';
      if (n.st === 'queued') {                    // the device never learned that it went out: only trust a live local state
        if (o && o.st !== 'failed') n.st = o.st; else { n.st = 'failed'; n.why = 'lost'; }
      }
      if (o && o.why && n.st === 'failed') n.why = o.why;
    }
    return n;
  });
  old.forEach((x) => {
    if (x.dir === 'out' && !x.did && !x.fl && (x.st === 'queued' || x.st === 'sending' || x.st === 'failed') && !res.some((r) => r.id === x.id)) res.push(x);
  });
  S.msgs[chId] = res;
  saveMsgs(chId);
}

function ensureHist() {
  if (!WS.open || !S.dev) return;
  const r = route();
  const want = [];
  if (r.name === 'chat' && chById(r.arg)) want.push(r.arg);
  S.dev.channels.forEach((c) => { if (!want.includes(c.id)) want.push(c.id); });     // every chat: needed for unread counts and previews
  want.forEach((id) => {
    if (S.histOk[id]) return;
    S.histOk[id] = true;
    send({ t: 'hist.get', ch: id });
  });
}

function findMsg(chId, from, mid) {
  if (!from || !mid) return null;
  const arr = loadMsgs(chId);
  for (let i = arr.length - 1; i >= 0; i--) if (arr[i].mid === mid && arr[i].from === from) return arr[i];
  return null;
}

function refreshAll() {
  const r = route();
  if (r.name === 'chats') renderList(); else if (r.name === 'chat') redraw();
  if (['chats', 'contacts', 'radio', 'profile', 'settings'].includes(r.name)) setTabs(r.name);
}

function typingClear(chId, from) {
  const t = S.typing && S.typing[chId];
  if (t && t[from]) { delete t[from]; updateTyping(); }
}

function onIncoming(m) {
  if (!chById(m.ch)) return;
  const arr = loadMsgs(m.ch);
  if (m.id && arr.some((x) => x.did === m.id)) return;
  const ts = m.ts > 0 ? m.ts : Date.now();
  const r = route();
  const here = r.name === 'chat' && r.arg === m.ch && visible();
  const rf = m.rf && m.rf.f && Number(m.rf.m) > 0 ? { f: String(m.rf.f), m: Number(m.rf.m) } : null;
  if (m.fl && typeof m.fl === 'object' && !m.own) {
    const fl = { fid: String(m.fl.f || ''), name: String(m.fl.n || ''), size: Number(m.fl.z) || 0, kind: Number(m.fl.k) || 0, tid: Number(m.fl.x) || 0 };
    arr.push({ id: 'd' + m.id, did: m.id, dir: 'in', from: String(m.from || ''), name: String(m.name || ''), text: '', ts, st: 'receiving', fl, u: !here });
  } else if (m.own) {   // sent from another phone connected to this same device
    arr.push({ id: String(m.cid || 'd' + m.id), did: m.id, dir: 'out', from: S.dev.id, name: String(m.name || ''), text: String(m.text || ''), ts, st: 'queued', rf: rf || undefined });
  } else {
    const n = { id: 'd' + m.id, did: m.id, dir: 'in', from: String(m.from || ''), name: String(m.name || ''), text: String(m.text || ''), ts, u: !here };
    if (Number(m.mid) > 0) n.mid = Number(m.mid);
    if (rf) n.rf = rf;
    arr.push(n);
    typingClear(m.ch, n.from);
    if (!here) {
      if (!isMuted(m.ch)) alertUser();
      if (!(r.name === 'chat' && r.arg === m.ch)) banner(m.ch, n);
    }
  }
  saveMsgs(m.ch);
  recomputeUnread();
  refreshAll();
  if (here) markSeen(m.ch);
}

function onStatus(m) {
  Object.keys(S.msgs).forEach((id) => {
    S.msgs[id].forEach((x) => {
      if (x.dir === 'out' && x.id === m.cid) { x.st = m.st; x.why = m.reason || ''; saveMsgs(id); }
    });
  });
  refreshAll();
}

function onMid(m) {
  Object.keys(S.msgs).forEach((id) => {
    S.msgs[id].forEach((x) => { if (x.dir === 'out' && x.id === m.cid) { x.mid = Number(m.mid) || 0; saveMsgs(id); } });
  });
  refreshAll();
}

function applyReaction(chId, tf, tm, by, code) {
  const t = findMsg(chId, tf, tm);
  if (!t) return;
  if (!t.rx) t.rx = {};
  if (code >= 1 && code <= EMO.REACT.length) t.rx[by] = code; else delete t.rx[by];
  if (!Object.keys(t.rx).length) delete t.rx;
  saveMsgs(chId);
}

function onReaction(m) {
  if (!chById(m.ch)) return;
  applyReaction(m.ch, String(m.f || ''), Number(m.m) || 0, String(m.by || ''), Number(m.e) || 0);
  refreshAll();
}

// Somebody has read our message `m.m` and everything of ours before it.
function onRead(m) {
  if (!chById(m.ch)) return;
  const arr = loadMsgs(m.ch);
  let at = -1;
  arr.forEach((x, i) => { if (x.dir === 'out' && x.mid === Number(m.m)) at = i; });
  for (let i = 0; i <= at; i++) {
    const x = arr[i];
    if (x.dir !== 'out') continue;
    x.rdBy = x.rdBy || [];
    if (!x.rdBy.includes(m.by)) { x.rdBy.push(m.by); x.rd = (x.rd || 0) + 1; }
  }
  saveMsgs(m.ch);
  refreshAll();
}

function onTyping(m) {
  if (!chById(m.ch)) return;
  S.typing = S.typing || {};
  const t = S.typing[m.ch] = S.typing[m.ch] || {};
  t[String(m.from)] = { name: personName(String(m.from), String(m.name || '')), until: Date.now() + TYPING_SHOW_MS };
  updateTyping();
}

function typingNames(chId) {
  const t = (S.typing && S.typing[chId]) || {};
  const now = Date.now();
  return Object.keys(t).filter((k) => t[k].until > now).map((k) => t[k].name);
}
function typingText(chId) {
  const n = typingNames(chId);
  if (!n.length) return '';
  const c = chById(chId);
  if (c && c.dm) return _('печатает…');
  return n.length === 1 ? _('{0} печатает…', n[0]) : _('Печатают: {0}…', n.join(', '));
}

// the header and the chat list show "typing"; both are updated in place
function updateTyping() {
  const r = route();
  if (r.name === 'chat') {
    const c = chById(r.arg);
    const sub = $('#bar .title small');
    if (c && sub) {
      const tt = typingText(c.id);
      sub.classList.toggle('typing', !!tt);
      if (tt) { sub.textContent = ''; sub.appendChild(document.createTextNode(tt + ' ')); sub.appendChild(h('span', { class: 'dots' }, h('i'), h('i'), h('i'))); }
      else sub.textContent = chSubtitle(c);
    }
  } else if (r.name === 'chats') {
    renderList();
  }
}
setInterval(() => {
  const t = S.typing;
  if (!t) return;
  const now = Date.now();
  let changed = false;
  Object.keys(t).forEach((ch) => Object.keys(t[ch]).forEach((k) => { if (t[ch][k].until <= now) { delete t[ch][k]; changed = true; } }));
  if (changed) updateTyping();
}, 1000);

// a message arrived while another screen is open: a banner that opens the chat
let bannerTimer = 0;
function banner(chId, m) {
  const c = chById(chId);
  if (!c) return;
  document.querySelectorAll('.inbanner').forEach((e) => e.remove());
  const b = h('button', { class: 'inbanner', type: 'button', onclick: () => { b.remove(); location.hash = '#/chat/' + chId; } },
    h('b', null, c.dm ? chTitle(c) : chTitle(c) + ' · ' + personName(m.from, m.name)), h('span', null, snippet(m, 70)));
  document.body.appendChild(b);
  clearTimeout(bannerTimer);
  bannerTimer = setTimeout(() => b.remove(), 4500);
}

// ---------------------------------------------------------------------------
// read markers: everything the user can see counts as read
// ---------------------------------------------------------------------------
function markSeen(chId) {
  if (!S.dev || !visible()) return;
  const c = chById(chId);
  if (!c) return;
  const arr = loadMsgs(chId);
  let last = null;
  const marks = {};
  arr.forEach((m) => {
    if (m.dir !== 'in') return;
    if (m.u) { m.u = false; last = m; }
    if (m.mid && m.from) marks[m.from] = m.mid;       // newest message id per author
  });
  S.readSent = S.readSent || {};
  const sent = S.readSent[chId] = S.readSent[chId] || {};
  const out = [];
  Object.keys(marks).forEach((f) => { if (sent[f] !== marks[f] && out.length < 4) out.push({ f, m: marks[f] }); });
  if (last || out.length) {
    const req = { t: 'chat.read', ch: chId, upTo: last ? last.did : undefined };
    if (c.rcpt && out.length) { req.marks = out; out.forEach((x) => { sent[x.f] = x.m; }); }
    if (req.upTo || req.marks) send(req);
    saveMsgs(chId);
  }
  recomputeUnread();
  setTabs(null);
}

// ---------------------------------------------------------------------------
// one message
// ---------------------------------------------------------------------------
const view = { chId: '', search: '', searchIdx: 0, unreadFrom: 0, emoji: false, keys: new Map(), shown: false, inputEl: null };
S.reply = S.reply || {};      // chat id -> { f, m, name, text }: the message that is being answered

const meId = () => (S.dev ? S.dev.id : '');
function nameOf(chId, id) {
  if (id === meId()) return _('Вы');
  const arr = loadMsgs(chId);
  for (let i = arr.length - 1; i >= 0; i--) if (arr[i].from === id && arr[i].name) return personName(id, arr[i].name);
  return personName(id, '');
}

function tickText(m) {
  switch (m.st) {
    case 'queued': return '🕓';
    case 'sending': return '🕓';
    case 'sent': return '✓';
    case 'delivered': return '✓✓';
    default: return '';
  }
}

// text with the search hits wrapped in <mark>; built from text nodes only
function textNode(text, q) {
  const box = h('span', { class: 'mt' });
  if (!q) { box.textContent = text; return box; }
  const low = text.toLowerCase(), ql = q.toLowerCase();
  let at = 0;
  for (;;) {
    const i = low.indexOf(ql, at);
    if (i < 0) break;
    if (i > at) box.appendChild(document.createTextNode(text.slice(at, i)));
    box.appendChild(h('mark', null, text.slice(i, i + q.length)));
    at = i + q.length;
  }
  if (at < text.length) box.appendChild(document.createTextNode(text.slice(at)));
  return box;
}

function quoteNode(chId, m) {
  const t = findMsg(chId, m.rf.f, m.rf.m);
  const q = h('button', { type: 'button', class: 'quote', onclick: (e) => { e.stopPropagation(); if (t) jumpTo(t.id); else toast(_('Исходного сообщения нет в истории этого телефона')); } },
    h('b', null, t ? (t.dir === 'out' ? _('Вы') : personName(t.from, t.name)) : nameOf(chId, m.rf.f)),
    h('span', null, t ? snippet(t, 90) : _('Сообщение недоступно')));
  q.style.setProperty('--qh', hue(m.rf.f));
  return q;
}

function reactionsNode(chId, m) {
  const by = {};
  Object.keys(m.rx || {}).forEach((who) => { const c = m.rx[who]; by[c] = by[c] || { n: 0, mine: false }; by[c].n++; if (who === meId()) by[c].mine = true; });
  const box = h('div', { class: 'rxs' });
  Object.keys(by).sort((a, b) => by[b].n - by[a].n || a - b).forEach((code) => {
    const i = by[code];
    box.appendChild(h('button', { type: 'button', class: 'rx' + (i.mine ? ' mine' : ''), 'data-code': code, onclick: (e) => { e.stopPropagation(); react(chId, m, i.mine ? 0 : Number(code)); } },
      h('span', null, EMO.REACT[code - 1] || '?'), i.n > 1 ? h('i', null, i.n) : null));
  });
  return box;
}

function msgSig(chId, m) {
  const t = m.rf ? findMsg(chId, m.rf.f, m.rf.m) : null;
  const p = m.fl ? S.prog[m.fl.fid] : null;
  return [m.st, m.why || '', m.rd || 0, m.mid || 0, JSON.stringify(m.rx || null), m.text, view.search, t ? t.text : '-', m.fl ? (S.local[m.id] ? 1 : 0) + (S.audio[m.fl.fid] ? 'a' : '') + (p ? p.done + '/' + p.total : '') + (m._st ? 's' : '') : '',
    prefs.nick[m.from] || '', m.name, m.u ? 1 : 0, S.dev && chById(chId) ? chById(chId).dm : 0].join('|');
}

function msgNode(chId, m, c, grouped) {
  const out = m.dir === 'out';
  const meta = h('div', { class: 'meta' }, h('span', { class: 'time' }, fmtTime(m.ts)));
  if (out) {
    const tk = tickText(m);
    if (tk) {
      const read = m.st === 'delivered' && (m.rd || 0) > 0;
      meta.appendChild(h('span', { class: 'tick' + (read ? ' read' : ''), title: read ? _('Прочитано: {0}', m.rd) : '' }, tk, read && !c.dm && m.rd > 1 ? h('i', null, m.rd) : null));
    } else if (m.st === 'failed' && !m.fl) {
      meta.appendChild(h('button', { type: 'button', class: 'retry', onclick: (e) => { e.stopPropagation(); resend(chId, m.id); } }, whyText(m.why) + ' · ' + _('повторить')));
    }
  }
  const body = h('div', { class: 'mbody' });
  if (m.rf) body.appendChild(quoteNode(chId, m));
  if (m.fl) body.appendChild(fileBody(chId, m)); else body.appendChild(textNode(m.text, view.search));
  const node = h('div', { class: 'msg ' + (out ? 'out' : 'in') + (m.fl ? ' file' : '') + (grouped ? ' grouped' : ''), 'data-k': m.id, tabindex: '0' },
    !out && !c.dm && !grouped ? h('span', { class: 'who' }, personName(m.from, m.name)) : null, body, m.fl ? fileStatus(chId, m) : null,
    m.rx ? reactionsNode(chId, m) : null, meta);
  if (!out && !c.dm) node.style.setProperty('--who', 'hsl(' + hue(m.from || m.name) + ',65%,62%)');
  attachGestures(node, chId, m);
  return node;
}

// long press / right click / keyboard: the menu; double tap: heart; swipe to the right: reply
function attachGestures(node, chId, m) {
  let timer = 0, sx = 0, sy = 0, dx = 0, drag = false, moved = false, lastTap = 0;
  const clear = () => { clearTimeout(timer); timer = 0; };
  node.addEventListener('contextmenu', (e) => { e.preventDefault(); msgMenu(chId, m); });
  node.addEventListener('keydown', (e) => { if (e.key === 'Enter' && e.target === node) msgMenu(chId, m); });
  node.addEventListener('touchstart', (e) => {
    if (e.touches.length !== 1) return;
    sx = e.touches[0].clientX; sy = e.touches[0].clientY; dx = 0; drag = false; moved = false;
    clear();
    timer = setTimeout(() => { timer = 0; if (!moved) { if (navigator.vibrate && prefs.vibrate) { try { navigator.vibrate(12); } catch (x) { /* ignored */ } } msgMenu(chId, m); } }, 480);
  }, { passive: true });
  node.addEventListener('touchmove', (e) => {
    const t = e.touches[0];
    const ddx = t.clientX - sx, ddy = t.clientY - sy;
    if (Math.abs(ddx) > 8 || Math.abs(ddy) > 8) { moved = true; clear(); }
    if (!drag && ddx > 14 && Math.abs(ddy) < Math.abs(ddx) * 0.6) drag = true;
    if (drag) {
      dx = Math.max(0, Math.min(ddx, 90));
      node.style.transition = 'none';
      node.style.transform = 'translateX(' + dx + 'px)';
      node.classList.toggle('swipe-ready', dx > 56);
    }
  }, { passive: true });
  const end = () => {
    clear();
    if (drag) {
      node.style.transition = '';
      node.style.transform = '';
      node.classList.remove('swipe-ready');
      if (dx > 56) startReply(chId, m);
      drag = false;
    }
  };
  node.addEventListener('touchend', end);
  node.addEventListener('touchcancel', end);
  node.addEventListener('click', (e) => {
    if (e.target.closest('button, a, audio, img, input')) return;
    const now = Date.now();
    if (now - lastTap < 320) { lastTap = 0; react(chId, m, (m.rx && m.rx[meId()] === 3) ? 0 : 3); return; }
    lastTap = now;
  });
}

function react(chId, m, code) {
  if (!m.mid || !m.from) { toast(_('Реакцию можно поставить, когда у сообщения появится номер: подождите отправки.')); return; }
  if (!send({ t: 'msg.react', ch: chId, f: m.from, m: m.mid, e: code })) { toast(_('Нет связи с устройством')); return; }
}

function startReply(chId, m) {
  if (!m.mid || !m.from) { toast(_('Ответить можно на сообщение с номером: подождите отправки.')); return; }
  S.reply[chId] = { f: m.from, m: m.mid, name: m.dir === 'out' ? _('Вы') : personName(m.from, m.name), text: snippet(m, 90) };
  if (view.chId === chId) { drawReplyBar(); if (view.inputEl) view.inputEl.focus(); updateComposer(); }
}

function msgMenu(chId, m) {
  const c = chById(chId);
  if (!c) return;
  const mine = (m.rx && m.rx[meId()]) || 0;
  const rowEl = h('div', { class: 'reactrow' });
  EMO.REACT.forEach((e, i) => {
    rowEl.appendChild(h('button', { type: 'button', class: mine === i + 1 ? 'on' : '', 'aria-label': e, style: '--i:' + i, onclick: () => { ov.remove(); react(chId, m, mine === i + 1 ? 0 : i + 1); } }, e));
  });
  const item = (ic, label, fn, cls) => h('button', { class: 'menuitem' + (cls ? ' ' + cls : ''), type: 'button', onclick: () => { ov.remove(); fn(); } }, h('span', { class: 'mi' }, icon(ic)), label);
  const items = [rowEl, item('reply', _('Ответить'), () => startReply(chId, m))];
  if (!m.fl && m.text) items.push(item('copy', _('Копировать текст'), () => copyText(m.text)));
  items.push(item('info', _('Сведения'), () => infoSheet(chId, m)));
  if (m.dir === 'out' && m.st === 'failed' && !m.fl) items.push(item('retry', _('Отправить ещё раз'), () => resend(chId, m.id)));
  const ov = sheet(snippet(m, 40) || _('Сообщение'), items);
  ov.classList.add('menu');
}

function infoSheet(chId, m) {
  const c = chById(chId);
  const rows = [];
  const row = (k, v) => rows.push(h('div', { class: 'kv' }, h('span', null, k), h('span', null, v)));
  row(_('От'), m.dir === 'out' ? _('Вы') : personName(m.from, m.name));
  row(_('Время'), new Date(m.ts).toLocaleString(window.RCI18n.locale()));
  if (m.dir === 'out') {
    const stText = { queued: _('в очереди'), sending: _('отправка…'), sent: _('отправлено, подтверждения нет'), delivered: _('доставлено'), failed: _('не доставлено') };
    row(_('Статус'), stText[m.st] || '—');
    if (c && c.rcpt) row(_('Прочитали'), m.rd ? String(m.rd) : _('пока нет'));
    else row(_('Прочитали'), _('отметки «прочитано» выключены в этом чате'));
  }
  if (m.mid) row(_('Номер'), String(m.mid));
  if (m.rx) {
    Object.keys(m.rx).forEach((who) => row(nameOf(chId, who), EMO.REACT[m.rx[who] - 1] || '?'));
  }
  sheet(_('Сведения'), [h('div', { class: 'card' }, rows),
    h('p', { class: 'hint' }, _('«Доставлено» — получатель подтвердил приём по радио. «Прочитано» — получатель открыл чат; отметка приходит отдельным коротким пакетом и может потеряться.'))]);
}

function resend(chId, cid) {
  const arr = loadMsgs(chId);
  const i = arr.findIndex((x) => x.id === cid);
  if (i < 0) return;
  const old = arr[i];
  arr.splice(i, 1);          // a repeat is a new message: the old attempt may have arrived, only its confirmation was lost
  sendText(chId, old.text, old.rf);
}

function sendText(chId, text, rf) {
  const m = { id: rid(), dir: 'out', from: meId(), name: S.dev.name, text, ts: Date.now(), st: 'queued' };
  if (rf) m.rf = { f: rf.f, m: rf.m };
  loadMsgs(chId).push(m);
  if (WS.open) {
    m.st = 'sending';                                   // before send(): the reply may only update it
    const req = { t: 'msg.send', ch: chId, text, cid: m.id };
    if (rf) req.rt = { f: rf.f, m: rf.m };
    if (!send(req)) m.st = 'queued';
  }
  saveMsgs(chId);
  view.stickNext = true;
  redraw();
}

// ---------------------------------------------------------------------------
// the message list: keyed, so that only what changed is rebuilt (this is what makes the animations smooth)
// ---------------------------------------------------------------------------
function jumpTo(key) {
  const el = $('#msgs [data-k="' + (window.CSS && CSS.escape ? CSS.escape(key) : key) + '"]');
  if (!el) return;
  el.scrollIntoView({ block: 'center', behavior: animOn() ? 'smooth' : 'auto' });
  el.classList.remove('flash');
  void el.offsetWidth;
  el.classList.add('flash');
  setTimeout(() => el.classList.remove('flash'), 1400);
}

function searchHits(chId) {
  if (!view.search) return [];
  const q = view.search.toLowerCase();
  return loadMsgs(chId).filter((m) => !m.fl && m.text.toLowerCase().includes(q)).map((m) => m.id);
}

function redraw() {
  const r = route();
  const box = $('#msgs');
  if (r.name !== 'chat' || !box || view.chId !== r.arg) return;
  const c = chById(r.arg);
  if (!c) return;
  const chId = c.id;
  const near = box.scrollHeight - box.scrollTop - box.clientHeight < 90;
  const stick = near || !view.shown || view.stickNext;
  view.stickNext = false;
  const all = loadMsgs(chId);
  const arr = all.slice(-100);
  const want = [];
  let prevDay = -1, prevFrom = '', prevTs = 0, unreadShown = false;
  arr.forEach((m) => {
    const dk = dayKey(m.ts || Date.now());
    if (dk !== prevDay) { want.push({ k: 'day' + dk, day: m.ts || Date.now() }); prevDay = dk; prevFrom = ''; }
    if (view.unreadFrom && !unreadShown && m.id === view.unreadFrom) { want.push({ k: 'unread', unread: true }); unreadShown = true; prevFrom = ''; }
    const grouped = prevFrom === m.dir + ':' + m.from && m.ts - prevTs < 120000;
    want.push({ k: m.id, m, grouped });
    prevFrom = m.dir + ':' + m.from; prevTs = m.ts;
  });
  if (!arr.length) want.push({ k: 'empty', empty: true });

  const old = view.keys;
  const next = new Map();
  let cursor = box.firstChild;
  const fresh = [];
  want.forEach((w) => {
    let sig, el = null;
    if (w.day) sig = 'd' + dayLabel(w.day);
    else if (w.unread) sig = 'u' + _('Непрочитанные сообщения');
    else if (w.empty) sig = 'e' + _('Сообщений пока нет. Напишите первым.');
    else sig = msgSig(chId, w.m) + (w.grouped ? 'g' : '');
    const prev = old.get(w.k);
    if (prev && prev.sig === sig) el = prev.el;
    else {
      if (w.day) el = h('div', { class: 'day' }, h('span', null, dayLabel(w.day)));
      else if (w.unread) el = h('div', { class: 'unreadline' }, h('span', null, _('Непрочитанные сообщения')));
      else if (w.empty) el = h('div', { class: 'empty' }, h('p', null, _('Сообщений пока нет. Напишите первым.')));
      else el = msgNode(chId, w.m, c, w.grouped);
      el.setAttribute('data-k', w.k);
      if (!prev && view.shown && !w.empty) fresh.push(el);
    }
    next.set(w.k, { el, sig });
    if (el === cursor) cursor = cursor.nextSibling;
    else box.insertBefore(el, cursor);
  });
  const keep = new Set();
  next.forEach((v) => keep.add(v.el));
  old.forEach((v) => { if (!keep.has(v.el)) v.el.remove(); });
  view.keys = next;
  if (animOn()) fresh.forEach((el) => { el.classList.add('pop'); setTimeout(() => el.classList.remove('pop'), 400); });
  if (stick) {
    const target = view.unreadFrom && !view.shown ? $('#msgs .unreadline') : null;
    if (target) box.scrollTop = Math.max(0, target.offsetTop - 60); else box.scrollTop = box.scrollHeight;
  }
  view.shown = true;
  updateToBottom();
  updateSearchBar();
}

function updateToBottom() {
  const box = $('#msgs'), btn = $('#tobottom');
  if (!box || !btn) return;
  const far = box.scrollHeight - box.scrollTop - box.clientHeight > 220;
  btn.classList.toggle('show', far);
  const un = loadMsgs(view.chId).filter((m) => m.dir === 'in' && m.u).length;
  btn.lastChild.textContent = un ? String(un) : '';
}

// ---------------------------------------------------------------------------
// the chat screen
// ---------------------------------------------------------------------------
function chSubtitle(c) {
  const p = [];
  if (c.lock) p.push('🔒');
  if (c.dm && S.peers) {
    const e = S.peers.filter((x) => x.ch === c.id && x.from !== meId()).sort((a, b) => a.ago - b.ago)[0];
    if (e) p.push(agoText(e.ago + Math.round((Date.now() - S.peersAt) / 1000)) + ' ·');
  }
  p.push(fmtMHz(c.freq) + ' ' + _('МГц') + ' · ' + _('{0} бит/с', c.rate));
  return p.join(' ');
}

function askPeers() {
  if (!WS.open) return;
  if (S.peersAt && Date.now() - S.peersAt < 20000) return;
  send({ t: 'peers.get' });
}

function drawReplyBar() {
  const box = $('#replybar');
  if (!box) return;
  const r = S.reply[view.chId];
  box.textContent = '';
  box.classList.toggle('show', !!r);
  if (!r) return;
  box.appendChild(h('span', { class: 'ric' }, icon('reply')));
  const q = h('div', { class: 'rq' }, h('b', null, r.name), h('span', null, r.text));
  q.style.setProperty('--qh', hue(r.f));
  box.appendChild(q);
  box.appendChild(h('button', { type: 'button', class: 'iconbtn', 'aria-label': _('Отменить ответ'), onclick: () => { delete S.reply[view.chId]; drawReplyBar(); updateComposer(); } }, icon('close')));
}

function updateComposer() {
  const ta = view.inputEl;
  if (!ta) return;
  const id = view.chId;
  const reply = S.reply[id];
  const lim = textLimit(!!reply);
  const n = byteLen(ta.value);
  const counter = $('#counter');
  if (counter) {
    counter.textContent = _('{0} / {1} байт', n, lim);
    counter.classList.toggle('over', n > lim);
    counter.classList.toggle('show', n > lim * 0.6);
  }
  const sb = $('#sendbtn');
  if (sb) sb.disabled = n === 0 || n > lim || !ta.value.trim();
  ta.style.height = 'auto';
  ta.style.height = Math.min(ta.scrollHeight, 120) + 'px';
}

function saveDraft(id, v) {
  if (v) prefs.drafts[id] = v; else delete prefs.drafts[id];
  savePrefs();
}

function insertAtCaret(ta, s) {
  const a = ta.selectionStart == null ? ta.value.length : ta.selectionStart, b = ta.selectionEnd == null ? a : ta.selectionEnd;
  ta.value = ta.value.slice(0, a) + s + ta.value.slice(b);
  const p = a + s.length;
  try { ta.setSelectionRange(p, p); } catch (e) { /* ignored */ }
  ta.dispatchEvent(new Event('input'));
}

function emojiPanel(ta) {
  const wrap = h('div', { class: 'emojipanel' });
  const tabs = h('div', { class: 'etabs' });
  const grid = h('div', { class: 'egrid' });
  let cur = 0;
  const fill = () => {
    grid.textContent = '';
    EMO.GROUPS[cur].list.forEach((e) => grid.appendChild(h('button', { type: 'button', onclick: () => insertAtCaret(ta, e) }, e)));
    Array.from(tabs.children).forEach((b, i) => b.classList.toggle('on', i === cur));
  };
  EMO.GROUPS.forEach((g, i) => tabs.appendChild(h('button', { type: 'button', 'aria-label': g.id, onclick: () => { cur = i; fill(); } }, g.icon)));
  wrap.appendChild(tabs);
  wrap.appendChild(grid);
  fill();
  return wrap;
}

function viewChat(id) {
  const c = chById(id);
  if (!c) {
    setBar({ title: _('Канал'), back: '#/chats' });
    setTabs(null);
    setView(h('div', { class: 'empty' }, h('h2', null, _('Чат не найден')), h('a', { class: 'btn', href: '#/chats' }, _('К списку'))));
    return;
  }
  if (S.selSent !== id && WS.open) { send({ t: 'ch.select', id }); S.selSent = id; }
  if (view.chId !== id) {
    view.chId = id; view.search = ''; view.searchIdx = 0; view.keys = new Map(); view.shown = false; view.emoji = false;
    const first = loadMsgs(id).find((m) => m.dir === 'in' && m.u);
    view.unreadFrom = first ? first.id : 0;
    S.openedAt = Date.now();
  } else { view.keys = new Map(); view.shown = false; }
  askPeers();

  const searchBtn = h('button', { class: 'iconbtn', type: 'button', 'aria-label': _('Поиск в чате'), onclick: () => toggleSearch() }, icon('search'));
  const menu = h('button', { class: 'iconbtn', type: 'button', 'aria-label': _('Меню чата'), onclick: () => chatMenu(c) }, icon('more'));
  setBar({ title: chTitle(c), sub: chSubtitle(c), back: '#/chats', avatar: avatarFor(c), extra: h('span', { class: 'barbtns' }, searchBtn, menu) });
  setTabs(null);

  const ta = h('textarea', { rows: 1, placeholder: _('Сообщение'), 'aria-label': _('Текст сообщения'), enterkeyhint: 'send' });
  ta.value = prefs.drafts[id] || '';
  view.inputEl = ta;
  const sendBtn = h('button', { class: 'send', id: 'sendbtn', type: 'button', 'aria-label': _('Отправить') }, icon('send'));
  const attach = h('button', { class: 'attach', type: 'button', title: _('Фото, голос, файл'), 'aria-label': _('Вложение: фото, голос, файл'), onclick: () => attachSheet(id) }, icon('clip'));
  const emojiBtn = h('button', { class: 'attach', type: 'button', 'aria-label': _('Эмодзи'), onclick: () => toggleEmoji(ta) }, icon('smile'));
  let lastTyping = 0;
  ta.addEventListener('input', () => {
    saveDraft(id, ta.value);
    updateComposer();
    const cc = chById(id);
    if (cc && cc.typ && ta.value.trim() && Date.now() - lastTyping > TYPING_SEND_MS && WS.open) { lastTyping = Date.now(); send({ t: 'typing', ch: id }); }
  });
  const doSend = () => {
    const text = ta.value.trim();
    const rp = S.reply[id];
    if (!text || byteLen(text) > textLimit(!!rp)) return;
    delete S.reply[id];
    sendText(id, text, rp ? { f: rp.f, m: rp.m } : null);
    ta.value = '';
    saveDraft(id, '');
    drawReplyBar();
    updateComposer();
    ta.focus();
  };
  sendBtn.addEventListener('click', doSend);
  ta.addEventListener('keydown', (e) => {
    if (e.key !== 'Enter' || e.isComposing) return;
    const fine = window.matchMedia && matchMedia('(pointer: fine)').matches;
    if (e.ctrlKey || e.metaKey || (fine && !e.shiftKey)) { e.preventDefault(); doSend(); }
  });

  const tobottom = h('button', { class: 'tobottom', id: 'tobottom', type: 'button', 'aria-label': _('Вниз'), onclick: () => { const b = $('#msgs'); b.scrollTo({ top: b.scrollHeight, behavior: animOn() ? 'smooth' : 'auto' }); } }, icon('down'), h('i'));
  const msgs = h('div', { class: 'msgs', id: 'msgs', role: 'log', 'aria-live': 'polite' });
  msgs.addEventListener('scroll', updateToBottom, { passive: true });
  const panelHost = h('div', { class: 'panelhost', id: 'panelhost' });
  setView(h('div', { class: 'chat' }, radioBanner(), h('div', { class: 'searchbar', id: 'searchbar' }), h('div', { class: 'msgwrap' }, msgs, tobottom),
    h('div', { class: 'replybar', id: 'replybar' }), h('div', { class: 'counter', id: 'counter' }),
    h('div', { class: 'compose' }, attach, emojiBtn, ta, sendBtn), panelHost));
  $('#view').style.overflow = 'hidden';
  drawReplyBar();
  updateComposer();
  if (view.emoji) { panelHost.appendChild(emojiPanel(ta)); panelHost.classList.add('open'); }
  redraw();
  ensureHist();
  markSeen(id);
}

function toggleEmoji(ta) {
  const host = $('#panelhost');
  if (!host) return;
  view.emoji = !view.emoji;
  host.textContent = '';
  if (view.emoji) { host.appendChild(emojiPanel(ta)); requestAnimationFrame(() => host.classList.add('open')); }
  else host.classList.remove('open');
  setTimeout(() => { const b = $('#msgs'); if (b && view.stick !== false) b.scrollTop = b.scrollHeight; }, 0);
}

// search inside one chat
function toggleSearch(force) {
  const bar = $('#searchbar');
  if (!bar) return;
  const open = force === undefined ? !bar.classList.contains('show') : force;
  bar.classList.toggle('show', open);
  bar.textContent = '';
  if (!open) { view.search = ''; redraw(); return; }
  const inp = h('input', { type: 'search', placeholder: _('Поиск по сообщениям'), 'aria-label': _('Поиск по сообщениям'), value: view.search,
    oninput: (e) => { view.search = e.target.value.trim(); view.searchIdx = 0; redraw(); gotoHit(0, true); } });
  bar.appendChild(inp);
  bar.appendChild(h('span', { class: 'sc', id: 'scount' }));
  bar.appendChild(h('button', { type: 'button', class: 'iconbtn', 'aria-label': _('Предыдущее'), onclick: () => gotoHit(-1) }, icon('up')));
  bar.appendChild(h('button', { type: 'button', class: 'iconbtn', 'aria-label': _('Следующее'), onclick: () => gotoHit(1) }, icon('down')));
  bar.appendChild(h('button', { type: 'button', class: 'iconbtn', 'aria-label': _('Закрыть поиск'), onclick: () => toggleSearch(false) }, icon('close')));
  inp.focus();
}
function gotoHit(step, reset) {
  const hits = searchHits(view.chId);
  if (!hits.length) { updateSearchBar(); return; }
  if (reset) view.searchIdx = hits.length - 1;               // the newest hit first, like the other messengers
  else view.searchIdx = (view.searchIdx + step + hits.length) % hits.length;
  updateSearchBar();
  jumpTo(hits[view.searchIdx]);
}
function updateSearchBar() {
  const sc = $('#scount');
  if (!sc) return;
  const hits = searchHits(view.chId);
  sc.textContent = !view.search ? '' : (hits.length ? (Math.min(view.searchIdx, hits.length - 1) + 1) + ' / ' + hits.length : _('Нет совпадений'));
}

// ---------------------------------------------------------------------------
// chat menu, list menu
// ---------------------------------------------------------------------------
function setFlags(c, rcpt, typ) {
  c.rcpt = rcpt; c.typ = typ;
  send({ t: 'ch.set', id: c.id, rcpt, typ });
}

function switchRow(label, hint, on, fn) {
  const sw = h('button', { type: 'button', class: 'switch' + (on ? ' on' : ''), role: 'switch', 'aria-checked': on ? 'true' : 'false', 'aria-label': label, onclick: () => {
    const v = sw.getAttribute('aria-checked') !== 'true';
    sw.classList.toggle('on', v);
    sw.setAttribute('aria-checked', v ? 'true' : 'false');
    fn(v);
  } }, h('i'));
  return h('div', { class: 'swrow' }, h('div', null, h('b', null, label), hint ? h('small', null, hint) : null), sw);
}

function renameSheet(c) {
  const inp = h('input', { type: 'text', maxlength: 32, value: prefs.alias[c.id] || c.name });
  const ov = sheet(c.dm ? _('Имя собеседника') : _('Название у вас на телефоне'), [
    field(c.dm ? _('Имя собеседника') : _('Название'), inp, _('Видно только на этом телефоне; по радио имя канала не меняется.')),
    h('div', { class: 'btns' }, h('button', { class: 'btn', type: 'button', onclick: () => {
      const v = inp.value.trim();
      if (v && v !== c.name) prefs.alias[c.id] = v; else delete prefs.alias[c.id];
      savePrefs(); ov.remove(); render();
    } }, _('Сохранить')), h('button', { class: 'btn ghost', type: 'button', onclick: () => ov.remove() }, _('Отмена')))
  ]);
  setTimeout(() => inp.focus(), 50);
}

function clearHistory(c) {
  if (!confirm(_('Очистить историю чата «{0}» на устройстве и на этом телефоне?', chTitle(c)))) return;
  RC.store.del('rc.m.' + c.id);
  S.msgs[c.id] = [];
  S.unread[c.id] = 0;
  send({ t: 'hist.clear', ch: c.id });
  view.keys = new Map();
  refreshAll();
}
function deleteChat(c) {
  if (!confirm(_('Удалить чат «{0}» с устройства? История чата на устройстве и на этом телефоне тоже будет удалена.', chTitle(c)))) return;
  RC.store.del('rc.m.' + c.id);
  delete S.msgs[c.id];
  delete S.unread[c.id];
  delete prefs.drafts[c.id];
  delete prefs.alias[c.id];
  prefs.pins = prefs.pins.filter((x) => x !== c.id);
  prefs.mutes = prefs.mutes.filter((x) => x !== c.id);
  savePrefs();
  send({ t: 'ch.delete', id: c.id });
}
function markAllRead(c) {
  loadMsgs(c.id).forEach((m) => { if (m.u) m.u = false; });
  saveMsgs(c.id);
  const arr = loadMsgs(c.id);
  const last = arr.filter((m) => m.dir === 'in' && m.did).pop();
  if (last) send({ t: 'chat.read', ch: c.id, upTo: last.did });
  recomputeUnread();
  refreshAll();
}

function chatMenu(c) {
  const item = (ic, label, fn, cls) => h('button', { class: 'menuitem' + (cls ? ' ' + cls : ''), type: 'button', onclick: () => { ov.remove(); fn(); } }, h('span', { class: 'mi' }, icon(ic)), label);
  const flags = [
    switchRow(_('Отметки «прочитано»'), _('Собеседники видят, что вы прочли их сообщения. Каждая отметка — короткий пакет в эфире.'), !!c.rcpt, (v) => setFlags(c, v, !!c.typ)),
    switchRow(_('Показывать «печатает…»'), _('Раз в 10 секунд и реже уходит служебный пакет, пока вы набираете текст; при высокой загрузке эфира не отправляется.'), !!c.typ, (v) => setFlags(c, !!c.rcpt, v))
  ];
  const ov = sheet(chTitle(c), [
    h('div', { class: 'card' }, flags),
    item('pin', isPinned(c.id) ? _('Открепить') : _('Закрепить вверху'), () => togglePref('pins', c.id)),
    item('mute', isMuted(c.id) ? _('Включить уведомления') : _('Без звука'), () => togglePref('mutes', c.id)),
    item('edit', c.dm ? _('Переименовать собеседника') : _('Переименовать у себя'), () => renameSheet(c)),
    item('share', c.dm ? _('Пригласить (QR и код)') : _('Поделиться каналом (QR и код)'), () => shareSheet(c)),
    item('trash', _('Очистить историю'), () => clearHistory(c)),
    item('close', c.dm ? _('Удалить чат') : _('Удалить канал'), () => deleteChat(c), 'danger')
  ]);
}

function togglePref(key, id) {
  const a = prefs[key];
  const i = a.indexOf(id);
  if (i >= 0) a.splice(i, 1); else a.push(id);
  savePrefs();
  refreshAll();
}

// ---------------------------------------------------------------------------
// the chat list
// ---------------------------------------------------------------------------
const listState = { q: '', typed: false };

function lastOf(c) { const a = loadMsgs(c.id); return a.length ? a[a.length - 1] : null; }

function rowFor(c, idx, q) {
  const last = lastOf(c);
  const un = S.unread[c.id] || 0;
  const tt = typingText(c.id);
  const draft = prefs.drafts[c.id];
  let sub;
  if (tt) sub = h('span', { class: 'typing' }, tt);
  else if (draft && !(route().name === 'chat' && route().arg === c.id)) sub = h('span', null, h('em', { class: 'draft' }, _('Черновик:') + ' '), draft.replace(/\s+/g, ' ').slice(0, 80));
  else if (last) {
    const pre = last.dir === 'out' ? _('Вы:') + ' ' : (!c.dm && last.name ? personName(last.from, last.name) + ': ' : '');
    sub = h('span', null, pre, snippet(last, 80));
  } else sub = h('span', { class: 'dim' }, fmtMHz(c.freq) + ' ' + _('МГц') + ' · ' + _('{0} бит/с', c.rate));
  const tick = last && last.dir === 'out' && !tt ? h('span', { class: 'tick mini' + (last.st === 'delivered' && last.rd ? ' read' : '') }, tickText(last)) : null;
  const muted = isMuted(c.id);
  const a = h('a', { class: 'row' + (un ? ' unread' : ''), href: '#/chat/' + c.id, 'data-id': c.id, style: '--i:' + Math.min(idx, 12) },
    avatarFor(c),
    h('div', { class: 'row-main' },
      h('div', { class: 'row-top' }, h('span', { class: 'row-name' }, c.lock ? h('span', { class: 'lk' }, icon('lock')) : null, chTitle(c), muted ? h('span', { class: 'mu' }, icon('mute')) : null),
        h('span', { class: 'row-time' }, tick, last ? listTime(last.ts) : '')),
      h('div', { class: 'row-sub' }, sub, h('span', { class: 'row-end' }, isPinned(c.id) && !un ? h('span', { class: 'pn' }, icon('pin')) : null,
        un ? h('span', { class: 'badge' + (muted ? ' muted' : '') }, un > 99 ? '99+' : un) : null))));
  if (q) a.title = '';
  let timer = 0, long = false;
  const open = () => { long = true; chatRowMenu(c); };
  a.addEventListener('touchstart', () => { long = false; clearTimeout(timer); timer = setTimeout(open, 520); }, { passive: true });
  ['touchend', 'touchmove', 'touchcancel'].forEach((ev) => a.addEventListener(ev, () => clearTimeout(timer), { passive: true }));
  a.addEventListener('contextmenu', (e) => { e.preventDefault(); open(); });
  a.addEventListener('click', (e) => { if (long) { e.preventDefault(); long = false; } });
  return a;
}

function chatRowMenu(c) {
  const item = (ic, label, fn, cls) => h('button', { class: 'menuitem' + (cls ? ' ' + cls : ''), type: 'button', onclick: () => { ov.remove(); fn(); } }, h('span', { class: 'mi' }, icon(ic)), label);
  const items = [
    item('pin', isPinned(c.id) ? _('Открепить') : _('Закрепить вверху'), () => togglePref('pins', c.id)),
    item('mute', isMuted(c.id) ? _('Включить уведомления') : _('Без звука'), () => togglePref('mutes', c.id))
  ];
  if (S.unread[c.id]) items.push(item('chat', _('Отметить прочитанным'), () => markAllRead(c)));
  items.push(item('edit', c.dm ? _('Переименовать собеседника') : _('Переименовать у себя'), () => renameSheet(c)));
  items.push(item('share', c.dm ? _('Пригласить (QR и код)') : _('Поделиться каналом (QR и код)'), () => shareSheet(c)));
  items.push(item('trash', _('Очистить историю'), () => clearHistory(c)));
  items.push(item('close', c.dm ? _('Удалить чат') : _('Удалить канал'), () => deleteChat(c), 'danger'));
  const ov = sheet(chTitle(c), items);
}

function renderList() {
  const r = route();
  if (r.name !== 'chats' || !S.dev) return;
  const host = $('#chatlist');
  if (!host) { viewChats(); return; }
  fillList(host);
}

function listItems() {
  const q = listState.q.toLowerCase();
  let chs = S.dev.channels.slice();
  const f = prefs.filter;
  if (f === 'groups') chs = chs.filter((c) => !c.dm);
  else if (f === 'dm') chs = chs.filter((c) => c.dm);
  else if (f === 'unread') chs = chs.filter((c) => S.unread[c.id]);
  if (q) {
    chs = chs.filter((c) => chTitle(c).toLowerCase().includes(q) || loadMsgs(c.id).some((m) => !m.fl && m.text.toLowerCase().includes(q)));
  }
  const ts = (c) => { const l = lastOf(c); return l ? l.ts : 0; };
  chs.sort((a, b) => (isPinned(b.id) - isPinned(a.id)) || (ts(b) - ts(a)));
  return chs;
}

function fillList(host) {
  const chs = listItems();
  const first = !host.hasChildNodes();
  host.textContent = '';
  if (!S.dev.channels.length) {
    host.appendChild(h('div', { class: 'empty' }, h('h2', null, _('Чатов пока нет')), h('p', null, _('Создайте канал, личный чат или войдите в существующий по коду.')),
      h('a', { class: 'btn', href: '#/new' }, _('Создать или войти'))));
    return;
  }
  if (!chs.length) host.appendChild(h('div', { class: 'empty' }, h('p', null, listState.q ? _('Ничего не найдено') : _('В этом разделе пусто'))));
  chs.forEach((c, i) => host.appendChild(rowFor(c, i, listState.q)));
  if (first && animOn()) host.classList.add('enter'); else host.classList.remove('enter');
}

function viewChats() {
  view.chId = '';
  RC.chat.leave();
  setBar({ title: 'RadioChat', sub: S.dev.name });
  setTabs('chats');
  const host = h('div', { class: 'list', id: 'chatlist' });
  const search = h('input', { type: 'search', placeholder: _('Поиск по чатам и сообщениям'), 'aria-label': _('Поиск по чатам и сообщениям'), value: listState.q,
    oninput: (e) => { listState.q = e.target.value.trim(); fillList(host); } });
  const tabs = h('div', { class: 'chips' });
  [['all', _('Все')], ['groups', _('Каналы')], ['dm', _('Личные')], ['unread', _('Непрочитанные')]].forEach((t) => {
    tabs.appendChild(h('button', { type: 'button', class: prefs.filter === t[0] ? 'on' : '', onclick: () => { setPref('filter', t[0]); Array.from(tabs.children).forEach((b) => b.classList.toggle('on', b === tabs.querySelector('[data-f="' + t[0] + '"]'))); fillList(host); }, 'data-f': t[0] }, t[1]));
  });
  setView(radioBanner(), h('div', { class: 'listtop' }, h('div', { class: 'searchrow' }, h('span', { class: 'ic2' }, icon('search')), search), tabs), host,
    h('a', { class: 'fab', href: '#/new', 'aria-label': _('Новый чат') }, icon('plus')));
  fillList(host);
  ensureHist();
  S.selSentLeave = true;
}

// ---------------------------------------------------------------------------
// contacts: personal chats + everybody the device has heard
// ---------------------------------------------------------------------------
function viewContacts() {
  view.chId = '';
  RC.chat.leave();
  setBar({ title: _('Контакты'), sub: S.dev.name });
  setTabs('contacts');
  const host = h('div', { class: 'contacts', id: 'contacts' });
  const search = h('input', { type: 'search', placeholder: _('Поиск по контактам'), 'aria-label': _('Поиск по контактам'), value: listState.cq || '',
    oninput: (e) => { listState.cq = e.target.value.trim(); fillContacts(host); } });
  setView(radioBanner(), h('div', { class: 'listtop' }, h('div', { class: 'searchrow' }, h('span', { class: 'ic2' }, icon('search')), search)), host,
    h('a', { class: 'fab', href: '#/new', 'aria-label': _('Новый чат'), onclick: () => { S.form.tab = 'dm'; } }, icon('plus')));
  fillContacts(host);
  S.peersAt = 0;
  askPeers();
}

function peerList() {
  const map = {};
  (S.peers || []).forEach((p) => {
    if (p.from === meId()) return;
    const e = map[p.from] = map[p.from] || { id: p.from, name: '', ago: 1e9, chans: [] };
    if (p.name) e.name = p.name;
    e.ago = Math.min(e.ago, p.ago + Math.round((Date.now() - S.peersAt) / 1000));
    if (chById(p.ch) && !e.chans.includes(p.ch)) e.chans.push(p.ch);
  });
  return Object.keys(map).map((k) => map[k]).sort((a, b) => a.ago - b.ago);
}

function fillContacts(host) {
  const q = (listState.cq || '').toLowerCase();
  host.textContent = '';
  const dms = S.dev.channels.filter((c) => c.dm && (!q || chTitle(c).toLowerCase().includes(q)));
  if (dms.length) {
    host.appendChild(h('div', { class: 'sect' }, _('Личные чаты')));
    dms.forEach((c, i) => host.appendChild(rowFor(c, i, q)));
  }
  const peers = peerList().filter((p) => !q || personName(p.id, p.name).toLowerCase().includes(q) || p.id.includes(q));
  host.appendChild(h('div', { class: 'sect' }, _('Слышно в эфире')));
  if (!peers.length) host.appendChild(h('p', { class: 'hint pad' }, S.peers ? _('Пока никого не слышно. Контакт появляется, когда от него приходит пакет по одному из ваших каналов.') : _('Загрузка…')));
  peers.forEach((p, i) => {
    const row = h('button', { type: 'button', class: 'row', style: '--i:' + Math.min(i, 12), onclick: () => peerSheet(p) },
      avatarPerson(p.id, p.name),
      h('div', { class: 'row-main' }, h('div', { class: 'row-top' }, h('span', { class: 'row-name' }, personName(p.id, p.name))),
        h('div', { class: 'row-sub' }, h('span', { class: 'dim' }, agoText(p.ago) + ' · ' + p.chans.map((id) => chTitle(chById(id))).join(', ')))));
    host.appendChild(row);
  });
  if (animOn()) { host.classList.remove('enter'); void host.offsetWidth; host.classList.add('enter'); }
}

function peerSheet(p) {
  const nm = personName(p.id, p.name);
  const inp = h('input', { type: 'text', maxlength: 32, value: prefs.nick[p.id] || p.name || '' });
  const items = [
    h('div', { class: 'card' }, h('div', { class: 'kv' }, h('span', null, _('Имя в эфире')), h('span', null, p.name || '—')),
      h('div', { class: 'kv' }, h('span', null, _('Идентификатор')), h('span', { class: 'mono' }, p.id)),
      h('div', { class: 'kv' }, h('span', null, _('Последний пакет')), h('span', null, agoText(p.ago)))),
    field(_('Как показывать это имя у вас'), inp, _('Только на этом телефоне.')),
    h('div', { class: 'btns' },
      h('button', { class: 'btn', type: 'button', onclick: () => { const v = inp.value.trim(); if (v) prefs.nick[p.id] = v; else delete prefs.nick[p.id]; savePrefs(); ov.remove(); refreshAll(); if (route().name === 'contacts') render(); } }, _('Сохранить')),
      h('button', { class: 'btn ghost', type: 'button', onclick: () => { ov.remove(); S.form.tab = 'dm'; S.form.name = nm; location.hash = '#/new'; } }, _('Личный чат с ним…')))
  ];
  p.chans.forEach((id) => items.push(h('a', { class: 'menuitem', href: '#/chat/' + id, onclick: () => ov.remove() }, h('span', { class: 'mi' }, icon('chat')), chTitle(chById(id)))));
  const ov = sheet(nm, items);
}

// ---------------------------------------------------------------------------
// wiring
// ---------------------------------------------------------------------------
RC.views.chats = viewChats;
RC.views.chat = viewChat;
RC.views.contacts = viewContacts;
RC.chat = {
  redraw() { refreshAll(); },
  ensureHist,
  leave() { view.inputEl = null; view.unreadFrom = 0; view.shown = false; },
  recomputeUnread
};

RC.on.hist = (m) => {
  if (!chById(m.ch) || !Array.isArray(m.msgs)) return;
  applyHist(m.ch, m.msgs);
  recomputeUnread();
  const r = route();
  if (r.name === 'chat' && r.arg === m.ch) {
    if (!view.shown && !view.unreadFrom) { const f = loadMsgs(m.ch).find((x) => x.dir === 'in' && x.u); view.unreadFrom = f ? f.id : 0; }
    redraw();
    markSeen(m.ch);
  } else refreshAll();
};
RC.on['msg.in'] = onIncoming;
RC.on['msg.status'] = onStatus;
RC.on['msg.mid'] = onMid;
RC.on['msg.react'] = onReaction;
RC.on['msg.read'] = onRead;
RC.on.typing = onTyping;
RC.on['react.fail'] = () => { toast(_('Реакция не ушла в эфир: она снята.')); };
RC.on.peers = (m) => { S.peers = Array.isArray(m.peers) ? m.peers : []; S.peersAt = Date.now(); const r = route(); if (r.name === 'contacts') { const host = $('#contacts'); if (host) fillContacts(host); } else if (r.name === 'chat') updateTyping(); };

// a page that comes back to the foreground counts as "seen"
document.addEventListener('visibilitychange', () => {
  const r = route();
  if (r.name === 'chat' && visible()) markSeen(r.arg);
});
})();
