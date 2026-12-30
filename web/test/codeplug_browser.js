// node web/test/codeplug_browser.js [out-dir]
// Headless-Chromium (Playwright) check of web/codeplug.html: the page is
// served under a strict Content-Security-Policy (connect-src 'none' and
// script-src 'self', so no fetch/XHR/WebSocket and no inline or remote
// script), the real vendor + ShackBox fixtures are dropped one at a time,
// the code plug is built, and CODEPLUG.BIN is downloaded from the page.
// Checks: the page builds with no CSP violation and no page error, the
// only network requests are the page itself and its three local scripts
// (nothing is fetched at run time), the on-screen counts match the same
// build run in node (web/codeplug.js), and the downloaded CODEPLUG.BIN is
// byte-for-byte the bin that node builds from the same files in the same
// order. Saves desktop- and phone-width screenshots to out-dir.
'use strict';
const fs = require('fs'), path = require('path'), os = require('os'), http = require('http');
const assert = require('assert');
const { chromium } = require('playwright');
const cp = require('../codeplug.js');

const ROOT = path.join(__dirname, '..', '..');
const WEB = path.join(ROOT, 'web');
const DATA = path.join(ROOT, 'crates', 'codeplug', 'tests', 'data');
// the page's "Export to other radios"
const EXPORTS = ['chirp.csv', 'Channel.CSV', 'TalkGroups.CSV', 'Zone.CSV', 'GD77_Channels.csv', 'GD77_Contacts.csv',
  'GD77_TG_Lists.csv', 'GD77_Zones.csv', 'RPT.csv', 'MEMORY.csv', 'ADMS.csv', 'export-report.txt'];

// The dropped set: every vendor and ShackBox fixture, plus a junk file that
// the page must recognise as "not recognised and left out". Fed one file at
// a time so the page's dropped order is deterministic and matches node's.
const FIXTURES = [
  'anytone/Channel.CSV', 'anytone/TalkGroups.CSV', 'anytone/Zone.CSV', 'anytone/DigitalContactList.CSV',
  'gd77/Channels.csv', 'gd77/Contacts.csv', 'gd77/TG_Lists.csv', 'gd77/Zones.csv',
  'icom/RPT.csv', 'chirp/chirp.csv',
  'own/CHANNELS.CSV', 'own/DESTINATIONS.CSV', 'own/RXGROUPS.CSV', 'own/ZONES.CSV', 'own/PEOPLE.CSV'];

// Strict policy the test serves the page under. connect-src 'none' forbids
// every network fetch (fetch/XHR/WebSocket/EventSource/sendBeacon); the rest
// forbid plugins, frames, form posts and a rebased document base. script-src
// and style-src are 'self'/'unsafe-inline' only, so the page's two local
// scripts and its inline <style> work while any inline or remote script is
// refused. Nothing here governs blob: download anchors, which must keep
// working for the "save" step.
const CSP = "default-src 'self'; script-src 'self'; style-src 'self' 'unsafe-inline'; " +
  "img-src 'none'; connect-src 'none'; object-src 'none'; frame-src 'none'; " +
  "base-uri 'none'; form-action 'none'";

function nodeBuild() {
  const files = FIXTURES.map((p) => ({ name: path.basename(p), text: cp.fromBytes(fs.readFileSync(path.join(DATA, p))) }));
  files.push({ name: 'junk.csv', text: 'a,b\n1,2\n' });
  const probs = [];
  const r = cp.build(files, 'us', (p) => probs.push(p));
  return {
    files, bin: Buffer.from(cp.compile(r.book)),
    counts: {
      chans: r.book.chans.length, dests: r.book.dests.length, groups: r.book.groups.length,
      zones: r.book.zones.length, people: r.book.people.length, merged: r.sum.merged,
      refused: probs.filter((p) => p.why < 40).length,
      rx: probs.filter((p) => p.why >= 50).length, unknown: r.unknown.length
    }
  };
}

(async () => {
  const out = process.argv[2] || fs.mkdtempSync(path.join(os.tmpdir(), 'cpb-'));
  fs.mkdirSync(out, { recursive: true });

  // junk.csv on disk so Playwright can set it as a dropped file.
  const junk = path.join(out, 'junk.csv');
  fs.writeFileSync(junk, 'a,b\n1,2\n');
  const paths = FIXTURES.map((p) => path.join(DATA, p)).concat([junk]);

  const want = nodeBuild();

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
  const url = base + '/codeplug.html';

  const br = await chromium.launch();
  const ctx = await br.newContext({ viewport: { width: 1000, height: 900 }, acceptDownloads: true });
  const pg = await ctx.newPage();

  // Collect CSP violations in the page, and every network request made.
  await pg.addInitScript(() => {
    window.__csp = [];
    // a radio on the cable: the console's echo, get and put of one file
    window.__radio = { file: 'SBCP the old one', puts: 0, open: 0, log: 'ShackBox\r\nic705> ' };
    var R = window.__radio, out, line = '', want = null, got = [];
    var enc = function (s) { return Uint8Array.from(s, function (c) { return c.charCodeAt(0); }); };
    var say = function (s) { for (var i = 0; i < s.length; i += 4000) out.enqueue(enc(s.slice(i, i + 4000))); };
    var run = function (l) {
      var a = l.replace(/\x15/g, '').split(' ');
      say(a.join(' ') + '\r\n');
      if (a[0] === 'echo') say(a[1] + '\r\n');
      if (a[0] === 'get' && a[1] === 'CONFIG\\CODEPLUG.BIN') {
        if (!R.file) say('error: ' + a[1] + ': no such file\r\n');
        else say('get ' + a[1] + ' ' + R.file.length + ' 0 ' + R.file.length + '\r\n' + R.file + 'crc ' + window.memories.crc32(enc(R.file)) + '\r\n');
      }
      if (a[0] === 'put') { want = { name: a[1], n: +a[2], crc: a[3] }; got = []; say('ready\r\n'); return; }
      say('ic705> ');
    };
    var take = function (b) {
      b.forEach(function (c) {
        if (want) {
          got.push(c);
          if (got.length < want.n) return;
          var g = Uint8Array.from(got), ok = window.memories.crc32(g) === want.crc && !R.refuse;
          if (ok) { R.file = window.memories.text(g); R.puts++; }
          say((ok ? 'ok ' + want.name + ' ' + want.n + ' bytes written' : 'error: ' + want.name + ': ' + R.refuse + '; not written') + '\r\nic705> ');
          want = null;
        } else if (c === 13) { var l = line; line = ''; run(l); } else line += String.fromCharCode(c);
      });
    };
    Object.defineProperty(navigator, 'serial', { value: { requestPort: async function () {
      return {
        open: async function () {
          R.open++;
          this.readable = new ReadableStream({ start: function (c) { out = c; say(R.log); } });
          this.writable = new WritableStream({ write: take });
        },
        setSignals: async function () {}, close: async function () { R.open--; }
      };
    } } });
    document.addEventListener('securitypolicyviolation', function (e) {
      window.__csp.push(e.effectiveDirective + ' blocked ' + (e.blockedURI || '(inline)'));
    });
  });
  const errs = []; pg.on('pageerror', (e) => errs.push(e.message));
  const reqs = []; pg.on('request', (r) => reqs.push(r.url()));

  await pg.goto(url, { waitUntil: 'networkidle' });

  // The page carries its own offline CSP meta, so "nothing is fetched" holds
  // even on a host that sends no CSP header.
  const metaCsp = await pg.evaluate(() => {
    const m = document.querySelector('meta[http-equiv="Content-Security-Policy" i]');
    return m ? m.getAttribute('content') : null;
  });
  assert.ok(metaCsp && /connect-src\s+'none'/.test(metaCsp), 'page should declare connect-src \'none\' in a CSP meta; got: ' + metaCsp);

  // Drop files one at a time; wait for each to appear in the list, so the
  // page's dropped order is deterministic and equals node's file order.
  for (let i = 0; i < paths.length; i++) {
    await pg.setInputFiles('#cp-pick', paths[i]);
    await pg.waitForFunction((n) => document.querySelectorAll('#cp-files li').length === n, i + 1, { timeout: 15000 });
  }
  const buildDisabled = await pg.evaluate(() => document.getElementById('cp-build').disabled);
  assert.strictEqual(buildDisabled, false, 'build button still disabled after dropping files');

  const junkRecognised = await pg.evaluate(() =>
    Array.from(document.querySelectorAll('#cp-files li'))
      .some((li) => /junk\.csv/.test(li.textContent) && /not recognised/.test(li.textContent)));
  assert.ok(junkRecognised, 'junk.csv should be shown as not recognised');

  await pg.selectOption('#cp-region', 'us');
  await pg.click('#cp-build');
  await pg.waitForSelector('#cp-out:not(.hide)', { timeout: 30000 });

  // On-screen counts must match the node build.
  const countsText = (await pg.textContent('#cp-counts')).replace(/\s+/g, ' ').trim();
  const num = (re) => { const m = countsText.match(re); assert.ok(m, 'count missing: ' + re + ' in "' + countsText + '"'); return +m[1]; };
  assert.strictEqual(num(/(\d+) channels/), want.counts.chans, 'channels');
  assert.strictEqual(num(/(\d+) destinations/), want.counts.dests, 'destinations');
  assert.strictEqual(num(/(\d+) RX groups/), want.counts.groups, 'RX groups');
  assert.strictEqual(num(/(\d+) zones/), want.counts.zones, 'zones');
  assert.strictEqual(num(/(\d+) stations/), want.counts.people, 'stations');
  assert.strictEqual(num(/(\d+) merged/), want.counts.merged, 'merged');
  assert.strictEqual(num(/(\d+) refused/), want.counts.refused, 'refused');
  assert.strictEqual(num(/(\d+) receive-only/), want.counts.rx, 'receive-only');
  const unknownShown = await pg.evaluate(() => /junk\.csv/.test(document.getElementById('cp-report').textContent));
  assert.ok(unknownShown && want.counts.unknown === 1, 'junk.csv should be reported as left out');

  // All five CSV links, CODEPLUG.BIN and the other programs' files are
  // present, and nothing else, each a blob download.
  const links = await pg.evaluate(() =>
    Array.from(document.querySelectorAll('#cp-save a[download]')).map((a) => ({ name: a.getAttribute('download'), blob: a.href.startsWith('blob:') })));
  const names = links.map((l) => l.name).sort();
  assert.deepStrictEqual(names, ['CHANNELS.CSV', 'CODEPLUG.BIN', 'DESTINATIONS.CSV', 'PEOPLE.CSV', 'RXGROUPS.CSV', 'ZONES.CSV'].concat(EXPORTS).sort(),
    'save links: ' + names.join(', '));
  assert.ok(links.every((l) => l.blob), 'every save link must be a blob: URL (built in the browser)');

  // Download CODEPLUG.BIN and compare bytes to the node build.
  const [dl] = await Promise.all([
    pg.waitForEvent('download', { timeout: 30000 }),
    pg.click('#cp-save a[download="CODEPLUG.BIN"]')
  ]);
  assert.strictEqual(dl.suggestedFilename(), 'CODEPLUG.BIN');
  const binPath = path.join(out, 'CODEPLUG.BIN');
  await dl.saveAs(binPath);
  const got = fs.readFileSync(binPath);
  if (Buffer.compare(got, want.bin) !== 0) {
    let i = 0; while (i < got.length && i < want.bin.length && got[i] === want.bin[i]) i++;
    assert.fail('downloaded CODEPLUG.BIN differs from node at byte ' + i + ' (' + got.length + ' vs ' + want.bin.length + ' bytes)');
  }

  // Sent by the cable: the radio's old one to the downloads first, then the
  // new one, byte for byte; refused by the radio: said, and nothing lost.
  const [old] = await Promise.all([pg.waitForEvent('download', { timeout: 30000 }), pg.click('#cp-send')]);
  assert.match(old.suggestedFilename(), /^CODEPLUG-old-\d{8}-\d{4}\.BIN$/);
  await old.saveAs(path.join(out, 'old.bin'));
  assert.strictEqual(fs.readFileSync(path.join(out, 'old.bin'), 'latin1'), 'SBCP the old one');
  await pg.waitForFunction(() => /The radio has the code plug/.test(document.getElementById('cp-say').textContent), null, { timeout: 30000 });
  const radio = await pg.evaluate(() => window.__radio);
  assert.ok(Buffer.from(radio.file, 'latin1').equals(want.bin), 'the radio has another file than node builds');
  assert.deepStrictEqual([radio.puts, radio.open], [1, 0]);
  await pg.screenshot({ path: path.join(out, 'codeplug_desktop.png'), fullPage: true });
  await pg.evaluate(() => { window.__radio.refuse = 'writing: card full'; window.__radio.file = ''; });
  await pg.click('#cp-send');
  await pg.waitForSelector('#cp-say.bad', { timeout: 30000 });
  assert.match(await pg.textContent('#cp-say'), /card full/);
  await pg.waitForFunction(() => !document.getElementById('cp-send').disabled && window.__radio.open === 0, null, { timeout: 5000 });
  await pg.setViewportSize({ width: 390, height: 844 });
  await pg.screenshot({ path: path.join(out, 'codeplug_phone.png'), fullPage: true });

  const csp = await pg.evaluate(() => window.__csp);
  await br.close();
  srv.close();

  // Nothing fetched: the only network requests are the page and its scripts.
  const net = reqs.filter((u) => u.startsWith('http://') || u.startsWith('https://'));
  const allowed = new Set([url, base + '/codeplug.js', base + '/memories.js', base + '/repdir.js']);
  const stray = net.filter((u) => !allowed.has(u));

  console.log('counts on the page match node:', JSON.stringify(want.counts));
  console.log('CODEPLUG.BIN downloaded:', got.length, 'bytes, byte-identical to node:', Buffer.compare(got, want.bin) === 0);
  console.log('save links:', names.join(', '));
  console.log('network requests:', net.length, net.map((u) => u.replace(base, '')).join(' '));
  console.log('CSP violations:', csp.length ? csp : 'none', '; page errors:', errs.length ? errs : 'none');
  console.log('screenshots in', out);

  assert.strictEqual(csp.length, 0, 'CSP violations: ' + csp.join('; '));
  assert.strictEqual(errs.length, 0, 'page errors: ' + errs.join('; '));
  assert.strictEqual(stray.length, 0, 'unexpected network requests: ' + stray.join(', '));
  console.log('PASS');
})().catch((e) => { console.error(e); process.exit(1); });
