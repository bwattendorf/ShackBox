// The web installer's card (site/card/) against the released online update
// (site/update/, issue #245: the installer went on installing an old version):
//
//   node tools/site_test/test_card_update.mjs [site folder]
//
// - the installer's own loader (site/install/js/card.js loadRelease) takes
//   every file of the card as it is in the repository, with its real checks;
// - the card's version is not older than the newest released update's
//   (site/update/beta/ and release/; test/ holds beta builds, not for new users);
// - at the same version, every file of the update is the same file on the card.
// If it fails after a new update: python3 tools/site_card_update.py
// (docs/RELEASE_CHECKLIST.md "Online update"). Prints
// "test_card_update: N checks, M failed".
import crypto from 'node:crypto';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { loadRelease, readSums } from '../../site/install/js/card.js';

const SITE = path.resolve(process.argv[2] || path.join(path.dirname(fileURLToPath(import.meta.url)), '..', '..', 'site'));
let checks = 0, failed = 0;
const ok = (c, what) => { checks++; if (!c) { failed++; console.log('FAIL: ' + what); } };
const bytes = (p) => (fs.existsSync(p) ? new Uint8Array(fs.readFileSync(p)) : null);
const text = (p) => (fs.existsSync(p) ? fs.readFileSync(p, 'utf8') : null);
const sha = (b) => crypto.createHash('sha256').update(b).digest('hex');

/** SemVer's order (as site_card_update.py version_key): below 0 if @a is older than @b. */
function compare(a, b) {
  const split = (v) => { const [core, ...pre] = v.split('+')[0].split('-'); return [core.split('.'), pre.length ? pre.join('-').split('.') : null]; };
  const one = (x, y) => {
    if (x === undefined || y === undefined) return (x !== undefined) - (y !== undefined);
    const nx = /^\d+$/.test(x), ny = /^\d+$/.test(y);
    if (nx && ny) return x - y;
    return nx !== ny ? ny - nx : (x > y) - (x < y);
  };
  const [ca, pa] = split(a), [cb, pb] = split(b);
  for (let i = 0; i < 3; i++) if (one(ca[i], cb[i])) return one(ca[i], cb[i]);
  if (!pa || !pb) return !pa - !pb;
  for (let i = 0; i < Math.max(pa.length, pb.length); i++) if (one(pa[i], pb[i])) return one(pa[i], pb[i]);
  return 0;
}
const order = ['1.0.0-beta.3', '1.0.0-rc.3', '1.0.0-rc.3.4', '1.0.0-rc.3.10', '1.0.0-rc.4', '1.0.0-rc.10', '1.0.0', '1.0.1'];
ok(order.every((a, i) => order.every((b, j) => Math.sign(compare(a, b)) === Math.sign(i - j))), 'versions in SemVer\'s order');

const card = path.join(SITE, 'card');
const version = (text(path.join(card, 'VERSION.txt')) || '').trim();
try {
  const r = await loadRelease(async (p) => bytes(path.join(card, p)), async (p) => text(path.join(card, p)));
  ok(r.version === version && Object.keys(r.files).length > 6, 'the installer takes the card');
  ok(r.splash !== null, 'the card has the start picture (#110)');
} catch (e) {
  ok(false, 'the installer takes the card: ' + e.message);
}

const sums = readSums(text(path.join(card, 'SHA256SUMS.txt')) || '');
let released = 0;
for (const channel of ['beta', 'release']) {
  const man = text(path.join(SITE, 'update', channel, 'MANIFEST.TXT'));
  if (man === null) continue;
  released++;
  const v = (/^version (\S+)$/m.exec(man) || [])[1] || '';
  const listed = [...man.matchAll(/^file (\S+) (\d+) ([0-9a-f]{64})$/gm)];
  ok(v && listed.length > 0, `update/${channel}: its manifest read`);
  const c = compare(version, v);
  ok(c >= 0, `the installer's card is ShackBox ${version}, older than the released update ${v} (site/update/${channel}/): ` +
    'new users would get the old one. Run python3 tools/site_card_update.py and commit site/card/');
  if (c !== 0) continue;
  for (const [, name, size, digest] of listed) {
    const d = bytes(path.join(card, name));
    ok(d && d.length === Number(size) && sha(d) === digest && sums[name] === digest, `card/${name}: the file of update ${v}`);
  }
}
ok(released > 0, 'a released update to compare with');

console.log(`test_card_update: ${checks} checks, ${failed} failed`);
process.exit(failed ? 1 : 0);
