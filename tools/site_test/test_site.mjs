// Host test of the web installer's modules (site/install/js/), on made-up inputs:
//
//   node tools/site_test/test_site.mjs
//
// No Icom file is read or needed. The made-up packages have Icom's container
// layout (header, MD5 checksums, the autokey byte transform, LZSS) with
// made-up contents, as firmware/tools/test_shackbox_setup.py makes them.
// If python3 and firmware/ are here, shackbox_setup.py's own functions check
// the page's results on the same made-up package. Prints
// "test_site: N checks, M failed".
import crypto from 'node:crypto';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import zlib from 'node:zlib';
import { spawnSync } from 'node:child_process';
import { fileURLToPath } from 'node:url';
import { md5 } from '../../site/install/js/md5.js';
import * as P from '../../site/install/js/ic705.js';
import * as C from '../../site/install/js/card.js';
import { build } from '../../site/install/js/pipeline.js';
import { MemoryDir } from './memfs.mjs';

const HERE = path.dirname(fileURLToPath(import.meta.url));
const FW = path.resolve(HERE, '..', '..', 'firmware');

let checks = 0, failed = 0;
function ok(cond, what) {
  checks++;
  if (!cond) { failed++; console.log('FAIL: ' + what); }
}
async function refuses(fn, expect, what) {
  try {
    await fn();
    ok(false, `${what}: refused`);
  } catch (e) {
    ok(String(e.message).includes(expect), `${what}: refused with '${expect}': ${e.message}`);
    return e;
  }
  return null;
}
const sha = (b) => crypto.createHash('sha256').update(b).digest('hex');
const enc = (s) => new TextEncoder().encode(s);
const same = (a, b) => Buffer.compare(Buffer.from(a), Buffer.from(b)) === 0;

// ------------------------------------------------------------------ a made-up package

const MAIN = 0x20000;            // a small main domain: the real one is 0x9C0000

function rng(seed) {             // a small fixed pseudo-random sequence
  let s = seed >>> 0;
  return () => { s = (s * 1664525 + 1013904223) >>> 0; return s >>> 24; };
}
const randomBytes = (r, n) => Uint8Array.from({ length: n }, r);
const le = (v) => Uint8Array.from([v & 255, (v >>> 8) & 255, (v >>> 16) & 255, (v >>> 24) & 255]);

function lzssLiteral(data) {     // every byte a literal: the decoder's format, no compression
  const out = [];
  for (let i = 0; i < data.length; i += 8) { out.push(0xff, ...data.subarray(i, i + 8)); }
  return Uint8Array.from(out);
}

function fakeBootstrap(r) {
  const boot = randomBytes(r, P.BOOT);
  boot.set([0x18, 0xf0, 0x9f, 0xe5, 0x18, 0xf0, 0x9f, 0xe5], 0);   // the reset vectors make_dat.py looks for
  boot.set(le(0x9BC), 0x88);
  boot.set(le(0xEBFFFF2A), 0x4944);
  boot.fill(0xff, 0x49BC, 0x49C4);
  boot.fill(0xff, P.HOOK_AT);
  boot.set(enc('SX4075 V0.10-000'), 0x4F00);
  return boot;
}

function fakeImage(fpga) {       // a made-up 2 MiB DSP/FPGA flash image holding @fpga as the bitstream
  const img = new Uint8Array(P.FLASH_IMAGE).fill(0xff);
  img.set(enc('30601120'), 0x40000);
  img.set(Uint8Array.from({ length: 256 }, (_, i) => i), 0x40008);
  img.set(enc('30001010'), 0x180000);
  img.set(fpga, 0x180008);
  return img;
}

function seal(f, body, header = f.header) {
  const [mainStored] = P.feedbackEncode(body, 0x64, f.iv);
  const [dspStored] = P.feedbackEncode(f.dspStream, 0x64, 0x37);
  const h = header.slice();
  const put = (at, v) => h.set(le(v), at);
  put(0x38, mainStored.length);
  put(0x44, f.aux1.length); put(0x48, f.aux1.length); put(0x4c, f.aux2.length); put(0x50, f.aux2.length);
  put(0x54, dspStored.length); put(0x58, P.FLASH_IMAGE);
  put(0x5c, f.wlan.length); put(0x60, f.wlan.length);
  const aux = C.concat([f.aux1, f.aux2]);
  return C.concat([h, mainStored, md5(mainStored), aux, aux.length ? md5(aux) : new Uint8Array(16),
    dspStored, md5(dspStored), f.wlan, md5(f.wlan), enc('@u')]);
}

function fakePackage({ region = 'E', seed = 1, fpga = Uint8Array.from({ length: 1800 }, (_, i) => (i & 1 ? 0x3c : 0x5a)), aux = true } = {}) {
  const r = rng(seed);
  const header = new Uint8Array(0x64);
  header.set(P.PACKAGE_MAGIC, 0);
  header.set(enc(`4.52-${region}001.00`), 4);
  const body = C.concat([fakeBootstrap(r), randomBytes(r, MAIN - P.BOOT)]);
  const f = { header, body, iv: 0x42, dspStream: lzssLiteral(fakeImage(fpga)), wlan: randomBytes(r, 4096),
    aux1: aux ? randomBytes(r, 300) : new Uint8Array(0), aux2: aux ? randomBytes(r, 200) : new Uint8Array(0), fpga };
  f.data = seal(f, body);
  return f;
}

/** What make_dat.py does, on a made-up package; with faults on request. */
function applyHook(f, hook, { stray = null, bodyChange = null, headerChange = false } = {}) {
  const body = f.body.slice();
  body.set(le(0x9C4), 0x88);
  body.set([...le(0xE51FF004), ...le(0x18005000)], 0x49BC);
  body.set(le(0xEB00001C), 0x4944);
  body.set(hook, P.HOOK_AT);
  if (stray !== null) body[stray] ^= 1;
  if (bodyChange !== null) body[bodyChange] ^= 1;
  const header = f.header.slice();
  if (headerChange) header[0x30] ^= 1;
  return seal(f, body, header);
}

const hook = Uint8Array.from({ length: 160 }, (_, i) => [0x00, 0x00, 0xa0, 0xe1][i & 3]);
const fake = fakePackage();
const knownOf = (f, extra = {}) => ({ [sha(f.data)]: { name: '705E140.dat', region: 'E', version: '1.40',
  size: f.data.length, fpga_sha256: sha(f.fpga), fpga_size: f.fpga.length, ...extra } });
const untestedOf = (f) => ({ [sha(f.data)]: { name: '705J140.dat', region: 'J', version: '1.40',
  size: f.data.length, fpga_sha256: sha(f.fpga), fpga_size: f.fpga.length } });
const J140 = '2522f62211ad5fdb313e793f94bb0574a22327660bdbde47ba9124f424114e45';   // 705J140.dat
const E140 = '132383f8388641d02d0fadaccf9878d01a1960fa77a028328f0eb33dcfbc147b';   // 705E140.dat
const E141 = '707d40103806f15d757767c0859315200a58322b6f0e32a3e7c87d8467db74c6';   // 705E141.dat
const untested141Of = (f) => ({ [sha(f.data)]: { name: '705E141.dat', region: 'E', version: '1.41',
  size: f.data.length, fpga_sha256: sha(f.fpga), fpga_size: f.fpga.length } });
const known = knownOf(fake);
const stockMd5 = Buffer.from(md5(fake.body.subarray(0, P.BOOT))).toString('hex');
const opts = { known, stockMd5, mainSize: MAIN };

// ------------------------------------------------------------------ md5, the transform, LZSS, the container

for (const n of [0, 1, 55, 56, 57, 63, 64, 65, 119, 120, 128, 1000, 65537]) {
  const d = crypto.randomBytes(n);
  ok(Buffer.from(md5(new Uint8Array(d))).toString('hex') === crypto.createHash('md5').update(d).digest('hex'), `md5 of ${n} bytes`);
}
{
  const d = randomBytes(rng(7), 5000);
  const [e] = P.feedbackEncode(d, 0x64, 0x42);
  ok(same(P.feedbackDecode(e, 0x64, 0x42)[0], d), 'feedback: decode(encode(x)) == x');
  const tailFF = C.concat([d, new Uint8Array(64).fill(0xff)]);
  const [e2] = P.feedbackEncode(tailFF, 0x64, 0x99);
  const [rev, iv] = P.feedbackReverse(e2, 0x64);
  ok(iv === 0x99 && same(rev, tailFF), 'feedback: reverse from the FF end finds the initial byte');
  // LZSS: 3 literals "abc", then a back-reference of 6 bytes to them
  const ring0 = 0xfee;
  const ref = [ring0 & 255, ((ring0 >> 4) & 0xf0) | (6 - 3)];
  const [out, used] = P.lzssDecode(Uint8Array.from([0b0111, 0x61, 0x62, 0x63, ...ref]), 9);
  ok(new TextDecoder().decode(out) === 'abcabcabc' && used === 6, 'lzss: literals and a back-reference');
  await refuses(() => P.lzssDecode(Uint8Array.from([0xff, 1, 2]), 9), 'Truncated', 'lzss: truncated input');
}
{
  const p = P.parse(fake.data);
  ok(p.checks.main === true && p.checks.auxiliary === true && p.checks.dsp === true, 'parse: a made-up package');
  ok(P.parse(fakePackage({ aux: false }).data).checks.auxiliary === 'omitted_zero_placeholder', 'parse: no aux, zero placeholder');
  const bad = fake.data.slice(); bad[5000] ^= 1;
  await refuses(() => P.parse(bad), 'Main MD5 failed', 'parse: a flipped byte');
  await refuses(() => P.parse(fake.data.subarray(0, fake.data.length - 1)), 'size equation', 'parse: one byte short');
}

// ------------------------------------------------------------------ 1. the package

ok(P.packageRegion('x.dat', enc('D\0wU4.52-E001.00')) === 'E', 'region E from the header');
ok(P.packageRegion('x.dat', enc('D\0wU4.52-J001.00')) === 'J', 'region J from the header');
ok(P.packageRegion('705J140.dat', enc('D\0wU????????????')) === 'J', 'region J from the name');
ok(P.packageRegion('x.dat', enc('D\0wU????????????')) === null, 'no region');
{
  const info = await P.checkPackage('705E140.dat', fake.data, opts);
  ok(info.tested && info.name === '705E140.dat' && info.sha256 === sha(fake.data), 'a known package passes');
  ok(Object.keys(P.KNOWN_PACKAGES).length === 1 && P.KNOWN_PACKAGES[Object.keys(P.KNOWN_PACKAGES)[0]].name === '705E140.dat',
    'the page knows 705E140.dat only, as shackbox-setup');
  const big = new Uint8Array(2 * 1024 * 1024); big.set([0x50, 0x4b, 3, 4]);
  const damaged = fake.data.slice(); damaged[5000] ^= 1;
  await refuses(() => P.checkPackage('a.dat', C.concat([Uint8Array.from(P.PACKAGE_MAGIC), new Uint8Array(1000)]), opts),
    "bytes; Icom's IC-705 package is about 12 MB", 'too small');
  await refuses(() => P.checkPackage('a.dat', big, opts), 'not an Icom IC-705 update package', 'not a package');
  await refuses(() => P.checkPackage('a.dat', damaged, opts), 'damaged', 'damaged');
  await refuses(() => P.checkPackage('a.dat', fake.data, { ...opts, known: {} }), 'not a package version ShackBox setup knows', 'unknown version');
  await refuses(() => P.checkPackage('a.dat', fake.data, { ...opts, known: {} }), '705E140.dat (1.40, export radios)', 'unknown version: advice for both regions');
  await refuses(() => P.checkPackage('a.dat', fake.data, { ...opts, known: {} }),
    '705E141.dat (1.41, export radios) and 705J140.dat (1.40, Japanese radios) are accepted as UNTESTED packages with the box ticked',
    'unknown version: 1.41 and J 1.40 as untested');
  await refuses(() => P.checkPackage('a.dat', fake.data, { stockMd5, mainSize: MAIN }), 'It knows only: 705E140.dat',
    'unknown to the real list');

  // the real lists, as shackbox-setup's: 705J140.dat 1.40 untested, the one package without aux parts
  ok(J140 in P.UNTESTED_PACKAGES && P.UNTESTED_PACKAGES[J140].name === '705J140.dat'
    && P.UNTESTED_PACKAGES[J140].region === 'J', 'untested: 705J140.dat 1.40, by SHA-256');
  ok(JSON.stringify(Object.keys(P.UNTESTED_PACKAGES).sort()) === JSON.stringify([J140, E141].sort()),
    'untested: 705J140.dat 1.40 and 705E141.dat 1.41 only');
  const u141 = P.UNTESTED_PACKAGES[E141];
  ok(u141 && u141.name === '705E141.dat' && u141.region === 'E' && u141.version === '1.41' && u141.size === 12279020
    && u141.fpga_sha256 === P.KNOWN_PACKAGES[E140].fpga_sha256 && u141.fpga_size === 348812 && !P.AUX_OMITTED_PACKAGES.includes(E141),
    'untested: 705E141.dat 1.41 by SHA-256, the same FPGA.BIN as 1.40, with aux parts');
  ok(JSON.stringify(P.AUX_OMITTED_PACKAGES) === JSON.stringify([J140]), 'without aux parts: 705J140.dat 1.40 only');

  // Japanese (made up, laid out as 705J140.dat: no aux parts): only with the
  // box ticked, only by its SHA-256, and said to be untested
  const j = fakePackage({ region: 'J', seed: 2, aux: false });
  const untested = untestedOf(j);
  const jopts = { known, untested, mainSize: MAIN, stockMd5: Buffer.from(md5(j.body.subarray(0, P.BOOT))).toString('hex') };
  const e = await refuses(() => P.checkPackage('705J140.dat', j.data, jopts), 'NEVER', 'J without the tick');
  ok(e && e.japanese === true && /tick the box/.test(e.message), 'J: the page is told to show the tick box');
  const jinfo = await P.checkPackage('705J140.dat', j.data, { ...jopts, japaneseUntested: true });
  ok(jinfo.region === 'J' && jinfo.tested === false && jinfo.version === '1.40' && jinfo.fpga_sha256 === sha(j.fpga),
    'J with the tick: accepted as untested');
  const { fpga: jf } = await P.makeFpga(j.data, jinfo);
  ok(same(jf, j.fpga), 'J: FPGA.BIN made, its SHA-256 checked');
  await refuses(() => P.makeFpga(j.data, { ...jinfo, fpga_sha256: '0'.repeat(64) }), 'not the expected one', 'J: FPGA.BIN with an unexpected hash');
  await refuses(() => P.checkPackage('705J140.dat', j.data, { ...jopts, japaneseUntested: true, untested: {} }),
    'not a package version', 'a J package not on the list: refused even with the tick');
  await refuses(() => P.checkPackage('705J140.dat', j.data, { ...jopts, japaneseUntested: true, untested: undefined }),
    '705J140.dat (SHA-256 2522f62211ad5fdb..., untested)', 'a J package not on the real list: refused even with the tick, the list named');
  await refuses(() => P.checkPackage('705J140.dat', j.data, { ...jopts, japaneseUntested: true,
    untested: { [sha(j.data)]: { ...untested[sha(j.data)], region: 'E' } } }),
  'not a package version', 'a J package listed as another region: refused');
  await refuses(() => P.checkPackage('705J140.dat', j.data, { ...jopts, japaneseUntested: true, mainSize: 0x9C0000 }),
    'not a package version', 'J of another layout: refused even with the tick');
  await refuses(() => P.checkPackage('705J140.dat', j.data, { ...jopts, japaneseUntested: true, stockMd5: '0'.repeat(32) }),
    'not a package version', 'J without the stock bootstrap: refused even with the tick');

  // export 1.41 (made up, aux parts as 1.40's): untested like J 1.40, only
  // with the tick box (untestedOk; japaneseUntested is its old name)
  const e41 = fakePackage({ region: 'E', seed: 6 });
  const u41 = untested141Of(e41);
  const eopts = { known, untested: u41, mainSize: MAIN, stockMd5: Buffer.from(md5(e41.body.subarray(0, P.BOOT))).toString('hex') };
  const e1 = await refuses(() => P.checkPackage('705E141.dat', e41.data, eopts),
    '705E141.dat is Icom\'s version 1.41, UNTESTED: checked on a computer, not yet installed on a radio with ShackBox.',
    'E 1.41 without the tick: refused, says why');
  ok(e1 && e1.untested && e1.untested.name === '705E141.dat' && e1.untested.version === '1.41' && e1.japanese === false
    && /tick the box/.test(e1.message), 'E 1.41: the page is told to show the tick box, for this package');
  ok(e && e.untested && e.untested.name === '705J140.dat', 'J: the page is told which package the tick box is for');
  const einfo = await P.checkPackage('705E141.dat', e41.data, { ...eopts, untestedOk: true });
  ok(einfo.name === '705E141.dat' && einfo.version === '1.41' && einfo.region === 'E' && einfo.tested === false
    && einfo.fpga_sha256 === sha(e41.fpga), 'E 1.41 with the tick: accepted as untested');
  const einfo2 = await P.checkPackage('705E141.dat', e41.data, { ...eopts, japaneseUntested: true });
  ok(JSON.stringify(einfo2) === JSON.stringify(einfo), 'E 1.41 with the old option name: the same');
  const other = fakePackage({ region: 'E', seed: 7 });
  for (const o of [{ untestedOk: true }, { japaneseUntested: true }]) {
    await refuses(() => P.checkPackage('705E141.dat', other.data, { ...eopts, ...o }), 'not a package version ShackBox setup knows',
      `an unknown E package, even named 705E141.dat, with ${Object.keys(o)[0]}: refused`);
  }
  await refuses(() => P.checkPackage('705E141.dat', e41.data, { ...eopts, untestedOk: true, untested: undefined }),
    '705E141.dat (SHA-256 707d40103806f15d..., untested)', 'a made-up E 1.41 not on the real list: refused, the list named');
  await refuses(() => P.checkPackage('705E141.dat', e41.data, { ...eopts, untestedOk: true,
    untested: { [sha(e41.data)]: { ...u41[sha(e41.data)], region: 'J' } } }),
  'not a package version', 'an E package listed as another region: refused');
}

// ------------------------------------------------------------------ 2. FPGA.BIN

{
  const info = await P.checkPackage('705E140.dat', fake.data, opts);
  const { fpga, tag } = await P.makeFpga(fake.data, info);
  ok(same(fpga, fake.fpga) && tag === '30001010', `FPGA.BIN cut from the made-up package (${fpga.length} bytes, ${tag})`);
  await refuses(() => P.makeFpga(fake.data, { ...info, fpga_sha256: '0'.repeat(64) }), 'not the expected one', 'FPGA.BIN with an unexpected hash');
  const ffEnd = fakePackage({ fpga: C.concat([fake.fpga, Uint8Array.from([1, 0xff, 0xff])]) });
  const { fpga: f2 } = await P.makeFpga(ffEnd.data, { fpga_sha256: null });
  ok(f2.length === fake.fpga.length + 1, 'FPGA.BIN: the erased FF tail is cut, the last real byte kept');
}

// ------------------------------------------------------------------ 3. the hook package

{
  const { dat, line } = await P.makeDat(fake.data, hook, opts);
  ok(same(dat, applyHook(fake, hook)), 'makeDat: the same bytes as the made-up make_dat');
  ok(line.includes(`hook ${hook.length} bytes`) && line.includes(sha(dat)), 'makeDat: its line names the hook size and SHA-256');
  ok(P.checkHookPackage(fake.data, dat, hook, opts).length === 0, 'a good hook package passes');
  const good = applyHook(fake, hook);
  for (const [what, neu, h, expect] of [
    ['a stray bootstrap byte', applyHook(fake, hook, { stray: 0x1234 }), hook, "outside the hook's places"],
    ['the firmware changed', applyHook(fake, hook, { bodyChange: 0x18000 }), hook, 'after the bootstrap'],
    ['the header changed', applyHook(fake, hook, { headerChange: true }), hook, "outside the bootstrap's domain"],
    ['another hook', good, C.concat([hook.subarray(0, hook.length - 4), new Uint8Array(4)]), "not this release's hook.bin"],
    ['a different size', C.concat([good, new Uint8Array(1)]), hook, 'size differs'],
    ['a broken checksum', (() => { const g = good.slice(); g[0x200] ^= 1; return g; })(), hook, 'checksums']]) {
    const why = P.checkHookPackage(fake.data, neu, h, opts);
    ok(why.some((w) => w.includes(expect)), `${what}: caught ('${expect}'): ${why}`);
  }
  ok(P.checkHookPackage(fake.data, good, hook, { ...opts, stockMd5: '0'.repeat(32) }).some((w) => w.includes('not the stock one')),
    'a package without the stock bootstrap: caught');
  await refuses(() => P.makeDat(fake.data, hook, { ...opts, stockMd5: '0'.repeat(32) }), 'not the known stock bootstrap', 'makeDat: not stock');
  await refuses(() => P.makeDat(fake.data, new Uint8Array(P.HOOK_END - P.HOOK_AT + 1), opts), 'more than', 'makeDat: a hook too big');
  const noAux = fakePackage({ aux: false });
  await refuses(() => P.makeDat(noAux.data, hook, { ...opts, stockMd5: Buffer.from(md5(noAux.body.subarray(0, P.BOOT))).toString('hex') }),
    "container checks failed {'main': True, 'auxiliary': 'omitted_zero_placeholder'", 'makeDat: no aux parts (as 705J140.dat), as make_dat.py');

  // no aux parts: accepted only for a package on the list (705J140.dat 1.40, by SHA-256)
  const naOpts = { ...opts, stockMd5: Buffer.from(md5(noAux.body.subarray(0, P.BOOT))).toString('hex') };
  const na = await P.makeDat(noAux.data, hook, { ...naOpts, auxOmitted: [sha(noAux.data)] });
  ok(same(na.dat, applyHook(noAux, hook)), 'makeDat: no aux parts, its SHA-256 on the list: made, the same bytes');
  for (const [what, list] of [['the real list (J 1.40 only)', undefined], ['E 1.40 on the list', [E140]], ['an empty list', []]]) {
    await refuses(() => P.makeDat(noAux.data, hook, { ...naOpts, auxOmitted: list }),
      "'auxiliary': 'omitted_zero_placeholder'", `makeDat: no aux parts, not on ${what}`);
  }
  ok((await P.makeDat(fake.data, hook, { ...opts, auxOmitted: [] })).dat.length === fake.data.length,
    'makeDat: aux parts, every check True: made with an empty list');
  const naGood = applyHook(noAux, hook);
  ok(P.checkHookPackage(noAux.data, naGood, hook, { ...naOpts, origSha256: sha(noAux.data), auxOmitted: [sha(noAux.data)] }).length === 0,
    'checkHookPackage: no aux parts, on the list: passes');
  for (const [what, o] of [['without its SHA-256', { auxOmitted: [sha(noAux.data)] }],
    ['not on the real list', { origSha256: sha(noAux.data) }],
    ['the J hash given for another package', { origSha256: J140, auxOmitted: [sha(noAux.data)] }]]) {
    const why = P.checkHookPackage(noAux.data, naGood, hook, { ...naOpts, ...o });
    ok(why.some((w) => w.includes('container checks') && w.includes('omitted_zero_placeholder')),
      `checkHookPackage: no aux parts, ${what}: caught: ${why}`);
  }
  ok(P.checkHookPackage(fake.data, good, hook, { ...opts, auxOmitted: [] }).length === 0,
    'checkHookPackage: aux parts, every check True: passes with an empty list');

  // the rule itself, as make_dat.py container_refusal
  const allTrue = { main: true, auxiliary: true, dsp: true, wlan: true };
  const noAuxChecks = { ...allTrue, auxiliary: 'omitted_zero_placeholder' };
  ok(P.containerChecksOk(noAuxChecks, J140), 'rule: no aux, the J hash: accepted');
  ok(!P.containerChecksOk(noAuxChecks, E140), 'rule: no aux, the E hash: refused');
  ok(!P.containerChecksOk(noAuxChecks, undefined), 'rule: no aux, no hash: refused');
  ok(!P.containerChecksOk(noAuxChecks, J140.slice(0, -1) + 'f'), 'rule: no aux, a J hash with one character changed: refused');
  ok(P.containerChecksOk(allTrue, E140) && P.containerChecksOk(allTrue, '0'.repeat(64)), 'rule: every check True: accepted, as before');
  for (const [what, c] of [['dsp false', { ...noAuxChecks, dsp: false }], ['main the placeholder', { ...noAuxChecks, main: 'omitted_zero_placeholder' }],
    ['aux another value', { ...noAuxChecks, auxiliary: 'something_else' }], ['aux false', { ...noAuxChecks, auxiliary: false }],
    ['aux a truthy non-true', { ...noAuxChecks, auxiliary: 1 }]]) {
    ok(!P.containerChecksOk(c, J140) && !P.containerChecksOk(c, E140), `rule: ${what}: refused for J and E`);
  }
  const broken = fake.data.slice(); broken[0x64 + 0x15000] ^= 1;
  await refuses(() => P.makeDat(broken, hook, opts), "main MD5 does not check", 'makeDat: a broken main MD5');
  const r = await P.makeHookPackage(fake.data, hook, opts);
  ok(r.name === '705SDB40.dat' && same(r.dat, good), 'makeHookPackage: 705SDB40.dat');
}

// ------------------------------------------------------------------ the card

for (const [rel, want] of [
  ['IC-705/EEPR705.BIN', true], ['IC-705/eepr706.bin', true], ['IC-705/EEPROM.TXT', true], ['IC-705/EECHECK.TXT', true], ['IC-705/A261216.BIN', true],
  ['IC-705/B261216.BIN', true], ['IC-705/SETTINGS.BIN', true], ['IC-705/SETTINGS.BAK', true], ['IC-705/SETBAK.BIN', true],
  ['IC-705/WIFI.TXT', true], ['IC-705/RADIO.LOG', true], ['IC-705/N0CALL.ADI', true], ['IC-705/N0CALL.ADIF', true],
  ['IC-705/CALLLOG.BIN', true], ['IC-705/MEMORY.CSV', true], ['IC-705/DMM/0001.CSV', true], ['IC-705/REC/0001.WAV', true],
  ['IC-705\\Logs\\x.txt', true], ['IC-705/BOOT.BIN', false], ['IC-705/APP.BIN', false], ['IC-705/FPGA.BIN', false],
  ['IC-705/705SDB40.dat', false], ['IC-705/705E140.dat', false], ['IC-705/SHA256SUMS.txt', false],
  ['IC-705/SPLASH.BMP', false], ['IC-705/A2612160.BIN', false]]) {
  ok(C.isPrivate(rel) === want, `isPrivate(${rel}) == ${want}`);
}
{
  const s = C.readSums(`${'a'.repeat(64)}  IC-705/BOOT.BIN\r\n${'b'.repeat(64)} *x y\nnot a line\n`);
  ok(s['IC-705/BOOT.BIN'] === 'a'.repeat(64) && s['x y'] === 'b'.repeat(64) && Object.keys(s).length === 2, 'readSums');
}

const releaseFiles = {
  'BOOT.BIN': C.concat([enc('IC705SDB'), new Uint8Array(300)]),
  'APP.BIN': enc('IC705SDB' + 'app'.repeat(200)),
  'DSPPROG.BIN': C.concat([Uint8Array.from([0xa5]), new Uint8Array(200)]),
  'WORLD.MAP': C.concat([enc('SBWMAP1\n'), new Uint8Array(64)]),
  // the FPGAs as the site ships them (site/card/, put there by tools/site_card.py; pinned by
  // SHA-256 in card.js): ShackBox's fixed5 as FPGATEST.BIN, VA3BPF's original as the spare
  'FPGATEST.BIN': new Uint8Array(fs.readFileSync(path.resolve(HERE, '..', '..', 'site', 'card', 'IC-705', 'FPGATEST.BIN'))),
  'FPGA/VA3BPF.BIN': new Uint8Array(fs.readFileSync(path.resolve(HERE, '..', '..', 'site', 'card', 'IC-705', 'FPGA', 'VA3BPF.BIN'))),
};
ok(sha(releaseFiles['FPGATEST.BIN']) === C.FPGATEST_SHA256, "site/card's FPGATEST.BIN is the pinned one (fixed5)");
ok(sha(releaseFiles['FPGA/VA3BPF.BIN']) === C.VA3BPF_SHA256, "site/card's FPGA/VA3BPF.BIN is the pinned one (VA3BPF's original)");
ok(C.FPGATEST_SHA256 === '30cca942ffe9130e79aa16b7bde6c0697637442d9c1a2e61fe381c67b72e20ec'
  && C.VA3BPF_SHA256 === '64aeef0a5acb592c26932a5cd38c5859d08ac113ad4afdc9a50e7f5200005f65' && C.VA3BPF_SPARE === 'FPGA/VA3BPF.BIN',
  "the pins: FPGATEST.BIN is ShackBox's fixed5, FPGA/VA3BPF.BIN is VA3BPF's v0.3.0 original");
// the BBS's adventures: by their pins, none in an older release, another file refused
{
  const games = Object.fromEntries(Object.keys(C.GAMES).map((n) =>
    [n, new Uint8Array(fs.readFileSync(path.resolve(HERE, '..', '..', 'firmware', 'card', n)))]));
  const load = (extra) => {
    const all = { ...Object.fromEntries(Object.entries({ ...releaseFiles, ...extra }).map(([n, d]) => ['IC-705/' + n, d])), [C.HOOK_FILE]: hook };
    const text = Object.entries(all).map(([n, d]) => `${sha(d)}  ${n}\n`).join('');
    return C.loadRelease(async (n) => all[n] || null, async (n) => (n === 'SHA256SUMS.txt' ? text : n === 'VERSION.txt' ? '1' : null));
  };
  const withGames = await load(games);
  ok(Object.keys(games).length === 4 && Object.entries(games).every(([n, d]) => same(withGames.files[n], d)), 'Zork in the release: among the files');
  ok(!Object.keys((await load({})).files).some((n) => n.startsWith('BBS/')), 'a release without them: none, no error');
  await refuses(() => load({ ...games, 'BBS/ZORK1.Z3': enc('other') }), 'not the file ShackBox ships', 'another ZORK1.Z3');
  ok(!C.isPrivate('IC-705/BBS/ZORK1.Z3') && C.isPrivate('IC-705/BBS/MSG00001.TXT') && C.isPrivate('IC-705/BBS/MINE.Z3'), 'only the pinned games are ours in BBS');
}
const release = { files: releaseFiles, splash: null, hook, version: '0.0.0-test' };

{
  const layout = await C.cardLayout({ release: releaseFiles, datName: '705SDB40.dat', dat: fake.data,
    stockName: '705E140.dat', stock: fake.data });
  ok(JSON.stringify(layout.map(([r]) => r)) === JSON.stringify(['IC-705/BOOT.BIN', 'IC-705/APP.BIN', 'IC-705/DSPPROG.BIN',
    'IC-705/WORLD.MAP', 'IC-705/FPGATEST.BIN', 'IC-705/FPGA/VA3BPF.BIN', 'IC-705/705SDB40.dat', 'IC-705/705E140.dat',
    'IC-705/SHA256SUMS.txt']),
  'the layout: shackbox-setup\'s files, in its order');
  ok(layout.filter(([r]) => /\.dat$/i.test(r)).every(([r]) => /^IC-705\/[^/]+$/.test(r)),
    'both packages right in IC-705/, none in a folder (stock\'s Firmware Update lists only \\IC-705\\*.dat)');
  const sums = new TextDecoder().decode(layout[8][1]);
  ok(sums === layout.slice(0, 8).map(([r, d]) => `${sha(d)}  ${r.slice(7)}\n`).join(''), 'SHA256SUMS.txt: setup\'s format, names inside IC-705');
  const ns = await C.cardLayout({ release: releaseFiles, datName: '705SDB40.dat', dat: fake.data,
    stockName: '705E140.dat', stock: fake.data, noStockCopy: true });
  ok(!ns.some(([r]) => r.endsWith('705E140.dat')), 'noStockCopy: no stock package');
  ok(!layout.some(([r]) => r === 'IC-705/FPGA.BIN') && sums.includes(`${C.FPGATEST_SHA256}  FPGATEST.BIN\n`)
    && sums.includes(`${C.VA3BPF_SHA256}  FPGA/VA3BPF.BIN\n`),
    'the layout: no FPGA.BIN (stock\'s is in the radio); FPGATEST.BIN and FPGA/VA3BPF.BIN listed in SHA256SUMS.txt');
  await refuses(() => C.cardLayout({ release: { ...releaseFiles, 'FPGA.BIN': enc('x') }, datName: '705SDB40.dat', dat: fake.data,
    stockName: '705E140.dat', stock: fake.data }), "Icom's bitstream", 'the layout: an FPGA.BIN among the files');
}

// the zip: CRC-32, and read back by an independent reader (node's zlib for the check value)
ok(C.crc32(enc('123456789')) === 0xCBF43926, 'crc32 check value');
{
  const files = [['IC-705/A.BIN', randomBytes(rng(3), 1000)], ['IC-705/Firmware/B.dat', new Uint8Array(0)], ['IC-705/C.txt', enc('hi\n')]];
  const z = Buffer.from(C.concat(C.zipParts(files)));
  ok(zlib.crc32 ? zlib.crc32(Buffer.from(files[0][1])) === C.crc32(files[0][1]) : true, 'crc32 agrees with zlib');
  const e = z.length - 22;
  ok(z.readUInt32LE(e) === 0x06054b50 && z.readUInt16LE(e + 10) === 3, 'zip: end record, 3 entries');
  let c = z.readUInt32LE(e + 16), good = true;
  for (const [n, d] of files) {
    const nlen = z.readUInt16LE(c + 28), lh = z.readUInt32LE(c + 42);
    const name = z.toString('utf8', c + 46, c + 46 + nlen);
    const start = lh + 30 + z.readUInt16LE(lh + 26);
    good = good && name === n && same(z.subarray(start, start + d.length), d) && z.readUInt32LE(c + 16) === C.crc32(d);
    c += 46 + nlen;
  }
  ok(good, 'zip: every name, CRC and file body where the central directory says');
  ok(same(C.concat(C.zipParts(files)), z), 'zip: the same files make the same zip');
}

// writing into a picked folder (in memory)
async function put(dir, rel, data) {
  const p = rel.split('/');
  let d = dir;
  for (const x of p.slice(0, -1)) d = await d.getDirectoryHandle(x, { create: true });
  const w = await (await d.getFileHandle(p[p.length - 1], { create: true })).createWritable();
  await w.write(data); await w.close();
}
{
  const layout = await C.cardLayout({ release: releaseFiles, datName: '705SDB40.dat',
    dat: applyHook(fake, hook), stockName: '705E140.dat', stock: fake.data });
  const card = new MemoryDir('');
  const priv = { 'IC-705/EEPR705.BIN': enc('cal'.repeat(50)), 'IC-705/SETTINGS.BIN': enc('set'), 'IC-705/WIFI.TXT': enc('SSID=x'),
    'IC-705/A261216.BIN': enc('old'), 'IC-705/REC/0001.WAV': enc('RIFF'), 'IC-705/RADIO.LOG': enc('log'), 'OTHER/x.txt': enc('x') };
  for (const [r, d] of Object.entries(priv)) await put(card, r, d);
  const steps = await C.planCard(card, layout);
  ok(steps.every((s) => s.state === 'new'), 'an empty card: every file new');
  const logged = [];
  await C.writeCard(card, steps, (l) => logged.push(l));
  ok(layout.every(([r, d]) => same(card.read(r), d)), 'written, and each file is what was planned');
  ok(logged.length === layout.length, 'one line a file written');
  const again = await C.planCard(card, layout);
  ok(again.every((s) => s.state === 'same'), 'a second time: every file the same');
  await put(card, 'IC-705/boot.bin', enc('IC705SDB old'));
  const third = await C.planCard(card, layout);
  ok(third.filter((s) => s.state === 'replace').map((s) => s.rel).join() === 'IC-705/BOOT.BIN', 'a different BOOT.BIN: to replace (names not case-sensitive, as FAT)');
  const counts = {};
  for (const r of Object.keys(priv)) counts[r] = card.node(r).writes;
  await C.writeCard(card, third);
  ok(same(card.read('IC-705/BOOT.BIN'), releaseFiles['BOOT.BIN']), 'replaced');
  ok(Object.entries(priv).every(([r, d]) => same(card.read(r), d) && card.node(r).writes === counts[r]), 'private and other files: untouched, never rewritten');
  ok(card.list().length === layout.length + Object.keys(priv).length, 'nothing deleted, nothing else made');
  await refuses(() => C.planCard(card, [['IC-705/EEPR705.BIN', enc('x')]]), "user's private file", 'planning a private file');
  await refuses(() => C.writeCard(card, [{ rel: 'IC-705/WIFI.TXT', data: enc('x'), state: 'new' }]), "private file", 'writing a private file');
  await refuses(() => C.planCard(card, [['IC-705/../x', enc('x')]]), 'not a plain path', 'a path that leaves the card');

  // the picked folder is IC-705 itself
  const ic = new MemoryDir('IC-705');
  await C.writeCard(ic, await C.planCard(ic, layout));
  ok(same(ic.read('FPGATEST.BIN'), releaseFiles['FPGATEST.BIN']) && ic.read('FPGA.BIN') === null
    && same(ic.read('FPGA/VA3BPF.BIN'), releaseFiles['FPGA/VA3BPF.BIN'])
    && same(ic.read('705E140.dat'), fake.data) && !ic.node('IC-705'),
    'a picked IC-705 folder: files go into it, not into IC-705/IC-705');

  // a card that loses a byte: caught on reading back
  const lossy = new MemoryDir('');
  const real = lossy.getDirectoryHandle.bind(lossy);
  lossy.getDirectoryHandle = async (n, o) => {
    const d = await real(n, o);
    const gf = d.getFileHandle.bind(d);
    d.getFileHandle = async (m, o2) => {
      const f = await gf(m, o2);
      const cw = f.createWritable.bind(f);
      f.createWritable = async () => { const w = await cw(); return { ...w, write: (x) => w.write(m === 'APP.BIN' ? x.subarray(1) : x) }; };
      return f;
    };
    return d;
  };
  await refuses(async () => C.writeCard(lossy, await C.planCard(lossy, layout)), 'read back differs for IC-705/APP.BIN', 'a failing card');
  ok(lossy.read('IC-705/APP.BIN') === null, 'a failing card: the APP.BIN that read back wrong is deleted, never left on the card');
  ok(same(lossy.read('IC-705/BOOT.BIN'), releaseFiles['BOOT.BIN']), 'a failing card: the files that read back right stay');

  // a file whose bytes do not match the card's own SHA256SUMS.txt: refused on reading back, and deleted
  const tampered = layout.map(([r, d]) => [r, r === 'IC-705/DSPPROG.BIN' ? C.concat([d, Uint8Array.of(0)]) : d]);
  const tcard = new MemoryDir('');
  await refuses(async () => C.writeCard(tcard, await C.planCard(tcard, tampered)),
    'IC-705/DSPPROG.BIN', 'a file that does not match SHA256SUMS.txt');
  ok(tcard.read('IC-705/DSPPROG.BIN') === null && tcard.read('IC-705/APP.BIN') !== null,
    'a file that does not match SHA256SUMS.txt: deleted, the others kept');
  // a file the card's SHA256SUMS.txt does not list at all: the same
  const unlisted = [...layout.slice(0, -1), ['IC-705/EXTRA.BIN', enc('x')], layout[layout.length - 1]];
  const ucard = new MemoryDir('');
  await refuses(async () => C.writeCard(ucard, await C.planCard(ucard, unlisted)), 'IC-705/EXTRA.BIN', 'a file SHA256SUMS.txt does not list');
  ok(ucard.read('IC-705/EXTRA.BIN') === null, 'a file SHA256SUMS.txt does not list: deleted');
}

// an app as the firmware's mkboot.py --app makes it (test_release.py's app_bytes): @n bytes,
// loaded at @load, its app block at byte 64; one byte flipped at @damage
function appBytes(n, { load = 0x20010400, block = true, damage = null } = {}) {
  const image = Uint8Array.from({ length: n - 512 }, (_, i) => (i * 13 + 7) & 255);
  const d = new Uint8Array(n);
  const v = new DataView(d.buffer);
  d.set(enc('IC705SDB'));
  [1, load, image.length, load, C.crc32(image)].forEach((x, i) => v.setUint32(8 + 4 * i, x, true));
  v.setUint32(28, C.crc32(d.subarray(0, 28)), true);
  d.set(image, 512);
  if (block) {
    d.set(enc('SBXAPP1\0'), 64);
    d.set(enc('XARA'), 72);
    d.set(enc('0.1'), 88);
    v.setUint32(64 + 44, C.crc32(d.subarray(64, 108)), true);
  }
  if (damage !== null) d[damage] ^= 0x40;
  return d;
}

// the release files from the site
function site(files) {
  return [async (p) => (p in files ? files[p] : null), async (p) => (p in files ? new TextDecoder().decode(files[p]) : null)];
}
{
  const files = {};
  for (const [n, d] of Object.entries(releaseFiles)) files['IC-705/' + n] = d;
  files['tools/hook/hook.bin'] = hook;
  const sums = (fs_) => enc(Object.entries(fs_).map(([n, d]) => `${sha(d)}  ${n}\n`).join(''));
  const withSums = { ...files, 'SHA256SUMS.txt': sums(files), 'VERSION.txt': enc('0.0.0-test\n') };
  const r = await C.loadRelease(...site(withSums));
  ok(r.version === '0.0.0-test' && same(r.hook, hook) && r.splash === null &&
    JSON.stringify(Object.keys(r.files)) === JSON.stringify([...C.CARD_FILES, C.VA3BPF_SPARE]),
    'loadRelease: card files, the spare, hook, version');
  const e = await refuses(() => C.loadRelease(...site(files)), 'no ShackBox release files yet', 'loadRelease: nothing on the site');
  ok(e && e.noRelease, 'loadRelease: the page is told there is no release');
  const bad = { ...withSums, 'IC-705/APP.BIN': enc('changed') };
  await refuses(() => C.loadRelease(...site(bad)), 'does not match', 'loadRelease: a damaged file');
  const missing = { ...withSums }; delete missing['tools/hook/hook.bin'];
  await refuses(() => C.loadRelease(...site(missing)), 'missing', 'loadRelease: no hook');
  const nofpga = { ...withSums }; delete nofpga['IC-705/FPGATEST.BIN'];
  await refuses(() => C.loadRelease(...site(nofpga)), 'missing', 'loadRelease: no FPGATEST.BIN');
  // another FPGATEST.BIN, even with its own line in SHA256SUMS.txt: not the pinned one, refused
  const other = { ...files, 'IC-705/FPGATEST.BIN': C.concat([releaseFiles['FPGATEST.BIN'], Uint8Array.of(0)]) };
  await refuses(() => C.loadRelease(...site({ ...other, 'SHA256SUMS.txt': sums(other) })), 'not the Open705 FPGA',
    'loadRelease: an FPGATEST.BIN that is not the pinned one');
  // VA3BPF's original as FPGATEST.BIN: refused (the radio loads fixed5); the spare: required, only its pin
  const swapped = { ...files, 'IC-705/FPGATEST.BIN': releaseFiles['FPGA/VA3BPF.BIN'] };
  await refuses(() => C.loadRelease(...site({ ...swapped, 'SHA256SUMS.txt': sums(swapped) })), 'only as the spare',
    "loadRelease: VA3BPF's original as FPGATEST.BIN");
  const nospare = { ...withSums }; delete nospare['IC-705/FPGA/VA3BPF.BIN'];
  await refuses(() => C.loadRelease(...site(nospare)), 'missing', 'loadRelease: no FPGA/VA3BPF.BIN');
  for (const [what, d] of [['fixed5', releaseFiles['FPGATEST.BIN']],
    ['another bitstream', C.concat([releaseFiles['FPGA/VA3BPF.BIN'], Uint8Array.of(0)])]]) {
    const ws2 = { ...files, 'IC-705/FPGA/VA3BPF.BIN': d };
    await refuses(() => C.loadRelease(...site({ ...ws2, 'SHA256SUMS.txt': sums(ws2) })), "not VA3BPF's original",
      `loadRelease: ${what} as the spare FPGA/VA3BPF.BIN`);
  }
  const bmp = enc('BM' + 'x'.repeat(100));
  const ws = { ...files, 'IC-705/SPLASH.BMP': bmp };
  const r2 = await C.loadRelease(...site({ ...ws, 'SHA256SUMS.txt': sums(ws) }));
  ok(same(r2.splash, bmp) && !('SPLASH.BMP' in r2.files), 'loadRelease: the release\'s SPLASH.BMP kept aside, not on the card unless asked');
  await refuses(() => C.checkSplash('me.png', enc('\x89PNG')), 'not a BMP', 'a splash that is not a BMP');

  // the release's apps: IC-705/APPS/NAME.BIN listed in SHA256SUMS.txt, sorted, after the
  // card files and before the splash, each checked as the radio checks an app
  const xara = appBytes(20000), clock = appBytes(9000);
  const wa = { ...files, 'IC-705/APPS/XARA.BIN': xara, 'IC-705/APPS/HAMCLOCK.BIN': clock };
  const ra = await C.loadRelease(...site({ ...wa, 'SHA256SUMS.txt': sums(wa) }));
  ok(JSON.stringify(Object.keys(ra.files)) === JSON.stringify([...C.CARD_FILES, C.VA3BPF_SPARE, 'APPS/HAMCLOCK.BIN', 'APPS/XARA.BIN'])
    && same(ra.files['APPS/XARA.BIN'], xara), 'loadRelease: the apps, sorted, after the card files: ' + Object.keys(ra.files));
  const la = await C.cardLayout({ release: ra.files, datName: '705SDB40.dat', dat: fake.data,
    stockName: '705E140.dat', stock: fake.data });
  const lsums = new TextDecoder().decode(la[la.length - 1][1]);
  ok(la.some(([n, d]) => n === 'IC-705/APPS/XARA.BIN' && same(d, xara)) &&
    lsums.includes(`${sha(xara)}  APPS/XARA.BIN\n`), 'cardLayout: IC-705/APPS/XARA.BIN and its line in the card\'s SHA256SUMS.txt');
  const zip = C.concat(C.zipParts(la));
  const zf = path.join(os.tmpdir(), `site-apps-${process.pid}.zip`);
  fs.writeFileSync(zf, zip);
  const unz = spawnSync('python3', ['-c', 'import sys, zipfile; z = zipfile.ZipFile(sys.argv[1]); ' +
    'sys.stdout.buffer.write(z.read("IC-705/APPS/XARA.BIN"))', zf]);
  fs.rmSync(zf, { force: true });
  ok(unz.status === 0 && same(unz.stdout, xara), 'the zip: IC-705/APPS/XARA.BIN in it, whole');
  const mem = new MemoryDir('');
  await C.writeCard(mem, await C.planCard(mem, la));
  ok(mem.read('IC-705/APPS/XARA.BIN') !== null && same(mem.read('IC-705/APPS/XARA.BIN'), xara), 'the folder writer: \\IC-705\\APPS\\XARA.BIN written and read back');
  for (const [what, n, d, why] of [
    ['a damaged app', 'XARA.BIN', appBytes(20000, { damage: 19000 }), 'image CRC is wrong'],
    ['not an app', 'XARA.BIN', appBytes(20000, { block: false }), 'no app block'],
    ['an app block damaged', 'XARA.BIN', appBytes(20000, { damage: 80 }), 'app block is damaged'],
    ['a header damaged', 'XARA.BIN', appBytes(20000, { damage: 10 }), 'header is damaged'],
    ['APPS/APP.BIN', 'APP.BIN', xara, "not an app's file name"],
    ['APPS/xara.bin', 'xara.bin', xara, "not an app's file name"],
    ['APPS/README.TXT', 'README.TXT', enc('hi'), "not an app's file name"]]) {
    const wb = { ...files, ['IC-705/APPS/' + n]: d };
    await refuses(() => C.loadRelease(...site({ ...wb, 'SHA256SUMS.txt': sums(wb) })), why, 'loadRelease: ' + what);
  }
  const wc = { ...wa, 'SHA256SUMS.txt': sums(wa), 'IC-705/APPS/XARA.BIN': appBytes(20001) };
  await refuses(() => C.loadRelease(...site(wc)), 'does not match', 'loadRelease: an app changed since the sums');
}

// ------------------------------------------------------------------ the whole run

{
  const lines = [];
  const r = await build({ name: '705E140.dat', data: fake.data, release, opts, log: (l) => lines.push(l) });
  ok(r.files.length === 9 && same(r.dat, applyHook(fake, hook)) && !r.files.some(([n]) => n === 'IC-705/FPGA.BIN')
    && same(Object.fromEntries(r.files)['IC-705/FPGATEST.BIN'], releaseFiles['FPGATEST.BIN'])
    && same(Object.fromEntries(r.files)['IC-705/FPGA/VA3BPF.BIN'], releaseFiles['FPGA/VA3BPF.BIN']),
    'build: the card\'s files, FPGATEST.BIN, the spare FPGA/VA3BPF.BIN and no FPGA.BIN');
  ok(lines.some((l) => l.includes("VA3BPF's original FPGA, a spare")), 'build: the spare is said');
  ok(!lines.some((l) => l.includes('FPGA.BIN,') || l.includes('Making FPGA.BIN')) && lines.some((l) => l.includes('SHA-256 as pinned')),
    'build: no FPGA.BIN made; FPGATEST.BIN checked against its pin');
  ok(lines.some((l) => l.includes("four places"))
    && lines.some((l) => l.includes('checked again')), 'build: its lines, like shackbox-setup\'s');
  const r2 = await build({ name: '705E140.dat', data: fake.data, release, splash: ['me.bmp', enc('BMxx')], opts });
  ok(r2.files.map(([n]) => n).indexOf('IC-705/SPLASH.BMP') === 6, 'build: SPLASH.BMP after the release files, as setup\'s --splash');
  await refuses(() => build({ name: '705E140.dat', data: fake.data, release, opts: { ...opts, known: {} } }),
    'not a package version', 'build: an unknown package stops at step 1');
  const j = fakePackage({ region: 'J', seed: 3 });
  const jo = { known, untested: untestedOf(j), mainSize: MAIN, stockMd5: Buffer.from(md5(j.body.subarray(0, P.BOOT))).toString('hex'), japaneseUntested: true };
  const rj = await build({ name: '705J140.dat', data: j.data, release, opts: jo });
  ok(rj.stockName === '705J140.dat' && rj.files.some(([n]) => n === 'IC-705/705J140.dat') && !rj.info.tested,
    'build: a (made-up, with aux) J package with the tick: the user\'s own file name on the card');

  // a made-up J laid out as 705J140.dat (no aux parts): only with its SHA-256 on the no-aux list
  const jn = fakePackage({ region: 'J', seed: 4, aux: false });
  const jno = { known, untested: untestedOf(jn), mainSize: MAIN, stockMd5: Buffer.from(md5(jn.body.subarray(0, P.BOOT))).toString('hex'),
    japaneseUntested: true };
  const jlines = [];
  const rjn = await build({ name: '705J140.dat', data: jn.data, release, opts: { ...jno, auxOmitted: [sha(jn.data)] }, log: (l) => jlines.push(l) });
  ok(same(rjn.dat, applyHook(jn, hook)) && !rjn.info.tested, 'build: a no-aux J on the list, with the tick: its 705SDB40.dat');
  ok(jlines.some((l) => l.includes('NOT TESTED')) && jlines.some((l) => l.includes('SHA-256 as pinned')),
    'build: the no-aux J said to be untested, FPGATEST.BIN checked');
  await refuses(() => build({ name: '705J140.dat', data: jn.data, release, opts: jno }),
    "'auxiliary': 'omitted_zero_placeholder'", 'build: a no-aux J not on the real no-aux list: refused at make_dat');
  await refuses(() => build({ name: '705J140.dat', data: jn.data, release, opts: { ...jno, auxOmitted: [sha(jn.data)], japaneseUntested: false } }),
    'NEVER', 'build: a no-aux J on the list, without the tick: refused');

  // a made-up export 1.41: built with the tick, said to be untested; refused without
  const e41 = fakePackage({ region: 'E', seed: 8 });
  const eo = { known, untested: untested141Of(e41), mainSize: MAIN, stockMd5: Buffer.from(md5(e41.body.subarray(0, P.BOOT))).toString('hex') };
  const elines = [];
  const re = await build({ name: '705E141.dat', data: e41.data, release, opts: { ...eo, untestedOk: true }, log: (l) => elines.push(l) });
  ok(same(re.dat, applyHook(e41, hook)) && re.datName === '705SDB40.dat' && re.stockName === '705E141.dat'
    && re.files.some(([n]) => n === 'IC-705/705E141.dat') && !re.info.tested,
  'build: a made-up E 1.41 with the tick: 705SDB40.dat and 705E141.dat on the card');
  ok(elines.some((l) => l.includes('705E141.dat, version 1.41 (E): NOT TESTED')
    && l.includes('checked on a computer, not yet installed on a radio with ShackBox'))
    && elines.some((l) => l.includes('SHA-256 as pinned')), 'build: E 1.41 said to be untested, FPGATEST.BIN checked');
  await refuses(() => build({ name: '705E141.dat', data: e41.data, release, opts: eo }),
    'not yet installed on a radio', 'build: E 1.41 without the tick: refused');
}

// ------------------------------------------------------------------ shackbox_setup.py's own checks, on the page's results

const py = spawnSync('python3', ['--version']);
if (py.status === 0 && fs.existsSync(path.join(FW, 'tools', 'shackbox_setup.py'))) {
  const tmp = fs.mkdtempSync(path.join(os.tmpdir(), 'site-test-'));
  try {
    const { dat } = await P.makeDat(fake.data, hook, opts);
    const info = await P.checkPackage('705E140.dat', fake.data, opts);
    const { fpga } = await P.makeFpga(fake.data, info);
    const noAux = fakePackage({ region: 'J', seed: 5, aux: false });
    const naMd5 = Buffer.from(md5(noAux.body.subarray(0, P.BOOT))).toString('hex');
    const { dat: naDat } = await P.makeDat(noAux.data, hook, { ...opts, stockMd5: naMd5, auxOmitted: [sha(noAux.data)] });
    for (const [n, d] of [['pkg.dat', fake.data], ['new.dat', dat], ['hook.bin', hook], ['fpga.bin', fpga],
      ['na.dat', noAux.data], ['na-new.dat', naDat]]) fs.writeFileSync(path.join(tmp, n), d);
    const r = spawnSync('python3', ['-c', `
import sys, os
sys.path.insert(0, os.path.join(sys.argv[1], "tools")); sys.path.insert(0, os.path.join(sys.argv[1], "decoder"))
import shackbox_setup as S
t = dict(decoder=S.Path(sys.argv[1]) / "decoder")
rd = lambda n: open(os.path.join(sys.argv[2], n), "rb").read()
pkg, new, hook, fpga = rd("pkg.dat"), rd("new.dat"), rd("hook.bin"), rd("fpga.bin")
print("check_hook_package", S.check_hook_package(pkg, new, hook, t, stock_md5=sys.argv[3]))
f, tag = S.make_fpga(pkg, dict(fpga_sha256=None), t)
print("make_fpga", f == fpga, tag)
import extract_streams
print("parse", extract_streams.parse(new)["checks"])
import hashlib
na, nanew = rd("na.dat"), rd("na-new.dat")
print("no-aux listed", S.check_hook_package(na, nanew, hook, t, stock_md5=sys.argv[4], aux_omitted={hashlib.sha256(na).hexdigest()}))
print("no-aux unlisted", any("container checks" in w for w in S.check_hook_package(na, nanew, hook, t, stock_md5=sys.argv[4])))
print("lists", sorted(S.AUX_OMITTED_PACKAGES), sorted(S.UNTESTED_PACKAGES), sorted(S.KNOWN_PACKAGES))
import release, importlib.util
spec = importlib.util.spec_from_file_location("site_card", os.path.join(sys.argv[1], "..", "tools", "site_card.py"))
sc = importlib.util.module_from_spec(spec); spec.loader.exec_module(sc)
print("card files", list(S.CARD_FILES))
print("pins", S.FPGATEST_SHA256, release.FPGATEST_SHA256, sc.FPGATEST_SHA256, "before", sc.FPGATEST_PREV)
print("spare pins", S.VA3BPF_SHA256, release.VA3BPF_SHA256, sc.VA3BPF_SHA256, S.VA3BPF_SPARE, release.VA3BPF_SPARE)`, FW, tmp, stockMd5, naMd5], { encoding: 'utf8' });
    ok(r.status === 0, 'python: ran ' + r.stderr);
    ok(r.stdout.includes('check_hook_package []'), "python's check_hook_package passes the page's 705SDB40.dat: " + r.stdout.trim());
    ok(r.stdout.includes('make_fpga True 30001010'), "python's make_fpga makes the page's FPGA.BIN");
    ok(r.stdout.includes('no-aux listed []'), "python's check_hook_package passes the page's no-aux 705SDB40.dat when listed");
    ok(r.stdout.includes('no-aux unlisted True'), "python's check_hook_package refuses the page's no-aux 705SDB40.dat when not listed");
    const lists = `lists ${JSON.stringify(P.AUX_OMITTED_PACKAGES)} ${JSON.stringify(Object.keys(P.UNTESTED_PACKAGES).sort())} ` +
      JSON.stringify(Object.keys(P.KNOWN_PACKAGES).sort());
    ok(r.stdout.includes(lists.replace(/"/g, "'").replace(/,/g, ', ')), "the page's package lists are shackbox-setup's: " + lists);
    // the same card, the same order: shackbox-setup lays out the page's card files (FPGATEST.BIN
    // among them, no FPGA.BIN), and every tool pins the same Open705 FPGA
    const cf = `card files ${JSON.stringify(C.CARD_FILES)}`.replace(/"/g, "'").replace(/,/g, ', ');
    ok(r.stdout.includes(cf) && C.CARD_FILES.includes('FPGATEST.BIN') && !C.CARD_FILES.includes('FPGA.BIN'),
      "the page's card files are shackbox-setup's, with FPGATEST.BIN and no FPGA.BIN: " + cf);
    // the page's card is the released update's: its FPGA is the tools' pin, or, until the next update is out, the one before it
    const pins = /^pins (\w{64}) \1 \1 before (\w{64})\r?$/m.exec(r.stdout) || [];
    ok(pins.length === 3 && pins[1] !== pins[2], 'FPGATEST.BIN pinned alike in shackbox_setup.py, release.py and site_card.py');
    ok(pins.slice(1).includes(C.FPGATEST_SHA256), "card.js's FPGATEST.BIN is the tools' pin or the one before it");
    ok(r.stdout.includes(`spare pins ${C.VA3BPF_SHA256} ${C.VA3BPF_SHA256} ${C.VA3BPF_SHA256} ${C.VA3BPF_SPARE} ${C.VA3BPF_SPARE}`),
      'FPGA/VA3BPF.BIN pinned alike in card.js, shackbox_setup.py, release.py and site_card.py');
  } finally {
    fs.rmSync(tmp, { recursive: true, force: true });
  }
} else {
  console.log('(python3 or firmware/ not here: the cross-check with shackbox_setup.py skipped)');
}

// the copy of the card before anything is written (backupCard)
{
  const put = async (root, rel, data) => {
    const p = rel.split('/');
    let d = root;
    for (const x of p.slice(0, -1)) d = await d.getDirectoryHandle(x, { create: true });
    const w = await (await d.getFileHandle(p[p.length - 1], { create: true })).createWritable();
    await w.write(data); await w.close();
  };
  const card = new MemoryDir('E'), pc = new MemoryDir('Documents');
  const big = new Uint8Array((4 << 20) + 5).fill(7);
  await put(card, 'IC-705/WIFI.TXT', enc('private'));
  await put(card, 'IC-705/SETTINGS.BIN', enc('settings'));
  await put(card, 'SHACKBOX/RECORD/LONG.WAV', big);
  await put(card, 'SHACKBOX/EMPTY.TXT', enc(''));
  await put(card, 'System Volume Information/IndexerVolumeGuid', enc('pc'));
  await (await card.getDirectoryHandle('SHACKBOX')).getDirectoryHandle('MAPS', { create: true });
  const before = card.list().join();
  const one = await C.backupCard(card, pc, 'copy');
  ok(one.folder === 'copy' && one.files === 4 && one.bytes === big.length + 15, 'every file copied, the computer\'s own folder left out');
  ok(pc.list().join() === ['copy/IC-705/SETTINGS.BIN', 'copy/IC-705/WIFI.TXT', 'copy/SHACKBOX/EMPTY.TXT',
    'copy/SHACKBOX/RECORD/LONG.WAV'].join(), 'in their folders');
  ok(pc.node('copy/SHACKBOX/MAPS').kind === 'directory', 'an empty folder too');
  ok(pc.read('copy/SHACKBOX/RECORD/LONG.WAV').length === big.length, 'a long file whole');
  ok(card.list().join() === before && [...(await card.getDirectoryHandle('IC-705')).entries.values()].every((f) => f.writes === 1),
    'the card only read');
  await put(card, 'IC-705/SETTINGS.BIN', enc('newer'));
  ok((await C.backupCard(card, pc, 'copy')).folder === 'copy-2', 'a second copy in a folder of its own');
  ok(new TextDecoder().decode(pc.read('copy/IC-705/SETTINGS.BIN')) === 'settings', 'the first copy not touched');
  await refuses(() => C.backupCard(card, card, 'x'), 'on the card itself', 'a copy onto the card');
  await refuses(async () => C.backupCard(card, await card.getDirectoryHandle('SHACKBOX'), 'x'), 'on the card itself', 'a copy into the card\'s own folder');
  ok(card.list().join() === before, 'nothing written there');
  await refuses(() => C.backupCard(new MemoryDir('F'), pc, 'none'), 'nothing to copy', 'an empty drive');
  // a computer's disk that loses the end of a file: said, never called complete
  const bad = new MemoryDir('Bad');
  const mk = bad.getDirectoryHandle.bind(bad);
  bad.getDirectoryHandle = async (n, o) => {
    const d = await mk(n, o), sub = d.getDirectoryHandle.bind(d);
    d.getDirectoryHandle = async (m, q) => {
      const e = await sub(m, q), gf = e.getFileHandle.bind(e);
      e.getFileHandle = async (l, w) => { const f = await gf(l, w), g = f.getFile.bind(f); f.getFile = async () => (await g()).slice(0, 3); return f; };
      return e;
    };
    return d;
  };
  await refuses(() => C.backupCard(card, bad, 'copy'), 'NOT complete', 'a copy that differs');
}

console.log(`test_site: ${checks} checks, ${failed} failed`);
process.exit(failed ? 1 : 0);
