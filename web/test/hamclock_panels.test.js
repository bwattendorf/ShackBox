// node web/test/hamclock_panels.test.js
// The HamClock page's panels (web/hamclock.js): the documents the Rust side
// writes (hamclock_space.json, hamclock_space_nodata.json,
// hamclock_hotspot.json, hamclock_feed.json, all made by crates/hamclock's
// tests) read and checked, bad documents refused, the age fade, the band
// table with "heard" over the estimate, the solar tiles, the no-data line,
// the hotspot list and the polling back-off. Made-up stations only.
'use strict';
const assert = require('assert');
const fs = require('fs');
const path = require('path');
const H = require('../hamclock.js');

const fx = (f) => fs.readFileSync(path.join(__dirname, f), 'utf8');
const space = H.parseDoc(fx('hamclock_space.json'), 'space');
const none = H.parseDoc(fx('hamclock_space_nodata.json'), 'space');
const hot = H.parseDoc(fx('hamclock_hotspot.json'), 'hotspot');
const feed = H.parseDoc(fx('hamclock_feed.json'), 'feed');

// --- bad documents ------------------------------------------------------
assert.throws(() => H.parseDoc('{"v":1,"stations":[', 'feed'), SyntaxError, 'cut JSON');
assert.throws(() => H.parseDoc('', 'feed'), SyntaxError);
assert.throws(() => H.parseDoc('<html>', 'space'), SyntaxError);
assert.throws(() => H.parseDoc('{"v":2,"stations":[]}', 'feed'), /version 1/);
assert.throws(() => H.parseDoc('[]', 'feed'), /version 1/);
assert.throws(() => H.parseDoc('null', 'hotspot'), /version 1/);
assert.throws(() => H.parseDoc('{"v":1,"stations":{}}', 'feed'), /no stations/);
assert.throws(() => H.parseDoc('{"v":1}', 'hotspot'), /no callers/);
assert.throws(() => H.parseDoc('{"v":1,"bands":{"groups":7}}', 'space'), /band groups/);
assert.strictEqual(H.parseDoc('{"v":1,"now":7,"stations":[]}', 'feed').now, 7);

// --- age fade ----------------------------------------------------------
// The radio's percent is used as sent, and it agrees with the page's own
// rule (to 1 % from the integer rounding).
assert.strictEqual(H.fadeAlpha({ age: 10, fade: 40 }), 0.4);
for (const age of [0, 900, 901, 1800, 2250, 3000, 3599]) {
  const own = H.fadeAlpha({ age });
  const radio = 100 - Math.floor((age - 900) * 75 / 2700);
  assert(Math.abs(own * 100 - Math.min(100, radio)) <= 1, 'age ' + age);
}
let prev = 2;
for (let age = 0; age < 3600; age += 37) {
  const a = H.fadeAlpha({ age });
  assert(a <= prev && a > 0.25, 'fades steadily, age ' + age);
  prev = a;
}
assert.strictEqual(H.fadeAlpha({ age: 3600 }), null, 'gone at an hour');
assert.strictEqual(H.fadeAlpha({ age: 10, fade: 'x' }), 1, 'odd fade: the page rule');
assert.strictEqual(H.fadeAlpha({ fade: 50 }), null, 'no age: not drawn');
assert.strictEqual(H.fadeAlpha(null), null);
feed.stations.forEach((s) => assert.strictEqual(H.stationStyle(s).alpha, s.fade / 100));
hot.callers.forEach((c) => assert.strictEqual(H.fadeAlpha(c), c.fade / 100));

// --- hotspot -----------------------------------------------------------
assert.strictEqual(hot.on, true);
const rows = H.hotspotRows(hot);
assert.deepStrictEqual(rows.map((r) => r.call), ['W1BAW', 'K1ABC', 'N0CALL', 'VE3/K1ABC/P', 'N0CALL-7']);
assert.deepStrictEqual(rows[0], { call: 'W1BAW', mode: 'DMR', dir: 'RF', where: 'TG 3100', place: 'FN42', approx: true, age: 5, alpha: 1 });
assert.strictEqual(rows[2].place, '-', 'no place known');
assert.strictEqual(rows[3].place, '(prefix)');
assert.deepStrictEqual([rows[4].where, rows[4].dir, rows[4].approx, rows[4].alpha], ['America-Link', 'Net', false, 0.7]);
assert.strictEqual(H.callerStyle(hot.callers[2]), null, 'no place: listed, not drawn');
assert.strictEqual(H.callerStyle(hot.callers[0]).shape, 'diamond-ring');
assert.strictEqual(H.callerStyle(hot.callers[4]).shape, 'diamond');
assert.deepStrictEqual(H.hotspotRows({ v: 1, callers: [{ call: 'N0OLD', age: 4000 }] }), []);
assert.deepStrictEqual(H.hotspotRows(null), []);

// --- band table ----------------------------------------------------------
const day = H.bandRows(space, true);
assert.deepStrictEqual(day.map((r) => r.band), ['160-80m', '60-40m', '30-20m', '17-15m', '12-10m']);
assert.deepStrictEqual(day.map((r) => [r.day.text, r.night.text]), [
  ['Poor', 'Good'], ['Fair', 'Good'], ['Heard', 'Fair'], ['Good', 'Poor'], ['Heard', 'Poor']]);
assert.deepStrictEqual([day[2].heard, day[2].heardAge, day[2].now], [3, 100, 'day']);
const night = H.bandRows(space, false);
assert.deepStrictEqual(night.map((r) => [r.day.text, r.night.text]), [
  ['Poor', 'Good'], ['Fair', 'Good'], ['Good', 'Heard'], ['Good', 'Poor'], ['Fair', 'Heard']], 'heard goes in the current column');
const nopos = H.bandRows(space, null);
assert.deepStrictEqual(nopos.map((r) => r.day.cls), ['poor', 'fair', 'good', 'good', 'fair'], 'no position: the estimate as sent');
assert.strictEqual(nopos[2].heard, 3, '...and heard in its own column');
// Every cell has words as well as a colour class.
day.concat(night, nopos).forEach((r) => [r.day, r.night].forEach((c) => assert(c.text && c.cls)));
const unk = H.bandRows(none, true);
assert(unk.every((r) => r.day.text === '?' && r.night.cls === 'unknown' && !r.heard));
assert.deepStrictEqual(H.condCell('bogus'), { text: '?', cls: 'unknown' });
assert.deepStrictEqual(H.bandRows({}, true), []);
assert.strictEqual(space.bands.kind, 'estimate', 'the radio labels it an estimate');

// --- solar tiles and the line under them ----------------------------------
const tiles = H.solarTiles(space, space.utc);
assert.deepStrictEqual(tiles.map((t) => t.k + '=' + t.v + ':' + t.lvl[0]), [
  'SFI=142:moderate', 'Kp=2.3:quiet', 'A=8:unsettled', 'SSN=96:', 'X-ray=C1.2:', 'R=R0:none', 'S=S0:none', 'G=G0:none']);
assert(tiles.every((t) => !t.old));
const later = H.solarTiles(space, space.utc + 2 * 86400);
assert.deepStrictEqual(later.filter((t) => t.old).map((t) => t.k), ['Kp', 'A', 'X-ray', 'R', 'S', 'G'], 'flux and SSN keep three days');
assert.deepStrictEqual(H.solarTiles({ kp: 6.33, a: 40, sfi: 70, scales: { r: 3, s: 1, g: 2 } }, 0).map((t) => t.lvl[1]),
  ['poor', 'poor', 'poor', 'poor', 'fair', 'fair']);
assert.deepStrictEqual(H.solarTiles({ xray: '"><b>' }, 0), [], 'odd X-ray text not shown');
assert.deepStrictEqual(H.solarTiles(none, none.utc), []);
assert.deepStrictEqual(H.spaceLine(space), { text: 'NOAA SWPC, fetched 20 min ago', warn: false });
assert.deepStrictEqual(H.spaceLine(none), { text: 'No internet through this Wi-Fi', warn: true });
assert.deepStrictEqual(H.spaceLine({ ok: true, age: 50000, why_text: 'Space weather is old' }), { text: 'Space weather is old (data 13.9 h old)', warn: true });
assert.strictEqual(H.spaceLine(null).warn, true);

// --- day or night, back-off ------------------------------------------------
// 12:00 UTC near the December solstice: day at 0 E, night at 180 E.
const noon = Date.UTC(2026, 11, 20, 12);
assert.strictEqual(H.isDayAt({ lat: 0, lon: 0 }, noon), true);
assert.strictEqual(H.isDayAt({ lat: 0, lon: 180 }, noon), false);
assert.strictEqual(H.isDayAt(null, noon), null);
assert.deepStrictEqual([0, 1, 2, 3].map((f) => H.nextDelay(5000, f)), [5000, 10000, 20000, 40000]);
assert.strictEqual(H.nextDelay(5000, 50), 300000, 'at most 5 minutes');
assert.strictEqual(H.nextDelay(60000, -3), 60000);
// --- who heard me ------------------------------------------------------------
const heard = H.parseDoc(fx('hamclock_heard.json'), 'heard');
let hr = H.heardRows(heard, 1797600000);
assert.deepStrictEqual(hr.map((r) => r.call), ['G0ABC', 'JA1ABC', 'K9XYZ'], 'one over two hours old is gone');
assert.strictEqual(hr[0].age, 60); assert(hr[0].alpha > hr[1].alpha);
assert.strictEqual(hr[2].age, null); assert.strictEqual(hr[2].snr, null);
assert.deepStrictEqual(H.heardRows(heard, 1797600000 + 90000).map((r) => r.call), ['K9XYZ']);
assert.strictEqual(H.heardRows(heard, 0).length, 3, 'no clock: from when they were fetched');
assert.strictEqual(H.heardRows(null, 5).length, 0);
assert.strictEqual(H.heardLine(heard, hr), '');
assert(/^Off/.test(H.heardLine({ state: 'off' }, []))); assert(/waiting/.test(H.heardLine({ state: 'waiting' }, [])));
assert(/^Nobody/.test(H.heardLine({ state: 'on' }, []))); assert(/^No reports/.test(H.heardLine(null, [])));
assert.throws(() => H.parseDoc('{"v":1}', 'heard'), /no spots/);
const pp = H.pathPoints({ lat: 42.5, lon: -71 }, { lat: 35.5, lon: 139 }, 48);
assert.strictEqual(pp.length, 49);
assert(Math.abs(pp[0].lat - 42.5) < 1e-6 && Math.abs(pp[48].lon - 139) < 1e-6);
assert(Math.max(...pp.map((p) => p.lat)) > 70, 'Boston to Japan goes over the Arctic');
assert.strictEqual(H.pathPoints({ lat: 0, lon: 0 }, { lat: 0, lon: 180 }, 8).length, 2, 'the far side of the world: a plain line');
console.log('hamclock panels ok');
