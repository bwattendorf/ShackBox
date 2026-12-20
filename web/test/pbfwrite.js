// Test-only .osm.pbf writer, from the same published format description as
// web/osmpbf.js (OpenStreetMap wiki "PBF Format"), so the reader is checked
// against the document and not only against itself: the field numbers here
// are typed from the wiki's tables, independently of the reader. MIT.
'use strict';
const zlib = require('zlib');

class Pb {
  constructor() { this.a = []; }
  varint(v) {
    if (v < 0) throw new Error('negative varint');
    while (v >= 128) { this.a.push((v % 128) | 128); v = Math.floor(v / 128); }
    this.a.push(v);
    return this;
  }
  key(field, wire) { return this.varint(field * 8 + wire); }
  uint(field, v) { return this.key(field, 0).varint(v); }
  sint(field, v) { return this.uint(field, v >= 0 ? 2 * v : -2 * v - 1); }
  bytes(field, b) { this.key(field, 2).varint(b.length); for (const x of b) this.a.push(x); return this; }
  str(field, s) { return this.bytes(field, Buffer.from(s, 'utf8')); }
  msg(field, pb) { return this.bytes(field, pb.a); }
  packed(field, vals, signed) {
    const p = new Pb();
    for (const v of vals) p.varint(signed ? (v >= 0 ? 2 * v : -2 * v - 1) : v);
    return this.msg(field, p);
  }
  buf() { return Buffer.from(this.a); }
}

function delta(a) { const o = []; let p = 0; for (const v of a) { o.push(v - p); p = v; } return o; }

// One file block: [u32 BE header length][BlobHeader][Blob].
function fileBlock(type, payload, compress) {
  const blob = new Pb();
  if (compress) blob.uint(2, payload.length).bytes(3, zlib.deflateSync(payload));
  else blob.bytes(1, payload);
  const bb = blob.buf();
  const hdr = new Pb().str(1, type).uint(3, bb.length).buf();
  const len = Buffer.alloc(4); len.writeUInt32BE(hdr.length);
  return Buffer.concat([len, hdr, bb]);
}

function headerBlock(o) {
  const h = new Pb();
  if (o.bbox) h.msg(1, new Pb().sint(1, o.bbox.left).sint(2, o.bbox.right).sint(3, o.bbox.top).sint(4, o.bbox.bottom));
  for (const f of o.required || ['OsmSchema-V0.6', 'DenseNodes']) h.str(4, f);
  h.str(16, 'shackbox-test');
  return h.buf();
}

// Strings of a block: index 0 is the empty string.
function table() {
  const list = [''], at = new Map([['', 0]]);
  return {
    id(s) { if (!at.has(s)) { at.set(s, list.length); list.push(s); } return at.get(s); },
    pb() { const t = new Pb(); for (const s of list) t.str(1, s); return t; }
  };
}

// nodes: [{id, lat, lon, tags:[[k,v]]}] with lat/lon as integers in units
// of `gran` nanodegrees after `latOff`/`lonOff`; ways: [{id, refs, tags}].
function dataBlock(nodes, ways, o) {
  const st = table(), b = new Pb(), g = new Pb();
  if (nodes.length && o.dense !== false) {
    const kv = [];
    let any = false;
    for (const n of nodes) { for (const [k, v] of n.tags || []) { kv.push(st.id(k), st.id(v)); any = true; } kv.push(0); }
    const d = new Pb().packed(1, delta(nodes.map((n) => n.id)), true)
      .packed(8, delta(nodes.map((n) => n.lat)), true).packed(9, delta(nodes.map((n) => n.lon)), true);
    if (any) d.packed(10, kv, false);
    g.msg(2, d);
  } else {
    for (const n of nodes) {
      const m = new Pb().sint(1, n.id);
      const t = n.tags || [];
      if (t.length) m.packed(2, t.map((x) => st.id(x[0])), false).packed(3, t.map((x) => st.id(x[1])), false);
      m.sint(8, n.lat).sint(9, n.lon);
      g.msg(1, m);
    }
  }
  const gw = new Pb();
  for (const w of ways) {
    const m = new Pb().uint(1, w.id);
    const t = w.tags || [];
    if (t.length) m.packed(2, t.map((x) => st.id(x[0])), false).packed(3, t.map((x) => st.id(x[1])), false);
    m.packed(8, delta(w.refs), true);
    gw.msg(3, m);
  }
  b.msg(1, st.pb());
  if (nodes.length) b.msg(2, g);
  if (ways.length) b.msg(2, gw);
  if (o.gran !== undefined && o.gran !== 100) b.uint(17, o.gran);
  if (o.latOff) b.uint(19, o.latOff);
  if (o.lonOff) b.uint(20, o.lonOff);
  return b.buf();
}

// The whole file. o: {bbox, per: entities a block, compress, dense, gran}.
function write(data, o = {}) {
  const per = o.per || 8000, compress = o.compress !== false, out = [];
  out.push(fileBlock('OSMHeader', headerBlock(o), compress));
  for (let i = 0; i < data.nodes.length; i += per) out.push(fileBlock('OSMData', dataBlock(data.nodes.slice(i, i + per), [], o), compress));
  for (let i = 0; i < data.ways.length; i += per) out.push(fileBlock('OSMData', dataBlock([], data.ways.slice(i, i + per), o), compress));
  return Buffer.concat(out);
}

// "42.0050" -> 420050000 in units of 1e-7 degree, exactly (no floats).
function dec7(s) {
  const m = /^(-?)(\d+)(?:\.(\d*))?$/.exec(s);
  if (!m) throw new Error('not a decimal: ' + s);
  const frac = (m[3] || '').padEnd(7, '0');
  if (frac.length > 7) throw new Error('more than 7 decimals: ' + s);
  const v = Number(m[2]) * 1e7 + Number(frac);
  return m[1] ? -v : v;
}

function unxml(s) { return s.replace(/&quot;/g, '"').replace(/&apos;/g, "'").replace(/&lt;/g, '<').replace(/&gt;/g, '>').replace(/&amp;/g, '&'); }

// The small OSM XML shape mapbake reads, into {nodes, ways} with lat/lon in
// 1e-7 degrees (granularity 100).
function fromXml(xml) {
  const nodes = [], ways = [];
  const re = /<(node|way)\b([^>]*?)(\/?)>([\s\S]*?)(?:<\/\1>|(?=<node\b|<way\b|<\/osm>))/g;
  const attr = (s, k) => { const m = new RegExp(' ' + k + '="([^"]*)"').exec(s); return m ? unxml(m[1]) : null; };
  const tags = (body) => [...body.matchAll(/<tag k="([^"]*)" v="([^"]*)"\/>/g)].map((m) => [unxml(m[1]), unxml(m[2])]);
  let m;
  while ((m = re.exec(xml))) {
    const body = m[3] ? '' : m[4];
    if (m[1] === 'node') nodes.push({ id: Number(attr(m[2], 'id')), lat: dec7(attr(m[2], 'lat')), lon: dec7(attr(m[2], 'lon')), tags: tags(body) });
    else ways.push({ id: Number(attr(m[2], 'id')), refs: [...body.matchAll(/<nd ref="(\d+)"\/>/g)].map((x) => Number(x[1])), tags: tags(body) });
  }
  return { nodes, ways };
}

module.exports = { write, fileBlock, headerBlock, dataBlock, fromXml, dec7, Pb };
