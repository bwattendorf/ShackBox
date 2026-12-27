// Streaming reader for OpenStreetMap .osm.pbf files, for the map maker page
// (web/mapmake.html). Written for ShackBox from the published format
// description (OpenStreetMap wiki "PBF Format", the fileformat.proto and
// osmformat.proto message layouts; see docs/PROVENANCE.md): our own small
// protobuf decoder and our own zlib inflater (used when the browser has no
// DecompressionStream). MIT. The data it reads is (c) OpenStreetMap
// contributors, ODbL.
//
// It never holds the whole file: blocks are read one at a time from a
// stream of chunks (a File's stream(), or fs.createReadStream in node), and
// a block is at most 32 MiB once inflated, as the format requires. Every
// damaged or cut file ends in an Error whose message starts with "pbf:";
// every loop moves forward through its input, so nothing can hang.
(function (root) {
  'use strict';

  var MAX_HEADER = 64 * 1024;          // BlobHeader: must be under 64 KiB
  var MAX_BLOB = 32 * 1024 * 1024;     // uncompressed Blob: must be under 32 MiB
  var MAX_BLOB_STORED = MAX_BLOB + 64 * 1024; // stored size, allowing for zlib's overhead

  function fail(m) { throw new Error('pbf: ' + m); }

  // ---- protobuf wire format -------------------------------------------------

  // A cursor over buf[p..end). Varints come back as Numbers (exact up to
  // 2^53, which covers every OSM id and coordinate).
  function Cur(buf, p, end) { this.b = buf; this.p = p; this.end = end; }

  Cur.prototype.varint = function () {
    var b = this.b, p = this.p, end = this.end;
    if (p >= end) fail('cut short (varint)');
    var c = b[p++];
    if (c < 0x80) { this.p = p; return c; }
    var v = c & 0x7F, s = 128;
    for (var i = 1; i < 10; i++) {
      if (p >= end) fail('cut short (varint)');
      c = b[p++];
      v += (c & 0x7F) * s;
      if (c < 0x80) { this.p = p; return v; }
      s *= 128;
    }
    fail('varint too long');
  };

  function unzig(n) { return (n % 2 === 0) ? n / 2 : -(n + 1) / 2; }

  Cur.prototype.svarint = function () { return unzig(this.varint()); };

  // Next field: sets this.field, this.wire and, for length-delimited fields,
  // this.vs/this.ve (the value's bytes); for varints this.val.
  Cur.prototype.next = function () {
    if (this.p >= this.end) return false;
    var key = this.varint();
    this.field = Math.floor(key / 8);
    this.wire = key % 8;
    if (this.field === 0) fail('field number 0');
    switch (this.wire) {
      case 0: this.val = this.varint(); break;
      case 1: this.skip(8); break;
      case 2: {
        var n = this.varint();
        if (n > this.end - this.p) fail('cut short (field ' + this.field + ')');
        this.vs = this.p; this.ve = this.p + n; this.p += n;
        break;
      }
      case 5: this.skip(4); break;
      default: fail('wire type ' + this.wire + ' not allowed');
    }
    return true;
  };

  Cur.prototype.skip = function (n) {
    if (n > this.end - this.p) fail('cut short');
    this.p += n;
  };

  Cur.prototype.sub = function () { return new Cur(this.b, this.vs, this.ve); };

  // A packed repeated varint field, or one unpacked occurrence of it.
  function packed(c, signed, out) {
    if (c.wire === 2) {
      var s = c.sub();
      while (s.p < s.end) out.push(signed ? s.svarint() : s.varint());
    } else if (c.wire === 0) {
      out.push(signed ? unzig(c.val) : c.val);
    } else fail('field ' + c.field + ' has the wrong wire type');
  }

  var td = typeof TextDecoder !== 'undefined' ? new TextDecoder('utf-8') : null;
  function utf8(b, s, e) {
    if (td) return td.decode(b.subarray(s, e));
    var r = '';
    for (var i = s; i < e; i++) r += String.fromCharCode(b[i]);
    return r;
  }

  // ---- zlib (RFC 1950) and deflate (RFC 1951), our own ---------------------

  // Code-length tables for the decoder: counts per length and the symbols
  // sorted by code.
  function huff(lengths, n) {
    var count = new Uint16Array(16), sym = new Uint16Array(n), offs = new Uint16Array(16), i;
    for (i = 0; i < n; i++) count[lengths[i]]++;
    count[0] = 0;
    var left = 1;
    for (i = 1; i < 16; i++) { left = left * 2 - count[i]; if (left < 0) fail('bad zlib data (code lengths)'); }
    for (i = 1; i < 15; i++) offs[i + 1] = offs[i] + count[i];
    for (i = 0; i < n; i++) if (lengths[i]) sym[offs[lengths[i]]++] = i;
    return { count: count, sym: sym };
  }

  var LBASE = [3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258];
  var LEXT = [0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0];
  var DBASE = [1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577];
  var DEXT = [0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13];
  var ORDER = [16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15];
  var FIXED = null;

  // Inflate zlib data into exactly `size` bytes (the Blob's raw_size); any
  // other length is an error, and so is a wrong Adler-32.
  function inflateSync(src, size) {
    if (size > MAX_BLOB) fail('block too big');
    if (src.length < 6) fail('bad zlib data (cut short)');
    var cmf = src[0], flg = src[1];
    if ((cmf & 15) !== 8 || ((cmf << 8) | flg) % 31 !== 0 || (flg & 0x20)) fail('bad zlib data (header)');
    var out = new Uint8Array(size), op = 0, pos = 2, bitbuf = 0, bitcnt = 0, end = src.length - 4;
    function bits(n) {
      while (bitcnt < n) {
        if (pos >= end) fail('bad zlib data (cut short)');
        bitbuf |= src[pos++] << bitcnt; bitcnt += 8;
      }
      var v = bitbuf & ((1 << n) - 1);
      bitbuf >>>= n; bitcnt -= n;
      return v;
    }
    function decode(h) {
      var code = 0, first = 0, index = 0;
      for (var len = 1; len < 16; len++) {
        code |= bits(1);
        var c = h.count[len];
        if (code - c < first) return h.sym[index + (code - first)];
        index += c; first += c; first <<= 1; code <<= 1;
      }
      fail('bad zlib data (code)');
    }
    var last;
    do {
      last = bits(1);
      var type = bits(2);
      if (type === 0) {
        bitbuf = 0; bitcnt = 0;
        if (pos + 4 > end) fail('bad zlib data (cut short)');
        var len = src[pos] | (src[pos + 1] << 8), nlen = src[pos + 2] | (src[pos + 3] << 8);
        pos += 4;
        if (len !== (~nlen & 0xFFFF)) fail('bad zlib data (stored block)');
        if (pos + len > end) fail('bad zlib data (cut short)');
        if (op + len > size) fail('block bigger than it says');
        out.set(src.subarray(pos, pos + len), op); op += len; pos += len;
        continue;
      }
      var lit, dist;
      if (type === 1) {
        if (!FIXED) {
          var l = new Uint8Array(288), i;
          for (i = 0; i < 144; i++) l[i] = 8;
          for (; i < 256; i++) l[i] = 9;
          for (; i < 280; i++) l[i] = 7;
          for (; i < 288; i++) l[i] = 8;
          var d = new Uint8Array(30); d.fill(5);
          FIXED = [huff(l, 288), huff(d, 30)];
        }
        lit = FIXED[0]; dist = FIXED[1];
      } else if (type === 2) {
        var nlit = bits(5) + 257, ndist = bits(5) + 1, ncode = bits(4) + 4;
        if (nlit > 286 || ndist > 30) fail('bad zlib data (counts)');
        var cl = new Uint8Array(19), k;
        for (k = 0; k < ncode; k++) cl[ORDER[k]] = bits(3);
        var ch = huff(cl, 19), lens = new Uint8Array(nlit + ndist);
        k = 0;
        while (k < nlit + ndist) {
          var s = decode(ch), rep = 0, val = 0;
          if (s < 16) { lens[k++] = s; continue; }
          if (s === 16) { if (k === 0) fail('bad zlib data (repeat)'); val = lens[k - 1]; rep = 3 + bits(2); }
          else if (s === 17) rep = 3 + bits(3);
          else rep = 11 + bits(7);
          if (k + rep > nlit + ndist) fail('bad zlib data (repeat)');
          while (rep--) lens[k++] = val;
        }
        lit = huff(lens.subarray(0, nlit), nlit); dist = huff(lens.subarray(nlit), ndist);
      } else fail('bad zlib data (block type)');
      for (;;) {
        var sym = decode(lit);
        if (sym < 256) {
          if (op >= size) fail('block bigger than it says');
          out[op++] = sym;
        } else if (sym === 256) break;
        else {
          sym -= 257;
          if (sym >= 29) fail('bad zlib data (length)');
          var n = LBASE[sym] + bits(LEXT[sym]);
          var ds = decode(dist);
          if (ds >= 30) fail('bad zlib data (distance)');
          var back = DBASE[ds] + bits(DEXT[ds]);
          if (back > op) fail('bad zlib data (distance)');
          if (op + n > size) fail('block bigger than it says');
          for (var j = 0; j < n; j++, op++) out[op] = out[op - back];
        }
      }
    } while (!last);
    if (op !== size) fail('block smaller than it says');
    var a = 1, b2 = 0;
    for (var q = 0; q < size; q++) { a = (a + out[q]) % 65521; b2 = (b2 + a) % 65521; }
    var want = ((src[end] << 24) | (src[end + 1] << 16) | (src[end + 2] << 8) | src[end + 3]) >>> 0;
    if ((((b2 << 16) | a) >>> 0) !== want) fail('bad zlib data (checksum)');
    return out;
  }

  // The browser's own inflater when there is one (faster), ours otherwise.
  // Either way the result must be exactly `size` bytes.
  async function inflate(src, size, opts) {
    if (size > MAX_BLOB) fail('block too big');
    if (opts && opts.ownInflate || typeof DecompressionStream === 'undefined') return inflateSync(src, size);
    var out = new Uint8Array(size), op = 0;
    try {
      var ds = new DecompressionStream('deflate');
      var w = ds.writable.getWriter();
      w.write(src).catch(function () {});
      w.close().catch(function () {});
      var r = ds.readable.getReader();
      for (;;) {
        var x = await r.read();
        if (x.done) break;
        if (op + x.value.length > size) { r.cancel().catch(function () {}); fail('block bigger than it says'); }
        out.set(x.value, op); op += x.value.length;
      }
    } catch (e) {
      if (e && /^pbf:/.test(e.message)) throw e;
      fail('bad zlib data');
    }
    if (op !== size) fail('block smaller than it says');
    return out;
  }

  // ---- the file: [length][BlobHeader][Blob] ... ------------------------------

  // Turn a ReadableStream (browser File.stream()) or any async iterable of
  // Uint8Array chunks into an async iterator.
  function chunks(src) {
    if (src && typeof src.getReader === 'function' && !src[Symbol.asyncIterator]) {
      var rd = src.getReader();
      return { next: function () { return rd.read(); }, return: function () { rd.cancel(); return Promise.resolve({ done: true }); } };
    }
    if (src && src[Symbol.asyncIterator]) return src[Symbol.asyncIterator]();
    if (src instanceof Uint8Array) {
      var given = false;
      return { next: function () { var d = given; given = true; return Promise.resolve(d ? { done: true } : { done: false, value: src }); } };
    }
    fail('not a stream');
  }

  // Reads exact byte counts from a chunk stream, holding only what is asked.
  function Feed(src) { this.it = chunks(src); this.q = []; this.have = 0; this.done = false; this.pos = 0; }

  Feed.prototype.fill = async function (n) {
    while (this.have < n && !this.done) {
      var x = await this.it.next();
      if (x.done) { this.done = true; break; }
      var v = x.value instanceof Uint8Array ? x.value : new Uint8Array(x.value);
      if (v.length) { this.q.push(v); this.have += v.length; }
    }
    return this.have >= n;
  };

  Feed.prototype.take = function (n) {
    var out = new Uint8Array(n), o = 0;
    while (o < n) {
      var h = this.q[0], k = Math.min(h.length, n - o);
      out.set(h.subarray(0, k), o); o += k;
      if (k === h.length) this.q.shift(); else this.q[0] = h.subarray(k);
    }
    this.have -= n; this.pos += n;
    return out;
  };

  // Async generator of {type, data, offset, size}: each block's payload
  // inflated. `offset` is where the block started in the file (for progress).
  async function* blocks(src, opts) {
    var f = new Feed(src);
    for (;;) {
      var start = f.pos;
      if (!(await f.fill(1))) return;
      if (!(await f.fill(4))) fail('cut short (block length)');
      var lb = f.take(4), hl = ((lb[0] << 24) | (lb[1] << 16) | (lb[2] << 8) | lb[3]) >>> 0;
      if (hl === 0 || hl > MAX_HEADER) fail('bad block header length ' + hl);
      if (!(await f.fill(hl))) fail('cut short (block header)');
      var hb = f.take(hl), c = new Cur(hb, 0, hl), type = null, size = -1;
      while (c.next()) {
        if (c.field === 1 && c.wire === 2) type = utf8(hb, c.vs, c.ve);
        else if (c.field === 3 && c.wire === 0) size = c.val;
      }
      if (type === null || size < 0) fail('block header without type or size');
      if (size > MAX_BLOB_STORED) fail('block too big');
      if (!(await f.fill(size))) fail('cut short (block)');
      var bb = f.take(size);
      if (type !== 'OSMHeader' && type !== 'OSMData') continue; // unknown kinds are skipped
      var b = new Cur(bb, 0, size), raw = null, zs = -1, ze = -1, rawSize = -1, other = 0;
      while (b.next()) {
        if (b.field === 1 && b.wire === 2) raw = bb.subarray(b.vs, b.ve);
        else if (b.field === 2 && b.wire === 0) rawSize = b.val;
        else if (b.field === 3 && b.wire === 2) { zs = b.vs; ze = b.ve; }
        else if (b.field >= 4 && b.field <= 7) other = b.field;
      }
      var data;
      if (raw) data = raw;
      else if (zs >= 0) {
        if (rawSize < 0) fail('zlib block without its size');
        data = await inflate(bb.subarray(zs, ze), rawSize, opts);
      } else if (other) fail('block compression ' + ['', '', '', '', 'lzma', 'bzip2', 'lz4', 'zstd'][other] + ' is not supported: use a zlib-compressed file (Geofabrik\'s are)');
      else fail('empty block');
      if (data.length > MAX_BLOB) fail('block too big');
      yield { type: type, data: data, offset: start, size: f.pos - start };
    }
  }

  var KNOWN = { 'OsmSchema-V0.6': 1, 'DenseNodes': 1 };

  // HeaderBlock: {bbox: {left,right,top,bottom} nanodegrees or null,
  // required: [...]}. Throws for a required feature we do not handle.
  function header(data) {
    var c = new Cur(data, 0, data.length), out = { bbox: null, required: [], optional: [] };
    while (c.next()) {
      if (c.field === 1 && c.wire === 2) {
        var s = c.sub(), bb = {};
        while (s.next()) if (s.wire === 0) bb[['', 'left', 'right', 'top', 'bottom'][s.field] || 'x'] = unzig(s.val);
        out.bbox = bb;
      } else if (c.field === 4 && c.wire === 2) out.required.push(utf8(data, c.vs, c.ve));
      else if (c.field === 5 && c.wire === 2) out.optional.push(utf8(data, c.vs, c.ve));
    }
    var missing = out.required.filter(function (r) { return !KNOWN[r]; });
    if (missing.length) fail('file needs features this page does not handle: ' + missing.join(', ') +
      (missing.indexOf('HistoricalInformation') >= 0 ? ' (a history file: use a normal extract)' : ''));
    return out;
  }

  // Walk one OSMData block. `want` may have:
  //   node(id, latN, lonN, tags)   latN/lonN in nanodegrees (integers);
  //                                 tags an array of [key, value], or null
  //   way(id, tags, refs)          refs() decodes the node ids on demand
  // Relations and changesets are skipped. Groups of a kind nobody wants are
  // not decoded at all.
  function primitive(data, want) {
    var c = new Cur(data, 0, data.length), st = null, groups = [], gran = 100, latOff = 0, lonOff = 0;
    while (c.next()) {
      if (c.field === 1 && c.wire === 2) st = [c.vs, c.ve];
      else if (c.field === 2 && c.wire === 2) groups.push([c.vs, c.ve]);
      else if (c.field === 17 && c.wire === 0) gran = c.val;
      else if (c.field === 19 && c.wire === 0) latOff = c.val;
      else if (c.field === 20 && c.wire === 0) lonOff = c.val;
    }
    // int64 offsets are plain varints: a negative one is a 10-byte two's
    // complement value, which arrives here as a number near 2^64.
    if (latOff >= 9.2e18) latOff -= 18446744073709551616;
    if (lonOff >= 9.2e18) lonOff -= 18446744073709551616;
    if (gran < 1 || gran > 1e9) fail('bad granularity');
    if (!st) fail('block without a string table');
    var ss = [], sc = new Cur(data, st[0], st[1]);
    while (sc.next()) if (sc.field === 1 && sc.wire === 2) ss.push(sc.vs, sc.ve);
    var nstr = ss.length / 2, cache = new Array(nstr);
    function str(i) {
      if (i >= nstr) fail('string index out of range');
      var v = cache[i];
      if (v === undefined) v = cache[i] = utf8(data, ss[2 * i], ss[2 * i + 1]);
      return v;
    }
    function coord(raw, isLon) {
      var n = (isLon ? lonOff : latOff) + gran * raw;
      if (!(Math.abs(n) <= 181e9)) fail('coordinate out of range');
      return n;
    }
    for (var g = 0; g < groups.length; g++) {
      var gc = new Cur(data, groups[g][0], groups[g][1]);
      while (gc.next()) {
        if (gc.wire !== 2) continue;
        if (gc.field === 2 && want.node) dense(gc.sub(), want.node, str, coord);
        else if (gc.field === 1 && want.node) plainNode(gc.sub(), want.node, str, coord);
        else if (gc.field === 3 && want.way) way(gc.sub(), want.way, str);
      }
    }
  }

  function dense(c, cb, str, coord) {
    var ids = [], lats = [], lons = [], kv = [];
    while (c.next()) {
      if (c.field === 1) packed(c, true, ids);
      else if (c.field === 8) packed(c, true, lats);
      else if (c.field === 9) packed(c, true, lons);
      else if (c.field === 10) packed(c, false, kv);
    }
    if (lats.length !== ids.length || lons.length !== ids.length) fail('dense nodes: lengths differ');
    var id = 0, la = 0, lo = 0, k = 0;
    for (var i = 0; i < ids.length; i++) {
      id += ids[i]; la += lats[i]; lo += lons[i];
      var tags = null;
      if (kv.length) {
        while (k < kv.length && kv[k] !== 0) {
          if (k + 1 >= kv.length) fail('dense nodes: odd tag list');
          (tags || (tags = [])).push([str(kv[k]), str(kv[k + 1])]);
          k += 2;
        }
        k++; // the 0 that ends this node's tags
      }
      cb(id, coord(la, false), coord(lo, true), tags);
    }
  }
  function plainNode(c, cb, str, coord) {
    var id = null, lat = null, lon = null, keys = [], vals = [];
    while (c.next()) {
      if (c.field === 1 && c.wire === 0) id = unzig(c.val);
      else if (c.field === 8 && c.wire === 0) lat = unzig(c.val);
      else if (c.field === 9 && c.wire === 0) lon = unzig(c.val);
      else if (c.field === 2) packed(c, false, keys);
      else if (c.field === 3) packed(c, false, vals);
    }
    if (id === null || lat === null || lon === null) fail('node without id or position');
    cb(id, coord(lat, false), coord(lon, true), tagList(keys, vals, str));
  }

  function tagList(keys, vals, str) {
    if (keys.length !== vals.length) fail('keys and values differ in number');
    if (!keys.length) return null;
    var t = [];
    for (var i = 0; i < keys.length; i++) t.push([str(keys[i]), str(vals[i])]);
    return t;
  }

  function way(c, cb, str) {
    var id = null, keys = [], vals = [], refs = [];
    while (c.next()) {
      if (c.field === 1 && c.wire === 0) id = c.val;
      else if (c.field === 2) packed(c, false, keys);
      else if (c.field === 3) packed(c, false, vals);
      else if (c.field === 8) {
        if (c.wire !== 0 && c.wire !== 2) fail('way refs have the wrong wire type');
        refs.push(c.wire, c.vs, c.ve, c.val);
      }
    }
    if (id === null) fail('way without id');
    if (id >= 9.2e18) id -= 18446744073709551616;
    var b = c.b;
    cb(id, tagList(keys, vals, str) || [], function () {
      var out = [], r = 0;
      for (var i = 0; i < refs.length; i += 4) {
        if (refs[i] === 2) {
          var s = new Cur(b, refs[i + 1], refs[i + 2]);
          while (s.p < s.end) { r += s.svarint(); out.push(r); }
        } else { r += unzig(refs[i + 3]); out.push(r); }
      }
      return out;
    });
  }

  var api = { blocks: blocks, header: header, primitive: primitive, inflateSync: inflateSync, inflate: inflate, Cur: Cur, MAX_BLOB: MAX_BLOB };
  if (typeof module !== 'undefined' && module.exports) module.exports = api; else root.osmpbf = api;
})(typeof self !== 'undefined' ? self : this);
