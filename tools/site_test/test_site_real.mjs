// The web installer against shackbox-setup, on your own Icom packages:
//
//   node tools/site_test/test_site_real.mjs --zip ShackBox-X.Y.Z.zip [--firmware DIR] PACKAGE.dat [705E141.dat ...]
//
// For each package: runs firmware/tools/shackbox_setup.py (this checkout's,
// or the firmware tree at --firmware DIR; with the release zip's card files,
// its apps (IC-705/APPS/*.BIN) and hook.bin) into a temporary folder,
// runs the page's own modules (site/install/js/) on the same inputs, and compares
// every file of \IC-705\ byte for byte. It also checks the page's zip
// (python's zipfile reads it back) and its folder writer (into memory).
// An untested package (705E141.dat, 705J140.dat: UNTESTED_PACKAGES, by
// SHA-256) is run as shackbox-setup --untested runs it, the page's box ticked.
//
// The packages are read from where you keep them and never copied anywhere
// but the temporary folder, which is deleted. Local only: not run by CI.
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import zlib from 'node:zlib';
import crypto from 'node:crypto';
import { execFileSync, spawnSync } from 'node:child_process';
import { fileURLToPath } from 'node:url';
import { build } from '../../site/install/js/pipeline.js';
import { zipParts, concat, planCard, writeCard, loadRelease } from '../../site/install/js/card.js';
import { UNTESTED_PACKAGES } from '../../site/install/js/ic705.js';
import { MemoryDir } from './memfs.mjs';

const HERE = path.dirname(fileURLToPath(import.meta.url));
const TOP = path.resolve(HERE, '..', '..');

function unzip(file) {
  const b = fs.readFileSync(file);
  let e = b.length - 22;
  while (b.readUInt32LE(e) !== 0x06054b50) e--;
  const n = b.readUInt16LE(e + 10);
  let c = b.readUInt32LE(e + 16);
  const out = {};
  for (let i = 0; i < n; i++) {
    const method = b.readUInt16LE(c + 10), csize = b.readUInt32LE(c + 20);
    const nlen = b.readUInt16LE(c + 28), xlen = b.readUInt16LE(c + 30), clen = b.readUInt16LE(c + 32);
    const name = b.toString('utf8', c + 46, c + 46 + nlen);
    const lh = b.readUInt32LE(c + 42);
    const start = lh + 30 + b.readUInt16LE(lh + 26) + b.readUInt16LE(lh + 28);
    const raw = b.subarray(start, start + csize);
    out[name.replace(/^[^/]+\//, '')] = method === 8 ? zlib.inflateRawSync(raw) : Buffer.from(raw);
    c += 46 + nlen + xlen + clen;
  }
  return out;
}

function put(p, data) {
  fs.mkdirSync(path.dirname(p), { recursive: true });
  fs.writeFileSync(p, data);
}

function walk(dir, base = dir) {
  let out = [];
  for (const e of fs.readdirSync(dir, { withFileTypes: true })) {
    const p = path.join(dir, e.name);
    if (e.isDirectory()) out = out.concat(walk(p, base));
    else out.push(path.relative(base, p).split(path.sep).join('/'));
  }
  return out.sort();
}

const args = process.argv.slice(2);
const zi = args.indexOf('--zip');
if (zi < 0 || args.length < 3) {
  console.error('usage: node tools/site_test/test_site_real.mjs --zip ShackBox-X.Y.Z.zip PACKAGE.dat [...]');
  process.exit(1);
}
const zipFile = args[zi + 1];
const fi = args.indexOf('--firmware');
const FW = fi < 0 ? path.join(TOP, 'firmware') : path.resolve(args[fi + 1]);
const packages = args.filter((_, i) => i !== zi && i !== zi + 1 && (fi < 0 || (i !== fi && i !== fi + 1)));
console.log(`shackbox_setup.py from ${FW}`);
const rel = unzip(zipFile);
const release = { files: {}, hook: new Uint8Array(rel['tools/hook/hook.bin']), version: 'test' };
for (const n of ['BOOT.BIN', 'APP.BIN', 'DSPPROG.BIN', 'WORLD.MAP', 'FPGATEST.BIN', 'FPGA/VA3BPF.BIN']) {
  if (rel['IC-705/' + n]) release.files[n] = new Uint8Array(rel['IC-705/' + n]);
}
// the packet BBS's adventures and their licence (card.js GAMES), since rc.3
for (const n of Object.keys(rel).filter((k) => k.startsWith('IC-705/BBS/') && !k.endsWith('/')).sort()) {
  release.files[n.slice('IC-705/'.length)] = new Uint8Array(rel[n]);
}
// the release's apps, sorted, after the card files (card.js loadRelease, shackbox_setup.release_files)
const apps = Object.keys(rel).filter((n) => n.startsWith('IC-705/APPS/') && !n.endsWith('/')).sort();
for (const n of apps) release.files[n.slice('IC-705/'.length)] = new Uint8Array(rel[n]);
console.log(`apps in the release: ${apps.length ? apps.join(', ') : 'none'}`);

let checks = 0, failed = 0;
const ok = (cond, what) => { checks++; if (!cond) { failed++; console.log('FAIL: ' + what); } else console.log('ok:   ' + what); };

// what the site itself serves (site/card/, through the page's own loader) is this zip's files
{
  const at = (n) => path.join(TOP, 'site', 'card', n);
  const site = await loadRelease(async (n) => (fs.existsSync(at(n)) ? new Uint8Array(fs.readFileSync(at(n))) : null),
    async (n) => (fs.existsSync(at(n)) ? fs.readFileSync(at(n), 'utf8') : null));
  ok(JSON.stringify(Object.keys(site.files).sort()) === JSON.stringify(Object.keys(release.files).sort()),
    `site/card (${site.version}) has the zip's card files, no more and no less`);
  ok(Object.entries(release.files).every(([n, d]) => site.files[n] && Buffer.compare(Buffer.from(site.files[n]), Buffer.from(d)) === 0),
    'site/card: each one byte-identical to the zip\'s');
  ok(Buffer.compare(Buffer.from(site.hook), Buffer.from(release.hook)) === 0, 'site/card: the same hook.bin');
}

const tmp = fs.mkdtempSync(path.join(os.tmpdir(), 'site-real-'));
try {
  // a release folder as the zip lays it out, with this checkout's setup, decoder and make_dat.py
  const base = path.join(tmp, 'release');
  put(path.join(base, 'shackbox-setup.py'), fs.readFileSync(path.join(FW, 'tools', 'shackbox_setup.py')));
  put(path.join(base, 'tools', 'dsp_split.py'), fs.readFileSync(path.join(FW, 'tools', 'dsp_split.py')));
  for (const f of ['ic705_decode.py', 'ic705_codec.py', 'extract_streams.py', 'LICENSE']) {
    put(path.join(base, 'tools', 'decoder', f), fs.readFileSync(path.join(FW, 'decoder', f)));
  }
  put(path.join(base, 'tools', 'hook', 'make_dat.py'), fs.readFileSync(path.join(FW, 'hook', 'make_dat.py')));
  put(path.join(base, 'tools', 'hook', 'hook.bin'), release.hook);
  for (const [n, d] of Object.entries(release.files)) put(path.join(base, 'IC-705', n), d);
  // JS8's word list: in the zip only, not on the site (site/install/index.html says so)
  const js8 = rel['IC-705/JS8JSC.BIN'];
  if (js8) put(path.join(base, 'IC-705', 'JS8JSC.BIN'), js8);
  put(path.join(base, 'SHA256SUMS.txt'), rel['SHA256SUMS.txt']);

  for (const pkg of packages) {
    if (!fs.existsSync(pkg)) { console.log(`skip: ${pkg} is not here`); continue; }
    const name = path.basename(pkg);
    const digest = crypto.createHash('sha256').update(fs.readFileSync(pkg)).digest('hex');
    const untested = digest in UNTESTED_PACKAGES;
    console.log(`\n== ${name}${untested ? ' (untested: as --untested, the box ticked)' : ''}`);
    const card = path.join(tmp, 'card-' + name);
    fs.mkdirSync(card);
    const t0 = Date.now();
    const run = spawnSync('python3', [path.join(base, 'shackbox-setup.py'), '--package', pkg, '--card', card,
      '--any-folder', '--yes', ...(untested ? ['--untested'] : [])],
    { encoding: 'utf8', stdio: ['ignore', 'pipe', 'pipe'] });
    const py = run.stdout + run.stderr;
    const pyLine = py.split('\n').find((l) => l.includes('make_dat.py:') || l.includes('stopped:'));
    console.log(`shackbox_setup.py: exit ${run.status}, ${((Date.now() - t0) / 1000).toFixed(1)} s; ${pyLine ? pyLine.trim() : ''}`);

    const data = new Uint8Array(fs.readFileSync(pkg));
    const t1 = Date.now();
    const lines = [];
    let r, jsError = null;
    try {
      r = await build({ name, data, release, opts: { untestedOk: untested }, log: (l) => lines.push(l) });
    } catch (e) {
      jsError = e;
    }
    console.log(`web installer: ${((Date.now() - t1) / 1000).toFixed(1)} s; ` +
      (jsError ? 'stopped: ' + jsError.message : lines.find((l) => l.includes('make_dat:')).trim()));

    // FPGA.BIN, by shackbox_setup.make_fpga itself, whatever happens after it
    const pyFpga = execFileSync('python3', ['-c', `
import sys; sys.path.insert(0, sys.argv[1]); sys.argv[0] = sys.argv[1] + "/shackbox-setup.py"
import importlib.util
spec = importlib.util.spec_from_file_location("S", sys.argv[1] + "/shackbox-setup.py"); S = importlib.util.module_from_spec(spec); spec.loader.exec_module(S)
t = S.find_tools(S.Path(sys.argv[1]))
data, info = S.check_package(sys.argv[2], t, untested_ok=True)
sys.stdout.buffer.write(S.make_fpga(data, info, t)[0])`, base, pkg], { maxBuffer: 1 << 24 });
    const { makeFpga, checkPackage } = await import('../../site/install/js/ic705.js');
    const jsInfo = await checkPackage(name, data, { untestedOk: true });
    const jsFpga = (await makeFpga(data, jsInfo)).fpga;
    ok(Buffer.compare(pyFpga, Buffer.from(jsFpga)) === 0, `FPGA.BIN: byte-identical to shackbox_setup.make_fpga's (${jsFpga.length} bytes, tag ${(await makeFpga(data, jsInfo)).tag})`);

    if (run.status !== 0) {
      const pyWhy = (py.match(/stopped: ([\s\S]*)$/) || [, ''])[1].trim();
      ok(jsError !== null, 'shackbox-setup refused this package; the web installer refuses it too');
      const lastPy = pyWhy.split('\n').pop().trim();
      ok(jsError && jsError.message.includes(lastPy), `the same reason: "${lastPy}"`);
      continue;
    }
    ok(jsError === null, 'shackbox-setup made the card; the web installer makes it too');
    if (jsError) continue;
    if (untested) {
      ok(py.includes('NOT TESTED (--untested): checked on a computer, not yet installed on a radio with ShackBox')
        && lines.some((l) => l.includes('NOT TESTED (box ticked): checked on a computer, not yet installed on a radio with ShackBox')),
      'both say the package is untested');
    }
    console.log(`${r.datName}: sha256 ${crypto.createHash('sha256').update(r.dat).digest('hex')}, ` +
      `md5 ${crypto.createHash('md5').update(r.dat).digest('hex')}`);

    if (js8) {
      const p = path.join(card, 'IC-705', 'JS8JSC.BIN');
      ok(fs.existsSync(p) && Buffer.compare(fs.readFileSync(p), Buffer.from(js8)) === 0, 'JS8JSC.BIN on shackbox-setup\'s card: the zip\'s');
      // the one difference between the two cards: the file and its line in the sums
      fs.rmSync(p, { force: true });
      const sums = path.join(card, 'IC-705', 'SHA256SUMS.txt'), all = fs.readFileSync(sums, 'utf8').split('\n');
      const rest = all.filter((l) => !l.endsWith('JS8JSC.BIN'));
      ok(all.length - rest.length === 1, 'SHA256SUMS.txt: one line for it');
      fs.writeFileSync(sums, rest.join('\n'));
    }
    const pyFiles = walk(card).filter((f) => f.startsWith('IC-705/'));
    const jsFiles = r.files.map(([f]) => f).sort();
    ok(JSON.stringify(pyFiles) === JSON.stringify(jsFiles), `same files: ${jsFiles.join(', ')}`);
    ok(apps.every((n) => jsFiles.includes(n) && pyFiles.includes(n)), `the release's apps on both cards: ${apps.join(', ') || 'none'}`);
    for (const [f, d] of r.files) {
      const p = path.join(card, f);
      const same = fs.existsSync(p) && Buffer.compare(fs.readFileSync(p), Buffer.from(d)) === 0;
      ok(same, `${f}: byte-identical (${d.length} bytes)`);
    }

    // the zip, read back by python's zipfile
    const zipPath = path.join(tmp, name + '.zip');
    fs.writeFileSync(zipPath, concat(zipParts(r.files)));
    const zcheck = execFileSync('python3', ['-I', '-c', `
import sys, zipfile, os
z = zipfile.ZipFile(sys.argv[1]); assert z.testzip() is None
for i in z.infolist():
    want = open(os.path.join(sys.argv[2], i.filename), 'rb').read()
    assert z.read(i) == want, i.filename
print(len(z.infolist()))`, zipPath, card], { encoding: 'utf8' }).trim();
    ok(Number(zcheck) === r.files.length, `the page's zip: python reads ${zcheck} files, each byte-identical to setup's`);

    // the folder writer, into memory, with a private file already on the card
    const mem = new MemoryDir('');
    await (await (await mem.getDirectoryHandle('IC-705', { create: true })).getFileHandle('EEPR705.BIN', { create: true }))
      .createWritable().then(async (w) => { await w.write(new Uint8Array([1, 2, 3])); await w.close(); });
    const steps = await planCard(mem, r.files);
    await writeCard(mem, steps);
    let all = true;
    for (const [f, d] of r.files) all = all && Buffer.compare(Buffer.from(mem.read(f)), fs.readFileSync(path.join(card, f))) === 0;
    ok(all, 'the folder writer: every file byte-identical to setup\'s');
    ok(Buffer.from(mem.read('IC-705/EEPR705.BIN')).equals(Buffer.from([1, 2, 3])), 'the folder writer: EEPR705.BIN untouched');
  }
} finally {
  fs.rmSync(tmp, { recursive: true, force: true });
}
console.log(`\ntest_site_real: ${checks} checks, ${failed} failed`);
process.exit(failed ? 2 : 0);
