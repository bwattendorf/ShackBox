// Bakes OpenStreetMap .osm.pbf extracts into ShackBox's map file
// (docs/MAP_FORMAT.md) in the browser, with nothing uploaded. The selection
// and the arithmetic follow tools/mapbake step for step, so for the same
// data and area the bytes are the same as mapbake's (tested in
// web/test/mapmake.test.js). MIT. The data is (c) OpenStreetMap
// contributors, ODbL: whoever shows the map must say so.
//
// Three passes over each extract, one block at a time (the file itself is
// never held): 1. ways, to learn which nodes the kept roads and water use;
// 2. nodes, keeping only those positions (and the place names); 3. ways
// again, cut to the area and written out. Memory is about 24 bytes for each
// node of a kept way (more while sorting), plus the output; footpaths,
// buildings and everything else cost nothing.
(function (root) {
  'use strict';
  var pbf = (typeof module !== 'undefined' && module.exports) ? require('./osmpbf.js') : root.osmpbf;

  var MAX_POINTS = 250, MAX_LABEL = 32, REC_LINE = 1, REC_LABEL = 2, HEADER_LEN = 36;
  var CREDIT = '(c) OpenStreetMap contributors';
  var KIND = { minor: 0, major: 1, highway: 2, water: 3 };

  function fail(m) { throw new Error('map maker: ' + m); }

  // f64::round (halves away from zero); JS Math.round sends -2.5 to -2.
  function round(v) { var r = Math.round(Math.abs(v)); return v < 0 ? -r : r; }
  function e6(d) { return round(d * 1e6); }

  // mapbake's Area::around. Rust's to_radians is x * (PI / 180). The cosine
  // may differ from Rust's in the last bit on some platforms, so a radius
  // area can, rarely, land one microdegree apart; a bounding box cannot.
  function around(latDeg, lonDeg, radiusM) {
    var dlat = radiusM / 111195.0;
    var dlon = dlat / Math.max(Math.cos(latDeg * (Math.PI / 180)), 0.01);
    return {
      minLatE6: e6(Math.max(latDeg - dlat, -90)), maxLatE6: e6(Math.min(latDeg + dlat, 90)),
      minLonE6: e6(Math.max(lonDeg - dlon, -180)), maxLonE6: e6(Math.min(lonDeg + dlon, 180))
    };
  }

  function bbox(minLat, minLon, maxLat, maxLon) {
    return { minLatE6: e6(minLat), minLonE6: e6(minLon), maxLatE6: e6(maxLat), maxLonE6: e6(maxLon) };
  }

  function get(tags, k) {
    for (var i = 0; i < tags.length; i++) if (tags[i][0] === k) return tags[i][1];
    return null;
  }

  // mapbake's classify(): the line kind of a kept way, or -1.
  function classify(tags) {
    var h = get(tags, 'highway');
    if (h !== null) {
      switch (h) {
        case 'motorway': case 'motorway_link': case 'trunk': case 'trunk_link': return KIND.highway;
        case 'primary': case 'primary_link': case 'secondary': case 'secondary_link':
        case 'tertiary': case 'tertiary_link': return KIND.major;
        case 'residential': case 'unclassified': case 'living_street': case 'service': case 'track': return KIND.minor;
        default: return -1;
      }
    }
    var w = get(tags, 'waterway');
    if (w === 'river' || w === 'canal' || get(tags, 'natural') === 'water') return KIND.water;
    return -1;
  }

  function isPlace(tags) {
    if (!tags) return null;
    var p = get(tags, 'place'), n = get(tags, 'name');
    if (p === null || n === null) return null;
    return (p === 'city' || p === 'town' || p === 'village' || p === 'hamlet') ? n : null;
  }

  // mapbake's clip_param: the part of a segment inside a box, as 0..1.
  function clipParam(p0, p1, lo, hi) {
    var t0 = 0, t1 = 1;
    var ax = [[p1[0] - p0[0], p0[0], lo[0], hi[0]], [p1[1] - p0[1], p0[1], lo[1], hi[1]]];
    for (var i = 0; i < 2; i++) {
      var d = ax[i][0], a = ax[i][1], l = ax[i][2], h = ax[i][3];
      if (d === 0) {
        if (a < l || a > h) return null;
      } else {
        var ta = (l - a) / d, tb = (h - a) / d;
        if (ta > tb) { var s = ta; ta = tb; tb = s; }
        t0 = Math.max(t0, ta); t1 = Math.min(t1, tb);
        if (t0 > t1) return null;
      }
    }
    return [t0, t1];
  }

  // Growable byte buffer.
  function Bytes() { this.b = new Uint8Array(4096); this.n = 0; }
  Bytes.prototype.room = function (k) {
    if (this.n + k <= this.b.length) return;
    var nb = new Uint8Array(Math.max(this.b.length * 2, this.n + k));
    nb.set(this.b.subarray(0, this.n)); this.b = nb;
  };
  Bytes.prototype.u8 = function (v) { this.room(1); this.b[this.n++] = v & 0xFF; };
  Bytes.prototype.u16 = function (v) { this.room(2); this.b[this.n++] = v & 0xFF; this.b[this.n++] = (v >>> 8) & 0xFF; };
  Bytes.prototype.u32 = function (v) { this.room(4); for (var i = 0; i < 4; i++) this.b[this.n++] = (v >>> (8 * i)) & 0xFF; };
  Bytes.prototype.put = function (a) { this.room(a.length); this.b.set(a, this.n); this.n += a.length; };
  Bytes.prototype.varint = function (v) { while (v >= 0x80) { this.u8((v & 0x7F) | 0x80); v = Math.floor(v / 128); } this.u8(v); };
  Bytes.prototype.bytes = function () { return this.b.slice(0, this.n); };

  function zigzag(v) { return v >= 0 ? 2 * v : -2 * v - 1; }

  function putRecord(payload, type, body) {
    payload.u8(type); payload.u16(body.n); payload.put(body.b.subarray(0, body.n));
  }

  // mapbake's put_line: records of at most 250 points sharing end points.
  function putLine(st, kind, pts) {
    var start = 0;
    while (start + 1 < pts.length) {
      var end = Math.min(start + MAX_POINTS, pts.length), body = new Bytes();
      body.u8(kind); body.u16(end - start);
      body.varint(pts[start][0]); body.varint(pts[start][1]);
      for (var i = start + 1; i < end; i++) {
        body.varint(zigzag(pts[i][0] - pts[i - 1][0]));
        body.varint(zigzag(pts[i][1] - pts[i - 1][1]));
      }
      if (body.n > 1024) fail('internal: record too long');
      putRecord(st.payload, REC_LINE, body);
      st.records++; st.lines++;
      start = end - 1;
    }
  }

  function asciiLabel(s) {
    var out = [];
    var b = new TextEncoder().encode(s);
    for (var i = 0; i < b.length && out.length < MAX_LABEL; i++) if (b[i] >= 0x20 && b[i] < 0x7F) out.push(b[i]);
    return out;
  }

  var CRC = (function () {
    var t = new Uint32Array(256);
    for (var i = 0; i < 256; i++) {
      var c = i;
      for (var k = 0; k < 8; k++) c = (c & 1) ? (0xEDB88320 ^ (c >>> 1)) : (c >>> 1);
      t[i] = c >>> 0;
    }
    return t;
  })();
  function crc32(b, n) {
    var c = 0xFFFFFFFF;
    for (var i = 0; i < n; i++) c = CRC[(c ^ b[i]) & 0xFF] ^ (c >>> 8);
    return (c ^ 0xFFFFFFFF) >>> 0;
  }

  // Growable Float64Array.
  function F64() { this.a = new Float64Array(1 << 16); this.n = 0; }
  F64.prototype.push = function (v) {
    if (this.n === this.a.length) { var na = new Float64Array(this.a.length * 2); na.set(this.a); this.a = na; }
    this.a[this.n++] = v;
  };

  function find(ids, n, id) {
    var lo = 0, hi = n - 1;
    while (lo <= hi) {
      var m = (lo + hi) >>> 1, v = ids[m];
      if (v === id) return m;
      if (v < id) lo = m + 1; else hi = m - 1;
    }
    return -1;
  }

  // Read just the header block of an extract: its bounding box (degrees) if
  // it has one. `open()` returns a fresh stream of the file.
  async function extractInfo(open, opts) {
    for await (var blk of pbf.blocks(open(), opts)) {
      if (blk.type === 'OSMHeader') {
        var h = pbf.header(blk.data), b = h.bbox;
        if (b && b.left !== undefined && b.right !== undefined && b.top !== undefined && b.bottom !== undefined) {
          return { bbox: { minLat: b.bottom / 1e9, minLon: b.left / 1e9, maxLat: b.top / 1e9, maxLon: b.right / 1e9 }, header: h };
        }
        return { bbox: null, header: h };
      }
      return { bbox: null, header: null };
    }
    return { bbox: null, header: null };
  }

  // One pass over one extract: every data block handed to primitive().
  async function pass(open, want, opts, report) {
    for await (var blk of pbf.blocks(open(), opts)) {
      if (blk.type === 'OSMHeader') pbf.header(blk.data);
      else pbf.primitive(blk.data, want);
      if (report) report(blk.offset + blk.size);
    }
  }

  // Make the map file.
  //   sources: [{ name, size, open }] where open() gives a new stream of the
  //            file (File.stream(), fs.createReadStream, a Uint8Array).
  //   area:    { minLatE6, minLonE6, maxLatE6, maxLonE6 } (around()/bbox()).
  //   opts.step:     grid in microdegrees, or null for mapbake's choice.
  //   opts.credit:   true adds a label "(c) OpenStreetMap contributors" at
  //                  the area's south-west corner (a place label, kind 0:
  //                  the format has no attribution record yet; see
  //                  docs/MAP_FORMAT.md). mapbake adds none, so the tests
  //                  that compare bytes turn it off.
  //   opts.maxNodes: refuse (rather than run the browser out of memory)
  //                  when the kept ways use more nodes than this.
  //   opts.progress(pass 1..3, file index, bytes read, file size).
  // Returns { bytes, records, lines, labels, step, area, nodes }.
  async function make(sources, area, opts) {
    opts = opts || {};
    var A = area;
    if (!A || !(A.minLatE6 < A.maxLatE6) || !(A.minLonE6 < A.maxLonE6) || A.minLatE6 < -90000000 ||
        A.maxLatE6 > 90000000 || A.minLonE6 < -180000000 || A.maxLonE6 > 180000000) fail('the area is empty or not on the globe');
    if (!sources.length) fail('no extract given');
    var maxNodes = opts.maxNodes || 20e6;
    var span = Math.max(A.maxLatE6 - A.minLatE6, A.maxLonE6 - A.minLonE6);
    var step = opts.step ? opts.step : Math.max(Math.ceil(span / 65000), 10);
    step = Math.max(step, Math.ceil(span / 65535), 1);
    if (step > 100000) fail('the area is too big for one map file: make it smaller');
    var multi = sources.length > 1;
    // With several extracts, a way or place in more than one of them (along
    // a shared border) is taken from the first only.
    var wayFile = multi ? new Map() : null;
    var prog = function (p, i) {
      return opts.progress ? function (at) { opts.progress(p, i, at, sources[i].size || 0); } : null;
    };

    // Pass 1: the nodes the kept ways use.
    var need = new F64(), i;
    for (let fi = 0; fi < sources.length; fi++) {
        await pass(sources[fi].open, {
          way: function (id, tags, refs) {
            if (classify(tags) < 0) return;
            if (multi) {
              var f = wayFile.get(id);
              if (f !== undefined && f !== fi) return;
              wayFile.set(id, fi);
            }
            var r = refs();
            for (var k = 0; k < r.length; k++) {
              need.push(r[k]);
              if (need.n > 3 * maxNodes) fail('the extract has too many roads for this browser: pick a smaller extract');
            }
          }
        }, opts, prog(1, fi));
    }
    var ids = need.a.subarray(0, need.n).sort(), n = 0;
    for (i = 0; i < ids.length; i++) if (i === 0 || ids[i] !== ids[i - 1]) ids[n++] = ids[i];
    if (n > maxNodes) fail('the kept roads use ' + n + ' nodes, more than this page allows (' + maxNodes + '): pick a smaller extract');
    ids = new Float64Array(ids.subarray(0, n)); need = null;
    var lat = new Float64Array(n).fill(NaN), lon = new Float64Array(n).fill(NaN);

    // Pass 2: their positions, and the place names.
    var places = [], placeIds = multi ? new Set() : null;
    for (i = 0; i < sources.length; i++) {
      await pass(sources[i].open, {
        node: function (id, latN, lonN, tags) {
          var k = find(ids, n, id);
          // Later copies win, as in mapbake's table.
          if (k >= 0) { lat[k] = latN / 1e9; lon[k] = lonN / 1e9; }
          var name = isPlace(tags);
          if (name !== null) {
            if (multi) { if (placeIds.has(id)) return; placeIds.add(id); }
            places.push({ lat: latN / 1e9, lon: lonN / 1e9, name: name });
          }
        }
      }, opts, prog(2, i));
    }

    // Pass 3: the ways, cut to the area.
    var st = { payload: new Bytes(), records: 0, lines: 0, labels: 0 };
    var lo = [A.minLatE6 / 1e6, A.minLonE6 / 1e6], hi = [A.maxLatE6 / 1e6, A.maxLonE6 / 1e6];
    function grid(la, lo2) {
      var y = round((la * 1e6 - A.minLatE6) / step), x = round((lo2 * 1e6 - A.minLonE6) / step);
      return [Math.min(Math.max(x, 0), 65535), Math.min(Math.max(y, 0), 65535)];
    }
    for (let fi = 0; fi < sources.length; fi++) {
        await pass(sources[fi].open, {
          way: function (id, tags, refs) {
            var kind = classify(tags);
            if (kind < 0) return;
            if (multi && wayFile.get(id) !== fi) return;
            var r = refs(), pts = [];
            for (var k = 0; k < r.length; k++) {
              var j = find(ids, n, r[k]);
              if (j >= 0 && lat[j] === lat[j]) pts.push([lat[j], lon[j]]);
            }
            var run = [];
            var flush = function () {
              var d = [];
              for (var q = 0; q < run.length; q++) {
                var last = d[d.length - 1];
                if (!last || last[0] !== run[q][0] || last[1] !== run[q][1]) d.push(run[q]);
              }
              if (d.length >= 2) putLine(st, kind, d);
              run = [];
            };
            for (var s = 0; s + 1 < pts.length; s++) {
              var w0 = pts[s], w1 = pts[s + 1], t = clipParam(w0, w1, lo, hi);
              if (t) {
                var a0 = w0[0] + (w1[0] - w0[0]) * t[0], a1 = w0[1] + (w1[1] - w0[1]) * t[0];
                var b0 = w0[0] + (w1[0] - w0[0]) * t[1], b1 = w0[1] + (w1[1] - w0[1]) * t[1];
                run.push(grid(a0, a1)); run.push(grid(b0, b1));
                if (t[1] < 1) flush();
              } else flush();
            }
            flush();
          }
        }, opts, prog(3, fi));
    }

    for (i = 0; i < places.length; i++) {
      var pl = places[i];
      if (pl.lat < lo[0] || pl.lat > hi[0] || pl.lon < lo[1] || pl.lon > hi[1]) continue;
      addLabel(st, grid(pl.lat, pl.lon), asciiLabel(pl.name));
    }
    if (st.records === 0) fail('nothing from the extract falls inside the area');
    if (opts.credit) addLabel(st, [0, 0], asciiLabel(CREDIT));

    var f = new Bytes();
    f.put([0x4F, 0x37, 0x4D, 0x50, 1, 0, 0, 0]);
    [A.minLatE6, A.minLonE6, A.maxLatE6, A.maxLonE6].forEach(function (v) { f.u32(v >>> 0); });
    f.u32(step); f.u32(st.records); f.u32(st.payload.n);
    f.put(st.payload.b.subarray(0, st.payload.n));
    f.u32(crc32(f.b, f.n));
    return { bytes: f.bytes(), records: st.records, lines: st.lines, labels: st.labels, step: step, area: A, nodes: n };
  }

  function addLabel(st, xy, text) {
    if (!text.length) return;
    var body = new Bytes();
    body.u8(0); body.u16(xy[0]); body.u16(xy[1]); body.u8(text.length); body.put(text);
    putRecord(st.payload, REC_LABEL, body);
    st.records++; st.labels++;
  }

  // Size of an area on the ground, km (for the page).
  function areaKm(A) {
    var midLat = (A.minLatE6 + A.maxLatE6) / 2e6;
    var h = (A.maxLatE6 - A.minLatE6) / 1e6 * 111.195;
    var w = (A.maxLonE6 - A.minLonE6) / 1e6 * 111.195 * Math.cos(midLat * Math.PI / 180);
    return { widthKm: w, heightKm: h };
  }

  var api = { make: make, around: around, bbox: bbox, extractInfo: extractInfo, classify: classify, areaKm: areaKm, CREDIT: CREDIT };
  if (typeof module !== 'undefined' && module.exports) module.exports = api; else root.mapmake = api;
})(typeof self !== 'undefined' ? self : this);
