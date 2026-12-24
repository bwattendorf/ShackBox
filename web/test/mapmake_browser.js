// node web/test/mapmake_browser.js [out-dir]
// Optional check of web/mapmake.html in headless Chromium (Playwright):
// makes a few-MB made-up .osm.pbf, drops it on the page, bakes it, checks
// the result equals mapmake.js run in node, and prints the time and the
// page's JS heap. Saves screenshots (desktop and phone width) to out-dir.
'use strict';
const fs = require('fs'), path = require('path'), os = require('os'), http = require('http');
const { chromium } = require('playwright');
const W = require('./pbfwrite.js');
const mm = require('../mapmake.js');

function rng(seed) { let s = seed >>> 0; return () => { s = (s + 0x6D2B79F5) >>> 0; let x = s; x = Math.imul(x ^ (x >>> 15), x | 1); x ^= x + Math.imul(x ^ (x >>> 7), x | 61); return ((x ^ (x >>> 14)) >>> 0) / 4294967296; }; }

// A made-up grid town (no real place): streets every ~100 m, a highway, a river.
function town() {
  const r = rng(5), nodes = [], ways = [];
  let id = 1;
  const N = 220, base = [350000000, -1000000000], d = 9000;
  const node = (la, lo, tags) => { nodes.push({ id, lat: la, lon: lo, tags: tags || [] }); return id++; };
  for (let k = 0; k < N; k++) for (const dir of [0, 1]) {
    const refs = [];
    for (let j = 0; j < N; j++) {
      const la = base[0] + (dir ? j : k) * d + Math.floor(r() * 300), lo = base[1] + (dir ? k : j) * d + Math.floor(r() * 300);
      refs.push(node(la, lo));
    }
    ways.push({ id: 10 * k + dir + 1, refs, tags: [['highway', k % 10 === 0 ? 'primary' : k === 55 ? 'motorway' : 'residential']] });
  }
  for (let b = 0; b < 400000; b++) { const la = base[0] + Math.floor(r() * N * d), lo = base[1] + Math.floor(r() * N * d); const a = node(la, lo), c = node(la + 80, lo), e = node(la + 80, lo + 80); ways.push({ id: 100000 + b, refs: [a, c, e, a], tags: [['building', 'yes']] }); }
  const river = []; for (let j = 0; j < 400; j++) river.push(node(base[0] + j * 5000, base[1] + 600000 + Math.floor(Math.sin(j / 9) * 90000)));
  ways.push({ id: 900000, refs: river, tags: [['waterway', 'river']] });
  for (let p = 0; p < 6; p++) node(base[0] + 200000 + p * 300000, base[1] + 300000 + p * 250000, [['place', 'village'], ['name', 'Testville ' + (p + 1)]]);
  return { nodes, ways };
}

(async () => {
  const out = process.argv[2] || fs.mkdtempSync(path.join(os.tmpdir(), 'mmb-'));
  fs.mkdirSync(out, { recursive: true });
  const d = town();
  const bbox = { left: -1000000000 * 100, right: (-1000000000 + 220 * 9000) * 100, top: (350000000 + 220 * 9000) * 100, bottom: 350000000 * 100 };
  const file = W.write(d, { bbox });
  const pbfPath = path.join(out, 'testtown.osm.pbf');
  fs.writeFileSync(pbfPath, file);
  const want = await mm.make([{ open: () => new Uint8Array(file) }], mm.bbox(35, -100, 35.198, -99.802), { credit: true });

  const root = path.join(__dirname, '..');
  // Serve under a strict policy: connect-src 'none' forbids every network
  // fetch, so the "nothing is uploaded" promise is proven, not just claimed.
  const CSP = "connect-src 'none'; object-src 'none'; frame-src 'none'; form-action 'none'; base-uri 'none'";
  const srv = http.createServer((q, s) => {
    const f = path.join(root, decodeURIComponent(q.url.split('?')[0]));
    if (!f.startsWith(root) || !fs.existsSync(f)) { s.writeHead(404); s.end(); return; }
    s.writeHead(200, { 'Content-Type': f.endsWith('.html') ? 'text/html' : 'text/javascript', 'Content-Security-Policy': CSP }); s.end(fs.readFileSync(f));
  }).listen(0);
  const base = 'http://127.0.0.1:' + srv.address().port;
  const url = base + '/mapmake.html';
  const br = await chromium.launch({ args: ['--enable-precise-memory-info', '--js-flags=--expose-gc'] });
  const pg = await br.newPage({ viewport: { width: 1000, height: 900 } });
  await pg.addInitScript(() => {
    window.__csp = [];
    document.addEventListener('securitypolicyviolation', function (e) {
      window.__csp.push(e.effectiveDirective + ' blocked ' + (e.blockedURI || '(inline)'));
    });
  });
  const errs = []; pg.on('pageerror', (e) => errs.push(e.message));
  const reqs = []; pg.on('request', (r) => reqs.push(r.url()));
  await pg.goto(url);
  const metaCsp = await pg.evaluate(() => {
    const m = document.querySelector('meta[http-equiv="Content-Security-Policy" i]');
    return m ? m.getAttribute('content') : null;
  });
  if (!metaCsp || !/connect-src\s+'none'/.test(metaCsp)) { console.error('page lacks connect-src \'none\' CSP meta:', metaCsp); process.exit(1); }
  await pg.setInputFiles('#pick', pbfPath);
  await pg.waitForFunction(() => document.getElementById('s').value !== '');
  const box = await pg.evaluate(() => ['s', 'w', 'nn', 'e'].map((i) => document.getElementById(i).value));
  const t0 = Date.now();
  await pg.evaluate(() => { window.__peak = 0; window.__t = setInterval(() => { window.__peak = Math.max(window.__peak, performance.memory.usedJSHeapSize); }, 20); });
  const heap0 = await pg.evaluate(() => { if (window.gc) window.gc(); return performance.memory.usedJSHeapSize; });
  await pg.click('#go');
  await pg.waitForSelector('#out:not(.hide)', { timeout: 120000 });
  const ms = Date.now() - t0;
  const peak = await pg.evaluate(() => { clearInterval(window.__t); return window.__peak; });
  const got = await pg.evaluate(() => Array.from(result.bytes));
  const same = Buffer.compare(Buffer.from(got), Buffer.from(want.bytes)) === 0;
  const ok = await pg.textContent('#ok');
  await pg.screenshot({ path: path.join(out, 'mapmake_desktop.png'), fullPage: true });
  await pg.setViewportSize({ width: 390, height: 844 });
  await pg.screenshot({ path: path.join(out, 'mapmake_phone.png'), fullPage: true });
  const csp = await pg.evaluate(() => window.__csp);
  await br.close(); srv.close();
  // Nothing fetched: the only network requests are the page and its scripts.
  const net = reqs.filter((u) => u.startsWith('http://') || u.startsWith('https://'));
  const allowed = new Set([url, base + '/osmpbf.js', base + '/mapmake.js', base + '/o7map.js']);
  const stray = net.filter((u) => !allowed.has(u));
  console.log('box filled from the header:', box.join(', '));
  console.log('extract', (file.length / 1048576).toFixed(1), 'MB,', d.nodes.length, 'nodes,', d.ways.length, 'ways');
  console.log('page:', ok);
  console.log('time', ms, 'ms (click to result, incl. preview); JS heap before', (heap0 / 1048576).toFixed(1), 'MB, peak seen', (peak / 1048576).toFixed(1), 'MB');
  console.log('same bytes as mapmake.js in node:', same, '; page errors:', errs.length ? errs : 'none');
  console.log('network requests:', net.length, net.map((u) => u.replace(base, '')).join(' '));
  console.log('CSP violations:', csp.length ? csp : 'none');
  console.log('screenshots in', out);
  if (!same || errs.length || csp.length || stray.length) {
    if (csp.length) console.error('CSP violations:', csp.join('; '));
    if (stray.length) console.error('unexpected network requests:', stray.join(', '));
    process.exit(1);
  }
})().catch((e) => { console.error(e); process.exit(1); });
