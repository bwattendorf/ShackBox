// node web/test/hamclock.test.js [WORLD.MAP]
// Checks the HamClock page's pure parts (web/hamclock.js): the world map
// reader on a map written here from the format in world_map.h (node's own
// zlib CRC, not the page's), every flipped byte and cut refused; the sun
// at the 2026 solstices and equinoxes and the equation of time's extremes; the
// projection; great circles against known distances; the SWPC readers on
// the same made-up files the Rust readers are tested with; and the feed
// example the Rust side writes (hamclock_feed.json) parsed as JSON.
// With a real WORLD.MAP (e.g. firmware/card/WORLD.MAP) it also checks
// land and sea at a few known places.
'use strict';
const assert = require('assert');
const fs = require('fs');
const path = require('path');
const zlib = require('zlib');
const H = require('../hamclock.js');

const near = (a, b, tol, what) => assert(Math.abs(a - b) <= tol, `${what}: ${a} vs ${b}`);

// --- world map --------------------------------------------------------
function makeMap(colourAt, palette) {
  const out = [...Buffer.from('SBWMAP1\n'), 360 & 255, 360 >> 8, 180, 0, palette.length, 0, 0, 0];
  palette.forEach((p) => out.push(...p));
  for (let y = 0; y < 180; y++) {
    let x = 0;
    while (x < 360) {
      const c = colourAt(x, y);
      let n = 1;
      while (x + n < 360 && colourAt(x + n, y) === c && n < 271) n++;
      if (n < 16) out.push(c << 4 | (n - 1)); else out.push(c << 4 | 15, n - 16);
      x += n;
    }
  }
  const crc = zlib.crc32(Buffer.from(out));
  out.push(crc & 255, (crc >>> 8) & 255, (crc >>> 16) & 255, crc >>> 24);
  return Uint8Array.from(out);
}
assert.strictEqual(H.crc32(new TextEncoder().encode('123456789'), 9), 0xCBF43926);
// Land in the northern half west of 0, sea elsewhere; a stripe of colour 2.
const pal = [[10, 20, 30], [40, 50, 60], [70, 80, 90]];
const at = (x, y) => (y === 100 ? 2 : (y < 90 && x < 180 ? 1 : 0));
const mf = makeMap(at, pal);
const m = H.parseWorldMap(mf);
assert.deepStrictEqual(m.palette, pal);
for (let y = 0; y < 180; y += 7) for (let x = 0; x < 360; x += 11) assert.strictEqual(m.px[y * 360 + x], at(x, y));
assert.strictEqual(m.px[100 * 360 + 359], 2);
for (let i = 0; i < mf.length; i++) {
  const b = mf.slice(); b[i] ^= 0x55;
  assert.throws(() => H.parseWorldMap(b), /world map/, 'byte ' + i);
}
for (let n = 0; n < mf.length; n += 3) assert.throws(() => H.parseWorldMap(mf.slice(0, n)), /world map/, 'cut ' + n);
assert.throws(() => H.parseWorldMap(Uint8Array.from([...mf, 0])), /world map/);
// A run past the row end, under a good CRC, is refused.
{
  const bad = makeMap(() => 0, [[0, 0, 0]]);
  const body = Array.from(bad.slice(0, bad.length - 4));
  body[19] = 0x0F; body[20] = 255; // first run: 271 pixels, then the row's rest would not fit
  body.splice(21, 0, 0x0F, 255); // ...and another 271: past 360
  const crc = zlib.crc32(Buffer.from(body));
  assert.throws(() => H.parseWorldMap(Uint8Array.from([...body, crc & 255, (crc >>> 8) & 255, (crc >>> 16) & 255, crc >>> 24])), /world map: data/);
}

// --- sun --------------------------------------------------------------
// Declination near the solstices and equinoxes (published values: about
// +23.44 at the June solstice, -23.44 at the December one, 0 at the
// equinoxes); the formulas are good to about 0.01 degree.
near(H.sunAt(Date.UTC(2026, 5, 21, 8, 24)).decl, 23.436, 0.02, 'June solstice');
near(H.sunAt(Date.UTC(2026, 11, 21, 20, 50)).decl, -23.436, 0.02, 'December solstice');
near(H.sunAt(Date.UTC(2026, 2, 20, 14, 46)).decl, 0, 0.02, 'March equinox');
near(H.sunAt(Date.UTC(2026, 8, 23, 0, 5)).decl, 0, 0.02, 'September equinox');
// Equation of time: about -14.2 min near 11 February, +16.4 min near 3 November.
near(H.sunAt(Date.UTC(2026, 1, 11, 12)).eqt, -14.2, 0.2, 'eqt February');
near(H.sunAt(Date.UTC(2026, 10, 3, 12)).eqt, 16.4, 0.2, 'eqt November');
// The sub-solar point at 12:00 UTC is near 0 E, minus the equation of time.
{
  const s = H.sunAt(Date.UTC(2026, 10, 3, 12));
  near(s.lon, -s.eqt / 4, 1e-9, 'sub-solar longitude');
  near(H.sinElev(s.lat, s.lon, s), 1, 1e-12, 'overhead at the sub-solar point');
  near(H.sinElev(-s.lat, s.lon + 180, s), -1, 1e-12, 'the antipode');
  // 6 hours later the sun is 90 degrees further west.
  const s6 = H.sunAt(Date.UTC(2026, 10, 3, 18));
  near(((s.lon - s6.lon) + 360) % 360, 90, 0.1, 'moves west 15 degrees an hour');
}
// Shading: day 0, deep night the maximum, twilight in between and rising.
assert.strictEqual(H.nightAlpha(0.5), 0);
assert.strictEqual(H.nightAlpha(-0.5), H.NIGHT);
let prev = 0;
for (let el = 0; el >= -14; el -= 0.5) {
  const a = H.nightAlpha(Math.sin(el * Math.PI / 180));
  assert(a >= prev - 1e-12 && a <= H.NIGHT, 'darker as the sun sinks, el ' + el);
  prev = a;
}
assert(H.inGreyLine(Math.sin(-3 * Math.PI / 180)) && H.inGreyLine(Math.sin(3 * Math.PI / 180)));
assert(!H.inGreyLine(Math.sin(-7 * Math.PI / 180)) && !H.inGreyLine(0.5));

// --- projection, layout -----------------------------------------------
assert.deepStrictEqual(H.fitRect(1000, 300), { x: 200, y: 0, w: 600, h: 300 });
assert.deepStrictEqual(H.fitRect(400, 600), { x: 0, y: 200, w: 400, h: 200 });
const r = { x: 10, y: 20, w: 720, h: 360 };
assert.deepStrictEqual(H.project(90, -180, r, 0), [10, 20]);
assert.deepStrictEqual(H.project(0, 0, r, 0), [370, 200]);
assert.deepStrictEqual(H.project(-90, 90, r, 0), [550, 380]);
// Centred on 100 W: 100 W is in the middle, 80 E at the left edge.
assert.deepStrictEqual(H.project(0, -100, r, -100), [370, 200]);
assert.deepStrictEqual(H.project(0, 80, r, -100), [10, 200]);

// --- great circles ----------------------------------------------------
// London-Paris about 344 km at 148 degrees; one degree of the equator
// 111.19 km; New York-Boston about 306 km.
{
  const lp = H.greatCircle({ lat: 51.5074, lon: -0.1278 }, { lat: 48.8566, lon: 2.3522 });
  near(lp.km, 344, 2, 'London-Paris'); near(lp.deg, 148, 1, 'London-Paris bearing');
  near(H.greatCircle({ lat: 0, lon: 0 }, { lat: 0, lon: 1 }).km, 111.19, 0.01, 'a degree');
  near(H.greatCircle({ lat: 0, lon: 0 }, { lat: 0, lon: 1 }).deg, 90, 1e-9, 'east');
  near(H.greatCircle({ lat: 40.7128, lon: -74.006 }, { lat: 42.3601, lon: -71.0589 }).km, 306, 2, 'NY-Boston');
  near(H.greatCircle({ lat: 0, lon: 179.5 }, { lat: 0, lon: -179.5 }).km, 111.19, 0.01, 'across the date line');
}

// --- styles -----------------------------------------------------------
assert.deepStrictEqual(H.stationStyle({ src: 'FT8', fix: 'grid', age: 10 }), { colour: H.SRC_COLOUR.FT8, shape: 'square', alpha: 1 });
assert.strictEqual(H.stationStyle({ src: 'DV', fix: 'prefix', age: 0 }).shape, 'ring');
assert.strictEqual(H.stationStyle({ src: 'APRS', fix: 'pos', age: 0 }).shape, 'dot');
near(H.stationStyle({ src: 'WSPR', fix: 'grid', age: 3599 }).alpha, 0.25, 0.01, 'faded');
assert.strictEqual(H.stationStyle({ src: 'WSPR', fix: 'grid', age: 3600 }), null);
assert.strictEqual(H.stationStyle({ src: 'WSPR', fix: 'grid' }), null, 'no age, not drawn');
assert.strictEqual(H.fmtAge(30), '30 s');
assert.strictEqual(H.fmtAge(600), '10 min');
assert.strictEqual(H.fmtAge(5400), '1.5 h');

// --- SWPC readers, same files as crates/hamclock/tests/solar.rs ---------
const data = path.join(__dirname, '..', '..', 'crates', 'hamclock', 'tests', 'data');
const J = (f) => JSON.parse(fs.readFileSync(path.join(data, f), 'utf8'));
assert.deepStrictEqual(H.kpLatest(J('kp_objects.json')), { v: 1.67, t: Date.UTC(2026, 11, 17, 21) });
assert.deepStrictEqual(H.kpLatest(J('kp_rows.json')), { v: 4.67, t: Date.UTC(2026, 11, 17, 21) });
assert.deepStrictEqual(H.f107Latest(J('f107.json')), { v: 91, t: Date.UTC(2026, 11, 17, 22) });
assert.deepStrictEqual(H.xrayLatest(J('xray.json')), { v: 'M5.6', t: Date.UTC(2026, 11, 18, 11, 10) });
assert.strictEqual(H.kpLatest({}), null);
assert.strictEqual(H.f107Latest([{ time_tag: '2026-12-18T00:00:00', frequency: 1415, flux: 50 }]), null);
assert.strictEqual(H.xrayClass(1.647e-7), 'B1.6');
assert.strictEqual(H.xrayClass(1e-4), 'X1.0');
assert.strictEqual(H.xrayClass(2.8e-3), 'X28.0');
assert.strictEqual(H.xrayClass(5e-9), 'A0.5');
assert(Number.isNaN(H.tagMs('2026-12-17')));

// --- the feed the Rust side writes ---------------------------------------
const feed = JSON.parse(fs.readFileSync(path.join(__dirname, 'hamclock_feed.json'), 'utf8'));
assert.strictEqual(feed.v, 1);
assert.strictEqual(feed.own.grid, 'FN31mm');
assert.strictEqual(feed.radio.band, '20m');
assert.strictEqual(feed.solar.xray, 'B1.6');
assert.deepStrictEqual(feed.stations.map((s) => s.src), ['APRS', 'FT8', 'DV', 'WSPR', 'FT4']);
feed.stations.forEach((s) => {
  assert(H.stationStyle(s), s.call + ' drawable');
  const q = H.project(s.lat, s.lon, r, 0);
  assert(q[0] >= r.x && q[0] <= r.x + r.w && q[1] >= r.y && q[1] <= r.y + r.h, s.call + ' on the map');
});

// --- a real WORLD.MAP ---------------------------------------------------
if (process.argv[2]) {
  const w = H.parseWorldMap(fs.readFileSync(process.argv[2]));
  const px = (lat, lon) => w.px[Math.floor(90 - lat) * 360 + Math.floor(lon + 180)];
  // Palette order from mkworldmap.py: 0 sea, 1 land, 2 polar land, 3 coast, 4 border, 5 lake.
  assert.strictEqual(px(0.5, -150.5), 0, 'central Pacific is sea');
  assert.strictEqual(px(-30.5, -20.5), 0, 'south Atlantic is sea');
  assert([1, 4].includes(px(39.5, -100.5)), 'Kansas is land');
  assert([1, 4].includes(px(-25.5, 134.5)), 'central Australia is land');
  assert.strictEqual(px(-85.5, 0.5), 2, 'Antarctica is polar land');
  console.log('WORLD.MAP ok:', w.palette.length, 'colours');
}
// --- the radio serves these very files ------------------------------------
for (const [a, b] of [['hamclock.html', 'hamclock_page.html'], ['hamclock.js', 'hamclock.js']]) {
  const read = (...p) => fs.readFileSync(require('path').join(__dirname, ...p));
  assert(read('..', a).equals(read('..', '..', 'firmware', 'src', 'wifi', b)), 'web/' + a + ' and firmware/src/wifi/' + b + ' are the same');
}
console.log('hamclock ok');
