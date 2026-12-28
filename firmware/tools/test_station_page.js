// The station page's own reading of what the radio sends (src/wifi/
// station_page.html), run in node as it is: the live frame (app/
// station_live.h's bytes), park spots, spots to a frequency and mode; and
// that no text from the air is ever set as HTML.
// Usage: node tools/test_station_page.js   (exit 1 on a failed check)
'use strict';
const fs = require('fs');
const path = require('path');
const vm = require('vm');
const html = fs.readFileSync(path.join(__dirname, '..', 'src', 'wifi', 'station_page.html'), 'utf8');
let checks = 0, failed = 0;
function ok(c, what) { checks++; if (!c) { failed++; console.log('failed: ' + what); } }
function fn(name) {                     // a function's text, by its braces
  const a = html.indexOf('function ' + name + '(');
  ok(a > 0, name + ' found');
  let d = 0, i = html.indexOf('{', html.indexOf(')', a));
  for (; i < html.length; i++) {
    if (html[i] === '{') d++;
    if (html[i] === '}' && !--d) break;
  }
  return html.slice(a, i + 1);
}
const bands = html.match(/const BANDS=\[\[.*?\]\];/);
ok(bands, 'BANDS found');
const box = vm.createContext({ DataView, Math, Number, String, Date });
vm.runInContext(bands[0] + ['parseFrame', 'readPota', 'spotTune'].map(fn).join('\n'), box);

const f = new Uint8Array(515), v = new DataView(f.buffer);
f.set([83, 66, 88, 2]);
v.setUint32(4, 14205000, true);
v.setUint16(22, 475, true);
v.setUint16(24, 9800, true); f[26] = 13; f[27] = 2;
v.setUint16(28, 12760, true); v.setUint16(30, 1620, true); v.setUint16(32, 310, true);
f[34] = 100; f[35] = 10; f[36] = 40; f[37] = 1;
f[40] = 7; f[514] = 9;
const r = vm.runInContext('parseFrame', box)(f);
ok(r && r.len === 515, 'a whole frame');
ok(r && r.po === 9.8 && r.swr === 1.3 && r.temp === 2 && r.vd === 12.76 && r.id === 1.62 && r.ib === 0.31, 'the meters');
ok(r && r.rf === 100 && r.max === 10 && r.alc === 40 && r.can === true, 'the settings');
ok(r && r.bins.length === 475 && r.bins[0] === 7 && r.bins[474] === 9, 'the bins, first and last');
ok(Object.values(r).includes(14205000), 'the frequency');
for (const n of [0, 3, 39, 40, 514]) ok(vm.runInContext('parseFrame', box)(f.slice(0, n)) === null, 'cut at ' + n);
const old = f.slice(); old[3] = 1;
ok(vm.runInContext('parseFrame', box)(old) === null, 'another version refused');

const pota = vm.runInContext('readPota', box)([
  { activator: 'W1AW', reference: 'US-0001', frequency: '14062', mode: 'CW', spotTime: '2026-12-28T01:00:00', name: '<b>x</b>' },
  { activator: 'K1ABC', reference: 'US-0002', frequency: '', mode: 'SSB', spotTime: '2026-12-28T01:00:00' },
  { activator: 'K2ABC', reference: 'US-0003', frequency: '7200', mode: 'SSB', invalid: true, spotTime: '2026-12-28T01:00:00' },
], Date.parse('2026-12-28T01:05:00Z'));
ok(pota.length === 1 && pota[0].call === 'W1AW', 'only spots with a frequency, not withdrawn');
ok(vm.runInContext('spotTune', box)({}) === null, 'nothing to tune to');
// innerHTML only for the clocks' digits and the fixed band names with a count
const set = [...html.matchAll(/(\S{0,12})\.(innerHTML|outerHTML)|insertAdjacentHTML|document\.write/g)].map(m => html.slice(m.index, m.index + 60));
const fixed = [/\$\('utc'\)\.innerHTML=two\(/, /\$\('loc'\)\.innerHTML=two\(/, /e\.innerHTML='<span>'\+b\[0\]\+/];
ok(set.length === 3 && set.every(t => fixed.some(x => x.test(t))), 'text from the air is never set as HTML: ' + set.join(' | '));
ok(!/\/ptt|tx on/i.test(html), 'nothing there keys the radio');
const hosts = [...new Set(html.match(/https?:\/\/[a-z0-9.-]+/gi) || [])].filter(h => !/w3\.org/.test(h));
ok(hosts.every(h => /^https:\/\/(api\.)?pota\.app$/.test(h)), 'no other site: ' + hosts);
ok(/park:/.test(html) && !/park:\s*(true|1|!0)\b/.test(html), 'park spots are off by default');
console.log('test_station_page: ' + checks + ' checks, ' + failed + ' failed');
process.exit(failed ? 1 : 0);
