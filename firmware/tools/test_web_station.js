// The HamClock web page's station pop-up (src/wifi/hamclock_page.html,
// showStation), run in node as it is against a made-up radio: a station
// picked shows what the page knows at once, then the radio's facts, each
// with its source, asked again until the card is read; another station
// picked meanwhile is not overwritten by the first one's answer; the text
// is set as text, never as HTML; a radio that does not answer says so.
// The answers are canned; nothing is fetched.
// Usage: node tools/test_web_station.js   (exit 1 on a failed check)
'use strict';
const fs = require('fs');
const path = require('path');
const vm = require('vm');

const html = fs.readFileSync(path.join(__dirname, '..', 'src', 'wifi', 'hamclock_page.html'), 'utf8');
const a = html.indexOf('// A station or hotspot caller picked on the map or in the list');
const b = html.indexOf('function setBtn(');
let checks = 0, failed = 0;
function ok(c, what) { checks++; if (!c) { failed++; console.log('failed: ' + what); } }
ok(a > 0 && b > a, 'the station script found');
const code = html.slice(a, b);

function page(answer) {
  const timers = [], urls = [];
  const info = { style: {}, textContent: '', set innerHTML(v) { ok(false, 'innerHTML set'); } };
  const ctx = {
    encodeURIComponent, Math, Error, JSON, st: { feed: { own: { lat: 41, lon: -72 } }, sel: null },
    H: { fmtAge: () => '5 min', greatCircle: () => ({ km: 100, deg: 45 }) },
    $: () => info,
    setTimeout(f) { timers.push(f); },
    radioText(u) { urls.push(u); return Promise.resolve().then(() => answer(u, urls.length)); },
  };
  vm.createContext(ctx);
  vm.runInContext(code, ctx);
  return { ctx, info, timers, urls };
}
const settle = () => new Promise((r) => setImmediate(() => setImmediate(r)));
const K1 = { call: 'K1ABC', src: 'FT8', mode: 'FT8', age: 300, grid: 'FN42', fix: 'grid' };
const W9 = { call: 'W9XYZ/P', src: 'DV', age: 10, grid: 'EN54', fix: 'prefix' };
const body = (whole, name, from) => (JSON.stringify({ call: 'K1ABC', whole,
  rows: [['NAME', name, from, 0], ['LOGS', 'no log on the card yet', '', 1]], looked: 'IDS.BIN: not in it' }));

(async () => {
  let p = page((u, n) => (n === 1 ? body(0, 'looking ...', '') : body(1, '<b>Test</b>', 'IDS.BIN 2026-12-01')));
  p.ctx.showStation({ s: K1 });
  ok(p.info.textContent.startsWith('K1ABC  FT8') && p.info.style.display === 'block', 'what the page knows, at once');
  await settle();
  ok(p.urls[0] === '/hamclock/station.json?c=K1ABC&g=FN42', 'the call and the place it sent: ' + p.urls[0]);
  ok(p.info.textContent.includes('NAME: looking ...') && p.timers.length === 1, 'not whole: asked again');
  p.timers.shift()(); await settle();
  ok(p.info.textContent.includes('NAME: <b>Test</b>  (IDS.BIN 2026-12-01)'), 'the name and its source, as text');
  ok(p.info.textContent.includes('LOGS: no log on the card yet') && p.info.textContent.endsWith('IDS.BIN: not in it'), 'why the rest is missing');
  ok(p.timers.length === 0, 'whole: not asked again');

  // another picked while the first is read: the late answer is dropped
  p = page((u) => body(1, u.includes('W9XYZ') ? 'Second' : 'First', ''));
  p.ctx.showStation({ s: K1 }); p.ctx.showStation({ s: W9 }); await settle();
  ok(p.urls[1] === '/hamclock/station.json?c=W9XYZ%2FP', 'a call with a stroke; a place from the prefix is not sent as its own: ' + p.urls[1]);
  ok(p.info.textContent.includes('Second') && !p.info.textContent.includes('First'), 'the last one picked stays');

  // the radio busy, then gone: says so, and stops asking
  p = page(() => { throw new Error('503'); });
  p.ctx.showStation({ s: K1 }); await settle();
  for (let i = 0; i < 10 && p.timers.length; i++) { p.timers.shift()(); await settle(); }
  ok(p.urls.length === 3 && p.info.textContent.includes('the radio did not say more'), 'no answer: said, not asked for ever');
  // the hotspot's page: its heard table, a call in it touched
  const hs = fs.readFileSync(path.join(__dirname, '..', 'src', 'wifi', 'hotspot_page.html'), 'utf8');
  const code2 = hs.slice(hs.indexOf('const $='), hs.indexOf('// The login cookie'));
  ok(code2.includes('function station('), 'the hotspot page has station()');
  let rows = [], built = 0;
  const els = {};
  const el = () => ({ style: {}, set innerHTML(v) { ok(false, 'innerHTML set'); }, insertRow() {
    const w = { cells: [], insertCell() { const c = {}; w.cells.push(c); return c; } }; rows.push(w); built++; return w; } });
  let answer = () => ({ ok: true, status: 200, json: () => Promise.resolve({ call: 'K1ABC', whole: 1, rows: [['NAME', '<i>x</i>', 'IDS.BIN', 0]], looked: 'L' }) });
  const urls = [], timers = [];
  const c2 = { JSON, Error, String, Math, encodeURIComponent, document: { getElementById: (i) => els[i] = els[i] || el() },
    fetch(u) { urls.push(u); return Promise.resolve(answer()); }, setTimeout(f) { timers.push(f); } };
  vm.createContext(c2); vm.runInContext(code2, c2);
  const j = { link: 'idle', ref: '', mod: '', heard: [{ utc: '12:00', call: 'K1ABC/P', sfx: '', ur: 'CQ', r1: '', r2: '', src: 'NET', dur: 2, msg: '' }] };
  c2.show(j); c2.show(JSON.parse(JSON.stringify(j)));
  ok(built === 1, 'the table is not built again while nothing changed (' + built + ')');
  rows[0].cells[1].onclick(); await settle();
  ok(urls[0] === '/hamclock/station.json?c=K1ABC%2FP', 'the call touched is asked: ' + urls[0]);
  ok(els.stn.textContent === 'K1ABC\nNAME: <i>x</i>  (IDS.BIN)\nL', 'its facts, as text: ' + els.stn.textContent);
  els.stn.onclick(); ok(els.stn.style.display === 'none', 'a touch closes it');
  answer = () => ({ ok: false, status: 400 });
  c2.station('CQCQCQ'); await settle();
  ok(els.stn.textContent.includes('is not a callsign'), 'not a callsign: said');
  answer = () => ({ ok: false, status: 503 });
  c2.station('K1ABC'); await settle();
  for (let i = 0; i < 10 && timers.length; i++) { timers.shift()(); await settle(); }
  ok(els.stn.textContent.includes('did not say more') && urls.length === 7, 'busy: said, not asked for ever (' + urls.length + ')');
  console.log('test_web_station ' + checks + ' checks, ' + failed + ' failed');
  process.exit(failed ? 1 : 0);
})();
