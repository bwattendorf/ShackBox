// node web/test/morsebook_browser.js [out-dir]
// Headless-Chromium (Playwright) check of web/morsebook.html, the offline
// "Morse book maker": the page is served under a strict Content-Security-
// Policy with connect-src 'none' (no fetch/XHR/WebSocket), a made-up plain
// text book (original text, nothing copyrighted) is dropped on the page,
// converted, and the Morse text file is downloaded. Checks: the page
// converts with no CSP violation and no page error, the only network
// requests are the page and its one local script (nothing is fetched at run
// time), and the downloaded .TXT is byte-for-byte the text that node builds
// with the same convert() and options (web/morsebook.js). Saves desktop-
// and phone-width screenshots to out-dir.
//
// The page keeps its page logic in an inline <script>, so the served policy
// does not restrict script-src (it would block that inline script); the
// meaningful guarantee under test is connect-src 'none': nothing is fetched.
'use strict';
const fs = require('fs'), path = require('path'), os = require('os'), http = require('http');
const assert = require('assert');
const { chromium } = require('playwright');
const M = require('../morsebook.js');

const WEB = path.join(__dirname, '..');

// A made-up public-domain-style book (original text written here; nothing
// copyrighted). Two chapters so the chapters table has rows.
const BOOK =
  'The Lantern Keeper\n' +
  'by A. Nonymous\n' +
  '\n' +
  'Chapter One\n' +
  '\n' +
  'The light on the point had burned for forty years, and the keeper knew\n' +
  'every stair by the sound it made. On clear nights he counted the boats\n' +
  'going out and the boats coming back, and the numbers were never the same.\n' +
  '\n' +
  'Chapter Two\n' +
  '\n' +
  'A storm came up from the south before dawn. He trimmed the wick, set the\n' +
  'glass, and sent the long slow flashes the fishermen had asked him for,\n' +
  'and in the morning every boat was home.\n';

// Page defaults: wpm 20, cwpm 20, width 72, strip Gutenberg on, title on.
const OPTS = { wpm: 20, charWpm: 20, width: 72, gutenberg: true, title: true };

(async () => {
  const out = process.argv[2] || fs.mkdtempSync(path.join(os.tmpdir(), 'mbb-'));
  fs.mkdirSync(out, { recursive: true });

  const bookPath = path.join(out, 'lantern.txt');
  fs.writeFileSync(bookPath, BOOK, 'latin1');

  const bytes = new Uint8Array(fs.readFileSync(bookPath));
  const want = M.convert(bytes, 'lantern.txt', OPTS);
  assert.ok(want.text.trim().length > 0, 'node convert produced no text');
  const wantName = M.fileName(want.title || 'lantern');

  const CSP = "connect-src 'none'; object-src 'none'; frame-src 'none'; form-action 'none'; base-uri 'none'";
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
  const url = base + '/morsebook.html';

  const br = await chromium.launch();
  const ctx = await br.newContext({ viewport: { width: 1000, height: 900 }, acceptDownloads: true });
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

  // The page carries its own offline CSP meta.
  const metaCsp = await pg.evaluate(() => {
    const m = document.querySelector('meta[http-equiv="Content-Security-Policy" i]');
    return m ? m.getAttribute('content') : null;
  });
  assert.ok(metaCsp && /connect-src\s+'none'/.test(metaCsp), 'page should declare connect-src \'none\' in a CSP meta; got: ' + metaCsp);

  // Drop the book (converts on load) and wait for the result to show.
  await pg.setInputFiles('#file', bookPath);
  await pg.waitForSelector('#out:not([hidden])', { timeout: 20000 });

  const err = (await pg.textContent('#err')).trim();
  assert.strictEqual(err, '', 'page reported an error: ' + err);

  const fname = await pg.inputValue('#fname');
  assert.strictEqual(fname, wantName, 'suggested file name');
  const summary = (await pg.textContent('#summary')).trim();
  assert.ok(/chapters,/.test(summary) && /words/.test(summary), 'summary: ' + summary);
  const chapterRows = await pg.evaluate(() => document.querySelectorAll('#chapters tbody tr').length);
  assert.ok(chapterRows >= 2, 'expected at least two chapter rows, got ' + chapterRows);

  // Download the Morse text and compare to node's convert().text.
  const [dl] = await Promise.all([
    pg.waitForEvent('download', { timeout: 20000 }),
    pg.click('#save')
  ]);
  assert.ok(/\.TXT$/i.test(dl.suggestedFilename()), 'download name: ' + dl.suggestedFilename());
  const txtPath = path.join(out, 'BOOK.TXT');
  await dl.saveAs(txtPath);
  const got = fs.readFileSync(txtPath, 'latin1');
  if (got !== want.text) {
    const g = got.split('\n'), w = want.text.split('\n');
    let i = 0; while (i < g.length && g[i] === w[i]) i++;
    assert.fail('downloaded text differs from node at line ' + (i + 1) + ':\n  page: ' + JSON.stringify(g[i]) + '\n  node: ' + JSON.stringify(w[i]));
  }

  await pg.screenshot({ path: path.join(out, 'morsebook_desktop.png'), fullPage: true });
  await pg.setViewportSize({ width: 390, height: 844 });
  await pg.screenshot({ path: path.join(out, 'morsebook_phone.png'), fullPage: true });

  const csp = await pg.evaluate(() => window.__csp);
  await br.close();
  srv.close();

  const net = reqs.filter((u) => u.startsWith('http://') || u.startsWith('https://'));
  const allowed = new Set([url, base + '/morsebook.js']);
  const stray = net.filter((u) => !allowed.has(u));

  console.log('converted:', summary);
  console.log('file name suggested:', fname);
  console.log('downloaded', got.length, 'chars, byte-identical to node convert():', got === want.text);
  console.log('network requests:', net.length, net.map((u) => u.replace(base, '')).join(' '));
  console.log('CSP violations:', csp.length ? csp : 'none', '; page errors:', errs.length ? errs : 'none');
  console.log('screenshots in', out);

  assert.strictEqual(csp.length, 0, 'CSP violations: ' + csp.join('; '));
  assert.strictEqual(errs.length, 0, 'page errors: ' + errs.join('; '));
  assert.strictEqual(stray.length, 0, 'unexpected network requests: ' + stray.join(', '));
  console.log('PASS');
})().catch((e) => { console.error(e); process.exit(1); });
