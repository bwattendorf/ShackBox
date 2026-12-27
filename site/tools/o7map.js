// Reader for the baked map files (docs/MAP_FORMAT.md) for the radio's Wi-Fi
// page. Same checks as crates/mapfile: a bad or cut file throws an Error and
// draws nothing. MIT. The map data is (c) OpenStreetMap contributors (ODbL).
(function (root) {
  'use strict';
  var KINDS = ['minor', 'major', 'highway', 'water'];

  var CRC = (function () {
    var t = new Uint32Array(256);
    for (var i = 0; i < 256; i++) {
      var c = i;
      for (var k = 0; k < 8; k++) c = (c & 1) ? (0xEDB88320 ^ (c >>> 1)) : (c >>> 1);
      t[i] = c >>> 0;
    }
    return t;
  })();

  function crc32(bytes, end) {
    var c = 0xFFFFFFFF;
    for (var i = 0; i < end; i++) c = CRC[(c ^ bytes[i]) & 0xFF] ^ (c >>> 8);
    return (c ^ 0xFFFFFFFF) >>> 0;
  }

  // buf: ArrayBuffer or Uint8Array. Returns {info, lines:[{kind,pts:[[x,y]..]}], labels:[{x,y,text}]}.
  function parse(buf) {
    var b = buf instanceof Uint8Array ? buf : new Uint8Array(buf);
    var dv = new DataView(b.buffer, b.byteOffset, b.byteLength);
    function fail(m) { throw new Error('map file: ' + m); }
    if (b.length < 40) fail('too short');
    if (String.fromCharCode(b[0], b[1], b[2], b[3]) !== 'O7MP') fail('not a map file');
    if (b[4] !== 1) fail('unknown version');
    if (b[5] || b[6] || b[7]) fail('bad header');
    var info = {
      minLat: dv.getInt32(8, true) / 1e6, minLon: dv.getInt32(12, true) / 1e6,
      maxLat: dv.getInt32(16, true) / 1e6, maxLon: dv.getInt32(20, true) / 1e6,
      stepE6: dv.getUint32(24, true), records: dv.getUint32(28, true), payload: dv.getUint32(32, true)
    };
    if (Math.abs(info.minLat) > 90 || Math.abs(info.maxLat) > 90 || Math.abs(info.minLon) > 180 ||
        Math.abs(info.maxLon) > 180 || info.minLat >= info.maxLat || info.minLon >= info.maxLon ||
        info.stepE6 < 1 || info.stepE6 > 100000) fail('bad header');
    if (b.length !== 36 + info.payload + 4) fail(b.length < 36 + info.payload + 4 ? 'cut short' : 'bad length');
    if (crc32(b, b.length - 4) !== dv.getUint32(b.length - 4, true)) fail('checksum');
    var lines = [], labels = [], at = 36, end = 36 + info.payload, seen = 0;
    while (at < end) {
      if (end - at < 3) fail('bad record');
      var type = b[at], len = dv.getUint16(at + 1, true);
      if (len > 1024 || at + 3 + len > end) fail('bad record');
      var p = at + 3, pe = p + len;
      if (type === 1) {
        if (len < 3 || b[p] > 3) fail('bad record');
        var kind = b[p], n = dv.getUint16(p + 1, true);
        if (n < 2 || n > 250) fail('bad record');
        p += 3;
        var pts = [], x = 0, y = 0;
        var num = function () {
          var v = 0;
          for (var s = 0; s < 35; s += 7) {
            if (p >= pe) fail('bad record');
            var c = b[p++];
            v += (c & 0x7F) * Math.pow(2, s);
            if (!(c & 0x80)) return v;
          }
          fail('bad record');
        };
        var zz = function (v) { return (v % 2 === 0) ? v / 2 : -(v + 1) / 2; };
        for (var i = 0; i < n; i++) {
          var a = num(), c2 = num();
          if (i === 0) { x = a; y = c2; } else { x += zz(a); y += zz(c2); }
          if (x < 0 || x > 65535 || y < 0 || y > 65535) fail('bad record');
          pts.push([x, y]);
        }
        if (p !== pe) fail('bad record');
        lines.push({ kind: KINDS[kind], pts: pts });
      } else if (type === 2) {
        if (len < 6) fail('bad record');
        var tl = b[p + 5];
        if (tl > 32 || len !== 6 + tl) fail('bad record');
        var text = '';
        for (var j = 0; j < tl; j++) text += String.fromCharCode(b[p + 6 + j]);
        labels.push({ x: dv.getUint16(p + 1, true), y: dv.getUint16(p + 3, true), text: text });
      }
      at += 3 + len;
      seen++;
    }
    if (seen !== info.records) fail('bad record count');
    return { info: info, lines: lines, labels: labels };
  }

  // Grid point to degrees.
  function toLatLon(info, x, y) {
    return [info.minLat + y * info.stepE6 / 1e6, info.minLon + x * info.stepE6 / 1e6];
  }

  var api = { parse: parse, crc32: crc32, toLatLon: toLatLon };
  if (typeof module !== 'undefined' && module.exports) module.exports = api; else root.o7map = api;
})(typeof self !== 'undefined' ? self : this);
