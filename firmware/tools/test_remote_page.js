// The radio's main page (src/wifi/web_page.html): the live frame read as
// app/station_live.h has it, the controls it asks for are ones app/
// panel_ctl.c takes, the lists the same as the firmware's, no text set as
// HTML, no other site, and only the signed web PTT keys.
// Usage: node tools/test_remote_page.js   (exit 1 on a failed check)
'use strict';
const fs = require('fs'), path = require('path'), vm = require('vm');
const src = (f) => fs.readFileSync(path.join(__dirname, '..', 'src', f), 'utf8');
const html = src('wifi/web_page.html'), js = /<script>\n([\s\S]*)<\/script>/.exec(html)[1];
let checks = 0, failed = 0;
const ok = (c, what) => { checks++; if (!c) { failed++; console.log('failed: ' + what); } };
new vm.Script(js);
const a = js.indexOf('function parseFrame('), box = vm.createContext({ DataView });
vm.runInContext(js.slice(a, js.indexOf('\nfunction onFrame', a)), box);
const f = new Uint8Array(515), v = new DataView(f.buffer), parse = vm.runInContext('parseFrame', box);
f.set([83, 66, 88, 2]); v.setUint32(4, 14205000, true); v.setUint32(8, 14155000, true); v.setUint32(12, 14255000, true);
v.setUint16(16, 77, true); f[18] = 1; f[19] = 3; v.setInt8(20, -12); f[21] = 90; v.setUint16(22, 475, true); v.setUint16(24, 9800, true); f[26] = 13;
f[34] = 50; f[35] = 100; f[37] = 1; f[40] = 7; f[514] = 9;
const r = parse(f);
ok(r && r.len === 515 && r.hz === 14205000 && r.lo === 14155000 && r.hi === 14255000 && r.sweep === 77, 'the frequency and the sweep');
ok(r && r.mode === 1 && r.tx && r.meter && r.db === -12 && r.po === 9.8 && r.swr === 1.3 && r.can && r.rf === 50, 'the meters');
ok(r && r.bins.length === 475 && r.bins[0] === 7 && r.bins[474] === 9, 'the bins');
for (const n of [0, 39, 40, 514]) ok(parse(f.slice(0, n)) === null, 'cut at ' + n);
const old = f.slice(); old[3] = 1; ok(parse(old) === null, 'another version refused');
const takes = new Set([...src('app/panel_ctl.c').matchAll(/strcmp\(key, "(\w+)"\)/g)].map((m) => m[1]));
const asks = new Set([...js.matchAll(/(?<![.\w])(?:set|lev)\('(\w+)'/g)].map((m) => m[1]));
ok(takes.size === 12 && asks.size === 12, 'the controls found: ' + takes.size + ', ' + asks.size);
for (const k of asks) ok(takes.has(k), 'panel_ctl.c takes ' + k);
for (const k of takes) ok(asks.has(k), 'the page has ' + k);
const names = /names\[RADIO_MODES\] = \{([^}]*)\}/.exec(src('app/memory.c'))[1].match(/"[^"]+"/g).join();
ok(/const MODES=\[([^\]]*)\]/.exec(js)[1].replace(/'/g, '"') === names, 'the modes in the firmware\'s order');
const spans = /spans\[\] = \{ ([^}]*) \}/.exec(src('app/station_live.c'))[1].replace(/ /g, '');
ok(js.includes('[' + spans + '].map(k=>'), 'the spans the radio takes');
const web = src('wifi/web.c');
for (const p of ['/panel.json', '/panel/set', '/panel/open', '/panel/pages', '/station/live', '/station/tune'])
  ok(js.includes("'" + p) && web.includes('"' + p + '"'), p + ' asked and answered');
ok(!/innerHTML=[^;]*(e\.data|value|text|name)/.test(js) && !/insertAdjacentHTML|document\.write|outerHTML/.test(js), 'nothing from the radio set as HTML');
ok(!/https?:\/\//.test(html), 'no other site');
ok((js.match(/\/ptt\//g) || []).length === 1 && !/gen_tx [a-km-z]|tx on/i.test(js.replace(/\/\/.*/g, '')), 'only the signed web PTT keys');
for (const m of js.matchAll(/\$\('([\w-]+)'\)/g)) ok(html.includes('id="' + m[1] + '"'), 'the page has #' + m[1]);
console.log(`test_remote_page: ${checks} checks, ${failed} failed`);
process.exit(failed ? 1 : 0);
