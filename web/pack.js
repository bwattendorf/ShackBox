// A pack's manifest, PACK.TXT, in the browser: a port of the firmware's
// reader (firmware/src/fs/pack.c, firmware/docs/SD_LAYOUT.md "Pack
// manifests"), byte for byte, checked against the C code by
// web/test/theme.test.js. Plus the theme editor's manifest writer: the five
// keys the firmware needs (KIND=themes) and the editor's own keys (THEME,
// LAYOUT, ICONS), which today's firmware skips as keys a later version knows.
(function (root) {
  'use strict';

  const PACK_MAX = 2048, PACK_LINE = 128;
  const KINDS = [null, 'lang', 'fonts', 'icons', 'themes'];
  const E = { NOFILE: 1, TOOBIG: 2, BINARY: 3, LONG: 4, SYNTAX: 5, VALUE: 6, TWICE: 7, MISSING: 8, KIND: 9, WRONG: 10 };
  const WHY = ['ok', 'no PACK.TXT', 'too big', 'not text', 'a line too long', 'a line not KEY=VALUE',
               'a value empty or too long', 'a key twice', 'a key missing', 'an unknown KIND', 'another kind of pack'];
  const FIELDS = ['name', 'version', 'author', 'licence', 'kind'];
  const ROOM = { name: 32, version: 16, author: 32, licence: 24 };   // with the C string's NUL
  // the editor's own keys (not read by today's firmware)
  const ICON_SETS = ['line', 'solid'];  // drawn in web/theme-editor.js, our own

  const lower = (c) => (c >= 0x41 && c <= 0x5A ? c + 32 : c);
  function same(t, a, n, word) {
    if (n !== word.length) return false;
    for (let i = 0; i < n; i++) if (lower(t[a + i]) !== lower(word.charCodeAt(i))) return false;
    return true;
  }
  function charLen(t, i, n) {
    const c = t[i];
    let k, min;
    if (c < 0x80) return 1;
    if (c >= 0xC2 && c <= 0xDF) { k = 2; min = 0x80; }
    else if (c >= 0xE0 && c <= 0xEF) { k = 3; min = 0x800; }
    else if (c >= 0xF0 && c <= 0xF4) { k = 4; min = 0x10000; }
    else return 0;
    if (n < k) return 0;
    let v = c & (0x3F >> (k - 1));
    for (let j = 1; j < k; j++) {
      if ((t[i + j] & 0xC0) !== 0x80) return 0;
      v = v << 6 | (t[i + j] & 0x3F);
    }
    if (v < min || v > 0x10FFFF || (v >= 0xD800 && v <= 0xDFFF)) return 0;
    return k;
  }
  const isSpace = (c) => c === 0x20 || c === 0x09 || c === 0x0D;

  function toBytes(text) {
    if (text instanceof Uint8Array) return text;
    if (typeof Buffer !== 'undefined' && Buffer.isBuffer && Buffer.isBuffer(text)) return new Uint8Array(text);
    return new TextEncoder().encode(String(text));
  }

  // pack_parse: { error: 0 or E.*, pack: { name, version, author, licence, kind } or null, extra: { KEY: value } }
  function parsePack(input) {
    if (input == null) return { error: E.NOFILE, pack: null, extra: {} };
    const t = toBytes(input), n = t.length;
    const dec = (a, b) => new TextDecoder().decode(t.subarray(a, b));
    const fail = (e) => ({ error: e, pack: null, extra: {} });
    if (n > PACK_MAX) return fail(E.TOOBIG);
    const p = { name: '', version: '', author: '', licence: '', kind: 0 }, extra = {};
    let i = 0, seen = 0;
    if (n >= 3 && t[0] === 0xEF && t[1] === 0xBB && t[2] === 0xBF) i = 3;
    while (i < n) {
      let s = i;
      while (i < n && t[i] !== 0x0A) {
        const k = t[i] === 0x09 || t[i] === 0x0D ? 1 : t[i] < 0x20 || t[i] === 0x7F ? 0 : charLen(t, i, n - i);
        if (!k) return fail(E.BINARY);
        i += k;
      }
      let e = i;
      if (i < n) i++;
      while (e > s && isSpace(t[e - 1])) e--;
      if (e - s > PACK_LINE) return fail(E.LONG);
      while (s < e && isSpace(t[s])) s++;
      if (s === e || t[s] === 0x23) continue;
      let eq = s;
      while (eq < e && t[eq] !== 0x3D) eq++;
      if (eq === e) return fail(E.SYNTAX);
      const ks = s;
      let ke = eq;
      while (ke > ks && isSpace(t[ke - 1])) ke--;
      if (ke === ks) return fail(E.SYNTAX);
      let vs = eq + 1;
      const ve = e;
      while (vs < ve && isSpace(t[vs])) vs++;
      let f;
      if (same(t, ks, ke - ks, 'NAME')) f = 0;
      else if (same(t, ks, ke - ks, 'VERSION')) f = 1;
      else if (same(t, ks, ke - ks, 'AUTHOR')) f = 2;
      else if (same(t, ks, ke - ks, 'LICENCE') || same(t, ks, ke - ks, 'LICENSE')) f = 3;
      else if (same(t, ks, ke - ks, 'KIND')) f = 4;
      else {
        extra[dec(ks, ke).toUpperCase()] = dec(vs, ve);
        continue;
      }
      if (seen & 1 << f) return fail(E.TWICE);
      seen |= 1 << f;
      if (ve === vs) return fail(E.VALUE);
      for (let k = vs; k < ve; k++) if (t[k] === 0x09 || t[k] === 0x0D) return fail(E.VALUE);
      if (f === 4) {
        for (let k = 1; k < KINDS.length; k++) if (same(t, vs, ve - vs, KINDS[k])) p.kind = k;
        if (!p.kind) return fail(E.KIND);
        continue;
      }
      if (ve - vs >= ROOM[FIELDS[f]]) return fail(E.VALUE);
      p[FIELDS[f]] = dec(vs, ve);
    }
    if (seen !== (1 << FIELDS.length) - 1) return fail(E.MISSING);
    return { error: 0, pack: p, extra };
  }

  function usePack(input, want) {      // pack_use
    const r = parsePack(input);
    if (r.error) return r;
    if (r.pack.kind !== want) return { error: E.WRONG, pack: null, extra: {} };
    return r;
  }

  // the editor's manifest for a theme pack; refused (thrown) if the
  // firmware would not take it, so a saved PACK.TXT always reads
  function writePack(m) {
    const lines = ['# ShackBox theme pack (firmware/docs/SD_LAYOUT.md "Pack manifests")',
      `NAME=${m.name}`, `VERSION=${m.version}`, `AUTHOR=${m.author}`, `LICENCE=${m.licence}`, 'KIND=themes',
      '# read by the theme editor; skipped by firmware that does not know them yet'];
    if (m.theme) lines.push(`THEME=${m.theme}.THM`);
    if (m.layout) lines.push('LAYOUT=LAYOUT.JSN');
    if (m.icons) lines.push(`ICONS=${m.icons}`);
    const text = lines.join('\r\n') + '\r\n';
    const r = usePack(text, 4);
    if (r.error) throw new Error(`PACK.TXT: ${WHY[r.error]}`);
    return text;
  }

  // what is wrong with the editor's fields, before writing: [] if none
  function packProblems(m) {
    const out = [];
    const len = (s) => new TextEncoder().encode(s).length;
    for (const f of ['name', 'version', 'author', 'licence']) {
      const v = (m[f] || '').trim();
      if (!v) out.push(`${f}: empty`);
      else if (len(v) >= ROOM[f]) out.push(`${f}: at most ${ROOM[f] - 1} bytes`);
      else if (/[\x00-\x1f\x7f]/.test(v) || v !== m[f]) out.push(`${f}: no control characters or spaces at the ends`);
    }
    if (m.icons && !ICON_SETS.includes(m.icons)) out.push(`icons: one of ${ICON_SETS.join(', ')}`);
    return out;
  }

  const api = { PACK_MAX, PACK_LINE, KINDS, E, WHY, ROOM, ICON_SETS, parsePack, usePack, writePack, packProblems };
  if (typeof module !== 'undefined' && module.exports) module.exports = api; else root.sbxPack = api;
})(typeof self !== 'undefined' ? self : this);
