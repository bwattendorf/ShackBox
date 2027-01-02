// The SD card's \IC-705\ folder, as shackbox-setup lays it out
// (firmware/tools/shackbox_setup.py, MIT): which files, SHA256SUMS.txt, the
// user's private files that are never touched, a zip of the folder, and
// writing into a folder the user picks (File System Access API) with the
// same rules: new / same / replace, ask before replacing, never delete,
// read every file back.
import { SetupError, sha256hex, equal, HOOK_AT, HOOK_END } from './ic705.js';

export const CARD_FILES = ['BOOT.BIN', 'APP.BIN', 'DSPPROG.BIN', 'WORLD.MAP', 'FPGATEST.BIN'];
// The FPGA the radio loads, its default: ShackBox's "fixed5" build of VA3BPF's Open705
// FPGA design (MIT; branch fpga-fixed5). The only one this page puts on a card as
// FPGATEST.BIN; the same pin as tools/site_card.py, release.py and shackbox_setup.py.
export const FPGATEST_SHA256 = '30cca942ffe9130e79aa16b7bde6c0697637442d9c1a2e61fe381c67b72e20ec';
// A spare on the card for comparison testing, IC-705/FPGA/VA3BPF.BIN: VA3BPF's original,
// the FPGATEST.BIN of Open705 v0.3.0 (commit 5c13e93; the same file in 0.4.0 to 0.6.0).
// The radio never loads it from there: to test it, copy it over FPGATEST.BIN.
export const VA3BPF_SPARE = 'FPGA/VA3BPF.BIN';
export const VA3BPF_SHA256 = '64aeef0a5acb592c26932a5cd38c5859d08ac113ad4afdc9a50e7f5200005f65';
/** The packet BBS's adventures and their licence (MIT, Microsoft 2025), in the user's own BBS
 * folder; the same pins as firmware/tools/release.py. A release before rc.3 has none. */
export const GAMES = {
  'BBS/ZORK.LIC': '98a96c38494df4963951e32b81ec4effebe4c8a812ab8d9e7d185d59e86fe2fc',
  'BBS/ZORK1.Z3': '37084966477dff679282de42974b2077156b1bd68fad92a65d4ea94d8eb64d79',
  'BBS/ZORK2.Z3': '3ae7d5558943e9721f3e4b273c8a7faec1a03a604e1ae4ee1cde472c21cb24ac',
  'BBS/ZORK3.Z3': 'b637a242865d059890184164ce8dec28554cc80901dcbf26c740b2d1ed0d4eb8',
};
export const HOOK_FILE = 'tools/hook/hook.bin';

// the user's own files on the card (shackbox_setup.py PRIVATE_NAMES, PRIVATE_DIRS)
export const PRIVATE_NAMES = [
  /^EEPR70[56]\.BIN$/, /^EEPROM\.TXT$/, /^EECHECK\.TXT$/, /^[AB]\d{6}\.BIN$/, /^SETTINGS\.(BIN|BAK)$/, /^SETBAK\.BIN$/,
  /^WIFI\.TXT$/, /^.*\.LOG$/, /^.*\.ADIF?$/, /^CALLLOG\.BIN$/, /^(MEMORY|MPAD|DTMF|RPT|HOME)\.CSV$/,
];
export const PRIVATE_DIRS = new Set(['DMM', 'REC', 'BBS', 'SSTV', 'PICTURE', 'LOG', 'LOGS']);

/** True if @rel (a path on the card) is one of the user's private files. */
export function isPrivate(rel) {
  const parts = rel.replace(/\\/g, '/').toUpperCase().split('/');
  const last = parts[parts.length - 1];
  if (parts.join('/').replace(/^IC-705\//, '') in GAMES) return false;    // ours, in the BBS folder
  // Python's re.fullmatch: "." does not match a newline; neither does JS's
  return PRIVATE_NAMES.some((p) => p.test(last)) || parts.slice(0, -1).some((d) => PRIVATE_DIRS.has(d));
}

/** shackbox_setup.read_sums: { name: sha256 } from a SHA256SUMS.txt text. */
export function readSums(text) {
  const sums = {};
  for (const line of text.split(/\r\n|\n|\r/)) {
    const m = /^([0-9a-f]{64}) [ *](.+)$/.exec(line.trim());
    if (m) sums[m[2]] = m[1];
  }
  return sums;
}

/**
 * The release's own files, fetched from this site's card/ folder (../card/
 * from the installer at /install/; put there by tools/site_card.py) and
 * checked against its SHA256SUMS.txt, as shackbox_setup.release_files does.
 * @get(path) returns the bytes or null.
 * Returns { files: {name: bytes} in CARD_FILES order, then the spare
 * FPGA/VA3BPF.BIN (VA3BPF's original, required, by its pin), then the apps
 * (APPS/NAME.BIN, sorted, each checked as an app), splash (the release's
 * SPLASH.BMP or null: on the card only if the user asks for it, as with
 * setup's --splash), hook, version }.
 */
export async function loadRelease(get, getText) {
  const sumsText = await getText('SHA256SUMS.txt');
  if (sumsText === null) {
    throw new SetupError('this site has no ShackBox release files yet (card/SHA256SUMS.txt is missing). ' +
      'Use the release zip and shackbox-setup instead (INSTALL.md)', { noRelease: true });
  }
  const sums = readSums(sumsText);
  const version = ((await getText('VERSION.txt')) || '').trim() || 'unknown version';
  const one = async (rel, optional) => {
    if (optional && !sums[rel]) return null;
    const data = await get(rel);
    if (data === null) throw new SetupError(`${rel} is missing from this site's release files`);
    if (sums[rel] !== await sha256hex(data)) {
      throw new SetupError(`${rel} does not match the release's SHA256SUMS.txt: the download is damaged ` +
        'or the site is out of step. Reload the page; if it stays, use the release zip');
    }
    return data;
  };
  const files = {};
  const games = {};
  for (const n of CARD_FILES) files[n] = await one('IC-705/' + n);
  const fpgaSha = await sha256hex(files['FPGATEST.BIN']);
  if (fpgaSha !== FPGATEST_SHA256) {
    const orig = fpgaSha === VA3BPF_SHA256 ? ` (it is VA3BPF's original, which goes on the card only as the spare ${VA3BPF_SPARE})` : '';
    throw new SetupError("IC-705/FPGATEST.BIN in this site's release is not the Open705 FPGA this page ships " +
      `(fixed5, SHA-256 ${FPGATEST_SHA256})${orig}: refused. Reload the page; if it stays, use the release zip`);
  }
  // the spare, VA3BPF's original, as shackbox_setup.release_files adds it (after the card files)
  for (const [n, pin] of Object.entries(GAMES)) {
    const data = await one('IC-705/' + n, true);
    if (data === null) continue;
    if ((await sha256hex(data)) !== pin) throw new SetupError(`IC-705/${n} is not the file ShackBox ships: refused`);
    games[n] = data;
  }
  files[VA3BPF_SPARE] = await one('IC-705/' + VA3BPF_SPARE);
  if ((await sha256hex(files[VA3BPF_SPARE])) !== VA3BPF_SHA256) {
    throw new SetupError(`IC-705/${VA3BPF_SPARE} in this site's release is not VA3BPF's original Open705 FPGA ` +
      `(SHA-256 ${VA3BPF_SHA256}): refused. Reload the page; if it stays, use the release zip`);
  }
  Object.assign(files, games);
  // the release's apps (IC-705/APPS/NAME.BIN, each in SHA256SUMS.txt), sorted, after the
  // card files, as shackbox_setup.release_files adds them
  const apps = Object.keys(sums).filter((k) => k.startsWith('IC-705/APPS/')).map((k) => k.slice(12)).sort();
  for (const n of apps) {
    const rel = 'APPS/' + n;
    if (!APP_NAME.test(n) || n === 'APP.BIN' || n === 'BOOT.BIN') {
      throw new SetupError(`${rel} in this site's release: not an app's file name (APPS/NAME.BIN, NAME 1 to 8 of A-Z 0-9 _ -)`);
    }
    const data = await one('IC-705/' + rel);
    const why = appReasons(data);
    if (why) throw new SetupError(`${rel} in this site's release is not an app ShackBox takes: ${why}`);
    files[rel] = data;
  }
  const splash = await one('IC-705/SPLASH.BMP', true);
  const hook = await one(HOOK_FILE);
  if (HOOK_AT + hook.length > HOOK_END) throw new SetupError(`hook.bin is ${hook.length} bytes, more than the room for it`);
  return { files, splash, hook, version };
}

export const APP_NAME = /^[A-Z0-9_-]{1,8}\.BIN$/;
const APP_MIN = 0x20010200, APP_MAX = 0x20700000;   // where an app may load (firmware board.h)

/** Why @data is not an app as the radio takes one (shackbox_setup.app_reasons): '' if it is. */
export function appReasons(data) {
  if (data.length < 512 + 4) return 'too short for an app';
  const v = new DataView(data.buffer, data.byteOffset, data.byteLength);
  const u = (at) => v.getUint32(at, true);
  if (String.fromCharCode(...data.subarray(0, 8)) !== 'IC705SDB') return 'no mkboot header (IC705SDB)';
  const [version, load, size, entry, imageCrc, headerCrc] = [8, 12, 16, 20, 24, 28].map(u);
  if (version !== 1 || crc32(data.subarray(0, 28)) !== headerCrc) return 'its header is damaged';
  if (size !== data.length - 512) return "its size differs from its header's";
  if ((load & 511) || load < APP_MIN || load > APP_MAX || size > APP_MAX - load ||
      entry < load || entry >= load + size || (entry & 3)) return 'its load address is out of range for an app';
  const block = data.subarray(64, 112);
  if (String.fromCharCode(...block.subarray(0, 8)) !== 'SBXAPP1\0') return 'not a ShackBox app (no app block)';
  if (crc32(block.subarray(0, 44)) !== u(64 + 44)) return 'its app block is damaged';
  for (const [a, b] of [[8, 24], [24, 40]]) {
    let t = block.subarray(a, b);
    let end = t.length;
    while (end > 0 && t[end - 1] === 0) end--;
    t = t.subarray(0, end);
    if (!t.length || t.length > 15 || t.some((c) => c < 0x20 || c > 0x7e)) return 'its app name or version is not readable';
  }
  if (u(64 + 40) & ~1) return 'its app block has flags this ShackBox does not know';
  if (crc32(data.subarray(512)) !== imageCrc) return 'its image CRC is wrong';
  return '';
}

/** A splash picture the user picked: a BMP (480 x 272 for SPLASH.BMP). */
export function checkSplash(name, data) {
  if (!(data[0] === 0x42 && data[1] === 0x4d)) throw new SetupError(`${name} is not a BMP picture (480 x 272 BMP for SPLASH.BMP)`);
  return data;
}

/**
 * [[path on the card, bytes]] as shackbox_setup.run lays them out:
 * the release files (FPGATEST.BIN and the spare FPGA/VA3BPF.BIN among them), <hook package>
 * and <stock package> (unless noStockCopy) right in IC-705/ (stock's
 * Firmware Update lists only IC-705/*.dat, never a folder below), then
 * SHA256SUMS.txt listing them all. No FPGA.BIN: stock's FPGA is in the
 * radio's own flash, and the radio loads it from there when it needs it.
 */
export async function cardLayout({ release, datName, dat, stockName, stock, noStockCopy = false }) {
  if ('FPGA.BIN' in release) {
    throw new SetupError("refusing to write IC-705/FPGA.BIN: Icom's bitstream is never put on a card by this page");
  }
  const files = Object.entries(release).map(([n, d]) => ['IC-705/' + n, d]);
  files.push(['IC-705/' + datName, dat]);
  if (!noStockCopy) files.push(['IC-705/' + stockName, stock]);
  let sums = '';
  for (const [rel, d] of files) sums += `${await sha256hex(d)}  ${rel.slice('IC-705/'.length)}\n`;
  files.push(['IC-705/SHA256SUMS.txt', new TextEncoder().encode(sums)]);
  for (const [rel] of files) {
    if (isPrivate(rel)) throw new SetupError(`refusing to write ${rel}: it is the user's private file`);
  }
  return files;
}

// ------------------------------------------------------------------ zip

const CRC_TABLE = (() => {
  const t = new Uint32Array(256);
  for (let n = 0; n < 256; n++) {
    let c = n;
    for (let k = 0; k < 8; k++) c = c & 1 ? 0xedb88320 ^ (c >>> 1) : c >>> 1;
    t[n] = c >>> 0;
  }
  return t;
})();

export function crc32(data) {
  let c = 0xffffffff;
  for (let i = 0; i < data.length; i++) c = CRC_TABLE[(c ^ data[i]) & 255] ^ (c >>> 8);
  return (c ^ 0xffffffff) >>> 0;
}

/**
 * A zip (stored, no compression: the big files do not compress) of
 * [[name, bytes]], with a fixed date (2026-01-01) so the same files make the
 * same zip. Returns the parts, to join into a Blob or a Uint8Array.
 */
export function zipParts(files) {
  const date = ((2026 - 1980) << 9) | (1 << 5) | 1, time = 0;
  const parts = [], central = [];
  let offset = 0;
  for (const [name, data] of files) {
    const nm = new TextEncoder().encode(name);
    const crc = crc32(data);
    const h = new DataView(new ArrayBuffer(30));
    h.setUint32(0, 0x04034b50, true); h.setUint16(4, 20, true); h.setUint16(6, 0, true); h.setUint16(8, 0, true);
    h.setUint16(10, time, true); h.setUint16(12, date, true); h.setUint32(14, crc, true);
    h.setUint32(18, data.length, true); h.setUint32(22, data.length, true);
    h.setUint16(26, nm.length, true); h.setUint16(28, 0, true);
    const c = new DataView(new ArrayBuffer(46));
    c.setUint32(0, 0x02014b50, true); c.setUint16(4, 20, true); c.setUint16(6, 20, true); c.setUint16(8, 0, true);
    c.setUint16(10, 0, true); c.setUint16(12, time, true); c.setUint16(14, date, true); c.setUint32(16, crc, true);
    c.setUint32(20, data.length, true); c.setUint32(24, data.length, true); c.setUint16(28, nm.length, true);
    c.setUint32(42, offset, true);
    parts.push(new Uint8Array(h.buffer), nm, data);
    central.push(new Uint8Array(c.buffer), nm);
    offset += 30 + nm.length + data.length;
  }
  const cdSize = central.reduce((s, p) => s + p.length, 0);
  const e = new DataView(new ArrayBuffer(22));
  e.setUint32(0, 0x06054b50, true); e.setUint16(8, files.length, true); e.setUint16(10, files.length, true);
  e.setUint32(12, cdSize, true); e.setUint32(16, offset, true);
  return [...parts, ...central, new Uint8Array(e.buffer)];
}

export function concat(parts) {
  const out = new Uint8Array(parts.reduce((s, p) => s + p.length, 0));
  let at = 0;
  for (const p of parts) { out.set(p, at); at += p.length; }
  return out;
}

// ------------------------------------------------------------------ writing into a folder

/** The folder the user picked is the card's top, or its IC-705 folder (as setup takes either). */
function relIn(root, rel) {
  return root.name && root.name.toUpperCase() === 'IC-705' ? rel.slice('IC-705/'.length) : rel;
}

function names(rel) {
  const p = rel.split('/');
  if (p.some((x) => !x || x === '.' || x === '..' || /[\\:]/.test(x))) throw new SetupError(`refusing to write ${rel}: not a plain path`);
  return p;
}

async function lookup(root, rel, create) {
  const p = names(rel);
  let dir = root;
  for (const d of p.slice(0, -1)) dir = await dir.getDirectoryHandle(d, { create });
  return [dir, p[p.length - 1]];
}

const notFound = (e) => e && (e.name === 'NotFoundError' || e.name === 'TypeMismatchError');

async function readFile(root, rel) {
  try {
    const [dir, leaf] = await lookup(root, rel, false);
    const f = await (await dir.getFileHandle(leaf)).getFile();
    return new Uint8Array(await f.arrayBuffer());
  } catch (e) {
    if (notFound(e)) return null;
    throw e;
  }
}

/** shackbox_setup.plan: [{ rel, data, state }] with state new / same / replace. */
export async function planCard(root, files) {
  const out = [];
  for (const [rel, data] of files) {
    if (isPrivate(rel)) {
      throw new SetupError(`refusing to write ${rel}: it is the user's private file (EEPROM backup, settings, ` +
        'Wi-Fi, logs, recordings), never touched');
    }
    const there = await readFile(root, relIn(root, rel));
    out.push({ rel, data, state: there === null ? 'new' : equal(there, data) ? 'same' : 'replace' });
  }
  return out;
}

/**
 * shackbox_setup.write_card: write the planned files, then read every one
 * back. createWritable() writes to a temporary file and swaps it in on
 * close(), like setup's .part file and os.replace. Never deletes anything.
 */
export async function writeCard(root, steps, log = () => {}) {
  for (const { rel, data, state } of steps) {
    if (state === 'same') continue;
    if (isPrivate(rel)) throw new SetupError(`refusing to write ${rel}: the user's private file`);
    const [dir, leaf] = await lookup(root, relIn(root, rel), true);
    const w = await (await dir.getFileHandle(leaf, { create: true })).createWritable();
    try {
      await w.write(data);
      await w.close();
    } catch (e) {
      if (w.abort) await w.abort().catch(() => {});
      throw new SetupError(`writing ${rel} failed (${e.message}): is the card full, locked or removed?`);
    }
    log(`wrote ${rel} (${data.length} bytes)`);
  }
  // every file read back and checked against what was meant and against the card's own
  // SHA256SUMS.txt (each file must be listed there); one that does not match is deleted,
  // so the radio never starts a damaged program
  const sumsStep = steps.find((s) => s.rel === 'IC-705/SHA256SUMS.txt');
  const sums = sumsStep ? readSums(new TextDecoder().decode(sumsStep.data)) : null;
  const bad = [];
  for (const { rel, data } of steps) {
    const got = await readFile(root, relIn(root, rel));
    const h = got === null ? null : await sha256hex(got);
    const listed = !sums || rel === 'IC-705/SHA256SUMS.txt' || sums[rel.slice('IC-705/'.length)] === h;
    if (h === null || h !== (await sha256hex(data)) || !listed) bad.push(rel);
  }
  if (bad.length) {
    const kept = [];
    for (const rel of bad) {
      if (isPrivate(rel)) continue;                       // never, but never delete one
      try {
        const [dir, leaf] = await lookup(root, relIn(root, rel), false);
        await dir.removeEntry(leaf);
      } catch (e) {
        if (!notFound(e)) kept.push(rel);
      }
    }
    throw new SetupError(`read back differs for ${bad.join(', ')} (or does not match SHA256SUMS.txt): ` +
      (kept.length ? `could not delete ${kept.join(', ')}: delete it by hand. ` : 'deleted from the card. ') +
      'The card may be failing or was removed. Format it, or try another card');
  }
}

// ------------------------------------------------------------------ a copy of the card first

const SKIP_DIRS = new Set(['SYSTEM VOLUME INFORMATION', '$RECYCLE.BIN', '.TRASHES', '.SPOTLIGHT-V100', '.FSEVENTSD']);
const PIECE = 4 << 20;                  // compared 4 MB at a time: a long recording does not fit in memory

async function* walk(dir, at) {
  for await (const h of dir.values()) {
    const name = h.name;
    if (h.kind === 'directory') {
      if (SKIP_DIRS.has(name.toUpperCase())) continue;     // the computer's own, not the radio's
      yield { path: [...at, name], dir: true };
      yield* walk(h, [...at, name]);
    } else {
      yield { path: [...at, name], file: h };
    }
  }
}

async function sameBytes(a, b) {
  if (a.size !== b.size) return false;
  for (let i = 0; i < a.size; i += PIECE) {
    const [x, y] = await Promise.all([a, b].map(async (f) => new Uint8Array(await f.slice(i, i + PIECE).arrayBuffer())));
    if (!equal(x, y)) return false;
  }
  return true;
}

/**
 * Everything in @card (the folder the user picked) copied into a new folder
 * @name in @dest, or @name-2 .. -99 where that is taken: nothing there is
 * ever replaced, and @card is only read. Each copy is read back and compared.
 * Refused when @dest is on the card itself. Returns { folder, files, bytes }.
 */
export async function backupCard(card, dest, name, log = () => {}) {
  if ((await card.isSameEntry(dest)) || (await card.resolve(dest)) !== null) {
    throw new SetupError('that folder is on the card itself: pick one on your computer. Nothing copied');
  }
  let folder = null, out = null;
  for (let n = 1; n < 100 && !out; n++) {
    folder = n === 1 ? name : `${name}-${n}`;
    try {
      await dest.getDirectoryHandle(folder);
    } catch (e) {
      if (e && e.name === 'TypeMismatchError') continue;
      if (!notFound(e)) throw e;
      out = await dest.getDirectoryHandle(folder, { create: true });
    }
  }
  if (!out) throw new SetupError(`${name} is there 99 times already: pick another folder. Nothing copied`);
  let files = 0, bytes = 0;
  for await (const it of walk(card, [])) {
    const rel = it.path.join('/');
    let dir = out;
    for (const d of it.path.slice(0, it.dir ? undefined : -1)) dir = await dir.getDirectoryHandle(d, { create: true });
    if (it.dir) continue;
    let ok = false, why = 'the copy differs';
    try {
      const from = await it.file.getFile();
      const h = await dir.getFileHandle(it.path[it.path.length - 1], { create: true });
      const w = await h.createWritable();
      try {
        await w.write(from);
        await w.close();
      } catch (e) {
        if (w.abort) await w.abort().catch(() => {});
        throw e;
      }
      ok = await sameBytes(from, await h.getFile());
      bytes += from.size;
    } catch (e) {
      why = e.message;
    }
    if (!ok) {
      throw new SetupError(`the copy stopped at ${rel} (${why}): it is NOT complete. Is the computer's disk full, ` +
        'or the card failing or removed? Nothing on the card was changed');
    }
    if (++files % 50 === 0) log(`${files} files copied...`);
  }
  if (!files) throw new SetupError('no files there: nothing to copy. Did you pick the card?');
  return { folder, files, bytes };
}
