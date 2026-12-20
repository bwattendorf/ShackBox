// node web/test/webmic.test.js : the page side of the web microphone
// (web/webmic.js): the packet against the shared vector (made with
// Python's hashlib, checked by crates/webmic's tests too), signatures,
// the talker's numbering, the resampler's level and alias rejection, and
// the "why is the microphone off" answers.
'use strict';
const fs = require('fs');
const path = require('path');
const W = require('../webptt.js');
const M = require('../webmic.js');
const hex = (b) => Buffer.from(b).toString('hex');
const enc = (s) => new TextEncoder().encode(s);
let fails = 0;
function ok(c, what) { if (!c) { console.log('FAIL ' + what); fails++; } }

const key = W.keyFromPassword(enc('0123456789abcdef'), 'correct horse');
const ch = enc('CHALLENGE-16BYTE');

// 1. The shared vector.
const v = fs.readFileSync(path.join(__dirname, 'webmic.vectors'), 'utf8').trim();
ok(hex(M.buildPacket(key, ch, M.FLAG_END, 7, 1234, [0, 1, -1, 32767, -32768, 1000])) === v, 'packet equals the shared vector');

// 2. A different key or challenge signs differently; the MAC covers every byte.
const p = M.buildPacket(key, ch, 0, 1, 0, [5, 6, 7]);
const q = M.buildPacket(W.keyFromPassword(enc('0123456789abcdef'), 'wrong'), ch, 0, 1, 0, [5, 6, 7]);
ok(hex(p.slice(-16)) !== hex(q.slice(-16)), 'another key, another MAC');
const r = M.buildPacket(key, ch, 0, 1, 0, [5, 6, 8]);
ok(hex(p.slice(-16)) !== hex(r.slice(-16)), 'another sample, another MAC');
let threw = false;
try { M.buildPacket(key, ch, 0, 1, 0, new Int16Array(1601)); } catch (e) { threw = true; }
ok(threw, '1601 samples refused');

// 3. The talker: sequence always rises, index restarts each over and
// counts samples, the last packet carries the end flag.
const t = new M.Talker(key, ch, 800);
ok(t.put(new Int16Array(800)).length === 0, 'nothing sent before press');
t.press();
let pk = t.put(new Int16Array(2000));
ok(pk.length === 2, 'two full packets from 2000 samples');
pk = pk.concat(t.release());
const hdr = (b) => { const d = new DataView(b.buffer); return { flags: b[3], seq: d.getUint32(4, true), index: d.getUint32(8, true), n: d.getUint16(12, true) }; };
const h = pk.map(hdr);
ok(h.map((x) => x.seq).join() === '1,2,3', 'sequence 1,2,3');
ok(h.map((x) => x.index).join() === '0,800,1600', 'index counts samples');
ok(h[2].n === 400 && h[2].flags === M.FLAG_END && h[0].flags === 0, 'rest sent with the end flag');
t.press();
const h2 = hdr(t.put(new Int16Array(800))[0]);
ok(h2.seq === 4 && h2.index === 0, 'a new over: index 0, sequence keeps rising');

// 4. The resampler: a 1 kHz tone keeps its level, 6 kHz (would alias to
// 2 kHz at 8 kHz) is cut, at 48000 and 44100.
function rms(a) { let s = 0; for (const x of a) s += x * x; return Math.sqrt(s / a.length); }
for (const rate of [48000, 44100, 16000]) {
  for (const [f, lo, hi] of [[1000, 0.95, 1.05], [6000, 0, 0.03]]) {
    if (f >= rate / 2) continue;
    const rs = new M.Resampler(rate);
    let out = [];
    for (let blk = 0; blk < 20; blk++) {
      const x = new Float32Array(2048);
      for (let i = 0; i < 2048; i++) x[i] = 0.5 * Math.sin(2 * Math.PI * f * (blk * 2048 + i) / rate);
      out = out.concat(Array.from(rs.push(x)));
    }
    const want = Math.round(20 * 2048 * 8000 / rate);
    ok(Math.abs(out.length - want) <= 40, `${rate}: ${out.length} samples, about ${want}`);
    const g = rms(out.slice(200)) / (0.5 * 32767 / Math.SQRT2);
    ok(g >= lo && g <= hi, `${rate} Hz input, ${f} Hz tone: gain ${g.toFixed(3)} in ${lo}..${hi}`);
  }
}

// 5. Why the microphone is off.
ok(!M.micAvailability({ isSecureContext: false, mediaDevices: {} }).ok, 'plain http: off');
ok(/secure page/.test(M.micAvailability({ isSecureContext: false }).reason), 'plain http: says why');
ok(!M.micAvailability({ isSecureContext: true }).ok, 'no mediaDevices: off');
ok(M.micAvailability({ isSecureContext: true, mediaDevices: { getUserMedia() {} } }).ok, 'secure with getUserMedia: on');
ok(/refused/.test(M.refusalText({ name: 'NotAllowedError' })), 'refusal in plain words');
ok(M.peak([0, -16384, 100]) === 0.5, 'peak');

if (fails) process.exit(1);
console.log('PASS webmic.js: packets match the shared vector, talker numbering, resampler level and alias cut, mic reasons');
