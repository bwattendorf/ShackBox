// The Downloads section's release facts (card/RELEASE.json, written by
// tools/site_card.py). No DOM work at load: home.js calls applyRelease, and
// tools/site_test/test_release_json.mjs tests both functions.
const RELEASES = 'https://github.com/bwattendorf/ShackBox/releases/';
const SHA = /^[0-9a-f]{64}$/;
const VERSION = /^[0-9A-Za-z.+-]{1,40}$/;
/** What the web installer puts on a card: newer than the release zip after an
 * online update (r.card, written by tools/site_card_update.py), else the zip's. */
export function cardVersion(r) {
  return r.card ? r.card.version : r.version;
}
export function releaseOk(r) {
  if (!r || typeof r !== 'object' || !r.zip || typeof r.zip !== 'object') return false;
  const z = r.zip;
  return typeof r.version === 'string' && VERSION.test(r.version)
    && typeof z.name === 'string' && z.name === `ShackBox-${r.version}.zip`
    && Number.isInteger(z.bytes) && z.bytes > 0 && SHA.test(z.sha256 || '')
    && typeof z.url === 'string' && z.url.startsWith(RELEASES + 'download/') && z.url.endsWith('/' + z.name)
    && typeof z.page === 'string' && z.page.startsWith(RELEASES + 'tag/')
    && !/[\s"'<>]/.test(z.url + z.page)
    && r.tools && typeof r.tools === 'object'
    && (r.card === undefined || (r.card !== null && typeof r.card === 'object' && VERSION.test(r.card.version)
      && Number.isInteger(r.card.update) && r.card.update > 0));
}
function fill(el, text) {
  el.textContent = text;
  el.classList.remove('placeholder');
}
export function applyRelease(r, doc = document) {
  if (!releaseOk(r)) return false;
  const one = (sel) => doc.querySelectorAll(sel);
  for (const el of one('[data-rel="version"]')) fill(el, r.version);
  for (const el of one('[data-rel="card-version"]')) fill(el, cardVersion(r));
  const older = doc.getElementById('zip-older');
  if (older) older.hidden = cardVersion(r) === r.version;
  for (const el of one('[data-rel="zip-name"]')) fill(el, r.zip.name);
  for (const el of one('[data-rel="zip-size"]')) fill(el, `${(r.zip.bytes / 1e6).toFixed(1)} MB (${r.zip.bytes.toLocaleString('en-US')} bytes)`);
  for (const el of one('[data-rel="zip-sha256"]')) fill(el, r.zip.sha256);
  for (const el of one('[data-rel-sha]')) {
    const h = r.tools[el.getAttribute('data-rel-sha')];
    if (typeof h === 'string' && SHA.test(h)) fill(el, h);
  }
  const link = doc.getElementById('zip-link');
  if (link) { link.href = r.zip.url; link.textContent = `Download ${r.zip.name}`; }
  const notes = doc.getElementById('rel-notes');
  if (notes) notes.href = r.zip.page;
  return true;
}
