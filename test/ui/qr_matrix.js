// usage: node qr_matrix.js  -> prints JSON [{text, version, size, rows:[ "0101..", ...]}]
const Q = require('../../firmware/data/qr.js');
const lens = [1400,1500,1600,1700,1800,1900,2000,2100,2200];
function rnd(n, seed) { let x = seed >>> 0, s = ''; for (let i = 0; i < n; i++) { x = (x * 1664525 + 1013904223) >>> 0; s += String.fromCharCode(33 + (x >>> 24) % 90); } return s; }
const out = lens.map((n, i) => { const t = rnd(n, i + 7); const q = Q.encode(t); const rows = []; for (let y = 0; y < q.size; y++) { let r = ''; for (let x = 0; x < q.size; x++) r += q.get(x, y) ? '1' : '0'; rows.push(r); } return { text: t, version: q.version, size: q.size, rows }; });
// a realistic share link with Cyrillic name
const link = 'http://192.168.4.1/#/join/rc2.' + Buffer.from(JSON.stringify({ v: 2, i: '1a2b3c4d', n: 'Семья — дача', f: 869500, r: 4800, p: 10, l: 1, s: '00112233445566778899aabbccddeeff', k: 'a1b2c3d4' })).toString('base64url');
{ const q = Q.encode(link); const rows = []; for (let y = 0; y < q.size; y++) { let r = ''; for (let x = 0; x < q.size; x++) r += q.get(x, y) ? '1' : '0'; rows.push(r); } out.push({ text: link, version: q.version, size: q.size, rows }); }
console.log(JSON.stringify(out));
