/* Minimal QR Code generator for RadioChat: byte mode, error correction level M, versions 1-40.
 * Written for this project from the QR Code (ISO/IEC 18004) algorithm; no network, no dependencies.
 * window.RCQR.toSvg(text) -> <svg> element; window.RCQR.encode(text) -> { size, get(x, y) }.
 * The generated matrix is checked in test/ui with an independent decoder (OpenCV). */
'use strict';
(function (root) {

var ECC_PER_BLOCK = [-1, 10, 16, 26, 18, 24, 16, 18, 22, 22, 26, 30, 22, 22, 24, 24, 28, 28, 26, 26, 26, 26, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28];
var NUM_BLOCKS = [-1, 1, 1, 1, 2, 2, 4, 4, 4, 5, 5, 5, 8, 9, 9, 10, 10, 11, 13, 14, 16, 17, 17, 18, 20, 21, 23, 25, 26, 28, 29, 31, 33, 35, 37, 38, 40, 43, 45, 47, 49];

function rawModules(ver) {
  var r = (16 * ver + 128) * ver + 64;
  if (ver >= 2) {
    var n = Math.floor(ver / 7) + 2;
    r -= (25 * n - 10) * n - 55;
    if (ver >= 7) r -= 36;
  }
  return r;
}
function dataCodewords(ver) {
  return Math.floor(rawModules(ver) / 8) - ECC_PER_BLOCK[ver] * NUM_BLOCKS[ver];
}

// --- Reed-Solomon over GF(256), polynomial 0x11D ---
function gfMul(x, y) {
  var z = 0;
  for (var i = 7; i >= 0; i--) {
    z = (z << 1) ^ ((z >>> 7) * 0x11D);
    z ^= ((y >>> i) & 1) * x;
  }
  return z;
}
function rsGenerator(degree) {
  var res = [];
  for (var i = 0; i < degree - 1; i++) res.push(0);
  res.push(1);
  var root = 1;
  for (var k = 0; k < degree; k++) {
    for (var j = 0; j < res.length; j++) {
      res[j] = gfMul(res[j], root);
      if (j + 1 < res.length) res[j] ^= res[j + 1];
    }
    root = gfMul(root, 2);
  }
  return res;
}
function rsRemainder(data, gen) {
  var res = gen.map(function () { return 0; });
  data.forEach(function (b) {
    var f = b ^ res.shift();
    res.push(0);
    gen.forEach(function (c, i) { res[i] ^= gfMul(c, f); });
  });
  return res;
}

function utf8(text) {
  if (typeof TextEncoder !== 'undefined') return Array.prototype.slice.call(new TextEncoder().encode(text));
  var s = unescape(encodeURIComponent(text)), out = [];
  for (var i = 0; i < s.length; i++) out.push(s.charCodeAt(i));
  return out;
}

function getBit(x, i) { return ((x >>> i) & 1) !== 0; }

function encode(text) {
  var bytes = utf8(text);
  var ver, capBits;
  for (ver = 1; ver <= 40; ver++) {
    capBits = dataCodewords(ver) * 8;
    var ccBits = ver <= 9 ? 8 : 16;
    if (4 + ccBits + bytes.length * 8 <= capBits) break;
  }
  if (ver > 40) throw new Error('QR: text too long');

  // bit stream: mode 0100, length, data, terminator, padding
  var bits = [];
  function put(val, len) { for (var i = len - 1; i >= 0; i--) bits.push((val >>> i) & 1); }
  put(4, 4);
  put(bytes.length, ver <= 9 ? 8 : 16);
  bytes.forEach(function (b) { put(b, 8); });
  put(0, Math.min(4, capBits - bits.length));
  put(0, (8 - bits.length % 8) % 8);
  for (var pad = 0xEC; bits.length < capBits; pad ^= 0xEC ^ 0x11) put(pad, 8);
  var data = [];
  for (var i = 0; i < bits.length; i += 8) {
    var v = 0;
    for (var j = 0; j < 8; j++) v = (v << 1) | bits[i + j];
    data.push(v);
  }

  // split into blocks, add error correction, interleave
  var nb = NUM_BLOCKS[ver], eccLen = ECC_PER_BLOCK[ver];
  var rawCw = Math.floor(rawModules(ver) / 8);
  var numShort = nb - rawCw % nb;
  var shortLen = Math.floor(rawCw / nb);
  var gen = rsGenerator(eccLen);
  var blocks = [];
  for (var b = 0, k = 0; b < nb; b++) {
    var dl = shortLen - eccLen + (b < numShort ? 0 : 1);
    var dat = data.slice(k, k + dl);
    k += dl;
    var ecc = rsRemainder(dat, gen);
    if (b < numShort) dat.push(0);                     // placeholder keeps the columns aligned
    blocks.push(dat.concat(ecc));
  }
  var all = [];
  for (var col = 0; col < blocks[0].length; col++) {
    for (var bl = 0; bl < nb; bl++) {
      if (col !== shortLen - eccLen || bl >= numShort) all.push(blocks[bl][col]);
    }
  }

  // matrix
  var size = ver * 4 + 17;
  var mod = [], fn = [];
  for (var y = 0; y < size; y++) { mod.push(new Array(size).fill(false)); fn.push(new Array(size).fill(false)); }
  function setFn(x, y, dark) { mod[y][x] = dark; fn[y][x] = true; }

  for (var t = 0; t < size; t++) { setFn(6, t, t % 2 === 0); setFn(t, 6, t % 2 === 0); }
  function finder(cx, cy) {
    for (var dy = -4; dy <= 4; dy++) {
      for (var dx = -4; dx <= 4; dx++) {
        var dist = Math.max(Math.abs(dx), Math.abs(dy)), xx = cx + dx, yy = cy + dy;
        if (xx >= 0 && xx < size && yy >= 0 && yy < size) setFn(xx, yy, dist !== 2 && dist !== 4);
      }
    }
  }
  finder(3, 3); finder(size - 4, 3); finder(3, size - 4);
  var pos = [];
  if (ver > 1) {
    var na = Math.floor(ver / 7) + 2;
    var step = ver === 32 ? 26 : Math.ceil((ver * 4 + 4) / (na * 2 - 2)) * 2;
    pos = [6];
    for (var p = size - 7; pos.length < na; p -= step) pos.splice(1, 0, p);
    for (var a = 0; a < na; a++) {
      for (var c = 0; c < na; c++) {
        if ((a === 0 && c === 0) || (a === 0 && c === na - 1) || (a === na - 1 && c === 0)) continue;
        for (var dy2 = -2; dy2 <= 2; dy2++) {
          for (var dx2 = -2; dx2 <= 2; dx2++) setFn(pos[a] + dx2, pos[c] + dy2, Math.max(Math.abs(dx2), Math.abs(dy2)) !== 1);
        }
      }
    }
  }
  function formatBits(mask) {
    var d = mask;                                      // level M = 00, then the mask number
    var rem = d;
    for (var i = 0; i < 10; i++) rem = (rem << 1) ^ ((rem >>> 9) * 0x537);
    var bitsF = ((d << 10) | rem) ^ 0x5412;
    for (var i2 = 0; i2 <= 5; i2++) setFn(8, i2, getBit(bitsF, i2));
    setFn(8, 7, getBit(bitsF, 6));
    setFn(8, 8, getBit(bitsF, 7));
    setFn(7, 8, getBit(bitsF, 8));
    for (var i3 = 9; i3 < 15; i3++) setFn(14 - i3, 8, getBit(bitsF, i3));
    for (var i4 = 0; i4 < 8; i4++) setFn(size - 1 - i4, 8, getBit(bitsF, i4));
    for (var i5 = 8; i5 < 15; i5++) setFn(8, size - 15 + i5, getBit(bitsF, i5));
    setFn(8, size - 8, true);
  }
  formatBits(0);                                       // reserve the area first
  if (ver >= 7) {
    var rv = ver;
    for (var q = 0; q < 12; q++) rv = (rv << 1) ^ ((rv >>> 11) * 0x1F25);
    var vb = (ver << 12) | rv;
    for (var m = 0; m < 18; m++) {
      var col2 = getBit(vb, m), aa = size - 11 + m % 3, bb = Math.floor(m / 3);
      setFn(aa, bb, col2);
      setFn(bb, aa, col2);
    }
  }

  // data modules, zigzag
  var idx = 0;
  for (var right = size - 1; right >= 1; right -= 2) {
    if (right === 6) right = 5;
    for (var vert = 0; vert < size; vert++) {
      for (var jj = 0; jj < 2; jj++) {
        var x = right - jj;
        var upward = ((right + 1) & 2) === 0;
        var yv = upward ? size - 1 - vert : vert;
        if (!fn[yv][x] && idx < all.length * 8) {
          mod[yv][x] = getBit(all[idx >>> 3], 7 - (idx & 7));
          idx++;
        }
      }
    }
  }

  function applyMask(mask) {
    for (var yy = 0; yy < size; yy++) {
      for (var xx = 0; xx < size; xx++) {
        var inv;
        switch (mask) {
          case 0: inv = (xx + yy) % 2 === 0; break;
          case 1: inv = yy % 2 === 0; break;
          case 2: inv = xx % 3 === 0; break;
          case 3: inv = (xx + yy) % 3 === 0; break;
          case 4: inv = (Math.floor(xx / 3) + Math.floor(yy / 2)) % 2 === 0; break;
          case 5: inv = xx * yy % 2 + xx * yy % 3 === 0; break;
          case 6: inv = (xx * yy % 2 + xx * yy % 3) % 2 === 0; break;
          default: inv = ((xx + yy) % 2 + xx * yy % 3) % 2 === 0; break;
        }
        if (inv && !fn[yy][xx]) mod[yy][xx] = !mod[yy][xx];
      }
    }
  }

  function penalty() {
    var score = 0, x, y, run, i;
    var pat1 = [1, 0, 1, 1, 1, 0, 1, 0, 0, 0, 0], pat2 = [0, 0, 0, 0, 1, 0, 1, 1, 1, 0, 1];
    for (var dir = 0; dir < 2; dir++) {
      for (y = 0; y < size; y++) {
        run = 1;
        for (x = 1; x < size; x++) {
          var cur = dir ? mod[x][y] : mod[y][x], prev = dir ? mod[x - 1][y] : mod[y][x - 1];
          if (cur === prev) { run++; if (run === 5) score += 3; else if (run > 5) score += 1; } else run = 1;
        }
        for (x = 0; x + 11 <= size; x++) {
          var m1 = true, m2 = true;
          for (i = 0; i < 11; i++) {
            var v = (dir ? mod[x + i][y] : mod[y][x + i]) ? 1 : 0;
            if (v !== pat1[i]) m1 = false;
            if (v !== pat2[i]) m2 = false;
          }
          if (m1 || m2) score += 40;
        }
      }
    }
    for (y = 0; y < size - 1; y++) {
      for (x = 0; x < size - 1; x++) {
        var c0 = mod[y][x];
        if (c0 === mod[y][x + 1] && c0 === mod[y + 1][x] && c0 === mod[y + 1][x + 1]) score += 3;
      }
    }
    var dark = 0;
    for (y = 0; y < size; y++) for (x = 0; x < size; x++) if (mod[y][x]) dark++;
    var total = size * size;
    score += (Math.ceil(Math.abs(dark * 20 - total * 10) / total) - 1) * 10;
    return score;
  }

  var best = 0, bestScore = Infinity;
  for (var mk = 0; mk < 8; mk++) {
    applyMask(mk);
    formatBits(mk);
    var sc = penalty();
    if (sc < bestScore) { bestScore = sc; best = mk; }
    applyMask(mk);                                     // undo (xor again)
  }
  applyMask(best);
  formatBits(best);

  return { size: size, version: ver, get: function (x, y) { return x >= 0 && y >= 0 && x < size && y < size && mod[y][x]; } };
}

function toSvg(text) {
  var q = encode(text), quiet = 4, n = q.size + quiet * 2;
  var NS = 'http://www.w3.org/2000/svg';
  var svg = document.createElementNS(NS, 'svg');
  svg.setAttribute('viewBox', '0 0 ' + n + ' ' + n);
  svg.setAttribute('shape-rendering', 'crispEdges');
  svg.setAttribute('role', 'img');
  svg.setAttribute('aria-label', (window.RC_T || ((k) => k))('QR-код канала'));
  var bg = document.createElementNS(NS, 'rect');
  bg.setAttribute('width', n);
  bg.setAttribute('height', n);
  bg.setAttribute('fill', '#ffffff');                  // always black on white: scanners need the contrast
  svg.appendChild(bg);
  var d = '';
  for (var y = 0; y < q.size; y++) {
    for (var x = 0; x < q.size; x++) if (q.get(x, y)) d += 'M' + (x + quiet) + ',' + (y + quiet) + 'h1v1h-1z';
  }
  var path = document.createElementNS(NS, 'path');
  path.setAttribute('d', d);
  path.setAttribute('fill', '#000000');
  svg.appendChild(path);
  return svg;
}

root.RCQR = { encode: encode, toSvg: toSvg };
if (typeof module !== 'undefined' && module.exports) module.exports = root.RCQR;
})(typeof window !== 'undefined' ? window : globalThis);
