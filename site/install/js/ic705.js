// The IC-705 update package, in the browser: checks the user's own Icom
// package and makes FPGA.BIN and the hook package 705SDB40.dat from it,
// byte for byte as ShackBox's shackbox-setup does.
//
// A JavaScript port of, all MIT:
//   firmware/decoder/extract_streams.py, ic705_decode.py (sq6emm's IC-705 .dat decoder)
//   firmware/tools/dsp_split.py, firmware/hook/make_dat.py (Open705)
//   firmware/tools/shackbox_setup.py (ShackBox): the checks and the messages
// No Icom code or data: only facts about Icom's files (sizes, SHA-256 values).
import { md5 } from './md5.js';

// Icom packages ShackBox setup has been checked with (shackbox_setup.py KNOWN_PACKAGES)
export const KNOWN_PACKAGES = {
  '132383f8388641d02d0fadaccf9878d01a1960fa77a028328f0eb33dcfbc147b': {
    name: '705E140.dat', region: 'E', version: '1.40', size: 12279020,
    fpga_sha256: '723e9067ac935e7d73299377912a5f04b4f18525837e3b3cabea482c96cda240',
    fpga_size: 348812,
  },
};
// Icom packages setup can use but that have never been installed on a radio
// with ShackBox (shackbox_setup.py UNTESTED_PACKAGES): only with the tick box
// (setup's --untested).
export const UNTESTED_PACKAGES = {
  '2522f62211ad5fdb313e793f94bb0574a22327660bdbde47ba9124f424114e45': {
    name: '705J140.dat', region: 'J', version: '1.40', size: 12259086,
    fpga_sha256: '723e9067ac935e7d73299377912a5f04b4f18525837e3b3cabea482c96cda240',
    fpga_size: 348812,
  },
  // 705E141.dat: bootstrap, FPGA.BIN, aux, DSP and WLAN parts as 1.40's; only
  // Icom's main program differs. Checked on a computer, not on a radio.
  '707d40103806f15d757767c0859315200a58322b6f0e32a3e7c87d8467db74c6': {
    name: '705E141.dat', region: 'E', version: '1.41', size: 12279020,
    fpga_sha256: '723e9067ac935e7d73299377912a5f04b4f18525837e3b3cabea482c96cda240',
    fpga_size: 348812,
  },
};
// Packages without the aux1+aux2 group, a zeroed MD5 placeholder in its place:
// only a hook package made from one of these may read 'omitted_zero_placeholder'
// for the auxiliary check (make_dat.py and shackbox_setup.py AUX_OMITTED_PACKAGES).
export const AUX_OMITTED_PACKAGES = ['2522f62211ad5fdb313e793f94bb0574a22327660bdbde47ba9124f424114e45']; // 705J140.dat
export const STOCK_BOOTSTRAP_MD5 = '9f97d0004c205a5d5bb247578098e153'; // E/J 1.40 and 1.41
export const PACKAGE_MAGIC = [0x44, 0x00, 0x77, 0x55];                 // "D\0wU"
export const MAIN_SIZE = 0x9C0000;
export const BOOT = 0x10000;
export const HOOK_AT = 0x5000, HOOK_END = 0xFF00;
export const HOOK_PATCHES = [[0x0088, 4], [0x4944, 4], [0x49BC, 8]];
export const FLASH_IMAGE = 2 * 1024 * 1024;
export const FPGA_PART = ['FPGA.BIN', 0x180000, 0x200000];
export const HOOK_DAT = '705SDB40.dat';

/** A reason to stop: the message says what is wrong and what to do. */
export class SetupError extends Error {
  constructor(message, extra) { super(message); this.name = 'SetupError'; Object.assign(this, extra || {}); }
}

// ------------------------------------------------------------------ bytes

export const hex = (b) => Array.from(b, (v) => v.toString(16).padStart(2, '0')).join('');
export const md5hex = (b) => hex(md5(b));
export async function sha256hex(b) {
  const c = globalThis.crypto && globalThis.crypto.subtle;
  if (!c) throw new SetupError('this browser has no Web Crypto (SHA-256). Open the page over https or from localhost, in a current browser');
  return hex(new Uint8Array(await c.digest('SHA-256', b)));
}
export function equal(a, b) {
  if (a.length !== b.length) return false;
  for (let i = 0; i < a.length; i++) if (a[i] !== b[i]) return false;
  return true;
}
export const u32 = (d, at) => (d[at] | (d[at + 1] << 8) | (d[at + 2] << 16) | (d[at + 3] << 24)) >>> 0;
function putU32(d, at, v) { for (let i = 0; i < 4; i++) d[at + i] = (v >>> (8 * i)) & 255; }
const ascii = (b) => String.fromCharCode(...b);

// ------------------------------------------------------------------ decoder/ (sq6emm)

/** The autokey byte transform: clear = stored ^ ((previous_clear + position - key) & 255). */
export function feedbackDecode(data, base, previous, key = 0x19) {
  const out = new Uint8Array(data.length);
  for (let i = 0; i < data.length; i++) {
    previous = data[i] ^ ((previous + base + i - key) & 255);
    out[i] = previous;
  }
  return [out, previous];
}

export function feedbackEncode(data, base, previous, key = 0x19) {
  const out = new Uint8Array(data.length);
  for (let i = 0; i < data.length; i++) {
    const p = data[i];
    out[i] = p ^ ((previous + base + i - key) & 255);
    previous = p;
  }
  return [out, previous];
}

/** Decode backwards from the bootstrap's erased (FF) end; returns [clear, initial feedback byte]. */
export function feedbackReverse(data, base, lastClear = 255, key = 0x19) {
  const out = new Uint8Array(data.length);
  let p = lastClear;
  for (let i = data.length - 1; i >= 0; i--) {
    out[i] = p;
    p = ((data[i] ^ p) - base - i + key) & 255;
  }
  return [out, p];
}

export function lzssDecode(data, expectedSize) {
  if (!(expectedSize > 0 && expectedSize <= 64 * 1024 * 1024)) throw new Error('Unreasonable output length');
  const ring = new Uint8Array(4096);
  const out = new Uint8Array(expectedSize);
  let cursor = 0xfee, pos = 0, flags = 0, n = 0;
  const get = () => {
    if (pos >= data.length) throw new Error('Truncated LZSS input');
    return data[pos++];
  };
  while (n < expectedSize) {
    flags >>>= 1;
    if (!(flags & 256)) flags = get() | 0xff00;
    if (flags & 1) {
      const v = get();
      out[n++] = v; ring[cursor] = v; cursor = (cursor + 1) & 4095;
    } else {
      const lo = get(), hi = get();
      const index = lo | ((hi & 240) << 4), length = (hi & 15) + 3;
      const m = Math.min(length, expectedSize - n);
      for (let j = 0; j < m; j++) {
        const v = ring[(index + j) & 4095];
        out[n++] = v; ring[cursor] = v; cursor = (cursor + 1) & 4095;
      }
    }
  }
  return [out, pos];
}

/** extract_streams.parse: the container's layout and its own MD5 checksums. Throws Error. */
export function parse(data) {
  if (data.length < 100 || !PACKAGE_MAGIC.every((v, i) => data[i] === v)) throw new Error('Not an IC705 container');
  const f = (o) => u32(data, o);
  const expected = 100 + f(0x38) + f(0x44) + f(0x4c) + f(0x54) + f(0x5c) + 66;
  if (data.length !== expected) throw new Error('Generalized size equation failed');
  let p = 100 + f(0x38);
  if (!equal(md5(data.subarray(100, p)), data.subarray(p, p + 16))) throw new Error('Main MD5 failed');
  const checks = { main: true };
  p += 16;
  const bundleStart = p, parts = [];
  for (const [name, n, target] of [['aux1', f(0x44), f(0x48)], ['aux2', f(0x4c), f(0x50)]]) {
    parts.push({ name, offset: p, size: n, target_size_field: target });
    p += n;
  }
  const expectedDigest = data.subarray(p, p + 16);
  if (p === bundleStart) {
    if (expectedDigest.some((v) => v !== 0)) throw new Error('Missing-aux placeholder is not zero');
    checks.auxiliary = 'omitted_zero_placeholder';
  } else {
    if (!equal(md5(data.subarray(bundleStart, p)), expectedDigest)) throw new Error('Auxiliary MD5 failed');
    checks.auxiliary = true;
  }
  p += 16;
  for (const [name, n, target] of [['dsp', f(0x54), f(0x58)], ['wlan', f(0x5c), f(0x60)]]) {
    if (!equal(md5(data.subarray(p, p + n)), data.subarray(p + n, p + n + 16))) throw new Error(name + ' MD5 failed');
    parts.push({ name, offset: p, size: n, target_size_field: target });
    checks[name] = true;
    p += n + 16;
  }
  if (data.length - p !== 2) throw new Error('Unexpected footer length');
  return { size: data.length, checks, parts };
}

// ------------------------------------------------------------------ 1. the package

/** 'E', 'J' or null, from the header's version text, else from the file name. */
export function packageRegion(name, data) {
  const m = /^\d\.\d\d-([EJ])\d{3}\.\d\d/.exec(ascii(data.subarray(4, 16)));
  if (m) return m[1];
  const base = String(name).split(/[\\/]/).pop();
  const n = /^705([EJ])\d{3}\.dat$/i.exec(base);
  return n ? n[1].toUpperCase() : null;
}

/** MD5 of the decoded 64 KiB bootstrap of package @data (the check make_dat.py makes). */
export function bootstrapMd5(data) {
  return md5hex(feedbackReverse(data.subarray(0x64, 0x64 + BOOT), 0x64)[0]);
}

/**
 * Check @data (the file the user picked, called @name) is an official IC-705
 * package ShackBox can use. Returns info; throws SetupError otherwise. An
 * untested package (UNTESTED_PACKAGES) is refused with err.untested = its
 * { name, version, region } (and err.japanese for J) unless opts.untestedOk
 * (the page's tick box, setup's --untested; opts.japaneseUntested is its old name).
 */
export async function checkPackage(name, data, opts = {}) {
  const known = opts.known || KNOWN_PACKAGES;
  const untested = opts.untested || UNTESTED_PACKAGES;
  const stockMd5 = opts.stockMd5 || STOCK_BOOTSTRAP_MD5;
  const mainSize = opts.mainSize || MAIN_SIZE;
  const size = data.length;
  if (!(size >= 1024 * 1024 && size <= 64 * 1024 * 1024)) {
    throw new SetupError(`${name}: ${size} bytes; Icom's IC-705 package is about 12 MB (705E140.dat: 12,279,020 ` +
      `bytes). Pick the .dat file from Icom's download, not the zip or the folder`);
  }
  if (!PACKAGE_MAGIC.every((v, i) => data[i] === v)) {
    throw new SetupError(`${name}: not an Icom IC-705 update package (no package header). Use the .dat file ` +
      `from Icom's official IC-705 firmware download`);
  }
  try {
    parse(data);
  } catch (e) {
    throw new SetupError(`${name}: the package's own checksums do not match (${e.message}): the download is damaged ` +
      `or the file was changed. Download it again from Icom`);
  }
  const digest = await sha256hex(data);
  const region = packageRegion(name, data);
  const info = known[digest];
  if (info) return { ...info, sha256: digest, tested: true };
  const u = untested[digest];
  if (u && u.region === region && u32(data, 0x38) === mainSize && bootstrapMd5(data) === stockMd5) {
    if (!(opts.untestedOk || opts.japaneseUntested)) {
      throw new SetupError(`${name} ${untestedWhy(u)} Only if you accept that, and have a full backup, tick the box ` +
        'to go on', { untested: { name: u.name, version: u.version, region: u.region }, japanese: u.region === 'J',
        sha256: digest });
    }
    return { ...u, sha256: digest, tested: false };
  }
  const names = [...Object.entries(known).map(([k, v]) => `${v.name} (SHA-256 ${k.slice(0, 16)}...)`),
    ...Object.entries(untested).map(([k, v]) => `${v.name} (SHA-256 ${k.slice(0, 16)}..., untested)`)].join(', ');
  throw new SetupError(`${name}: not a package version ShackBox setup knows (SHA-256 ${digest}). It knows only: ` +
    `${names}. A newer or older Icom version has not been checked with ShackBox's boot hook, and a wrong hook ` +
    `can leave a radio that does not start. Use 705E140.dat (1.40, export radios) if you have it. 705E141.dat (1.41, ` +
    'export radios) and 705J140.dat (1.40, Japanese radios) are accepted as UNTESTED packages with the box ticked: ' +
    'checked on a computer, not yet installed on a radio with ShackBox. Or wait for a ShackBox release that lists ' +
    'your version');
}

/** Why the untested package @u (from UNTESTED_PACKAGES) needs the tick box (shackbox_setup.py untested_why). */
export function untestedWhy(u) {
  if (u.region === 'J') {
    return 'looks like the Japanese package (705J...). ShackBox has NEVER been tried on a Japanese radio or with ' +
      'this package: band limits, menus and the boot hook are unchecked.';
  }
  return `is Icom's version ${u.version}, UNTESTED: checked on a computer, not yet installed on a radio with ShackBox.`;
}

// ------------------------------------------------------------------ 2. FPGA.BIN

/** FPGA.BIN from package @data: decode the DSP part to the 2 MiB flash image and cut out the bitstream. */
export async function makeFpga(data, info) {
  const dsp = parse(data).parts.find((p) => p.name === 'dsp');
  const cipher = data.subarray(dsp.offset, dsp.offset + dsp.size);
  const iv = ((cipher[0] ^ 255) - 0x4B) & 255;
  const [stream] = feedbackDecode(cipher, 0x64, iv);
  let image;
  try {
    [image] = lzssDecode(stream, dsp.target_size_field);
  } catch (e) {
    throw new SetupError(`the package's DSP/FPGA image does not decode (${e.message})`);
  }
  if (image.length !== FLASH_IMAGE) throw new SetupError(`the package's DSP/FPGA image is ${image.length} bytes, not 2 MiB`);
  const [, start, end] = FPGA_PART;
  const tag = ascii(image.subarray(start, start + 8));
  if (!/^\d{8}$/.test(tag)) throw new SetupError(`no FPGA bitstream tag at 0x${start.toString(16)} in the package's DSP/FPGA image`);
  let stop = end;
  while (stop > start + 8 && image[stop - 1] === 0xff) stop--;
  const fpga = image.slice(start + 8, stop);
  if (!fpga.length) throw new SetupError('the FPGA bitstream in the package is empty');
  if (info.fpga_sha256) {
    const got = await sha256hex(fpga);
    if (got !== info.fpga_sha256) {
      throw new SetupError(`FPGA.BIN made from ${info.name} is not the expected one (SHA-256 ${got}); nothing written`);
    }
  }
  return { fpga, tag };
}

// ------------------------------------------------------------------ 3. the hook package

function patch(boot, at, old, neu) {
  if (!equal(boot.subarray(at, at + old.length), old)) {
    throw new SetupError(`make_dat: bootstrap 0x${at.toString(16)}: expected ${hex(old)}, found ${hex(boot.subarray(at, at + old.length))}`);
  }
  boot.set(neu, at);
}
const le = (...words) => { const b = new Uint8Array(words.length * 4); words.forEach((w, i) => putU32(b, i * 4, w)); return b; };
const ff = (n) => new Uint8Array(n).fill(0xff);

/**
 * hook/make_dat.py: @raw (the stock package) with @hook put into its
 * bootstrap. Returns { dat, line }; throws SetupError where make_dat.py exits.
 * opts.stockMd5, opts.mainSize and opts.auxOmitted exist for tests on made-up packages.
 */
export async function makeDat(raw, hook, opts = {}) {
  const stockMd5 = opts.stockMd5 || STOCK_BOOTSTRAP_MD5;
  const packageSha256 = await sha256hex(raw);
  const mainEnd = 0x64 + (opts.mainSize || MAIN_SIZE);
  const out = raw.slice();
  if (!equal(md5(out.subarray(0x64, mainEnd)), out.subarray(mainEnd, mainEnd + 16))) {
    throw new SetupError("make_dat: the package's main MD5 does not check");
  }
  const [, iv] = feedbackReverse(out.subarray(0x64, 0x64 + BOOT), 0x64);
  const [body] = feedbackDecode(out.subarray(0x64, mainEnd), 0x64, iv);
  if (md5hex(body.subarray(0, BOOT)) !== stockMd5) throw new SetupError('make_dat: not the known stock bootstrap; refusing');
  if (HOOK_AT + hook.length > HOOK_END) {
    throw new SetupError(`make_dat: hook.bin is ${hook.length} bytes, more than ${HOOK_END - HOOK_AT}`);
  }
  const boot = body.subarray(0, BOOT);      // patched in place, inside body
  patch(boot, 0x0088, le(0x9BC), le(0x9C4));
  patch(boot, 0x49BC, ff(8), le(0xE51FF004, 0x18005000));
  patch(boot, 0x4944, le(0xEBFFFF2A), le(0xEB00001C));
  patch(boot, HOOK_AT, ff(hook.length), hook);
  if (ascii(boot.subarray(0x4F00, 0x4F10)) !== 'SX4075 V0.10-000' || boot.subarray(HOOK_END).some((v) => v !== 0xff)) {
    throw new SetupError('make_dat: marker tag or trailing FF disturbed');
  }
  const [stored] = feedbackEncode(body, 0x64, iv);
  out.set(stored, 0x64);
  out.set(md5(stored), mainEnd);
  // decode it back, as make_dat.py does: container checks, IV, bootstrap.
  // Every container check must be True; only a package on AUX_OMITTED_PACKAGES
  // (705J140.dat 1.40, by SHA-256) may read 'omitted_zero_placeholder' for aux.
  let checks;
  try {
    checks = parse(out).checks;
  } catch (e) {
    throw new SetupError(`make_dat: container checks failed (${e.message})`);
  }
  if (!containerChecksOk(checks, packageSha256, opts.auxOmitted)) {
    const text = Object.entries(checks).map(([k, v]) => `'${k}': ${v === true ? 'True' : `'${v}'`}`).join(', ');
    throw new SetupError(`make_dat: container checks failed {${text}}`, { containerChecks: checks });
  }
  const [rboot, riv] = feedbackReverse(out.subarray(0x64, 0x64 + BOOT), 0x64);
  if (hex(rboot.subarray(0, 8)) !== '18f09fe518f09fe5') throw new SetupError('make_dat: bootstrap vectors not recovered');
  const [rbody] = feedbackDecode(out.subarray(0x64, mainEnd), 0x64, riv);
  if (!equal(rbody.subarray(0, BOOT), rboot)) throw new SetupError('make_dat: forward/reverse bootstrap mismatch');
  if (!equal(feedbackEncode(rbody, 0x64, riv)[0], out.subarray(0x64, mainEnd))) throw new SetupError('make_dat: autokey round-trip failed');
  if (!equal(rboot, boot)) throw new SetupError('make_dat: decoded bootstrap differs');
  const line = `${HOOK_DAT}: hook ${hook.length} bytes, md5 ${md5hex(out)}, sha256 ${await sha256hex(out)}`;
  return { dat: out, line };
}

/**
 * make_dat.py container_refusal: every check True; only the auxiliary check of
 * a package whose SHA-256 is in @auxOmitted (AUX_OMITTED_PACKAGES by default)
 * may instead be exactly 'omitted_zero_placeholder'.
 */
export function containerChecksOk(checks, packageSha256, auxOmitted = AUX_OMITTED_PACKAGES) {
  const list = auxOmitted || AUX_OMITTED_PACKAGES;
  return Object.entries(checks).every(([k, v]) => v === true
    || (k === 'auxiliary' && v === 'omitted_zero_placeholder' && list.includes(packageSha256)));
}

/**
 * shackbox_setup.check_hook_package: an independent check of hook package
 * @neu made from @orig with @hook. Returns [] if good, else the reasons.
 * opts.origSha256 is @orig's SHA-256: without it a package without aux parts
 * is refused (opts.auxOmitted, AUX_OMITTED_PACKAGES by default, lists those allowed).
 */
export function checkHookPackage(orig, neu, hook, opts = {}) {
  const stockMd5 = opts.stockMd5 || STOCK_BOOTSTRAP_MD5;
  const why = [];
  if (neu.length !== orig.length) return [`its size differs from the package's (${neu.length}, ${orig.length})`];
  let container = null;
  try {
    container = parse(neu).checks;
  } catch (e) {
    why.push(`its checksums do not hold (${e.message})`);
  }
  if (container && !containerChecksOk(container, opts.origSha256, opts.auxOmitted)) {
    const text = Object.entries(container).map(([k, v]) => `'${k}': ${v === true ? 'True' : `'${v}'`}`).join(', ');
    why.push(`its container checks do not all hold ({${text}}); only a package known to have no aux ` +
      'parts (705J140.dat 1.40) may read omitted_zero_placeholder');
  }
  const main = u32(orig, 0x38);
  const lo = 0x64, hi = 0x64 + main + 16;
  if (!equal(neu.subarray(0, lo), orig.subarray(0, lo)) || !equal(neu.subarray(hi), orig.subarray(hi))) {
    why.push("bytes outside the bootstrap's domain changed (header, aux, DSP or WLAN)");
  }
  if (HOOK_AT + hook.length > HOOK_END) why.push(`the hook is ${hook.length} bytes, more than the room for it`);
  const [ob, oiv] = feedbackReverse(orig.subarray(lo, lo + BOOT), 0x64);
  const [nb, niv] = feedbackReverse(neu.subarray(lo, lo + BOOT), 0x64);
  if (md5hex(ob) !== stockMd5) why.push("the package's own bootstrap is not the stock one");
  const [obody] = feedbackDecode(orig.subarray(lo, lo + main), 0x64, oiv);
  const [nbody] = feedbackDecode(neu.subarray(lo, lo + main), 0x64, niv);
  if (!equal(nbody.subarray(0, BOOT), nb)) why.push('the new bootstrap does not decode the same both ways');
  if (!equal(obody.subarray(BOOT), nbody.subarray(BOOT))) why.push('the firmware after the bootstrap changed');
  const allowed = new Uint8Array(BOOT);
  for (const [at, n] of [...HOOK_PATCHES, [HOOK_AT, hook.length]]) allowed.fill(1, at, Math.min(at + n, BOOT));
  let stray = 0, first = -1;
  for (let i = 0; i < BOOT; i++) {
    if (ob[i] !== nb[i] && !allowed[i]) { stray++; if (first < 0) first = i; }
  }
  if (stray) why.push(`${stray} bootstrap bytes changed outside the hook's places (first at 0x${first.toString(16)})`);
  if (!equal(nb.subarray(HOOK_AT, HOOK_AT + hook.length), hook)) why.push("the hook in the package is not this release's hook.bin");
  return why;
}

/** make_dat, then the independent check: { name, dat, line }. */
export async function makeHookPackage(data, hook, opts = {}) {
  const { dat, line } = await makeDat(data, hook, opts);
  const why = checkHookPackage(data, dat, hook, { ...opts, origSha256: await sha256hex(data) });
  if (why.length) throw new SetupError('the hook package failed its check, nothing written:\n  ' + why.join('\n  '));
  return { name: HOOK_DAT, dat, line };
}
