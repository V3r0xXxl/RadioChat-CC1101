/* RadioChat media helpers: photo compression, voice (IMA ADPCM), transfer time estimate.
 * Pure functions (adpcm, estimate, formatting) are also loaded by the node tests; the parts that need
 * a browser (canvas, Web Audio) are only used from the page. No network, no dependencies. */
'use strict';
(function (root) {

// Translation: the page loads i18n.js first; the node tests have no translator and get the Russian text.
const _ = root.RC_T || ((k, ...a) => k.replace(/\{(\d+)\}/g, (m, i) => a[i]));
const N_ = (s) => s;

const FILE_CHUNK = 37;          // data bytes per radio packet (see firmware/src/proto_file.h)
const FILE_WINDOW = 24;         // chunks per acknowledgement window
const FILE_MAX_AGE_H = 6;       // the device gives up after this long

// ---------------------------------------------------------------------------
// IMA ADPCM, 4 bit per sample, mono. Container "RCV1":
//   'R' 'V' 0x01 | rate/100 (u8) | sample count (u32 BE) | predictor (i16 BE) | step index (u8) | nibbles
// The first sample is the predictor, the following samples are coded (high nibble first).
// ---------------------------------------------------------------------------
const STEP = [7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107,
  118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963, 1060, 1166,
  1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630,
  9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767];
const IDX = [-1, -1, -1, -1, 2, 4, 6, 8];
const RCV_HEADER = 11;

function clamp16(v) { return v > 32767 ? 32767 : (v < -32768 ? -32768 : v); }

function stepOnce(state, nib) {
  const step = STEP[state.idx];
  let diff = step >> 3;
  if (nib & 4) diff += step;
  if (nib & 2) diff += step >> 1;
  if (nib & 1) diff += step >> 2;
  state.pred = clamp16(nib & 8 ? state.pred - diff : state.pred + diff);
  state.idx += IDX[nib & 7];
  if (state.idx < 0) state.idx = 0;
  if (state.idx > 88) state.idx = 88;
}

function encodeNibble(state, sample) {
  const step = STEP[state.idx];
  let diff = sample - state.pred;
  let nib = 0;
  if (diff < 0) { nib = 8; diff = -diff; }
  let tmp = step;
  if (diff >= tmp) { nib |= 4; diff -= tmp; }
  tmp >>= 1;
  if (diff >= tmp) { nib |= 2; diff -= tmp; }
  tmp >>= 1;
  if (diff >= tmp) nib |= 1;
  stepOnce(state, nib);               // the encoder tracks exactly what the decoder will reconstruct
  return nib;
}

// samples: Int16Array (or array of ints); rate in Hz (multiple of 100, 1000..25500)
function adpcmEncode(samples, rate) {
  const n = samples.length;
  if (n < 1 || rate % 100 !== 0 || rate < 1000 || rate > 25500) throw new Error('bad audio');
  const out = new Uint8Array(RCV_HEADER + (n >> 1));          // n - 1 nibbles = n >> 1 bytes
  out[0] = 0x52; out[1] = 0x56; out[2] = 1; out[3] = rate / 100;
  out[4] = (n >>> 24) & 255; out[5] = (n >>> 16) & 255; out[6] = (n >>> 8) & 255; out[7] = n & 255;
  const st = { pred: samples[0], idx: 0 };
  out[8] = (st.pred >> 8) & 255; out[9] = st.pred & 255; out[10] = 0;
  let pos = RCV_HEADER, hi = true;
  for (let i = 1; i < n; i++) {
    const nib = encodeNibble(st, samples[i]);
    if (hi) out[pos] = nib << 4; else out[pos++] |= nib;
    hi = !hi;
  }
  return out;
}

// -> { rate, samples: Int16Array } or null if the bytes are not a valid RCV1 container
function adpcmDecode(b) {
  if (!b || b.length < RCV_HEADER || b[0] !== 0x52 || b[1] !== 0x56 || b[2] !== 1 || b[3] === 0) return null;
  const n = ((b[4] << 24) | (b[5] << 16) | (b[6] << 8) | b[7]) >>> 0;
  if (n < 1 || n > 400000 || b.length !== RCV_HEADER + (n >> 1)) return null;
  const st = { pred: (b[8] << 8 | b[9]) << 16 >> 16, idx: b[10] };
  if (st.idx > 88) return null;
  const s = new Int16Array(n);
  s[0] = st.pred;
  let pos = RCV_HEADER, hi = true;
  for (let i = 1; i < n; i++) {
    const nib = hi ? b[pos] >> 4 : b[pos++] & 15;
    hi = !hi;
    stepOnce(st, nib);
    s[i] = st.pred;
  }
  return { rate: b[3] * 100, samples: s };
}

function wavBytes(samples, rate) {
  const n = samples.length, out = new Uint8Array(44 + n * 2), dv = new DataView(out.buffer);
  const tag = (o, t) => { for (let i = 0; i < 4; i++) out[o + i] = t.charCodeAt(i); };
  tag(0, 'RIFF'); dv.setUint32(4, 36 + n * 2, true); tag(8, 'WAVE'); tag(12, 'fmt ');
  dv.setUint32(16, 16, true); dv.setUint16(20, 1, true); dv.setUint16(22, 1, true);
  dv.setUint32(24, rate, true); dv.setUint32(28, rate * 2, true); dv.setUint16(32, 2, true); dv.setUint16(34, 16, true);
  tag(36, 'data'); dv.setUint32(40, n * 2, true);
  for (let i = 0; i < n; i++) dv.setInt16(44 + i * 2, samples[i], true);
  return out;
}

// Area-averaging resampler (a box filter: it removes what the lower rate cannot carry) + peak normalisation.
function resampleMono(src, srcRate, dstRate, normalise) {
  const ratio = srcRate / dstRate;
  const n = Math.max(1, Math.floor(src.length / ratio));
  const out = new Float32Array(n);
  let peak = 1e-9;
  for (let i = 0; i < n; i++) {
    const a = i * ratio, b = Math.min(src.length, (i + 1) * ratio);
    let sum = 0, w = 0;
    for (let k = Math.floor(a); k < Math.ceil(b); k++) {
      const wk = Math.min(b, k + 1) - Math.max(a, k);
      sum += src[k] * wk; w += wk;
    }
    out[i] = w > 0 ? sum / w : 0;
    const av = Math.abs(out[i]);
    if (av > peak) peak = av;
  }
  const g = normalise ? Math.min(8, 0.9 / peak) : 1;
  const pcm = new Int16Array(n);
  for (let i = 0; i < n; i++) pcm[i] = clamp16(Math.round(out[i] * g * 32767));
  return pcm;
}

// ADPCM size in bytes for a clip of `seconds` at `rate`
const voiceBytes = (seconds, rate) => RCV_HEADER + Math.ceil((Math.floor(seconds * rate) - 1) / 2);

// ---------------------------------------------------------------------------
// transfer time estimate (the device repeats lost chunks, waits for acknowledgements and obeys the duty cycle)
// ---------------------------------------------------------------------------
function airMs(wire, rate) { return (4 + 2 + 1 + wire + 2) * 8 * 1000 / rate; }

// bytes, rate (bit/s), duty (permille, 1000 = unlimited), budgetMs/usedMs: this hour's airtime budget and use.
// Returns { chunks, airMs (our own transmit time), totalMs (wall time), dutyLimited, ok, hours }
function estimate(bytes, rate, duty, budgetMs, usedMs, loss) {
  const chunks = Math.ceil(bytes / FILE_CHUNK);
  const windows = Math.ceil(chunks / FILE_WINDOW);
  const lossFactor = 1 + (loss === undefined ? 0.1 : loss);
  const data = chunks * airMs(63, rate) * lossFactor;
  const own = data + airMs(61, rate) * 2 + airMs(48, rate);                 // offer, offer again at worst, name
  let total = own + windows * (airMs(35, rate) + 350) + 2500;               // acknowledgements + handshake delays
  let limited = false;
  const hourly = budgetMs > 0 ? budgetMs : 3600000 * (duty > 0 ? duty : 1000) / 1000;
  const left = Math.max(0, hourly - (usedMs || 0));
  if (duty < 1000 && own > left) {
    limited = true;
    total = Math.max(total, 2500 + (own - left) * 3600000 / hourly + left);   // wait for the hourly budget to refill
  }
  return { chunks, airMs: Math.round(own), totalMs: Math.round(total), dutyLimited: limited, ok: total <= FILE_MAX_AGE_H * 3600000 };
}

function fmtDuration(ms) {
  const s = Math.max(1, Math.round(ms / 1000));
  if (s < 60) return _('{0} с', s);
  if (s < 3600) { const m = Math.floor(s / 60), r = s % 60; return m < 10 && r >= 5 ? _('{0} мин {1} с', m, r) : _('{0} мин', m); }
  const h = Math.floor(s / 3600), m = Math.round((s % 3600) / 60);
  return m ? _('{0} ч {1} мин', h, m) : _('{0} ч', h);
}
function fmtBytes(n) {
  if (n < 1024) return _('{0} Б', n);
  return _('{0} КБ', (n / 1024).toFixed(n < 10240 ? 1 : 0));
}

// ---------------------------------------------------------------------------
// browser parts
// ---------------------------------------------------------------------------
const PHOTO_PRESETS = [
  { id: 'xs', label: N_('Мини'), target: 4096, side: 320 },
  { id: 's', label: N_('Малое'), target: 8192, side: 480 },
  { id: 'm', label: N_('Среднее'), target: 16384, side: 640 }
];

function loadBitmap(file) {
  if (root.createImageBitmap) {
    return root.createImageBitmap(file, { imageOrientation: 'from-image' }).catch(() => loadViaImg(file));
  }
  return loadViaImg(file);
}
function loadViaImg(file) {
  return new Promise((resolve, reject) => {
    const url = URL.createObjectURL(file);
    const img = new Image();
    img.onload = () => { URL.revokeObjectURL(url); resolve(img); };
    img.onerror = () => { URL.revokeObjectURL(url); reject(new Error('bad image')); };
    img.src = url;
  });
}
function canvasJpeg(canvas, q) {
  return new Promise((resolve, reject) => {
    canvas.toBlob((b) => (b ? resolve(b) : reject(new Error('jpeg'))), 'image/jpeg', q);
  });
}

// Shrink a photo in the browser until it fits `preset.target` bytes: first lower the quality, then the size.
async function compressImage(file, preset) {
  const bmp = await loadBitmap(file);
  const w0 = bmp.width, h0 = bmp.height;
  if (!w0 || !h0) throw new Error('bad image');
  let scale = Math.min(1, preset.side / Math.max(w0, h0));
  let best = null;
  for (let round = 0; round < 8; round++) {
    const w = Math.max(16, Math.round(w0 * scale)), h = Math.max(16, Math.round(h0 * scale));
    const c = document.createElement('canvas');
    c.width = w; c.height = h;
    const g = c.getContext('2d');
    g.fillStyle = '#fff';                                   // JPEG has no transparency
    g.fillRect(0, 0, w, h);
    g.drawImage(bmp, 0, 0, w, h);
    for (const q of [0.72, 0.6, 0.48, 0.36, 0.26]) {
      const blob = await canvasJpeg(c, q);
      best = { blob, w, h, q };
      if (blob.size <= preset.target) { if (bmp.close) bmp.close(); return best; }
    }
    scale *= 0.8;
  }
  if (bmp.close) bmp.close();
  return best;                                              // the caller checks the size against the limit
}

// Decode any audio the phone recorded to mono PCM at 8 kHz (Web Audio resamples while decoding).
async function decodeAudioFile(file) {
  const Ctx = root.OfflineAudioContext || root.webkitOfflineAudioContext;
  if (!Ctx) throw new Error('no web audio');
  const ctx = new Ctx(1, 1, 8000);
  const buf = await new Promise((resolve, reject) => {
    const ab = file.arrayBuffer ? file.arrayBuffer() : Promise.reject(new Error('no arrayBuffer'));
    ab.then((data) => {
      const p = ctx.decodeAudioData(data, resolve, reject);     // callback form for old Safari, promise form elsewhere
      if (p && p.then) p.then(resolve, reject);
    }, reject);
  });
  const ch = buf.numberOfChannels, n = buf.length, mono = new Float32Array(n);
  for (let c = 0; c < ch; c++) {
    const d = buf.getChannelData(c);
    for (let i = 0; i < n; i++) mono[i] += d[i] / ch;
  }
  return { samples: mono, rate: buf.sampleRate, seconds: n / buf.sampleRate };
}

const api = {
  FILE_CHUNK, FILE_WINDOW, RCV_HEADER, PHOTO_PRESETS,
  adpcmEncode, adpcmDecode, wavBytes, resampleMono, voiceBytes,
  airMs, estimate, fmtDuration, fmtBytes,
  compressImage, decodeAudioFile
};
if (typeof module !== 'undefined' && module.exports) module.exports = api;
else root.RCMedia = api;
})(typeof window !== 'undefined' ? window : globalThis);
