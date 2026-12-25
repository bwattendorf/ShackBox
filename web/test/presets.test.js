// node web/test/presets.test.js
// web/presets.js (the offline PRESETS.TXT editor logic) against the format
// and validation of docs/PRESETS.md and crates/presets/src/lib.rs: the same
// lines parse, the same bad lines refuse with the same reason, the canonical
// writer round-trips, duplicate names and the 32-preset limit are caught,
// and the band-limit check matches Preset::check. Also the page's script
// rules (no inline/remote script, nothing fetched).
'use strict';
const assert = require('assert');
const fs = require('fs');
const path = require('path');
const pr = require('../presets.js');

const ROOT = path.join(__dirname, '..', '..');
let passed = 0;
function t(name, fn) { fn(); passed++; console.log('ok ' + name); }

function good(line) {
  const r = pr.parseLine(line);
  assert.ok(r && r.preset, 'expected a preset for: ' + line + ' got ' + JSON.stringify(r));
  return r.preset;
}
function reason(line) {
  const r = pr.parseLine(line);
  assert.ok(r && r.error, 'expected a refusal for: ' + line + ' got ' + JSON.stringify(r));
  return r.error.reason;
}

t('a full valid line parses every field', () => {
  const p = good('POTA 20m CW;14062000;CW;2;POTA;wpm=20;pitch=600');
  assert.strictEqual(p.name, 'POTA 20m CW');
  assert.strictEqual(p.freq_hz, 14062000);
  assert.strictEqual(p.mode, 'CW');
  assert.strictEqual(p.filter, 2);
  assert.strictEqual(p.page, 'POTA');
  assert.deepStrictEqual(p.settings, { wpm: 20, pitch: 600 });
});

t('frequency: hertz, MHz, and the edges', () => {
  assert.strictEqual(good('a;14074000;USB;1;FT8').freq_hz, 14074000);
  assert.strictEqual(good('a;14.074;USB;1;FT8').freq_hz, 14074000);
  assert.strictEqual(good('a;146.94;FM;1;MAIN').freq_hz, 146940000);
  assert.strictEqual(good('a;0.000001;USB;1;MAIN').freq_hz, 1);
  assert.strictEqual(reason('a;0;USB;1;MAIN'), 'bad frequency');       // 0 Hz out of range
  assert.strictEqual(reason('a;1000.0;USB;1;MAIN'), 'bad frequency');  // int part > 999
  assert.strictEqual(reason('a;14.0740001;USB;1;MAIN'), 'bad frequency'); // > 6 decimals
  assert.strictEqual(reason('a;14,074;USB;1;MAIN'), 'bad frequency');
});

t('mode and page names, any case; CWR alias', () => {
  assert.strictEqual(good('a;14074000;cw-r;1;MAIN').mode, 'CW-R');
  assert.strictEqual(good('a;14074000;CWR;1;MAIN').mode, 'CW-R');
  assert.strictEqual(good('a;14074000;nxdn48;1;dv').mode, 'NXDN48');
  assert.strictEqual(good('a;14074000;FM;1;rptdir').page, 'RPTDIR');
  assert.strictEqual(reason('a;14074000;SSB;1;MAIN'), 'bad mode');     // SSB is not a mode here
  assert.strictEqual(reason('a;14074000;FM;1;HOME'), 'bad page');
});

t('filter: 1..3 or FIL1..FIL3', () => {
  assert.strictEqual(good('a;14074000;FM;FIL3;MAIN').filter, 3);
  assert.strictEqual(good('a;14074000;FM;fil2;MAIN').filter, 2);
  assert.strictEqual(reason('a;14074000;FM;0;MAIN'), 'bad filter');
  assert.strictEqual(reason('a;14074000;FM;4;MAIN'), 'bad filter');
});

t('name rules', () => {
  assert.strictEqual(reason(';14074000;FM;1;MAIN'), 'bad name');          // empty
  assert.strictEqual(pr.parseLine('#x;14074000;FM;1;MAIN'), null);        // a #-leading line is a comment
  assert.strictEqual(reason('a;b;14074000;FM;1;MAIN'), 'bad frequency');  // ';' cannot be in a name
  // a name that is 25 chars is too long
  assert.strictEqual(reason('x'.repeat(25) + ';14074000;FM;1;MAIN'), 'bad name');
  // 24 is allowed
  assert.strictEqual(good('x'.repeat(24) + ';14074000;FM;1;MAIN').name.length, 24);
});

t('settings ranges and reasons', () => {
  assert.deepStrictEqual(good('a;14074000;USB;1;FT8;ft8off=1500').settings, { ft8off: 1500 });
  assert.strictEqual(reason('a;14074000;USB;1;FT8;ft8off=99'), 'value out of range');
  assert.strictEqual(reason('a;14074000;USB;1;FT8;ft8off=3001'), 'value out of range');
  assert.strictEqual(reason('a;14062000;CW;1;KEYER;wpm=4'), 'value out of range');
  assert.strictEqual(reason('a;14062000;CW;1;KEYER;wpm=61'), 'value out of range');
  assert.strictEqual(reason('a;14062000;CW;1;KEYER;pitch=299'), 'value out of range');
  assert.strictEqual(reason('a;146940000;FM;1;MAIN;tx=1'), 'unknown setting'); // no transmit key
  assert.strictEqual(reason('a;146940000;FM;1;MAIN;power=100'), 'unknown setting');
  assert.strictEqual(reason('a;146940000;FM;1;MAIN;wpm'), 'setting not key=value');
  assert.strictEqual(reason('a;146940000;FM;1;MAIN;wpm='), 'setting not key=value');
  assert.strictEqual(reason('a;14062000;CW;1;KEYER;wpm=20;wpm=25'), 'setting repeated');
});

t('APRS path, duplex, tone, dcs', () => {
  assert.strictEqual(good('a;144390000;FM;1;APRS;path=WIDE1-1,WIDE2-1').settings.path, 'WIDE1-1,WIDE2-1');
  assert.strictEqual(good('a;144390000;FM;1;APRS;path=wide1-1').settings.path, 'WIDE1-1'); // upper-cased
  assert.strictEqual(reason('a;144390000;FM;1;APRS;path=W-16'), 'value out of range');     // ssid 16 > 15
  assert.strictEqual(reason('a;144390000;FM;1;APRS;path=TOOLONGCALL-1'), 'value out of range'); // call > 6
  assert.strictEqual(good('a;146940000;FM;1;MAIN;duplex=-600000').settings.duplex, -600000);
  assert.strictEqual(reason('a;146940000;FM;1;MAIN;duplex=0'), 'value out of range');
  assert.strictEqual(reason('a;146940000;FM;1;MAIN;duplex=20000001'), 'value out of range');
  assert.strictEqual(good('a;146940000;FM;1;MAIN;tone=100.0').settings.tone, 1000);
  assert.strictEqual(good('a;146940000;FM;1;MAIN;tone=88.5').settings.tone, 885);
  assert.strictEqual(reason('a;146940000;FM;1;MAIN;tone=59.0'), 'value out of range');
  assert.strictEqual(reason('a;146940000;FM;1;MAIN;tone=100.00'), 'value out of range'); // 2 decimals
  assert.strictEqual(good('a;146940000;FM;1;MAIN;dcs=023').settings.dcs, 23);
  assert.strictEqual(reason('a;146940000;FM;1;MAIN;dcs=000'), 'value out of range'); // > 0 required
  assert.strictEqual(reason('a;146940000;FM;1;MAIN;dcs=089'), 'value out of range'); // 8 not octal
  assert.strictEqual(reason('a;146940000;FM;1;MAIN;dcs=23'), 'value out of range');  // must be 3 digits
});

t('too long and missing fields', () => {
  assert.strictEqual(reason('a;14074000;FM;1'), 'missing fields');
  assert.strictEqual(reason('a'.repeat(201)), 'line too long');
  // more than seven settings
  const eight = 'a;146940000;FM;1;MAIN' + ';wpm=20;pitch=600;ft8off=1500;tone=100.0;dcs=023;duplex=-600000;path=W1-1;x=1';
  assert.strictEqual(reason(eight), 'missing fields'); // crate uses Fields for too many settings
});

t('blank lines and comments are skipped', () => {
  assert.strictEqual(pr.parseLine(''), null);
  assert.strictEqual(pr.parseLine('   '), null);
  assert.strictEqual(pr.parseLine('# a comment'), null);
  assert.strictEqual(pr.parseLine('  # indented comment'), null);
});

t('a trailing CR is ignored', () => {
  assert.strictEqual(good('a;14074000;FM;1;MAIN\r').freq_hz, 14074000);
});

t('canonical write round-trips', () => {
  const lines = [
    'POTA 20m CW;14062000;CW;2;POTA;wpm=20;pitch=600',
    '2m APRS;144390000;FM;1;APRS;path=WIDE1-1,WIDE2-1',
    'Club;146940000;FM;1;MAIN;duplex=-600000;tone=100.0;dcs=023',
    'DX;144200000;USB;1;MAIN;duplex=+600000'
  ];
  lines.forEach((l) => {
    const p = good(l);
    const out = pr.writePreset(p);
    assert.strictEqual(out, l, 'canonical form changed: ' + out);
    assert.deepStrictEqual(pr.parseLine(out).preset, p, 're-parse differs');
  });
});

t('loadFile: dedupe, 32-preset limit, problems', () => {
  const r = pr.loadFile(pr.HEADER + '\n' +
    'A;14074000;USB;1;FT8\n' +
    'a;14076000;USB;1;FT8\n' +   // duplicate name (any case)
    'B;bad;USB;1;FT8\n' +        // bad frequency
    '\n' +
    'C;14078000;USB;1;FT8\n');
  assert.strictEqual(r.presets.length, 2);
  assert.deepStrictEqual(r.presets.map((p) => p.name), ['A', 'C']);
  assert.strictEqual(r.problems.length, 2);
  assert.strictEqual(r.problems[0].reason, 'duplicate name');
  assert.strictEqual(r.problems[0].line, 3);
  assert.strictEqual(r.problems[1].reason, 'bad frequency');

  // the 33rd distinct preset is refused as the list being full
  let big = pr.HEADER + '\n';
  for (let i = 0; i < 33; i++) big += 'N' + i + ';14074000;USB;1;FT8\n';
  const rb = pr.loadFile(big);
  assert.strictEqual(rb.presets.length, 32);
  assert.strictEqual(rb.problems.length, 1);
  assert.strictEqual(rb.problems[0].reason, 'list full');
});

t('writeFile round-trips through loadFile', () => {
  const r = pr.loadFile('A;14074000;USB;1;FT8;ft8off=1500\nB;146940000;FM;1;MAIN;duplex=-600000;tone=100.0\n');
  const text = pr.writeFile(r.presets);
  assert.ok(text.indexOf(pr.HEADER) === 0, 'starts with the header');
  const back = pr.loadFile(text);
  assert.strictEqual(back.problems.length, 0);
  assert.deepStrictEqual(back.presets, r.presets);
});

t('band-limit check (Preset::check)', () => {
  const twentym = [{ lo: 14000000, hi: 14350000 }];
  const two = [{ lo: 144000000, hi: 148000000 }];
  assert.strictEqual(pr.check(good('a;14074000;USB;1;FT8'), twentym), null);
  assert.strictEqual(pr.check(good('a;7074000;USB;1;FT8'), twentym), 'frequency out of band');
  assert.strictEqual(pr.check(good('a;14074000;USB;1;FT8'), []), 'no band limits given');
  // a repeater whose input falls outside the limit is refused on the input
  assert.strictEqual(pr.check(good('a;147000000;FM;1;MAIN;duplex=+600000'), two), null); // input 147.6 inside
  assert.strictEqual(pr.check(good('a;147990000;FM;1;MAIN;duplex=+600000'), two), 'repeater input out of band'); // input 148.59 outside
});

t('page: no inline script, no remote script, nothing fetched', () => {
  const html = fs.readFileSync(path.join(ROOT, 'web', 'presets.html'), 'utf8');
  const scripts = html.match(/<script\b[^>]*>/g) || [];
  assert.ok(scripts.length >= 1);
  scripts.forEach((s) => assert.match(s, /src="[a-z0-9_.-]+\.js"/, 'script must be a local file: ' + s));
  assert.ok(!/<script\b[^>]*>[^<\s]/.test(html), 'inline script');
  assert.ok(!/\son[a-z]+=/.test(html), 'inline event handler');
  const js = fs.readFileSync(path.join(ROOT, 'web', 'presets.js'), 'utf8');
  assert.ok(!/fetch\(|XMLHttpRequest|sendBeacon|WebSocket|eval\(|new Function/.test(js), 'the editor must not fetch or eval');
});

console.log(passed + ' passed');
