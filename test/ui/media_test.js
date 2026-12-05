// node test/ui/media_test.js : ADPCM round trip, container checks, resampler, time estimate
const M = require('../../firmware/data/media.js');
let fails = 0;
const ok = (c, m) => { if (!c) { fails++; console.log('FAIL: ' + m); } else console.log('ok   : ' + m); };

// speech-like test signal: a few formants with a slow amplitude envelope, 8 kHz
function signal(n, rate) {
  const s = new Float32Array(n);
  for (let i = 0; i < n; i++) {
    const t = i / rate, env = 0.55 + 0.45 * Math.sin(2 * Math.PI * 3 * t);
    s[i] = env * (0.5 * Math.sin(2 * Math.PI * 220 * t) + 0.3 * Math.sin(2 * Math.PI * 660 * t + 1) + 0.15 * Math.sin(2 * Math.PI * 1500 * t + 2));
  }
  return s;
}
function snr(a, b) {
  let sig = 0, err = 0;
  for (let i = 0; i < a.length; i++) { sig += a[i] * a[i]; const d = a[i] - b[i]; err += d * d; }
  return 10 * Math.log10(sig / err);
}

for (const rate of [4000, 6000, 8000]) {
  const f = signal(rate * 3, rate);
  const pcm = M.resampleMono(f, rate, rate, true);
  const enc = M.adpcmEncode(pcm, rate);
  const dec = M.adpcmDecode(enc);
  ok(dec && dec.rate === rate && dec.samples.length === pcm.length, 'round trip keeps rate and sample count at ' + rate + ' Hz');
  ok(enc.length === M.voiceBytes(3, rate), 'size matches voiceBytes() at ' + rate + ' Hz (' + enc.length + ' B for 3 s)');
  ok(snr(pcm, dec.samples) > 20, 'SNR > 20 dB at ' + rate + ' Hz: ' + snr(pcm, dec.samples).toFixed(1) + ' dB');
}
// odd and tiny lengths
for (const n of [1, 2, 3, 4, 5, 101, 1000]) {
  const pcm = new Int16Array(n).map((_, i) => Math.round(8000 * Math.sin(i / 5)));
  const enc = M.adpcmEncode(pcm, 6000), dec = M.adpcmDecode(enc);
  ok(dec && dec.samples.length === n && dec.samples[0] === pcm[0], 'length ' + n + ' decodes with the first sample exact');
}
// decoder follows the encoder exactly (no drift): re-encoding the decoded signal is stable
{
  const pcm = M.resampleMono(signal(24000, 8000), 8000, 8000, true), enc = M.adpcmEncode(pcm, 8000), dec = M.adpcmDecode(enc);
  const q = pcm.length >> 2, rmsErr = (a, b) => { let e = 0; for (let i = a; i < b; i++) { const d = pcm[i] - dec.samples[i]; e += d * d; } return Math.sqrt(e / (b - a)); };
  const first = rmsErr(0, q), last = rmsErr(3 * q, 4 * q);
  ok(last < first * 2 + 50, 'no drift: RMS error ' + first.toFixed(0) + ' in the first quarter, ' + last.toFixed(0) + ' in the last');
}
// damaged containers are rejected
const good = M.adpcmEncode(new Int16Array(100).fill(500), 6000);
const bad = (f) => { const b = Uint8Array.from(good); f(b); return M.adpcmDecode(b); };
ok(M.adpcmDecode(good) !== null, 'valid container accepted');
ok(bad((b) => { b[0] = 0; }) === null, 'bad magic rejected');
ok(bad((b) => { b[2] = 2; }) === null, 'bad version rejected');
ok(bad((b) => { b[3] = 0; }) === null, 'rate 0 rejected');
ok(bad((b) => { b[10] = 200; }) === null, 'step index out of range rejected');
ok(bad((b) => { b[7] = 255; }) === null, 'sample count that does not match the length rejected');
ok(M.adpcmDecode(good.subarray(0, good.length - 1)) === null, 'truncated container rejected');
ok(M.adpcmDecode(new Uint8Array(5)) === null && M.adpcmDecode(null) === null, 'short input rejected');
// wav
const wav = M.wavBytes(new Int16Array([1, -2, 3]), 8000);
ok(wav.length === 50 && String.fromCharCode(...wav.slice(0, 4)) === 'RIFF' && String.fromCharCode(...wav.slice(8, 12)) === 'WAVE', 'WAV header');
// resampler: a 1 kHz tone survives 8000 -> 4000; a 3.5 kHz tone is attenuated (it is above the new Nyquist)
{
  const tone = (f) => { const s = new Float32Array(8000); for (let i = 0; i < s.length; i++) s[i] = 0.5 * Math.sin(2 * Math.PI * f * i / 8000); return s; };
  const rms = (a) => Math.sqrt(a.reduce((x, v) => x + v * v, 0) / a.length);
  const lo = M.resampleMono(tone(1000), 8000, 4000, false), hi = M.resampleMono(tone(3500), 8000, 4000, false);
  ok(lo.length === 4000, 'resampled length');
  ok(rms(hi) < rms(lo) * 0.5, 'a tone above the new Nyquist is attenuated (box filter): ' + (rms(hi) / rms(lo)).toFixed(2));
}
// estimate: sanity against the numbers in the README
{
  const e1 = M.estimate(8192, 4800, 1000, 0, 0);
  ok(e1.chunks === 222 && !e1.dutyLimited && e1.ok, '8 KB at 4800 bit/s, no duty limit: ' + M.fmtDuration(e1.totalMs));
  ok(e1.totalMs > 222 * 120 && e1.totalMs < 120000, 'time is more than the bare air time and below 2 min');
  const e2 = M.estimate(8192, 1200, 10, 36000, 0);          // 1 % duty = 36 s per hour; 8 KB at 1200 bit/s is ~106 s of air
  ok(e2.dutyLimited && e2.totalMs > 3600000 * 1.5, '8 KB at 1200 bit/s and 1 % duty needs well over an hour: ' + M.fmtDuration(e2.totalMs));
  const e2b = M.estimate(8192, 4800, 10, 36000, 0);
  ok(!e2b.dutyLimited, '8 KB at 4800 bit/s fits into the 36 s hourly budget of 1 %: ' + M.fmtDuration(e2b.totalMs));
  const e3 = M.estimate(32768, 1200, 10, 36000, 0);
  ok(!e3.ok, '32 KB at 1200 bit/s and 1 % duty is refused: ' + M.fmtDuration(e3.totalMs));
  const e4 = M.estimate(32768, 38400, 100, 360000, 0);
  ok(e4.ok && e4.totalMs < 600000, '32 KB at 38400 bit/s and 10 % duty is fine: ' + M.fmtDuration(e4.totalMs));
}
ok(M.fmtDuration(45000) === '45 с' && M.fmtDuration(125000) === '2 мин 5 с' && M.fmtDuration(7500000) === '2 ч 5 мин', 'duration formatting');
ok(M.fmtBytes(500) === '500 Б' && M.fmtBytes(2048) === '2.0 КБ' && M.fmtBytes(32768) === '32 КБ', 'size formatting');
console.log(fails ? '\n' + fails + ' FAILED' : '\nALL PASSED');
process.exit(fails ? 1 : 0);
