// The home page's Downloads section and card/RELEASE.json (site/assets/release.js,
// tools/site_card.py):
//
//   node tools/site_test/test_release_json.mjs
//
// - every placeholder the page fills is in site/index.html, starts as
//   "filled in at release", and every data-rel-sha names a tool site_card.py
//   writes into RELEASE.json (DOWNLOADS);
// - applyRelease fills them from a good RELEASE.json (on a small stand-in for
//   the page's elements) and releaseOk refuses a damaged or foreign one
//   (bad SHA-256, a link off this project's GitHub Releases, a name that is
//   not the version's);
// - a card/RELEASE.json in the repository, if any, is one releaseOk takes;
// - the page keeps its security policy: no inline script, no on...= handler.
// Prints "test_release_json: N checks, M failed".
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { releaseOk, applyRelease, cardVersion } from '../../site/assets/release.js';

const HERE = path.dirname(fileURLToPath(import.meta.url));
const TOP = path.resolve(HERE, '..', '..');
const read = (p) => fs.readFileSync(path.join(TOP, p), 'utf8');
let checks = 0, failed = 0;
const ok = (c, what) => { checks++; if (!c) { failed++; console.log('FAIL: ' + what); } };

const html = read('site/index.html');
const siteCard = read('tools/site_card.py');
const downloads = [...(/DOWNLOADS = \(([^)]*)\)/s.exec(siteCard) || ['', ''])[1].matchAll(/"([^"]+)"/g)].map((m) => m[1]);
ok(downloads.length === 7, 'site_card.py DOWNLOADS read: ' + downloads.join(', '));

// a tiny stand-in for the page's elements: every tag with data-rel, data-rel-sha or an id
class El {
  constructor(tag, attrs, text) { this.tag = tag; this.attrs = attrs; this.textContent = text; this.cls = new Set((attrs.class || '').split(/\s+/).filter(Boolean)); }
  getAttribute(n) { return n in this.attrs ? this.attrs[n] : null; }
  get classList() { return { remove: (c) => this.cls.delete(c), contains: (c) => this.cls.has(c) }; }
  set href(v) { this.attrs.href = v; }
  get href() { return this.attrs.href; }
}
function elements(src) {
  const out = [];
  for (const m of src.matchAll(/<([a-z0-9]+)((?:\s+[a-z-]+(?:="[^"]*")?)*)\s*>([^<]*)/g)) {
    const attrs = {};
    for (const a of m[2].matchAll(/([a-z-]+)="([^"]*)"/g)) attrs[a[1]] = a[2];
    if ('data-rel' in attrs || 'data-rel-sha' in attrs || 'id' in attrs) out.push(new El(m[1], attrs, m[3]));
  }
  return out;
}
function fakeDoc(src) {
  const els = elements(src);
  return {
    els,
    querySelectorAll(sel) {
      let m = /^\[data-rel="([^"]+)"\]$/.exec(sel);
      if (m) return els.filter((e) => e.attrs['data-rel'] === m[1]);
      m = /^\[data-rel-sha\]$/.exec(sel);
      if (m) return els.filter((e) => 'data-rel-sha' in e.attrs);
      throw new Error('selector not in the stand-in: ' + sel);
    },
    getElementById(id) { return els.find((e) => e.attrs.id === id) || null; },
  };
}

// ---- the page's placeholders
const doc = fakeDoc(html);
for (const k of ['version', 'card-version', 'zip-name', 'zip-size', 'zip-sha256']) {
  const found = doc.querySelectorAll(`[data-rel="${k}"]`);
  ok(found.length >= 1 && found.every((e) => e.cls.has('placeholder') && /filled in at release/.test(e.textContent)),
    `data-rel="${k}": on the page, marked as a placeholder`);
}
const shas = doc.querySelectorAll('[data-rel-sha]');
ok(shas.length === 6, 'six SHA-256 placeholders for the Windows tools: ' + shas.length);
ok(shas.every((e) => downloads.includes(e.attrs['data-rel-sha'])), 'each data-rel-sha is a file site_card.py lists');
for (const n of ['ShackBox-Setup.bat', 'ShackBox-Update.bat', 'ShackBox-EEPROM-Backup.bat']) {
  ok(shas.some((e) => e.attrs['data-rel-sha'] === n), `${n}: its SHA-256 shown`);
}
const zl = doc.getElementById('zip-link');
ok(zl && zl.href === 'https://github.com/bwattendorf/ShackBox/releases', 'the zip button goes to the Releases page until filled');
ok(/certutil -hashfile/.test(html) && /Get-FileHash/.test(html), 'how to check a download: certutil and Get-FileHash');
ok(/python\.org\/downloads/.test(html), 'Python from python.org');
ok(!/Coming soon/i.test(html), 'no "Coming soon" left');

// ---- a good RELEASE.json fills them
const H = (c) => c.repeat(64);
const good = {
  version: '0.5.0-beta.2', tag: 'v0.5.0-beta.2',
  zip: { name: 'ShackBox-0.5.0-beta.2.zip', bytes: 2345678, sha256: H('a'),
    url: 'https://github.com/bwattendorf/ShackBox/releases/download/v0.5.0-beta.2/ShackBox-0.5.0-beta.2.zip',
    page: 'https://github.com/bwattendorf/ShackBox/releases/tag/v0.5.0-beta.2' },
  tools: Object.fromEntries(downloads.map((n, i) => [n, H('0123456789'[i])])),
};
ok(releaseOk(good), 'a good RELEASE.json: taken');
const d2 = fakeDoc(html);
ok(applyRelease(good, d2) === true, 'applyRelease: done');
ok(d2.querySelectorAll('[data-rel="version"]').every((e) => e.textContent === '0.5.0-beta.2' && !e.cls.has('placeholder')), 'version filled');
ok(d2.querySelectorAll('[data-rel="zip-sha256"]').every((e) => e.textContent === H('a')), 'zip SHA-256 filled');
ok(d2.querySelectorAll('[data-rel="zip-name"]').every((e) => e.textContent === good.zip.name), 'zip name filled');
ok(d2.querySelectorAll('[data-rel="zip-size"]').every((e) => /^2\.3 MB \(2,345,678 bytes\)$/.test(e.textContent)), 'zip size filled');
ok(d2.querySelectorAll('[data-rel-sha]').every((e) => e.textContent === good.tools[e.attrs['data-rel-sha']]), 'every tool SHA-256 filled');
ok(d2.getElementById('zip-link').href === good.zip.url, 'the zip button links the asset');
ok(d2.getElementById('rel-notes').href === good.zip.page, 'release notes link the release');
const cards = (d) => d.querySelectorAll('[data-rel="card-version"]').map((e) => e.textContent).join();
ok(cards(d2) === '0.5.0-beta.2,0.5.0-beta.2' && d2.getElementById('zip-older').hidden === true,
  'no update since the release: the installer puts the zip\'s version, nothing said about an older zip');
// an online update since: the zip's facts stay, the installer's version is the update's, and the zip is said to be older
const upd = { ...good, card: { version: '0.5.0-beta.2.1', update: 9 } };
const d4 = fakeDoc(html);
ok(applyRelease(upd, d4) === true && cards(d4) === '0.5.0-beta.2.1,0.5.0-beta.2.1' && d4.getElementById('zip-older').hidden === false
  && d4.querySelectorAll('[data-rel="version"]').every((e) => e.textContent === '0.5.0-beta.2')
  && d4.getElementById('zip-link').href === good.zip.url, 'an update since the release: both versions, each at its place');
ok(/id="installs-version"/.test(read('site/install/index.html')) && /\$\('installs-version'\)\.textContent = v/.test(read('site/install/js/app.js')),
  'the install page says which version it installs');

// ---- damaged or foreign ones: nothing filled
const bad = [
  ['a short SHA-256', { ...good, zip: { ...good.zip, sha256: 'abc' } }],
  ['an upper-case SHA-256', { ...good, zip: { ...good.zip, sha256: H('A') } }],
  ['another site', { ...good, zip: { ...good.zip, url: 'https://example.com/ShackBox-0.5.0-beta.2.zip' } }],
  ['a javascript: link', { ...good, zip: { ...good.zip, page: 'javascript:alert(1)' } }],
  ['another project', { ...good, zip: { ...good.zip, url: 'https://github.com/someone/else/releases/download/v1/ShackBox-0.5.0-beta.2.zip' } }],
  ['a name not the version\'s', { ...good, zip: { ...good.zip, name: 'ShackBox-9.zip' } }],
  ['a markup version', { ...good, version: '<b>1</b>' }],
  ['a markup card version', { ...good, card: { version: '<b>1</b>', update: 9 } }],
  ['a card without its update', { ...good, card: { version: '0.5.0-beta.2.1' } }],
  ['a card that is null', { ...good, card: null }],
  ['no zip', { version: '1.0.0', tools: {} }],
  ['not an object', 'ShackBox'],
  ['a quote in the link', { ...good, zip: { ...good.zip, page: good.zip.page + '"x' } }],
];
for (const [what, r] of bad) {
  const d3 = fakeDoc(html);
  ok(!releaseOk(r) && applyRelease(r, d3) === false
    && d3.querySelectorAll('[data-rel="version"]').every((e) => e.cls.has('placeholder')), `${what}: refused, placeholders kept`);
}

// ---- what site_card.py really writes is what the page takes (python3 or python, if here)
{
  const { spawnSync } = await import('node:child_process');
  const os = await import('node:os');
  const tmp = fs.mkdtempSync(path.join(os.tmpdir(), 'release-json-'));
  const script = `
import sys, json, contextlib, io
from pathlib import Path
sys.path.insert(0, sys.argv[1])
import test_site_card as T, site_card
d = Path(sys.argv[2])
z = T.make_zip(d / "r.zip", T.FILES, version="0.5.0-beta.2")
fp = d / "FPGATEST.BIN"; fp.write_bytes(T.FPGATEST)
sp = d / "VA3BPF.BIN"; sp.write_bytes(T.VA3BPF)
with contextlib.redirect_stdout(io.StringIO()):
    st = site_card.main([str(z), "--out", str(d / "card"), "--fpgatest", str(fp), "--va3bpf", str(sp)])
print(st)
print((d / "card" / "RELEASE.json").read_text())`;
  let r = null;
  for (const py of ['python3', 'python']) {
    r = spawnSync(py, ['-c', script, path.join(TOP, 'tools'), tmp], { encoding: 'utf8' });
    if (!r.error) break;
  }
  if (r && !r.error) {
    const [st, ...rest] = r.stdout.split('\n');
    ok(st.trim() === '0', 'site_card.py ran: ' + r.stderr.slice(-300));
    let j = null;
    try { j = JSON.parse(rest.join('\n')); } catch { /* checked below */ }
    ok(j && releaseOk(j), "site_card.py's RELEASE.json is one the page takes");
    ok(j && downloads.every((n) => n in j.tools), "site_card.py's RELEASE.json has every tool's SHA-256");
  } else {
    console.log('(no python here: site_card.py\'s own RELEASE.json not tried)');
  }
  fs.rmSync(tmp, { recursive: true, force: true });
}

// ---- a RELEASE.json in the repository is a good one
const rj = path.join(TOP, 'site', 'card', 'RELEASE.json');
if (fs.existsSync(rj)) {
  const r = JSON.parse(fs.readFileSync(rj, 'utf8'));
  ok(releaseOk(r), 'site/card/RELEASE.json: taken by the page');
  ok(cardVersion(r) === fs.readFileSync(path.join(TOP, 'site', 'card', 'VERSION.txt'), 'utf8').trim(), 'RELEASE.json and VERSION.txt agree');
} else {
  console.log('(no site/card/RELEASE.json yet: the page shows its placeholders until the release fills it)');
}

// ---- the security policy: scripts only from files
for (const page of ['site/index.html', 'site/manual/index.html', 'site/contact/index.html', 'site/install/index.html']) {
  const src = read(page);
  ok(!/<script(?![^>]*\ssrc=)[^>]*>/i.test(src), `${page}: no inline script`);
  ok(!/\son[a-z]+\s*=/i.test(src.replace(/<!--[\s\S]*?-->/g, '')), `${page}: no inline event handler`);
  ok(/Content-Security-Policy" content="default-src 'self'; script-src 'self';/.test(src), `${page}: its CSP kept`);
}

console.log(`test_release_json: ${checks} checks, ${failed} failed`);
process.exit(failed ? 1 : 0);
