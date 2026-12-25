// node web/test/presets_browser.js [out-dir]
// Headless-Chromium (Playwright) check of web/presets.html, served under a
// strict Content-Security-Policy (connect-src 'none', script-src 'self').
// A mixed PRESETS.TXT (valid lines, a duplicate name and a bad line) is
// loaded through the file picker; the page's preset table and refused-line
// list are compared with the same load run in node (web/presets.js); the
// "Download PRESETS.TXT" link gives a blob that re-parses to the same valid
// presets. Asserts no CSP violation, no page error, and that the only
// network requests are the page and its one local script. Saves desktop-
// and phone-width screenshots to out-dir.
'use strict';
const fs = require('fs'), path = require('path'), os = require('os'), http = require('http');
const assert = require('assert');
const { chromium } = require('playwright');
const pr = require('../presets.js');

const ROOT = path.join(__dirname, '..', '..');
const WEB = path.join(ROOT, 'web');

const CSP = "default-src 'self'; script-src 'self'; style-src 'self' 'unsafe-inline'; " +
  "img-src 'none'; connect-src 'none'; object-src 'none'; frame-src 'none'; " +
  "base-uri 'none'; form-action 'none'";

const SAMPLE = pr.HEADER + '\n' +
  'POTA 20m CW;14062000;CW;2;POTA;wpm=20;pitch=600\n' +
  'FT8 40m;7074000;USB;1;FT8;ft8off=1500\n' +
  'pota 20m cw;14062000;CW;2;POTA\n' +   // duplicate name (any case)
  '2m APRS;144390000;FM;1;APRS;path=WIDE1-1,WIDE2-1\n' +
  'Bad;146940000;FM;1;MAIN;tx=1\n' +     // unknown setting (no transmit key)
  'Club;146.94;FM;1;MAIN;duplex=-600000;tone=100.0\n';

(async () => {
  const out = process.argv[2] || fs.mkdtempSync(path.join(os.tmpdir(), 'prb-'));
  fs.mkdirSync(out, { recursive: true });
  const samplePath = path.join(out, 'PRESETS.TXT');
  fs.writeFileSync(samplePath, SAMPLE);

  const want = pr.loadFile(SAMPLE);

  const srv = http.createServer((q, s) => {
    const rel = decodeURIComponent(q.url.split('?')[0]);
    const f = path.join(WEB, rel);
    if (!f.startsWith(WEB) || !fs.existsSync(f) || fs.statSync(f).isDirectory()) { s.writeHead(404); s.end(); return; }
    s.writeHead(200, { 'Content-Type': f.endsWith('.html') ? 'text/html' : 'text/javascript', 'Content-Security-Policy': CSP });
    s.end(fs.readFileSync(f));
  }).listen(0);
  const base = 'http://127.0.0.1:' + srv.address().port;
  const url = base + '/presets.html';

  const br = await chromium.launch();
  const ctx = await br.newContext({ viewport: { width: 960, height: 900 }, acceptDownloads: true });
  const pg = await ctx.newPage();
  await pg.addInitScript(() => {
    window.__csp = [];
    document.addEventListener('securitypolicyviolation', (e) => window.__csp.push(e.effectiveDirective + ' blocked ' + (e.blockedURI || '(inline)')));
  });
  const errs = []; pg.on('pageerror', (e) => errs.push(e.message));
  const reqs = []; pg.on('request', (r) => reqs.push(r.url()));

  await pg.goto(url, { waitUntil: 'networkidle' });

  const metaCsp = await pg.evaluate(() => {
    const m = document.querySelector('meta[http-equiv="Content-Security-Policy" i]');
    return m ? m.getAttribute('content') : null;
  });
  assert.ok(metaCsp && /connect-src\s+'none'/.test(metaCsp), 'page should declare connect-src \'none\'; got: ' + metaCsp);

  // Load the file through the picker.
  await pg.setInputFiles('#pr-pick', samplePath);
  await pg.waitForSelector('#pr-table-wrap:not(.hide)', { timeout: 15000 });
  await pg.waitForFunction((n) => document.querySelectorAll('#pr-rows tr').length === n, want.presets.length, { timeout: 15000 });

  const rowNames = await pg.evaluate(() => Array.from(document.querySelectorAll('#pr-rows tr td:first-child')).map((td) => td.textContent));
  assert.deepStrictEqual(rowNames, want.presets.map((p) => p.name), 'preset rows');

  const probCount = await pg.evaluate(() => document.querySelectorAll('#pr-problems li').length);
  assert.strictEqual(probCount, want.problems.length, 'problem count: ' + probCount + ' vs ' + want.problems.length);
  const probText = await pg.textContent('#pr-problems');
  assert.ok(/duplicate name/.test(probText), 'duplicate name reported');
  assert.ok(/unknown setting/.test(probText), 'unknown setting reported');

  // Download the canonical rewrite and re-parse.
  const [dl] = await Promise.all([
    pg.waitForEvent('download', { timeout: 15000 }),
    pg.click('#pr-save')
  ]);
  assert.strictEqual(dl.suggestedFilename(), 'PRESETS.TXT');
  const dlPath = path.join(out, 'PRESETS_download.txt');
  await dl.saveAs(dlPath);
  const back = pr.loadFile(fs.readFileSync(dlPath, 'utf8'));
  assert.strictEqual(back.problems.length, 0, 'the downloaded file has no refused lines');
  assert.deepStrictEqual(back.presets, want.presets, 'downloaded presets match the valid ones');

  const isBlob = await pg.evaluate(() => document.getElementById('pr-save').href.indexOf('blob:') === 0);
  assert.ok(isBlob, 'download link must be a blob: URL');

  // Reformat button rewrites the textarea to the canonical form.
  await pg.click('#pr-reformat');
  const ta = await pg.inputValue('#pr-text');
  assert.strictEqual(ta, pr.writeFile(want.presets), 'reformat gives the canonical file');
  // and the problems clear (canonical file is all-valid)
  await pg.waitForFunction(() => document.querySelectorAll('#pr-problems li').length === 0, null, { timeout: 5000 });

  await pg.screenshot({ path: path.join(out, 'presets_desktop.png'), fullPage: true });
  await pg.setViewportSize({ width: 390, height: 844 });
  await pg.screenshot({ path: path.join(out, 'presets_phone.png'), fullPage: true });

  const csp = await pg.evaluate(() => window.__csp);
  await br.close();
  srv.close();

  const net = reqs.filter((u) => u.startsWith('http://') || u.startsWith('https://'));
  const allowed = new Set([url, base + '/presets.js']);
  const stray = net.filter((u) => !allowed.has(u));

  console.log('preset rows match node:', JSON.stringify(rowNames));
  console.log('refused lines:', want.problems.map((p) => p.line + ':' + p.reason).join(', '));
  console.log('downloaded PRESETS.TXT re-parsed clean to', back.presets.length, 'presets; reformat gave the canonical file');
  console.log('network requests:', net.length, net.map((u) => u.replace(base, '')).join(' '));
  console.log('CSP violations:', csp.length ? csp : 'none', '; page errors:', errs.length ? errs : 'none');
  console.log('screenshots in', out);

  assert.strictEqual(csp.length, 0, 'CSP violations: ' + csp.join('; '));
  assert.strictEqual(errs.length, 0, 'page errors: ' + errs.join('; '));
  assert.strictEqual(stray.length, 0, 'unexpected network requests: ' + stray.join(', '));
  console.log('PASS');
})().catch((e) => { console.error(e); process.exit(1); });
