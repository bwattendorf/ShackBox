// node web/test/logview.test.js
// web/logview.js (the offline ADIF log viewer logic) against a made-up
// ShackBox-style ADIF fixture. Checks parsing (header, records, the
// ShackBox field layout), band-from-frequency, derived mode, search/band/
// mode/date filters, sorting, the duplicate rule (call+band+mode+UTC day),
// totals, a round-trip through export, and that a file cut short mid-record
// drops the partial record. Also the page's script rules (no inline or
// remote script, nothing fetched).
'use strict';
const assert = require('assert');
const fs = require('fs');
const path = require('path');
const lv = require('../logview.js');

const ROOT = path.join(__dirname, '..', '..');
const text = fs.readFileSync(path.join(__dirname, 'logview_sample.adi'), 'utf8');

let passed = 0;
function t(name, fn) { fn(); passed++; console.log('ok ' + name); }
const g = lv.recGet;

t('parse: header and all records', () => {
  const p = lv.parseAdif(text);
  assert.strictEqual(p.truncated, false);
  assert.strictEqual(p.records.length, 7, 'should read 7 records');
  assert.ok(p.header, 'should have a header');
  assert.strictEqual(g(p.header, 'ADIF_VER'), '3.1.4');
  assert.strictEqual(g(p.header, 'PROGRAMID'), 'shackbox-modes');
  const r0 = p.records[0];
  assert.strictEqual(g(r0, 'CALL'), 'K1ABC');
  assert.strictEqual(g(r0, 'QSO_DATE'), '20261220');
  assert.strictEqual(g(r0, 'TIME_ON'), '141500');
  assert.strictEqual(g(r0, 'SUBMODE'), 'FT4');
  // a field name is case-insensitive and stored upper-case
  assert.strictEqual(g(r0, 'call'), 'K1ABC');
});

t('band from frequency when BAND is absent', () => {
  const recs = lv.parseAdif(text).records;
  const ve3 = recs.find((r) => g(r, 'CALL') === 'VE3GHI');
  assert.strictEqual(g(ve3, 'BAND'), '', 'fixture has no BAND field for VE3GHI');
  assert.strictEqual(lv.bandOf(ve3), '30M', '10.1363 MHz is 30M');
  // explicit BAND is used as written
  assert.strictEqual(lv.bandOf(recs[0]), '20M');
  // parseMhz / bandForHz spot checks
  assert.strictEqual(lv.parseMhz('14.0740'), 14074000);
  assert.strictEqual(lv.bandForHz(14074000), '20M');
  assert.strictEqual(lv.bandForHz(1), '');
  assert.strictEqual(lv.parseMhz('abc'), null);
});

t('derived mode shows submode when it adds information', () => {
  const recs = lv.parseAdif(text).records;
  assert.strictEqual(lv.modeOf(recs[0]), 'MFSK/FT4');
  const ja = recs.find((r) => g(r, 'CALL') === 'JA1KLM');
  assert.strictEqual(lv.modeOf(ja), 'DIGITALVOICE/DMR');
  const ssb = recs.find((r) => g(r, 'CALL') === 'G0XYZ');
  assert.strictEqual(lv.modeOf(ssb), 'SSB');
});

t('distinct bands and modes', () => {
  const recs = lv.parseAdif(text).records;
  assert.deepStrictEqual(lv.bands(recs), ['20M', '2M', '30M', '40M', '80M']);
  assert.deepStrictEqual(lv.modes(recs), ['CW', 'DIGITALVOICE/DMR', 'FT8', 'MFSK/FT4', 'SSB']);
});

t('filter by band, mode, search and date', () => {
  const recs = lv.parseAdif(text).records;
  assert.strictEqual(lv.filterRecords(recs, { band: '20M' }).length, 3);
  assert.strictEqual(lv.filterRecords(recs, { mode: 'FT8' }).length, 2);
  assert.strictEqual(lv.filterRecords(recs, { mode: 'MFSK/FT4' }).length, 2);
  // search hits any field, case-insensitive (COMMENT on G0XYZ)
  const s = lv.filterRecords(recs, { search: 'gb-123' });
  assert.strictEqual(s.length, 1);
  assert.strictEqual(g(s[0], 'CALL'), 'G0XYZ');
  assert.strictEqual(lv.filterRecords(recs, { search: 'alex' }).length, 3);
  // date range inclusive
  assert.strictEqual(lv.filterRecords(recs, { dateFrom: '20261221', dateTo: '20261222' }).length, 3);
  assert.strictEqual(lv.filterRecords(recs, { dateFrom: '20261223' }).length, 1);
  assert.strictEqual(lv.filterRecords(recs, { dateTo: '20261219' }).length, 0);
  // combined
  assert.strictEqual(lv.filterRecords(recs, { band: '20M', dateFrom: '20261223' }).length, 1);
});

t('sort by date/time, call, band, freq', () => {
  const recs = lv.parseAdif(text).records;
  const byCall = lv.sortRecords(recs, 'call', 'asc').map((r) => g(r, 'CALL'));
  assert.deepStrictEqual(byCall, ['G0XYZ', 'JA1KLM', 'K1ABC', 'K1ABC', 'K1ABC', 'VE3GHI', 'W2DEF']);
  const descFirst = lv.sortRecords(recs, 'datetime', 'desc')[0];
  assert.strictEqual(g(descFirst, 'QSO_DATE'), '20261223');
  const ascFirst = lv.sortRecords(recs, 'datetime', 'asc')[0];
  assert.strictEqual(g(ascFirst, 'TIME_ON'), '141500');
  // freq sort puts the no-FREQ record (the 20261223 K1ABC) first ascending
  const freqAsc = lv.sortRecords(recs, 'freq', 'asc')[0];
  assert.strictEqual(g(freqAsc, 'FREQ'), '');
  // unknown key: unchanged order
  assert.deepStrictEqual(lv.sortRecords(recs, 'nope', 'asc'), recs);
});

t('sort is stable within equal keys', () => {
  const recs = lv.parseAdif(text).records;
  // the two FT4 K1ABC records share a band key; their order is preserved
  const byBand = lv.sortRecords(recs, 'band', 'asc');
  const twenties = byBand.filter((r) => lv.bandOf(r) === '20M').map((r) => g(r, 'TIME_ON'));
  assert.deepStrictEqual(twenties, ['141500', '142000', '120000']);
});

t('duplicate rule: call + band + mode + UTC day', () => {
  const recs = lv.parseAdif(text).records;
  const flags = lv.dupeFlags(recs);
  // the two 20261220 20M MFSK/FT4 K1ABC are dupes of each other
  const dupeCalls = recs.filter((r, i) => flags[i]).map((r) => g(r, 'CALL') + ' ' + g(r, 'TIME_ON'));
  assert.deepStrictEqual(dupeCalls, ['K1ABC 141500', 'K1ABC 142000']);
  // the third K1ABC (different day, FT8 not FT4) is not a dupe
  assert.strictEqual(flags[6], false);
  assert.strictEqual(lv.dupeKey(recs[0]), 'K1ABC|20M|MFSK/FT4|20261220');
});

t('totals', () => {
  const recs = lv.parseAdif(text).records;
  const tot = lv.totals(recs);
  assert.strictEqual(tot.count, 7);
  assert.strictEqual(tot.calls, 5, 'K1ABC counted once');
  assert.strictEqual(tot.dupes, 2);
  const band20 = tot.byBand.find((x) => x.key === '20M');
  assert.strictEqual(band20.count, 3);
  const ft4 = tot.byMode.find((x) => x.key === 'MFSK/FT4');
  assert.strictEqual(ft4.count, 2);
});

t('export round-trips through parse', () => {
  const recs = lv.parseAdif(text).records;
  const out = lv.toAdif(recs);
  const again = lv.parseAdif(out);
  assert.strictEqual(again.truncated, false);
  assert.strictEqual(again.records.length, recs.length);
  for (let i = 0; i < recs.length; i++) {
    for (const k of recs[i].order) {
      assert.strictEqual(g(again.records[i], k), g(recs[i], k), 'field ' + k + ' changed on round trip');
    }
  }
  // byte length (not character count) is what the field declares
  assert.strictEqual(lv.byteLen('abc'), 3);
  assert.strictEqual(lv.byteLen('\u00e9'), 2, 'e-acute is two UTF-8 bytes');
});

t('export selection re-parses to just that selection', () => {
  const recs = lv.parseAdif(text).records;
  const sel = lv.filterRecords(recs, { band: '20M' });
  const back = lv.parseAdif(lv.toAdif(sel)).records;
  assert.strictEqual(back.length, 3);
  assert.ok(back.every((r) => lv.bandOf(r) === '20M'));
});

t('a value may hold < and >', () => {
  const p = lv.parseAdif('<CALL:5>K1ABC <COMMENT:5><a:1> <EOR>\n');
  assert.strictEqual(p.records.length, 1);
  assert.strictEqual(g(p.records[0], 'COMMENT'), '<a:1>');
});

t('a record cut short (no EOR) is dropped and flagged', () => {
  const p = lv.parseAdif(text + '<CALL:5>Z9ZZZ <QSO_DATE:8>20261224 ');
  assert.strictEqual(p.records.length, 7, 'the partial record is not returned');
  assert.strictEqual(p.truncated, true);
  // a value that runs off the end is also truncation, not a crash
  const p2 = lv.parseAdif('<CALL:9>AB');
  assert.strictEqual(p2.records.length, 0);
  assert.strictEqual(p2.truncated, true);
});

t('no records, no header: empty but safe', () => {
  const p = lv.parseAdif('');
  assert.strictEqual(p.records.length, 0);
  assert.strictEqual(p.header, null);
  assert.deepStrictEqual(lv.totals(p.records), { count: 0, calls: 0, byBand: [], byMode: [], dupes: 0 });
});

t('a file with no header (records only) still parses', () => {
  const p = lv.parseAdif('<CALL:5>K1ABC <BAND:3>20M <MODE:3>FT8 <EOR>\n');
  assert.strictEqual(p.header, null);
  assert.strictEqual(p.records.length, 1);
  assert.strictEqual(g(p.records[0], 'CALL'), 'K1ABC');
});

t('page: no inline script, no remote script, nothing fetched', () => {
  const html = fs.readFileSync(path.join(ROOT, 'web', 'logview.html'), 'utf8');
  const scripts = html.match(/<script\b[^>]*>/g) || [];
  assert.ok(scripts.length >= 1);
  scripts.forEach((s) => assert.match(s, /src="[a-z0-9_.-]+\.js"/, 'script must be a local file: ' + s));
  assert.ok(!/<script\b[^>]*>[^<\s]/.test(html), 'inline script');
  assert.ok(!/\son[a-z]+=/.test(html), 'inline event handler');
  const js = fs.readFileSync(path.join(ROOT, 'web', 'logview.js'), 'utf8');
  assert.ok(!/fetch\(|XMLHttpRequest|sendBeacon|WebSocket|eval\(|new Function/.test(js), 'the viewer must not fetch or eval');
});

console.log(passed + ' passed');
