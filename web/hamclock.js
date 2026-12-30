// The pure parts of the HamClock web page (web/hamclock.html), testable in
// node (web/test/hamclock.test.js): the world map file reader, the sun's
// position and the day / grey line / night shading, the projection, great
// circle distance and bearing, station styles, and readers for NOAA SWPC's
// JSON (used only when the browser fetches SWPC itself). MIT.
//
// World map: \IC-705\WORLD.MAP, made by firmware/tools/mkworldmap.py from
// Natural Earth's public-domain 1:110m countries and lakes (layout in
// firmware/src/app/world_map.h, docs/HAMCLOCK_WEB.md).
// Sun: the low precision formulas for the Sun's position in the
// Astronomical Almanac (as published by the US Naval Observatory,
// "Approximate Solar Coordinates"; a US Government publication).
(function (root) {
  'use strict';
  var D2R = Math.PI / 180;

  var CRC = (function () {
    var t = new Uint32Array(256);
    for (var i = 0; i < 256; i++) {
      var c = i;
      for (var k = 0; k < 8; k++) c = (c & 1) ? (0xEDB88320 ^ (c >>> 1)) : (c >>> 1);
      t[i] = c >>> 0;
    }
    return t;
  })();
  function crc32(b, end) {
    var c = 0xFFFFFFFF;
    for (var i = 0; i < end; i++) c = CRC[(c ^ b[i]) & 0xFF] ^ (c >>> 8);
    return (c ^ 0xFFFFFFFF) >>> 0;
  }

  // WORLD.MAP: "SBWMAP1\n", u16 width 360, u16 height 180, u8 colours
  // (1..16), 3 zero bytes, the colours (R G B), then each row from the top
  // as runs that never cross a row end (high nibble colour, low nibble L:
  // L + 1 pixels when L < 15, else 16 + the next byte), then the CRC-32 of
  // everything before it. Returns {w, h, palette, px} or throws.
  var W = 360, H = 180;
  function parseWorldMap(buf) {
    var b = buf instanceof Uint8Array ? buf : new Uint8Array(buf);
    function fail(m) { throw new Error('world map: ' + m); }
    if (b.length < 16 + 3 + 4) fail('too short');
    if (String.fromCharCode.apply(null, b.subarray(0, 8)) !== 'SBWMAP1\n') fail('not a map file');
    var dv = new DataView(b.buffer, b.byteOffset, b.byteLength);
    if (dv.getUint16(8, true) !== W || dv.getUint16(10, true) !== H) fail('size');
    var n = b[12];
    if (n < 1 || n > 16 || b[13] || b[14] || b[15]) fail('palette');
    if (b.length < 16 + 3 * n + 4) fail('too short');
    if (crc32(b, b.length - 4) !== dv.getUint32(b.length - 4, true)) fail('checksum');
    var pal = [];
    for (var i = 0; i < n; i++) pal.push([b[16 + 3 * i], b[17 + 3 * i], b[18 + 3 * i]]);
    var px = new Uint8Array(W * H), at = 16 + 3 * n, end = b.length - 4;
    for (var y = 0; y < H; y++) {
      var x = 0;
      while (x < W) {
        if (at >= end) fail('data');
        var c = b[at] >> 4, l = b[at] & 15, run;
        at++;
        if (l < 15) run = l + 1;
        else { if (at >= end) fail('data'); run = 16 + b[at++]; }
        if (c >= n || x + run > W) fail('data');
        px.fill(c, y * W + x, y * W + x + run);
        x += run;
      }
    }
    if (at !== end) fail('data');
    return { w: W, h: H, palette: pal, px: px };
  }

  // The sun at a time (ms since 1970): declination (degrees), equation of
  // time (minutes) and the sub-solar point. The Astronomical Almanac's low
  // precision formulas (about 0.01 degree from 1950 to 2050).
  function sunAt(ms) {
    var n = ms / 864e5 + 2440587.5 - 2451545.0; // days from J2000.0
    var L = 280.460 + 0.9856474 * n, gm = (357.528 + 0.9856003 * n) * D2R;
    var lam = (L + 1.915 * Math.sin(gm) + 0.020 * Math.sin(2 * gm)) * D2R;
    var eps = (23.439 - 0.0000004 * n) * D2R;
    var ra = Math.atan2(Math.cos(eps) * Math.sin(lam), Math.cos(lam)) / D2R;
    var decl = Math.asin(Math.sin(eps) * Math.sin(lam)) / D2R;
    var eqDeg = (((L - ra) % 360) + 540) % 360 - 180; // mean minus apparent right ascension
    var hour = ((ms % 864e5) + 864e5) % 864e5 / 36e5;
    var lon = -15 * (hour - 12) - eqDeg;
    lon = (((lon + 180) % 360) + 360) % 360 - 180;
    return { decl: decl, eqt: eqDeg * 4, lat: decl, lon: lon };
  }

  // Sine of the sun's elevation at a place.
  function sinElev(lat, lon, sun) {
    var p = lat * D2R, dcl = sun.decl * D2R;
    return Math.sin(p) * Math.sin(dcl) + Math.cos(p) * Math.cos(dcl) * Math.cos((lon - sun.lon) * D2R);
  }

  // How dark to draw a place, 0 (day) to NIGHT (sun 12 degrees or more
  // below the horizon), rising through civil and nautical twilight.
  var NIGHT = 0.62, S6 = Math.sin(-6 * D2R), S12 = Math.sin(-12 * D2R);
  function nightAlpha(s) {
    if (s >= 0) return 0;
    if (s <= S12) return NIGHT;
    if (s >= S6) return 0.35 * s / S6;
    return 0.35 + (NIGHT - 0.35) * (s - S6) / (S12 - S6);
  }
  // In the grey line: the sun within 6 degrees of the horizon either side.
  function inGreyLine(s) { return s > S6 && s < -S6; }

  // The largest 2:1 rectangle centred in w x h.
  function fitRect(w, h) {
    var mw = Math.min(w, 2 * h), mh = mw / 2;
    return { x: (w - mw) / 2, y: (h - mh) / 2, w: mw, h: mh };
  }

  // Equirectangular, the map's middle at longitude c.
  function project(lat, lon, r, c) {
    var dx = ((lon - (c || 0) + 540) % 360 + 360) % 360 / 360; // 0..1 from the left edge (c - 180)
    return [r.x + dx * r.w, r.y + (90 - lat) / 180 * r.h];
  }

  // Great circle distance (km, mean Earth radius 6371 km) and initial
  // bearing (degrees true) from a to b ({lat, lon}).
  function greatCircle(a, b) {
    var p1 = a.lat * D2R, p2 = b.lat * D2R, dl = (b.lon - a.lon) * D2R;
    var h = Math.pow(Math.sin((p2 - p1) / 2), 2) + Math.cos(p1) * Math.cos(p2) * Math.pow(Math.sin(dl / 2), 2);
    var km = 2 * 6371 * Math.asin(Math.min(1, Math.sqrt(h)));
    var brg = Math.atan2(Math.sin(dl) * Math.cos(p2), Math.cos(p1) * Math.sin(p2) - Math.sin(p1) * Math.cos(p2) * Math.cos(dl)) / D2R;
    return { km: km, deg: (brg + 360) % 360 };
  }

  var SRC_COLOUR = { FT8: '#4aa3ff', FT4: '#3fd0d0', WSPR: '#e070e0', APRS: '#6fdc6f', DV: '#ffa040' };
  var HOTSPOT_COLOUR = '#ff6f9f';
  var EXPIRE = 3600, FADE = 900;
  // How strongly to draw something by its age: the radio's "fade" (percent,
  // crates/hamclock/src/fade.rs) when it sent one, else the same rule here
  // (full for 15 minutes, to a quarter at an hour); null once an hour old.
  function fadeAlpha(s) {
    if (!s || !(s.age >= 0) || s.age >= EXPIRE) return null;
    if (typeof s.fade === 'number' && s.fade >= 0 && s.fade <= 100) return s.fade / 100;
    return s.age <= FADE ? 1 : 1 - 0.75 * (s.age - FADE) / (EXPIRE - FADE);
  }
  // How to draw a station: colour by source, shape by how its place is
  // known (pos: filled dot, grid: filled square, prefix: hollow ring),
  // fading after 15 minutes to a quarter at an hour, then not drawn.
  function stationStyle(s) {
    var a = fadeAlpha(s);
    if (a == null) return null;
    return { colour: SRC_COLOUR[s.src] || '#ccc', shape: s.fix === 'pos' ? 'dot' : s.fix === 'prefix' ? 'ring' : 'square', alpha: a };
  }
  // A hotspot caller on the map: a diamond (hollow when the place is only
  // approximate); null when it has no place or is gone.
  function callerStyle(c) {
    var a = fadeAlpha(c);
    if (a == null || typeof c.lat !== 'number' || typeof c.lon !== 'number') return null;
    return { colour: HOTSPOT_COLOUR, shape: c.approx ? 'diamond-ring' : 'diamond', alpha: a };
  }

  // --- the radio's documents (docs/HAMCLOCK_ENDPOINTS.md) -------------
  // Each must be an object of version 1 with its list; anything else is
  // refused (the page then shows "no data" for that part, never junk).
  var LISTS = { feed: 'stations', hotspot: 'callers', space: 'bands', heard: 'spots' };
  function checkDoc(j, kind) {
    if (!j || typeof j !== 'object' || Array.isArray(j) || j.v !== 1) throw new Error(kind + ': not a version 1 document');
    var k = LISTS[kind];
    if (kind === 'space') {
      if (!j.bands || !Array.isArray(j.bands.groups)) throw new Error('space: no band groups');
    } else if (!Array.isArray(j[k])) throw new Error(kind + ': no ' + k);
    return j;
  }
  function parseDoc(text, kind) { return checkDoc(JSON.parse(text), kind); }

  // Polling with back-off: the normal period while the radio answers,
  // doubling with each failure in a row up to 5 minutes.
  function nextDelay(base, fails) {
    return Math.min(300000, base * Math.pow(2, Math.min(Math.max(fails | 0, 0), 8)));
  }

  // Is it day (the sun above the horizon) at a place at a time; null
  // without a place.
  function isDayAt(own, ms) {
    if (!own || typeof own.lat !== 'number' || typeof own.lon !== 'number') return null;
    return sinElev(own.lat, own.lon, sunAt(ms)) > 0;
  }

  // Band conditions: a cell's text and class. The estimate's words, or
  // "Heard" when a decoder heard stations on those bands lately (shown in
  // the column for the time of day it is now at the operator's position).
  var COND = {
    good: { text: 'Good', cls: 'good' }, fair: { text: 'Fair', cls: 'fair' }, poor: { text: 'Poor', cls: 'poor' },
    unknown: { text: '?', cls: 'unknown' }
  };
  function condCell(v) { return COND[v] || COND.unknown; }
  function bandRows(space, isDay) {
    var gs = (space && space.bands && space.bands.groups) || [];
    return gs.map(function (g) {
      var row = { band: String(g.band || ''), day: condCell(g.day), night: condCell(g.night), now: isDay === true ? 'day' : isDay === false ? 'night' : null,
        heard: g.heard > 0 ? g.heard : 0, heardAge: g.heard > 0 && g.heard_age >= 0 ? g.heard_age : null };
      if (row.heard && row.now) row[row.now] = { text: 'Heard', cls: 'heard' };
      return row;
    });
  }

  // Solar panel tiles: value text and a level in words (and a class for
  // the colour), marked old when the value is more than a day (flux: three
  // days) behind the radio's UTC.
  function level(k, v) {
    if (k === 'sfi') return v >= 150 ? ['high', 'good'] : v >= 90 ? ['moderate', 'fair'] : ['low', 'poor'];
    if (k === 'kp') return v >= 5 ? ['storm', 'poor'] : v >= 4 ? ['active', 'fair'] : ['quiet', 'good'];
    if (k === 'a') return v >= 30 ? ['storm', 'poor'] : v >= 16 ? ['active', 'fair'] : v >= 8 ? ['unsettled', 'fair'] : ['quiet', 'good'];
    if (k === 'scale') return v >= 3 ? ['strong', 'poor'] : v >= 1 ? ['minor', 'fair'] : ['none', 'good'];
    return ['', ''];
  }
  function solarTiles(sp, nowSec) {
    var out = [];
    if (!sp) return out;
    var old = function (t, max) { return !!(t && nowSec && nowSec - t > max); };
    if (typeof sp.sfi === 'number') out.push({ k: 'SFI', v: String(Math.round(sp.sfi)), lvl: level('sfi', sp.sfi), old: old(sp.sfi_t, 3 * 86400) });
    if (typeof sp.kp === 'number') out.push({ k: 'Kp', v: sp.kp.toFixed(1), lvl: level('kp', sp.kp), old: old(sp.kp_t, 86400) });
    if (typeof sp.a === 'number') out.push({ k: 'A', v: String(sp.a), lvl: level('a', sp.a), old: old(sp.a_t, 86400) });
    if (typeof sp.ssn === 'number') out.push({ k: 'SSN', v: String(sp.ssn), lvl: ['', ''], old: old(sp.ssn_t, 3 * 86400) });
    if (typeof sp.xray === 'string' && /^[ABCMX]\d+\.\d$/.test(sp.xray)) out.push({ k: 'X-ray', v: sp.xray, lvl: ['', ''], old: old(sp.xray_t, 86400) });
    var sc = sp.scales;
    if (sc) ['r', 's', 'g'].forEach(function (x) {
      if (typeof sc[x] === 'number') out.push({ k: x.toUpperCase(), v: x.toUpperCase() + sc[x], lvl: level('scale', sc[x]), old: old(sc.t, 86400) });
    });
    return out;
  }
  // The line under the tiles: why there is no (fresh) data, else where it
  // came from and how old it is.
  function spaceLine(sp) {
    if (!sp) return { text: 'No space weather from the radio', warn: true };
    if (sp.why_text) return { text: String(sp.why_text) + (sp.ok && sp.age >= 0 ? ' (data ' + fmtAge(sp.age) + ' old)' : ''), warn: true };
    return { text: 'NOAA SWPC' + (sp.age >= 0 ? ', fetched ' + fmtAge(sp.age) + ' ago' : ''), warn: false };
  }

  // Who heard our own call (heard.json), newest first as sent: the age at
  // @nowSec, drawn less strongly over two hours, then gone; no age: faint.
  var HEARD_COLOUR = '#ffe84a', HEARD_EXPIRE = 7200;
  function heardRows(h, nowSec) {
    var now = nowSec || (h && h.asof) || 0, out = [];
    ((h && h.spots) || []).forEach(function (s) {
      if (!s || typeof s.lat !== 'number' || typeof s.lon !== 'number') return;
      var age = typeof s.t === 'number' && now ? Math.max(0, now - s.t) : null;
      if (age != null && age >= HEARD_EXPIRE) return;
      out.push({ call: String(s.call), grid: String(s.grid || ''), band: String(s.band || ''), src: String(s.src || ''),
        snr: typeof s.snr === 'number' ? s.snr : null, km: +s.km || 0, deg: +s.deg || 0, lat: s.lat, lon: s.lon,
        age: age, alpha: age == null ? 0.4 : 1 - 0.7 * age / HEARD_EXPIRE });
    });
    return out;
  }
  function heardLine(h, rows) {
    if (!h) return 'No reports from the radio.';
    if (h.state === 'off') return 'Off: SET > Function > Heard Map on the radio turns it on.';
    if (rows.length) return '';
    return h.state === 'waiting' ? 'The radio is waiting for Wi-Fi, your call sign or the time.' : 'Nobody has reported hearing you in the last two hours.';
  }
  // Points along the short great circle from a to b, for a line on the map.
  function pathPoints(a, b, n) {
    function v(p) { var la = p.lat * D2R, lo = p.lon * D2R; return [Math.cos(la) * Math.cos(lo), Math.cos(la) * Math.sin(lo), Math.sin(la)]; }
    var p = v(a), q = v(b), d = Math.acos(Math.max(-1, Math.min(1, p[0] * q[0] + p[1] * q[1] + p[2] * q[2]))), out = [];
    if (d < 1e-6 || Math.PI - d < 1e-6) return [{ lat: a.lat, lon: a.lon }, { lat: b.lat, lon: b.lon }];
    for (var i = 0; i <= n; i++) {
      var s = Math.sin(d * (1 - i / n)) / Math.sin(d), t = Math.sin(d * i / n) / Math.sin(d);
      var x = s * p[0] + t * q[0], y = s * p[1] + t * q[1], z = s * p[2] + t * q[2];
      out.push({ lat: Math.atan2(z, Math.sqrt(x * x + y * y)) / D2R, lon: Math.atan2(y, x) / D2R });
    }
    return out;
  }

  // Hotspot list rows, newest first as sent, gone ones left out.
  function hotspotRows(h) {
    return ((h && h.callers) || []).filter(function (c) { return fadeAlpha(c) != null; }).map(function (c) {
      var where = c.tg ? 'TG ' + c.tg : c.room ? String(c.room) : '';
      var place = c.grid ? c.grid : c.fix === 'prefix' ? '(prefix)' : typeof c.lat === 'number' ? '' : '-';
      return { call: String(c.call), mode: String(c.mode || ''), dir: c.dir === 'rf' ? 'RF' : 'Net', where: where, place: place,
        approx: !!c.approx, age: c.age, alpha: fadeAlpha(c) };
    });
  }

  function fmtAge(s) {
    if (s < 60) return Math.round(s) + ' s';
    if (s < 3600) return Math.round(s / 60) + ' min';
    return (s / 3600).toFixed(1) + ' h';
  }

  // "2026-12-17T21:00:00" (optionally Z, fraction, space) as ms; NaN otherwise.
  function tagMs(t) {
    var m = /^(\d{4})-(\d\d)-(\d\d)[T ](\d\d):(\d\d)(?::(\d\d)(?:\.\d+)?)?Z?$/.exec(t || '');
    return m ? Date.UTC(+m[1], +m[2] - 1, +m[3], +m[4], +m[5], +(m[6] || 0)) : NaN;
  }
  function newest(rows, get) {
    var best = null;
    rows.forEach(function (r) {
      var v = get(r);
      if (v && isFinite(v.t) && isFinite(v.v) && (!best || v.t >= best.t)) best = v;
    });
    return best;
  }
  // SWPC noaa-planetary-k-index.json: objects, or rows under a header row.
  function kpLatest(j) {
    if (!Array.isArray(j)) return null;
    var cols = null;
    return newest(j, function (r) {
      if (Array.isArray(r)) {
        if (!cols) { cols = { t: r.indexOf('time_tag'), k: r.indexOf('Kp') }; return null; }
        r = { time_tag: r[cols.t], Kp: r[cols.k] };
      }
      var k = parseFloat(r && r.Kp);
      return k >= 0 && k <= 9 ? { v: k, t: tagMs(r.time_tag) } : null;
    });
  }
  // SWPC f107_cm_flux.json.
  function f107Latest(j) {
    if (!Array.isArray(j)) return null;
    return newest(j, function (r) {
      if (!r || (r.frequency != null && +r.frequency !== 2800)) return null;
      var f = +r.flux;
      return f > 0 ? { v: f, t: tagMs(r.time_tag) } : null;
    });
  }
  // A long-band flux (W/m^2) as a class: A/B/C/M/X and one decimal, the
  // decimal rounded down as the class letters are.
  function xrayClass(f) {
    if (!(f >= 0)) return null;
    var cls = [['X', 1e-4], ['M', 1e-5], ['C', 1e-6], ['B', 1e-7], ['A', 1e-8]];
    for (var i = 0; i < cls.length; i++) {
      if (f >= cls[i][1] || i === cls.length - 1) {
        var tenths = Math.floor(f / cls[i][1] * 10 + 1e-9);
        return cls[i][0] + Math.floor(tenths / 10) + '.' + (tenths % 10);
      }
    }
    return null;
  }
  // SWPC xrays-6-hour.json: the newest 0.1-0.8 nm flux.
  function xrayLatest(j) {
    if (!Array.isArray(j)) return null;
    var b = newest(j, function (r) {
      return r && r.energy === '0.1-0.8nm' && r.flux >= 0 ? { v: r.flux, t: tagMs(r.time_tag) } : null;
    });
    return b ? { v: xrayClass(b.v), t: b.t } : null;
  }

  var api = {
    parseWorldMap: parseWorldMap, crc32: crc32, sunAt: sunAt, sinElev: sinElev, nightAlpha: nightAlpha,
    inGreyLine: inGreyLine, fitRect: fitRect, project: project, greatCircle: greatCircle,
    stationStyle: stationStyle, fadeAlpha: fadeAlpha, callerStyle: callerStyle, checkDoc: checkDoc, parseDoc: parseDoc,
    nextDelay: nextDelay, isDayAt: isDayAt, bandRows: bandRows, condCell: condCell, solarTiles: solarTiles, spaceLine: spaceLine,
    hotspotRows: hotspotRows, heardRows: heardRows, heardLine: heardLine, pathPoints: pathPoints, HEARD_COLOUR: HEARD_COLOUR, HOTSPOT_COLOUR: HOTSPOT_COLOUR, fmtAge: fmtAge, tagMs: tagMs, kpLatest: kpLatest, f107Latest: f107Latest,
    xrayClass: xrayClass, xrayLatest: xrayLatest, SRC_COLOUR: SRC_COLOUR, EXPIRE: EXPIRE, NIGHT: NIGHT
  };
  if (typeof module !== 'undefined' && module.exports) module.exports = api; else root.hamclock = api;
})(typeof self !== 'undefined' ? self : this);
