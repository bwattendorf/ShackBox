// node web/test/logview_browser.js [out-dir]
// Headless-Chromium (Playwright) check of web/logview.html: the page is
// served under a strict Content-Security-Policy (connect-src 'none' and
// script-src 'self', so no fetch/XHR/WebSocket and no inline or remote
// script), the made-up ADIF fixture is opened through the file picker, and
// the table, filters, duplicate shading, totals and "Export shown" are
// exercised. Checks: the page loads and opens the file with no CSP
// violation and no page error, the only network requests are the page and
// its one local script (nothing is fetched at run time), the on-screen
// counts and totals match the same work in node (web/logview.js), filters
// and sorting change the rows, duplicates are shaded, and the exported
// selection downloads as a blob that re-parses to the shown rows. Saves
// desktop- and phone-width screenshots to out-dir.
'use strict';
const fs = require('fs'), path = require('path'), os = require('os'), http = require('http');
const assert = require('assert');
const { chromium } = require('playwright');
const lv = require('../logview.js');

const ROOT = path.join(__dirname, '..', '..');
const WEB = path.join(ROOT, 'web');
const FIXTURE = path.join(__dirname, 'logview_sample.adi');

// Strict policy the test serves the page under: connect-src 'none' forbids
// every network fetch; script-src 'self' forbids inline and remote script;
// the rest forbid plugins, frames, form posts and a rebased base. Nothing
// here governs blob: download anchors, which must keep working for export.
const CSP = "default-src 'self'; script-src 'self'; style-src 'self' 'unsafe-inline'; " +
  "img-src 'none'; connect-src 'none'; object-src 'none'; frame-src 'none'; " +
  "base-uri 'none'; form-action 'none'";

(async () => {
  const out = process.argv[2] || fs.mkdtempSync(path.join(os.tmpdir(), 'lvb-'));
  fs.mkdirSync(out, { recursive: true });

  const text = fs.readFileSync(FIXTURE, 'utf8');
  const want = lv.parseAdif(text);
  const wantTot = lv.totals(want.records);

  const srv = http.createServer((q, s) => {
    const rel = decodeURIComponent(q.url.split('?')[0]);
    const f = path.join(WEB, rel);
    if (!f.startsWith(WEB) || !fs.existsSync(f) || fs.statSync(f).isDirectory()) { s.writeHead(404); s.end(); return; }
    s.writeHead(200, {
      'Content-Type': f.endsWith('.html') ? 'text/html' : 'text/javascript',
      'Content-Security-Policy': CSP
    });
    s.end(fs.readFileSync(f));
  }).listen(0);
  const base = 'http://127.0.0.1:' + srv.address().port;
  const url = base + '/logview.html';

  const br = await chromium.launch();
  const ctx = await br.newContext({ viewport: { width: 1100, height: 900 }, acceptDownloads: true });
  const pg = await ctx.newPage();

  await pg.addInitScript(() => {
    window.__csp = [];
    document.addEventListener('securitypolicyviolation', function (e) {
      window.__csp.push(e.effectiveDirective + ' blocked ' + (e.blockedURI || '(inline)'));
    });
  });
  const errs = []; pg.on('pageerror', (e) => errs.push(e.message));
  const reqs = []; pg.on('request', (r) => reqs.push(r.url()));

  await pg.goto(url, { waitUntil: 'networkidle' });

  const metaCsp = await pg.evaluate(() => {
    const m = document.querySelector('meta[http-equiv="Content-Security-Policy" i]');
    return m ? m.getAttribute('content') : null;
  });
  assert.ok(metaCsp && /connect-src\s+'none'/.test(metaCsp), 'page should declare connect-src \'none\'; got: ' + metaCsp);

  // Open the fixture through the picker.
  await pg.setInputFiles('#lv-pick', FIXTURE);
  await pg.waitForSelector('#lv-table-wrap:not(.hide)', { timeout: 15000 });
  await pg.waitForFunction((n) => document.querySelectorAll('#lv-rows tr').length === n, want.records.length, { timeout: 15000 });

  const rowCount = () => pg.evaluate(() => document.querySelectorAll('#lv-rows tr').length);
  assert.strictEqual(await rowCount(), want.records.length, 'all records shown on load');

  // Totals line matches node.
  const totalsText = (await pg.textContent('#lv-totals')).replace(/\s+/g, ' ').trim();
  assert.ok(totalsText.indexOf(wantTot.count + ' contacts') >= 0, 'contacts: ' + totalsText);
  assert.ok(totalsText.indexOf(wantTot.calls + ' unique calls') >= 0, 'unique calls: ' + totalsText);
  assert.ok(totalsText.indexOf(wantTot.dupes + ' duplicates') >= 0, 'duplicates: ' + totalsText);

  // Duplicates are shaded (the two 20261220 FT4 K1ABC).
  const shaded = await pg.evaluate(() => document.querySelectorAll('#lv-rows tr.dupe').length);
  assert.strictEqual(shaded, 2, 'two rows shaded as duplicates, got ' + shaded);

  // Filter by band.
  await pg.selectOption('#lv-band', '20M');
  await pg.waitForFunction(() => document.querySelectorAll('#lv-rows tr').length === 3, null, { timeout: 5000 });
  assert.strictEqual(await rowCount(), lv.filterRecords(want.records, { band: '20M' }).length);
  await pg.selectOption('#lv-band', '');

  // Search.
  await pg.fill('#lv-search', 'gb-123');
  await pg.waitForFunction(() => document.querySelectorAll('#lv-rows tr').length === 1, null, { timeout: 5000 });
  const cell = await pg.textContent('#lv-rows tr td:nth-child(3)');
  assert.strictEqual(cell.trim(), 'G0XYZ', 'search found the right call');
  await pg.fill('#lv-search', '');
  await pg.waitForFunction((n) => document.querySelectorAll('#lv-rows tr').length === n, want.records.length, { timeout: 5000 });

  // Duplicates-only.
  await pg.check('#lv-dupes');
  await pg.waitForFunction(() => document.querySelectorAll('#lv-rows tr').length === 2, null, { timeout: 5000 });
  assert.strictEqual(await rowCount(), 2, 'duplicates-only shows the two dupes');
  await pg.uncheck('#lv-dupes');

  // Sort by call ascending (click the Call header).
  await pg.click('th[data-sort="call"]');
  await pg.waitForTimeout(50);
  const firstCall = (await pg.textContent('#lv-rows tr td:nth-child(3)')).trim();
  assert.strictEqual(firstCall, 'G0XYZ', 'ascending call sort starts at G0XYZ');

  // Export shown: download and re-parse to the shown rows.
  const shownCalls = await pg.evaluate(() =>
    Array.from(document.querySelectorAll('#lv-rows tr td:nth-child(3)')).map((td) => td.textContent.trim()));
  const [dl] = await Promise.all([
    pg.waitForEvent('download', { timeout: 15000 }),
    pg.click('#lv-export')
  ]);
  assert.strictEqual(dl.suggestedFilename(), 'LOGVIEW.ADI');
  const expPath = path.join(out, 'LOGVIEW.ADI');
  await dl.saveAs(expPath);
  const back = lv.parseAdif(fs.readFileSync(expPath, 'utf8'));
  assert.strictEqual(back.records.length, shownCalls.length, 'exported record count equals shown rows');
  assert.deepStrictEqual(back.records.map((r) => lv.recGet(r, 'CALL')), shownCalls, 'exported calls equal shown calls');

  // The export link is a blob built in the browser.
  const isBlob = await pg.evaluate(() => document.getElementById('lv-export').href.indexOf('blob:') === 0);
  assert.ok(isBlob, 'export link must be a blob: URL');

  await pg.screenshot({ path: path.join(out, 'logview_desktop.png'), fullPage: true });
  await pg.setViewportSize({ width: 390, height: 844 });
  await pg.screenshot({ path: path.join(out, 'logview_phone.png'), fullPage: true });

  const csp = await pg.evaluate(() => window.__csp);
  await br.close();
  srv.close();

  const net = reqs.filter((u) => u.startsWith('http://') || u.startsWith('https://'));
  const allowed = new Set([url, base + '/logview.js']);
  const stray = net.filter((u) => !allowed.has(u));

  console.log('records shown on load:', want.records.length, '; totals:', JSON.stringify({ count: wantTot.count, calls: wantTot.calls, dupes: wantTot.dupes }));
  console.log('duplicates shaded: 2; filter/search/sort/dupes-only all changed the rows');
  console.log('exported LOGVIEW.ADI re-parsed to', back.records.length, 'records, calls match the shown rows');
  console.log('network requests:', net.length, net.map((u) => u.replace(base, '')).join(' '));
  console.log('CSP violations:', csp.length ? csp : 'none', '; page errors:', errs.length ? errs : 'none');
  console.log('screenshots in', out);

  assert.strictEqual(csp.length, 0, 'CSP violations: ' + csp.join('; '));
  assert.strictEqual(errs.length, 0, 'page errors: ' + errs.join('; '));
  assert.strictEqual(stray.length, 0, 'unexpected network requests: ' + stray.join(', '));
  console.log('PASS');
})().catch((e) => { console.error(e); process.exit(1); });
