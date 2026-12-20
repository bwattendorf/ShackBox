// node --expose-gc web/test/mapmake.test.js
// The in-browser map maker (web/osmpbf.js + web/mapmake.js) against
// tools/mapbake: the same data as OSM XML (for mapbake) and as .osm.pbf
// (written by our own test encoder, web/test/pbfwrite.js) must give the same
// bytes. Also: damaged and cut files end in errors, the area clipping,
// merging several extracts, the memory bound, and that the reader
// web/o7map.js reads every file made. Needs cargo (builds mapbake once).
// UPDATE_GOLDEN=1 rewrites web/test/golden/*.o7m (read by crates/mapfile's
// test tools/mapbake/tests/mapmake_golden.rs, through crates/mapfile).
'use strict';
const assert = require('assert');
const fs = require('fs');
const os = require('os');
const path = require('path');
const zlib = require('zlib');
const { execFileSync } = require('child_process');
const pbf = require('../osmpbf.js');
const mm = require('../mapmake.js');
const o7 = require('../o7map.js');
const W = require('./pbfwrite.js');

const ROOT = path.join(__dirname, '..', '..');
const FIXTURE = path.join(ROOT, 'tools', 'mapbake', 'tests', 'fixture.osm');
const GOLDEN = path.join(__dirname, 'golden');
const TMP = fs.mkdtempSync(path.join(os.tmpdir(), 'mapmake-'));

let passed = 0;
async function t(name, fn) {
  const t0 = Date.now();
  await fn();
  passed++;
  console.log('ok', name, '(' + (Date.now() - t0) + ' ms)');
}

// ---- mapbake --------------------------------------------------------------

let BAKE = path.join(ROOT, 'target', 'release', 'mapbake');
execFileSync('cargo', ['build', '--release', '-q', '-p', 'mapbake'], { cwd: ROOT, stdio: 'inherit' });
if (process.env.CARGO_TARGET_DIR) BAKE = path.join(process.env.CARGO_TARGET_DIR, 'release', 'mapbake');

function mapbake(xmlFile, box, step) {
  const out = path.join(TMP, 'bake.o7m');
  try { fs.unlinkSync(out); } catch (e) { /* none yet */ }
  const args = [xmlFile, out, '--bbox', ...box.map(String)];
  if (step) args.push(String(step));
  try { execFileSync(BAKE, args, { stdio: 'pipe' }); } catch (e) { return null; }
  return fs.readFileSync(out);
}

const src = (buf, chunk) => ({ size: buf.length, open: () => (chunk ? chunked(buf, chunk) : new Uint8Array(buf)) });
async function* chunked(buf, n) { for (let i = 0; i < buf.length; i += n) yield new Uint8Array(buf.subarray(i, i + n)); }
const areaOf = (b) => mm.bbox(b[0], b[1], b[2], b[3]);

async function same(xmlFile, data, box, step, variants) {
  const want = mapbake(xmlFile, box, step);
  for (const v of variants) {
    const file = W.write(data, v.w || {});
    let got = null, err = null;
    try { got = await mm.make([src(file, v.chunk)], areaOf(box), { step: step || null, ownInflate: v.own }); } catch (e) { err = e; }
    if (want === null) {
      assert(err && /nothing from the extract/.test(err.message), 'mapbake baked nothing, so must we: ' + JSON.stringify(v));
      continue;
    }
    if (err) throw err;
    assert.strictEqual(Buffer.compare(want, Buffer.from(got.bytes)), 0, 'bytes differ from mapbake: box ' + box + ' step ' + step + ' ' + JSON.stringify(v));
    o7.parse(got.bytes);
  }
  return want;
}

const VARIANTS = [
  {},
  { own: true },
  { w: { compress: false } },
  { w: { dense: false, per: 3 }, chunk: 7 },
  { w: { per: 2 }, chunk: 1, own: true },
];

// ---- random extracts ------------------------------------------------------

function rng(seed) {
  let s = seed >>> 0;
  return () => { s = (s + 0x6D2B79F5) >>> 0; let x = s; x = Math.imul(x ^ (x >>> 15), x | 1); x ^= x + Math.imul(x ^ (x >>> 7), x | 61); return ((x ^ (x >>> 14)) >>> 0) / 4294967296; };
}
function fmt7(v) {
  const neg = v < 0; v = Math.abs(v);
  return (neg ? '-' : '') + Math.floor(v / 1e7) + '.' + String(v % 1e7).padStart(7, '0');
}
function esc(s) { return s.replace(/&/g, '&amp;').replace(/</g, '&lt;').replace(/>/g, '&gt;').replace(/"/g, '&quot;'); }

// Made-up geometry in open country (no real places or addresses): random
// walks of roads and rivers, kept and dropped tags, place names with
// non-ASCII letters and over-long names, ways with missing nodes.
function randomData(seed, nWays, baseLat, baseLon) {
  const r = rng(seed), nodes = [], ways = [];
  let id = 1000;
  const KINDS = [['highway', 'primary'], ['highway', 'residential'], ['highway', 'motorway_link'], ['highway', 'footway'],
    ['waterway', 'river'], ['natural', 'water'], ['building', 'yes'], ['highway', 'trunk'], ['waterway', 'stream'], ['highway', 'track']];
  for (let w = 0; w < nWays; w++) {
    const len = 2 + Math.floor(r() * (r() < 0.1 ? 700 : 30));
    let lat = baseLat + Math.floor(r() * 200000), lon = baseLon + Math.floor(r() * 200000);
    const refs = [];
    for (let i = 0; i < len; i++) {
      if (i > 0 && r() < 0.05 && refs.length) { refs.push(refs[Math.floor(r() * refs.length)]); continue; }
      lat += Math.floor((r() - 0.5) * 6000); lon += Math.floor((r() - 0.5) * 6000);
      nodes.push({ id: ++id, lat, lon, tags: [] });
      refs.push(id);
    }
    if (r() < 0.05) refs.splice(1, 0, 999); // a node the extract does not have
    const tags = [KINDS[Math.floor(r() * KINDS.length)]];
    if (r() < 0.3) tags.push(['name', 'Road ' + w]);
    ways.push({ id: 50000 + w, refs, tags });
  }
  const NAMES = ['Pine & Fir', 'Zoë "Hill"', 'A very long settlement name that goes on and on', 'Café <Nord>', '東京', 'Mill'];
  const PL = ['city', 'town', 'village', 'hamlet', 'locality', 'suburb'];
  for (let p = 0; p < 40; p++) {
    const tags = [['place', PL[Math.floor(r() * PL.length)]]];
    if (r() < 0.9) tags.push(['name', NAMES[Math.floor(r() * NAMES.length)] + (r() < 0.5 ? ' ' + p : '')]);
    nodes.push({ id: ++id, lat: baseLat + Math.floor(r() * 200000), lon: baseLon + Math.floor(r() * 200000), tags });
  }
  // Shuffle the nodes: ways may name nodes that come later in the file.
  for (let i = nodes.length - 1; i > 0; i--) { const j = Math.floor(r() * (i + 1)); [nodes[i], nodes[j]] = [nodes[j], nodes[i]]; }
  return { nodes, ways };
}

function toXml(d) {
  const o = ['<?xml version="1.0" encoding="UTF-8"?>', '<osm version="0.6">'];
  for (const n of d.nodes) {
    const head = ` <node id="${n.id}" lat="${fmt7(n.lat)}" lon="${fmt7(n.lon)}"`;
    if (!n.tags.length) o.push(head + '/>');
    else o.push(head + '>' + n.tags.map(([k, v]) => `<tag k="${esc(k)}" v="${esc(v)}"/>`).join('') + '</node>');
  }
  for (const w of d.ways) {
    o.push(` <way id="${w.id}">` + w.refs.map((x) => `<nd ref="${x}"/>`).join('') + w.tags.map(([k, v]) => `<tag k="${esc(k)}" v="${esc(v)}"/>`).join('') + '</way>');
  }
  o.push('</osm>');
  return o.join('\n');
}

async function expectFail(p, what) {
  try { await p; } catch (e) {
    assert(/^(pbf|map maker): /.test(e.message), what + ': wrong kind of error: ' + e.stack);
    return e;
  }
  assert.fail(what + ': no error');
}

(async () => {
  const fixtureXml = fs.readFileSync(FIXTURE, 'utf8');
  const fixture = W.fromXml(fixtureXml);
  assert.strictEqual(fixture.nodes.length, 14);
  assert.strictEqual(fixture.ways.length, 6);

  await t('fixture: byte-identical to mapbake, every area and encoding', async () => {
    const boxes = [
      [[41.999, -71.001, 42.011, -70.986], 10],   // the roundtrip test's area (cuts the motorway)
      [[41.999, -71.001, 42.011, -70.986], null], // mapbake's own step
      [[41.999, -71.001, 42.011, -70.975], 10],   // everything inside
      [[42.001, -70.999, 42.009, -70.991], 7],    // cuts every road
      [[42.003, -70.998, 42.004, -70.995], null], // a tiny box
      [[30.0, 10.0, 31.0, 11.0], null],           // nothing there
    ];
    for (const [box, step] of boxes) await same(FIXTURE, fixture, box, step, VARIANTS);
    // Offsets and another granularity: the same positions written differently.
    // (pbfwrite writes only non-negative offsets, so only the latitude.)
    const shifted = { nodes: fixture.nodes.map((n) => ({ ...n, lat: n.lat - 420000000 })), ways: fixture.ways };
    await same(FIXTURE, shifted, [41.999, -71.001, 42.011, -70.986], 10, [{ w: { latOff: 42e9 } }, { w: { latOff: 42e9 }, own: true }]);
  });

  await t('golden files for crates/mapfile and o7map.js', async () => {
    const file = W.write(fixture);
    const plain = await mm.make([src(file)], areaOf([41.999, -71.001, 42.011, -70.986]), { step: 10 });
    const credit = await mm.make([src(file)], areaOf([41.999, -71.001, 42.011, -70.986]), { step: 10, credit: true });
    const files = { 'fixture.o7m': plain.bytes, 'fixture_credit.o7m': credit.bytes };
    fs.mkdirSync(GOLDEN, { recursive: true });
    for (const [name, b] of Object.entries(files)) {
      const p = path.join(GOLDEN, name);
      if (process.env.UPDATE_GOLDEN) fs.writeFileSync(p, b);
      assert.strictEqual(Buffer.compare(fs.readFileSync(p), Buffer.from(b)), 0, name + ' is stale: run with UPDATE_GOLDEN=1');
    }
    // The credit is one more label at the area's south-west corner, last.
    const a = o7.parse(plain.bytes), b = o7.parse(credit.bytes);
    assert.deepStrictEqual(b.lines, a.lines);
    assert.deepStrictEqual(b.labels.slice(0, -1), a.labels);
    assert.deepStrictEqual(b.labels[b.labels.length - 1], { x: 0, y: 0, text: '(c) OpenStreetMap contributors' });
    assert.strictEqual(b.info.records, a.info.records + 1);
  });

  await t('random extracts: byte-identical to mapbake (long ways, edges, names, missing nodes)', async () => {
    for (let seed = 1; seed <= 6; seed++) {
      const d = randomData(seed, 300, 350000000, -1000000000);
      const xmlFile = path.join(TMP, 'r' + seed + '.osm');
      fs.writeFileSync(xmlFile, toXml(d));
      const boxes = [
        [[35.0, -100.0, 35.02, -99.98], null],
        [[35.005, -99.995, 35.015, -99.985], 10],
        [[35.002, -99.999, 35.004, -99.991], null],
        [[34.9, -100.1, 35.1, -99.9], null],
      ];
      for (const [box, step] of boxes) {
        const want = await same(xmlFile, d, box, step, seed === 1 ? VARIANTS : [{}]);
        if (want) {
          // The clipping: every point on the grid, every line touching the area.
          const m = o7.parse(want);
          for (const l of m.lines) for (const [x, y] of l.pts) assert(x >= 0 && x <= 65535 && y >= 0 && y <= 65535);
        }
      }
    }
  });

  await t('bounding box clipping: a road through the area with no node inside', async () => {
    const d = { nodes: [{ id: 1, lat: 420000000, lon: -710100000, tags: [] }, { id: 2, lat: 420000000, lon: -709900000, tags: [] }],
      ways: [{ id: 9, refs: [1, 2], tags: [['highway', 'primary']] }] };
    const xmlFile = path.join(TMP, 'through.osm');
    fs.writeFileSync(xmlFile, toXml(d));
    const want = await same(xmlFile, d, [41.999, -71.001, 42.001, -70.999], 10, [{}]);
    const m = o7.parse(want);
    assert.deepStrictEqual(m.lines, [{ kind: 'major', pts: [[0, 100], [200, 100]] }]);
  });

  await t('several extracts merge into one file (shared border ways and places once)', async () => {
    const d = randomData(42, 200, 350000000, -1000000000);
    const xmlFile = path.join(TMP, 'merge.osm');
    fs.writeFileSync(xmlFile, toXml(d));
    const box = [35.0, -100.0, 35.02, -99.98];
    const want = mapbake(xmlFile, box, null);
    // Two overlapping extracts as neighbouring regions are: each has every
    // node (as an extract has the nodes of its ways), the ways split with
    // twenty in both, the places split with five in both.
    const places = d.nodes.filter((n) => n.tags.length), rest = d.nodes.filter((n) => !n.tags.length);
    const a = { nodes: [...rest, ...places.slice(0, 25)], ways: d.ways.slice(0, 110) };
    const b = { nodes: [...rest, ...places.slice(20)], ways: d.ways.slice(90) };
    // Places come out in node order: keep them in the original order.
    const order = new Map(d.nodes.map((n, i) => [n.id, i]));
    a.nodes.sort((x, y) => order.get(x.id) - order.get(y.id));
    b.nodes.sort((x, y) => order.get(x.id) - order.get(y.id));
    const got = await mm.make([src(W.write(a)), src(W.write(b))], areaOf(box), {});
    // Same lines, same labels as baking the whole set (label order: those of
    // the first extract, then the new ones of the second).
    const ma = o7.parse(want), mg = o7.parse(got.bytes);
    assert.deepStrictEqual(mg.lines, ma.lines);
    const key = (l) => l.x + ',' + l.y + ',' + l.text;
    assert.deepStrictEqual(mg.labels.map(key).sort(), ma.labels.map(key).sort());
    assert.strictEqual(mg.info.records, ma.info.records);
    // A merge of one extract with itself is the extract.
    const once = await mm.make([src(W.write(d))], areaOf(box), {});
    const twice = await mm.make([src(W.write(d)), src(W.write(d))], areaOf(box), {});
    assert.strictEqual(Buffer.compare(Buffer.from(once.bytes), Buffer.from(twice.bytes)), 0);
    assert.strictEqual(Buffer.compare(Buffer.from(once.bytes), want), 0);
  });

  await t('cut files: every truncation is an error', async () => {
    for (const compress of [true, false]) {
      const file = W.write(fixture, { compress, per: 4 });
      for (let n = 1; n < file.length; n++) {
        // A cut exactly between blocks is a shorter, valid file.
        let p = 0, boundary = false;
        while (p < file.length) { const hl = file.readUInt32BE(p); const h = file.subarray(p + 4, p + 4 + hl); const sz = new pbf.Cur(h, 0, h.length); let ds = 0; while (sz.next()) if (sz.field === 3) ds = sz.val; p += 4 + hl + ds; if (p === n) boundary = true; }
        if (boundary) continue;
        await expectFail(mm.make([src(file.subarray(0, n))], areaOf([41.999, -71.001, 42.011, -70.986]), { step: 10 }), 'cut at ' + n);
      }
    }
  });

  await t('damaged files: every flipped byte ends cleanly; in zlib data it is an error', async () => {
    for (const own of [false, true]) {
      for (const compress of [true, false]) {
        const file = W.write(fixture, { compress });
        let errors = 0;
        for (let i = 0; i < file.length; i++) {
          const f = Buffer.from(file); f[i] ^= 0x55;
          try {
            const r = await mm.make([src(f)], areaOf([41.999, -71.001, 42.011, -70.986]), { step: 10, ownInflate: own });
            o7.parse(r.bytes); // whatever it made is a sound file
          } catch (e) {
            assert(/^(pbf|map maker): /.test(e.message), 'byte ' + i + ': ' + e.stack);
            errors++;
          }
        }
        if (compress) assert(errors >= file.length - 40, 'zlib data: ' + errors + ' of ' + file.length + ' flips refused');
      }
    }
  });

  await t('bad files: header length, sizes, compression, features, varints, strings', async () => {
    const area = areaOf([41.999, -71.001, 42.011, -70.986]);
    const run = (buf) => mm.make([src(buf)], area, { step: 10 });
    await expectFail(run(Buffer.from([0xff, 0xff, 0xff, 0xff])), 'huge header length');
    await expectFail(run(Buffer.from([0, 0, 0, 0])), 'zero header length');
    const hdr = new W.Pb().str(1, 'OSMData').uint(3, 40 * 1024 * 1024).buf();
    const l = Buffer.alloc(4); l.writeUInt32BE(hdr.length);
    await expectFail(run(Buffer.concat([l, hdr])), 'block over 32 MiB');
    const lzma = new W.Pb().uint(2, 10).bytes(4, [1, 2, 3]).buf();
    const h2 = new W.Pb().str(1, 'OSMData').uint(3, lzma.length).buf(); l.writeUInt32BE(h2.length);
    const e = await expectFail(run(Buffer.concat([l, h2, lzma])), 'lzma');
    assert(/lzma/.test(e.message));
    const hist = W.write(fixture, { required: ['OsmSchema-V0.6', 'DenseNodes', 'HistoricalInformation'] });
    assert(/HistoricalInformation/.test((await expectFail(run(hist), 'history')).message));
    const ok = W.write(fixture, { required: ['OsmSchema-V0.6', 'DenseNodes', 'Sort.Type_then_ID'] });
    assert(/Sort/.test((await expectFail(run(ok), 'unknown required feature')).message));
    // A varint that never ends, inside a raw block.
    const bad = new W.Pb().bytes(1, [0x0a, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x01]).buf();
    await expectFail(run(Buffer.concat([W.fileBlock('OSMHeader', W.headerBlock({}), false), W.fileBlock('OSMData', bad, false)])), 'long varint');
    // A tag pointing past the string table.
    const st = new W.Pb().str(1, '').str(1, 'highway');
    const way = new W.Pb().uint(1, 1).packed(2, [1], false).packed(3, [7], false).packed(8, [1, 1], true);
    const blk = new W.Pb().msg(1, st).msg(2, new W.Pb().msg(3, way)).buf();
    await expectFail(run(Buffer.concat([W.fileBlock('OSMHeader', W.headerBlock({}), false), W.fileBlock('OSMData', blk, false)])), 'string index');
    // zlib that says it is bigger or smaller than it is.
    for (const size of [10, 100000]) {
      const z = new W.Pb().uint(2, size).bytes(3, zlib.deflateSync(Buffer.alloc(50))).buf();
      const hz = new W.Pb().str(1, 'OSMData').uint(3, z.length).buf(); l.writeUInt32BE(hz.length);
      for (const own of [false, true]) await expectFail(mm.make([src(Buffer.concat([l, hz, z]))], area, { step: 10, ownInflate: own }), 'zlib size ' + size);
    }
    // Areas the format cannot hold.
    await expectFail(mm.make([src(W.write(fixture))], areaOf([42, -71, 41, -70]), {}), 'inverted area');
    await expectFail(mm.make([src(W.write(fixture))], areaOf([-91, -71, 41, -70]), {}), 'off the globe');
  });

  await t('own inflater matches zlib (stored, fixed and dynamic blocks)', async () => {
    const r = rng(7);
    for (let n = 0; n < 60; n++) {
      const len = Math.floor(r() * 200000);
      const b = Buffer.alloc(len);
      const alpha = 1 + Math.floor(r() * 255);
      for (let i = 0; i < len; i++) b[i] = r() < 0.3 && i > 10 ? b[i - 1 - Math.floor(r() * 10)] : Math.floor(r() * alpha);
      for (const level of [0, 1, 6, 9]) {
        const z = zlib.deflateSync(b, { level, strategy: n % 3 === 0 ? zlib.constants.Z_FIXED : zlib.constants.Z_DEFAULT_STRATEGY });
        assert.strictEqual(Buffer.compare(Buffer.from(pbf.inflateSync(z, len)), b), 0, 'len ' + len + ' level ' + level);
        assert.strictEqual(Buffer.compare(Buffer.from(await pbf.inflate(z, len)), b), 0);
      }
    }
  });

  await t('the extract header: bounding box for the page', async () => {
    const file = W.write(fixture, { bbox: { left: -71001000000, right: -70986000000, top: 42011000000, bottom: 41999000000 } });
    const info = await mm.extractInfo(() => new Uint8Array(file));
    assert.deepStrictEqual(info.bbox, { minLat: 41.999, minLon: -71.001, maxLat: 42.011, maxLon: -70.986 });
    assert.strictEqual((await mm.extractInfo(() => new Uint8Array(W.write(fixture)))).bbox, null);
  });

  await t('memory bound: a big stream of dropped data costs nothing to keep', async () => {
    // A generated extract, made block by block as it is read (the test never
    // holds it either): N building nodes and building ways, plus one road.
    const BLOCKS = 640, PER = 8000;
    let total = 0;
    async function* stream() {
      const head = W.fileBlock('OSMHeader', W.headerBlock({}), false); total = head.length; yield new Uint8Array(head);
      for (let b = 0; b < BLOCKS; b++) {
        const nodes = [];
        for (let i = 0; i < PER; i++) {
          const id = b * PER + i + 1;
          nodes.push({ id, lat: 350000000 + (id % 9973) * 7, lon: -1000000000 + (id % 7919) * 11, tags: i === 0 ? [['building', 'yes']] : [] });
        }
        const blk = W.fileBlock('OSMData', W.dataBlock(nodes, [], {}), false); total += blk.length; yield new Uint8Array(blk);
      }
      for (let b = 0; b < BLOCKS / 4; b++) {
        const ways = [];
        for (let i = 0; i < PER / 2; i++) { const s = (b * PER / 2 + i) * 4 % (BLOCKS * PER - 5) + 1; ways.push({ id: b * PER + i + 1, refs: [s, s + 1, s + 2, s + 3, s], tags: [['building', 'yes']] }); }
        if (b === 0) ways.push({ id: 1e9, refs: [1, 2, 3, 4, 5, 6], tags: [['highway', 'residential']] });
        const blk = W.fileBlock('OSMData', W.dataBlock([], ways, {}), false); total += blk.length; yield new Uint8Array(blk);
      }
    }
    if (global.gc) global.gc();
    const base = process.memoryUsage();
    let peak = 0;
    const r = await mm.make([{ size: 0, open: () => stream() }], areaOf([35.0, -100.0, 35.1, -99.9]), {
      // Retained memory after each block (garbage collected first, when
      // node runs with --expose-gc; without it the figure includes garbage).
      progress() { if (global.gc) global.gc(); const m = process.memoryUsage(); peak = Math.max(peak, m.heapUsed + m.arrayBuffers - base.heapUsed - base.arrayBuffers); }
    });
    assert.strictEqual(r.nodes, 6);
    assert.strictEqual(r.lines, 1);
    const mb = (x) => (x / 1048576).toFixed(1);
    console.log('   stream ' + mb(total) + ' MB a pass, 3 passes; most memory kept after a block ' + mb(peak) + ' MB' + (global.gc ? '' : ' (no --expose-gc: includes garbage)'));
    assert(total > 30 * 1048576, 'the stream is big');
    if (global.gc) assert(peak < 12 * 1048576, 'memory stayed bounded: ' + mb(peak) + ' MB');
  });

  await t('timing: a few-MB extract (printed, not checked)', async () => {
    const d = randomData(99, 12000, 350000000, -1000000000);
    const file = W.write(d);
    for (const own of [false, true]) {
      const t0 = Date.now();
      const r = await mm.make([src(file, 1 << 20)], areaOf([34.9, -100.1, 35.1, -99.9]), { ownInflate: own });
      console.log('   ' + (file.length / 1048576).toFixed(1) + ' MB .osm.pbf, ' + d.nodes.length + ' nodes, ' + d.ways.length +
        ' ways -> ' + r.bytes.length + ' bytes, ' + r.records + ' records in ' + (Date.now() - t0) + ' ms (' + (own ? 'own inflater' : 'DecompressionStream') + ')');
    }
  });

  console.log('mapmake: ' + passed + ' tests passed');
  fs.rmSync(TMP, { recursive: true, force: true });
})().catch((e) => { console.error(e); process.exit(1); });
