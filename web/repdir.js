// Repeater directory files in the browser: a club's list in PDF or text, and
// Google Earth files (KML, KMZ, or a ZIP of them, one folder a state). Read
// into plain entries that codeplug.js makes FM channels of. Nothing is sent
// anywhere, and no directory comes with ShackBox: the files are the owner's.
//
// What a directory's lines look like was learned from Codeplugger's
// importers (James Dawdy, KQ9I, MIT: docs/PROVENANCE.md). They read five
// clubs' PDFs, one pattern each; this reads any list whose lines hold an
// output frequency and a call sign. PDF: ISO 32000-1; ZIP: PKWARE's APPNOTE.
(function (root) {
  'use strict';

  var MAX_FILE = 80e6, MAX_OUT = 300e6, MAX_REPS = 60000;
  function Bad(m) { this.message = m; }
  function bad(m) { throw new Bad(m); }

  // ---------------------------------------------------------------- one line
  // [from, to, usual offset] in Hz: the bands the radio works that have repeaters
  var BANDS = [[28e6, 29.7e6, 100e3], [50e6, 54e6, 0], [144e6, 148e6, 600e3], [420e6, 450e6, 5e6]];
  var CTCSS = [670, 693, 719, 744, 770, 797, 825, 854, 885, 915, 948, 974, 1000, 1035, 1072, 1109, 1148, 1188, 1230, 1273,
    1318, 1365, 1413, 1462, 1514, 1567, 1598, 1622, 1655, 1679, 1713, 1738, 1773, 1799, 1835, 1862, 1899, 1928, 1966, 1995,
    2035, 2065, 2107, 2181, 2257, 2291, 2336, 2418, 2503, 2541];
  var DIGITAL = /\b(dmr|mototrbo|d-?star|p-?25|fusion|c4fm|ysf|nxdn|m17|wires|aprs|pkt|packet|atv|ntsc|dgtl|digital|cc ?\d{1,2})\b/i;
  function bandOf(hz) { for (var i = 0; i < BANDS.length; i++) if (hz >= BANDS[i][0] && hz < BANDS[i][1]) return BANDS[i]; return null; }
  // "147.03000+": [Hz, sign]. Two decimals or more: one decimal is a tone.
  function freqOf(t) {
    var m = /^\(?(\d{2,3})\.(\d{2,6})([-+sS]?)[),;*]*$/.exec(t);
    return m ? [parseInt(m[1], 10) * 1e6 + parseInt((m[2] + '00000').slice(0, 6), 10), m[3].toLowerCase()] : null;
  }
  // a tone as the code plug writes it: "103.5", "D023N"; '' when it is none
  function toneOf(t, bare) {
    var m = /^(?:PL|CTCSS|TSQL|T)?[:=]?(\d{2,3})(?:\.(\d))?(?:Hz)?[,;)]?$/i.exec(t);
    if (m && (m[2] !== undefined || bare)) {
      var d = parseInt(m[1], 10) * 10 + (m[2] ? +m[2] : 0);
      if (CTCSS.indexOf(d) >= 0) return Math.floor(d / 10) + '.' + d % 10;
    }
    m = /^(?:DCS|DPL|D)[:=]?([0-7]{2,3})N?$/i.exec(t);
    return m ? 'D' + ('00' + m[1]).slice(-3) + 'N' : '';
  }
  function callOf(t) {
    t = t.replace(/^[^A-Z0-9]+|[^A-Z0-9]+$/g, '').replace(/[/-](R|RPT|[A-Z])$/, '');
    return /^(?:[A-Z]{1,2}|[2-9][A-Z])\d{1,2}[A-Z]{1,4}$/.test(t) && !/^[A-R]{2}\d\d[A-X]{2}$/.test(t) ? t : '';
  }
  function titled(s) {
    return /[a-z]/.test(s) ? s : s.toLowerCase().replace(/(^|[^a-z'])([a-z])/g, function (_, a, b) { return a + b.toUpperCase(); });
  }
  // The input when the list gives none: the ARRL band plans' usual ones.
  function usualInput(rx) {
    if (rx >= 144e6 && rx < 148e6) {
      if ((rx >= 145.1e6 && rx <= 145.5e6) || (rx >= 146.6e6 && rx < 147e6)) return rx - 600e3;
      if (rx >= 147e6 && rx < 147.6e6) return rx + 600e3;
    }
    if (rx >= 440e6 && rx < 445e6) return rx + 5e6;
    if (rx >= 445e6 && rx < 450e6) return rx - 5e6;
    return 0;
  }
  // One entry. {rep} or {why}: 'none' (no frequency in it), 'digital',
  // 'closed', 'simplex', 'band', 'unread'. swap: the list has the input first.
  function entry(line, swap, call0) {
    var t = line.split(/\s+/).filter(Boolean), at = -1, f = null, i;
    for (i = 0; i < t.length && at < 0; i++) if ((f = freqOf(t[i]))) at = i;
    if (at < 0) return { why: 'none' };
    var rx = f[0], sign = f[1], tx = 0, j = at + 1, b = bandOf(rx);
    if (!b) return { why: rx >= 28e6 ? 'band' : 'none' };
    if (sign === '' && /^(\+|-|\+\/-)$/.test(t[j] || '')) { sign = t[j].slice(-1); if (t[j] === '+/-') sign = ''; j++; }
    var g = freqOf(t[j] || '');
    if (g && bandOf(g[0]) === b) { tx = g[0]; j++; }
    if (tx && swap) { var x = rx; rx = tx; tx = x; }
    var tone = '', toneAt = -1, call = call0 || '', callAt = -1;
    for (i = j; i < t.length && tone === ''; i++) {
      tone = toneOf(t[i], i <= j + 1);
      if (tone === '' && /^(DCS|DPL|PL|CTCSS|Tone:?)$/i.test(t[i]) && t[i + 1]) {
        tone = toneOf((/^D/i.test(t[i]) ? 'D' : '') + t[i + 1], true);
        if (tone) i++;
      }
      if (tone !== '') toneAt = i;
    }
    for (i = j; i < t.length && call === ''; i++) if (i !== toneAt && (call = callOf(t[i]))) callAt = i;
    for (i = 0; i < at && call === ''; i++) if ((call = callOf(t[i]))) callAt = i;
    if (call === '') return { why: 'unread' };
    // a second repeater on the line (a list in two columns): do not guess
    for (i = j; i < t.length; i++) {
      var h = freqOf(t[i]);
      if (h && bandOf(h[0]) && t.slice(i + 1).some(function (w) { return callOf(w) && callOf(w) !== call; })) return { why: 'unread' };
    }
    if (DIGITAL.test(line) && !/\b(analog|mixed)\b/i.test(line)) return { why: 'digital' };
    if (/\bclosed\b/i.test(line)) return { why: 'closed' };
    if (sign === 's' || tx === rx || /\bsimplex\b/i.test(line)) return { why: 'simplex' };
    var note = '';
    if (!tx && sign && b[2]) tx = sign === '+' ? rx + b[2] : rx - b[2];
    else if (!tx) { tx = sign ? 0 : usualInput(rx); note = tx ? 'usual offset assumed' : 'no input in the list'; }
    if (tx && bandOf(tx) !== b) { tx = 0; note = 'no input in the list'; }
    // where: before the frequency, else up to the call sign, else after it
    var w = t.slice(0, at).filter(function (s, k) { return k !== callAt && !/^\d+$/.test(s); });
    if (w.length > 1 && /^[A-Z]{2}$/.test(w[w.length - 1])) w.pop();
    if (!w.length && callAt > j) {
      w = t.slice(Math.max(j, toneAt < callAt ? toneAt + 1 : j), callAt)
        .filter(function (s) { return !/^([A-R]{2}\d\d([a-x]{2})?|N\/A|none|CSQ|\d+)$/i.test(s); });
    }
    if (!w.length && callAt >= j) {
      w = t.slice(callAt + 1);
      for (i = 0; i < w.length; i++) if (/^[A-Z]{2}$/.test(w[i])) break;
      w = w.slice(0, i < w.length ? i : 2);
    }
    var city = titled(w.join(' ').split(',')[0].replace(/[^\x20-\x7e]/g, '').trim());
    return { rep: { call: call, city: city, rx: rx, tx: tx, tone: tone, lat: null, lon: null, note: note } };
  }
  function newList(title) {
    return { title: title, reps: [], left: { digital: 0, closed: 0, simplex: 0, band: 0, offair: 0, unread: 0 }, unread: [] };
  }
  function put(out, r, text, line, area) {
    if (r.rep) {
      if (out.reps.length >= MAX_REPS) bad('too many repeaters');
      r.rep.line = line; r.rep.area = area; out.reps.push(r.rep);
    } else if (r.why !== 'none') {
      out.left[r.why]++;
      if (r.why === 'unread' && out.unread.length < 20) out.unread.push(text.trim().slice(0, 120));
    }
  }
  function list(text, title, out) {
    out = out || newList(title);
    var swap = false;
    text.split(/\r\n|\r|\n/).forEach(function (l, k) {
      l = l.slice(0, 1000).replace(/[,;|"\t]+/g, ' ');
      var h = l.toLowerCase(), a = h.search(/\binput\b/), b = h.search(/\boutput\b/);
      if (a >= 0 && b >= 0 && !/\d\.\d/.test(h)) swap = a < b;
      put(out, entry(l, swap), l, k + 1, title);
    });
    return out;
  }

  // ---------------------------------------------------------------- KML
  function plain(s) {
    s = s.replace(/<!\[CDATA\[|\]\]>/g, ' ');
    var tags = function (v) { return v.replace(/<[^<>]*>/g, ' '); };
    s = tags(s).replace(/&(lt|gt|quot|apos|nbsp|#\d{1,6}|amp);/g, function (_, e) {
      if (e[0] === '#') { var c = +e.slice(1); return c >= 32 && c < 0xFFFF ? String.fromCharCode(c) : ' '; }
      return { lt: '<', gt: '>', quot: '"', apos: "'", nbsp: ' ', amp: '&' }[e];
    });
    return tags(s).replace(/\s+/g, ' ').trim();
  }
  function inner(s, tag) {
    var a = s.indexOf('<' + tag), b = a < 0 ? -1 : s.indexOf('>', a), c = b < 0 ? -1 : s.indexOf('</' + tag + '>', b);
    return c < 0 ? '' : s.slice(b + 1, c);
  }
  function areaOf(name) {      // "Iowa/2 Meters/Iowa 2M.kml", "Iowa 70CM.kml"
    var p = name.split('/');
    var s = p.length > 2 ? p[p.length - 3] : p[p.length - 1].replace(/\.[a-z]+$/i, '');
    return s.replace(/[ _-]*(2 ?M(eters?)?|70 ?CM|70 Centimeters|6 ?M|10 ?M)$/i, '').trim() || 'Repeaters';
  }
  function kml(text, name, out) {
    out = out || newList(name);
    var area = areaOf(name), pos = 0, n = 0;
    for (;;) {
      var a = text.indexOf('<Placemark', pos), z = a < 0 ? -1 : text.indexOf('</Placemark>', a);
      if (z < 0) return out;
      pos = z + 12; n++;
      var pm = text.slice(a, Math.min(z, a + 20000)), what = plain(inner(pm, 'name')), d = plain(inner(pm, 'description'));
      var words = what.split(' '), call = '';
      for (var i = 0; i < words.length && !call; i++) call = callOf(words[i]);
      var r = entry(d, false, call);
      if (r.why === 'none') r = entry(what + ' ' + d, false, call);
      if (r.rep && /\bon-?air\s*:?\s*no\b/i.test(d)) r = { why: 'offair' };
      if (r.rep) {
        r.rep.city = r.rep.city.split(' ').slice(0, 4).join(' ');
        var c = inner(pm, 'coordinates').trim().split(/[\s,]+/), lo = parseFloat(c[0]), la = parseFloat(c[1]);
        if (Math.abs(la) <= 90 && Math.abs(lo) <= 180 && (la || lo)) { r.rep.lat = la; r.rep.lon = lo; }
      }
      put(out, r, what + ' ' + d, n, area);
    }
  }

  // ---------------------------------------------------------------- packed data
  function str(bytes, a, b) {
    var out = [];
    for (var i = a || 0, e = b === undefined ? bytes.length : b; i < e; i += 8192)
      out.push(String.fromCharCode.apply(null, bytes.subarray(i, Math.min(e, i + 8192))));
    return out.join('');
  }
  function utf8(bytes) { return new TextDecoder('utf-8').decode(bytes); }
  // What comes out before a fault is kept: PDFs often have a byte too many.
  function inflate(bytes, kind, budget) {
    var ds = new DecompressionStream(kind), w = ds.writable.getWriter(), r = ds.readable.getReader(), got = [], n = 0;
    w.write(bytes).catch(function () {});
    w.close().catch(function () {});
    function step() {
      return r.read().then(function (x) {
        if (x.done) return;
        n += x.value.length; budget.left -= x.value.length;
        if (budget.left < 0) { r.cancel().catch(function () {}); bad('the file unpacks to too much'); }
        got.push(x.value);
        return step();
      }, function () {});
    }
    return step().then(function () {
      var all = new Uint8Array(n), at = 0;
      got.forEach(function (g) { all.set(g, at); at += g.length; });
      return all;
    });
  }
  function unzip(b, want, budget) {      // [{name, bytes}] of the entries want(name) says yes to
    var v = new DataView(b.buffer, b.byteOffset, b.byteLength), e = b.length - 22, stop = Math.max(0, e - 65535);
    while (e >= stop && v.getUint32(e, true) !== 0x06054b50) e--;
    if (e < stop) bad('a damaged ZIP file');
    var n = v.getUint16(e + 10, true), at = v.getUint32(e + 16, true), jobs = [];
    for (var i = 0; i < n; i++) {
      if (at + 46 > b.length || v.getUint32(at, true) !== 0x02014b50) bad('a damaged ZIP file');
      var how = v.getUint16(at + 10, true), size = v.getUint32(at + 20, true), nl = v.getUint16(at + 28, true);
      var off = v.getUint32(at + 42, true), name = utf8(b.subarray(at + 46, at + 46 + nl));
      if (want(name)) {
        if (off + 30 > b.length || v.getUint32(off, true) !== 0x04034b50) bad('a damaged ZIP file');
        var from = off + 30 + v.getUint16(off + 26, true) + v.getUint16(off + 28, true);
        if (from + size > b.length || (how !== 0 && how !== 8) || (v.getUint16(at + 8, true) & 1)) bad('a ZIP file this page cannot open');
        jobs.push({ name: name, how: how, raw: b.subarray(from, from + size) });
      }
      at += 46 + nl + v.getUint16(at + 30, true) + v.getUint16(at + 32, true);
    }
    return jobs.reduce(function (p, j) {
      return p.then(function (all) {
        return (j.how ? inflate(j.raw, 'deflate-raw', budget) : Promise.resolve(j.raw))
          .then(function (d) { all.push({ name: j.name, bytes: d }); return all; });
      });
    }, Promise.resolve([]));
  }

  // ---------------------------------------------------------------- PDF
  // Values: numbers, arrays, {n: name}, {s: string}, {r: object number},
  // {d: dictionary}, {k: keyword}; undefined at the end.
  function Lex(s, pos, refs) { this.s = s; this.p = pos || 0; this.refs = refs; this.deep = 0; }
  var WS = /[\0\t\n\f\r ]/, DELIM = /[\0\t\n\f\r ()<>[\]{}/%]/;
  Lex.prototype.skip = function () {
    var s = this.s;
    for (;;) {
      var c = s[this.p];
      if (c === undefined) return;
      if (c === '%') { while (this.p < s.length && s[this.p] !== '\n' && s[this.p] !== '\r') this.p++; }
      else if (WS.test(c)) this.p++;
      else return;
    }
  };
  Lex.prototype.word = function () {
    var a = this.p;
    while (this.p < this.s.length && !DELIM.test(this.s[this.p])) this.p++;
    return this.s.slice(a, this.p);
  };
  Lex.prototype.value = function () {
    this.skip();
    var s = this.s, c = s[this.p], out, v;
    if (c === undefined) return undefined;
    if (c === '/') { this.p++; return { n: this.word().replace(/#([0-9a-f]{2})/gi, function (_, h) { return String.fromCharCode(parseInt(h, 16)); }) }; }
    if (c === '(') return { s: this.str() };
    if (c === '<' && s[this.p + 1] !== '<') {
      var e = s.indexOf('>', this.p), h = s.slice(this.p + 1, e < 0 ? s.length : e).replace(/[^0-9a-fA-F]/g, '');
      this.p = e < 0 ? s.length : e + 1;
      for (out = '', v = 0; v < h.length; v += 2) out += String.fromCharCode(parseInt((h.slice(v, v + 2) + '0').slice(0, 2), 16));
      return { s: out };
    }
    if (c === '[' || c === '<') {
      if (++this.deep > 40) bad('a damaged PDF file');
      this.p += c === '[' ? 1 : 2;
      out = [];
      while ((v = this.value()) !== undefined && v.k !== (c === '[' ? ']' : '>>')) out.push(v);
      this.deep--;
      if (c === '[') return out;
      var d = Object.create(null);
      for (v = 0; v + 1 < out.length; v += 2) if (out[v].n !== undefined) d[out[v].n] = out[v + 1]; else v--;
      return { d: d };
    }
    if (c === '>' && s[this.p + 1] === '>') { this.p += 2; return { k: '>>' }; }
    if (DELIM.test(c)) { this.p++; return { k: c }; }
    var w = this.word();
    if (!/^[-+]?(\d+\.?\d*|\.\d+)$/.test(w)) return { k: w };
    if (this.refs && /^\d+$/.test(w)) {
      var m = /^[\0\t\n\f\r ]{1,4}\d{1,5}[\0\t\n\f\r ]{1,4}R(?![A-Za-z0-9])/.exec(s.slice(this.p, this.p + 16));
      if (m) { this.p += m[0].length; return { r: +w }; }
    }
    return parseFloat(w);
  };
  Lex.prototype.str = function () {
    var s = this.s, deep = 0, out = '';
    for (this.p++; this.p < s.length; this.p++) {
      var c = s[this.p];
      if (c === '\\') {
        c = s[++this.p];
        var o = /^[0-7]{1,3}/.exec(s.slice(this.p, this.p + 3));
        if (o) { out += String.fromCharCode(parseInt(o[0], 8) & 255); this.p += o[0].length - 1; }
        else if (c === '\r') { if (s[this.p + 1] === '\n') this.p++; }
        else if (c !== '\n' && c !== undefined) out += { n: '\n', r: '\r', t: '\t', b: '\b', f: '\f' }[c] || c;
      } else if (c === ')' && deep-- === 0) { this.p++; return out; }
      else { if (c === '(') deep++; out += c; }
    }
    return out;
  };

  function Pdf(bytes, budget) { this.b = bytes; this.s = str(bytes); this.o = new Map(); this.budget = budget; this.root = null; }
  Pdf.prototype.get = function (v) { for (var i = 0; v && v.r !== undefined && i < 20; i++) v = this.o.get(v.r); return v; };
  Pdf.prototype.key = function (v, k) { v = this.get(v); return v && v.d ? this.get(v.d[k]) : undefined; };
  Pdf.prototype.name = function (v, k) { v = this.key(v, k); return v && v.n; };
  Pdf.prototype.scan = async function () {
    var s = this.s, p = 0, packed = [], me = this, a;
    var root = function (d) { if (d.d.Encrypt) bad('a PDF with a password or locked text'); if (d.d.Root) me.root = d.d.Root; };
    while ((p = s.indexOf('obj', p)) >= 0) {
      var m = /(\d{1,8})[\0\t\n\f\r ]+\d{1,5}[\0\t\n\f\r ]*$/.exec(s.slice(Math.max(0, p - 30), p));
      p += 3;
      if (!m) continue;
      var lx = new Lex(s, p, true), v = lx.value();
      if (v === undefined) continue;
      lx.skip();
      if (v.d && s.startsWith('stream', lx.p)) {
        a = lx.p + 6;
        if (s[a] === '\r') a++;
        if (s[a] === '\n') a++;
        v.at = a;
        var len = typeof v.d.Length === 'number' ? v.d.Length : -1;
        v.end = len >= 0 && /^[\0\t\n\f\r ]*endstream/.test(s.slice(a + len, a + len + 20)) ? a + len : s.indexOf('endstream', a);
        if (v.end < 0) v.end = s.length;
        lx.p = v.end;
        if (v.d.Type && v.d.Type.n === 'ObjStm') packed.push(v);
        if (v.d.Type && v.d.Type.n === 'XRef') root(v);
      }
      this.o.set(+m[1], v);
      p = Math.max(p, lx.p);
    }
    for (p = 0; (p = s.indexOf('trailer', p)) >= 0; p += 7) { var t = new Lex(s, p + 7, true).value(); if (t && t.d) root(t); }
    for (var i = 0; i < packed.length; i++) {
      var d = await this.data(packed[i]), first = this.key(packed[i], 'First') || 0, n = this.key(packed[i], 'N') || 0;
      var head = new Lex(d, 0);
      for (var k = 0; k < n; k++) {
        var num = head.value(), off = head.value();
        if (typeof num !== 'number' || typeof off !== 'number') break;
        if (!this.o.has(num)) this.o.set(num, new Lex(d, first + off, true).value());
      }
    }
  };
  // a stream's bytes as a string; '' for the kinds that are never text
  Pdf.prototype.data = async function (o) {
    o = this.get(o);
    if (!o || o.at === undefined) return '';
    var f = this.get(o.d.Filter), b = this.b.subarray(o.at, o.end), me = this;
    f = f === undefined ? [] : (Array.isArray(f) ? f : [f]).map(function (x) { x = me.get(x); return x && x.n; });
    for (var i = 0; i < f.length; i++) {
      if (f[i] === 'FlateDecode' || f[i] === 'Fl') b = await inflate(b, 'deflate', this.budget);
      else if (f[i] === 'ASCII85Decode' || f[i] === 'A85') b = a85(str(b));
      else if (f[i] === 'ASCIIHexDecode' || f[i] === 'AHx') { var h = new Lex('<' + str(b), 0).value().s; b = Uint8Array.from(h, function (c) { return c.charCodeAt(0); }); }
      else if (f[i] === 'LZWDecode') bad('a PDF packed the old way (LZW)');
      else return '';
    }
    return str(b);
  };
  function a85(s) {
    var out = [], g = [];
    var flush = function () {
      var k = g.length, v = 0;
      if (k < 2) return;
      while (g.length < 5) g.push(84);
      g.forEach(function (x) { v = v * 85 + x; });
      for (var i = 0; i < k - 1; i++) out.push(Math.floor(v / Math.pow(256, 3 - i)) & 255);
      g = [];
    };
    for (var i = 0; i < s.length && s[i] !== '~'; i++) {
      if (s[i] === 'z' && !g.length) { out.push(0, 0, 0, 0); continue; }
      var c = s.charCodeAt(i) - 33;
      if (c < 0 || c > 84) continue;
      g.push(c);
      if (g.length === 5) flush();
    }
    flush();
    return Uint8Array.from(out);
  }

  var GLYPHS = { space: ' ', period: '.', comma: ',', hyphen: '-', minus: '-', plus: '+', slash: '/', colon: ':', semicolon: ';',
    parenleft: '(', parenright: ')', ampersand: '&', quotesingle: "'", quoteright: "'", asterisk: '*', numbersign: '#',
    underscore: '_', equal: '=', at: '@', percent: '%', bar: '|', endash: '-', emdash: '-', quotedbl: '"', zero: '0', one: '1',
    two: '2', three: '3', four: '4', five: '5', six: '6', seven: '7', eight: '8', nine: '9' };
  function wide(s) { var o = ''; for (var i = 0; i + 1 < s.length; i += 2) o += String.fromCharCode(s.charCodeAt(i) << 8 | s.charCodeAt(i + 1)); return o; }
  function num(s) { var v = 0; for (var i = 0; i < s.length; i++) v = v * 256 + s.charCodeAt(i); return v; }
  function cmap(text) {
    var map = new Map(), lx = new Lex(text, 0), v, held = [];
    while ((v = lx.value()) !== undefined) {
      if (v.k === 'beginbfchar' || v.k === 'beginbfrange') held = [];
      else if (v.k === 'endbfchar') { for (var i = 0; i + 1 < held.length; i += 2) if (held[i].s !== undefined && held[i + 1].s !== undefined) map.set(num(held[i].s), wide(held[i + 1].s)); }
      else if (v.k === 'endbfrange') {
        for (var j = 0; j + 2 < held.length; j += 3) {
          if (held[j].s === undefined || held[j + 1].s === undefined) continue;
          var a = num(held[j].s), z = Math.min(num(held[j + 1].s), a + 65535), to = held[j + 2];
          for (var c = a; c <= z; c++) {
            if (Array.isArray(to)) { if (to[c - a] && to[c - a].s !== undefined) map.set(c, wide(to[c - a].s)); }
            else if (to.s !== undefined) { var u = wide(to.s); map.set(c, u.slice(0, -1) + String.fromCharCode(u.charCodeAt(u.length - 1) + c - a)); }
          }
        }
      } else held.push(v);
    }
    return map;
  }
  // {two: bytes a code, text(code), w(code) in text space}
  Pdf.prototype.font = async function (ref) {
    var me = this, f = this.get(ref);
    if (!f || !f.d) return { two: false, text: function (c) { return String.fromCharCode(c); }, w: function () { return 0.5; } };
    if (f.made) return f.made;
    var two = this.name(f, 'Subtype') === 'Type0', map = f.d.ToUnicode ? cmap(await this.data(f.d.ToUnicode)) : null, w = new Map(), dw, i;
    var arr = function (v) { v = me.get(v); return Array.isArray(v) ? v.map(function (x) { return me.get(x); }) : []; };
    var names = {};
    if (two) {
      var c = arr(f.d.DescendantFonts)[0], W = arr(this.key(c, 'W'));
      dw = this.key(c, 'DW'); dw = (typeof dw === 'number' ? dw : 1000) / 1000;
      for (i = 0; i < W.length;) {
        if (Array.isArray(W[i + 1])) { W[i + 1].forEach(function (x, k) { w.set(W[i] + k, me.get(x) / 1000); }); i += 2; }
        else { for (var k = W[i]; k <= Math.min(W[i + 1], W[i] + 65535); k++) w.set(k, W[i + 2] / 1000); i += 3; }
      }
    } else {
      var fm = arr(f.d.FontMatrix), unit = this.name(f, 'Subtype') === 'Type3' && fm.length === 6 ? Math.abs(fm[0]) : 0.001;
      var first = this.key(f, 'FirstChar') || 0, at = 0;
      dw = 0.5;
      arr(f.d.Widths).forEach(function (x, n) { if (typeof x === 'number') w.set(first + n, x * unit); });
      arr(this.key(f.d.Encoding, 'Differences')).forEach(function (x) {
        if (typeof x === 'number') at = x;
        else if (x && x.n !== undefined) {
          var u = /^uni([0-9A-F]{4})$/.exec(x.n);
          names[at++] = GLYPHS[x.n] || (u ? String.fromCharCode(parseInt(u[1], 16)) : x.n.length === 1 ? x.n : '');
        }
      });
    }
    f.made = {
      two: two,
      text: function (c) {
        if (map && map.has(c)) return map.get(c);
        if (names[c] !== undefined) return names[c];
        if (two) return '';
        return c === 0x96 || c === 0x97 || c === 0xAD ? '-' : c === 0x92 ? "'" : String.fromCharCode(c);
      },
      w: function (c) { var x = w.get(c); return typeof x === 'number' && isFinite(x) ? x : dw; }
    };
    return f.made;
  };
  function mul(a, b) {
    return [a[0] * b[0] + a[1] * b[2], a[0] * b[1] + a[1] * b[3], a[2] * b[0] + a[3] * b[2], a[2] * b[1] + a[3] * b[3],
      a[4] * b[0] + a[5] * b[2] + b[4], a[4] * b[1] + a[5] * b[3] + b[5]];
  }
  // the letters a page draws, each with its place: {x, y, x1, h, c}
  Pdf.prototype.draw = async function (text, res, ctm, out, deep) {
    var lx = new Lex(text, 0), st = [], v, keep = [], me = this;
    var g = { m: ctm, f: null, z: 1, tc: 0, tw: 0, th: 1, tl: 0, rise: 0 }, tm = [1, 0, 0, 1, 0, 0], lm = tm;
    var fonts = this.key(res, 'Font');
    var n = function (i) { return typeof st[i] === 'number' ? st[i] : 0; };
    var six = function () { return [n(0), n(1), n(2), n(3), n(4), n(5)]; };
    var move = function (x, y) { lm = tm = mul([1, 0, 0, 1, x, y], lm); };
    var show = function (s) {
      if (!g.f || s === undefined) return;
      for (var i = 0; i < s.length; i += g.f.two ? 2 : 1) {
        var c = g.f.two ? s.charCodeAt(i) << 8 | (s.charCodeAt(i + 1) || 0) : s.charCodeAt(i);
        var w = g.f.w(c) * g.z * g.th, a = mul([1, 0, 0, 1, 0, g.rise], mul(tm, g.m)), t = g.f.text(c);
        if (t && out.length < 5e6) out.push({ x: a[4], y: a[5], x1: a[4] + w * a[0], y1: a[5] + w * a[1], h: Math.hypot(a[2], a[3]) * Math.abs(g.z), c: t });
        tm = mul([1, 0, 0, 1, w + (g.tc + (!g.f.two && c === 32 ? g.tw : 0)) * g.th, 0], tm);
      }
    };
    while ((v = lx.value()) !== undefined) {
      if (v.k === undefined) { if (st.length < 64) st.push(v); continue; }
      switch (v.k) {
        case 'q': if (keep.length < 500) keep.push(Object.assign({}, g)); break;
        case 'Q': if (keep.length) g = keep.pop(); break;
        case 'cm': g.m = mul(six(), g.m); break;
        case 'BT': tm = lm = [1, 0, 0, 1, 0, 0]; break;
        case 'Tf': g.f = await this.font(fonts && fonts.d && st[0] ? fonts.d[st[0].n] : undefined); g.z = n(1); break;
        case 'Tc': g.tc = n(0); break;
        case 'Tw': g.tw = n(0); break;
        case 'Tz': g.th = n(0) / 100; break;
        case 'TL': g.tl = n(0); break;
        case 'Ts': g.rise = n(0); break;
        case 'Tm': tm = lm = six(); break;
        case 'Td': move(n(0), n(1)); break;
        case 'TD': g.tl = -n(1); move(n(0), n(1)); break;
        case 'T*': move(0, -g.tl); break;
        case 'Tj': if (st[0]) show(st[0].s); break;
        case "'": move(0, -g.tl); if (st[0]) show(st[0].s); break;
        case '"': g.tw = n(0); g.tc = n(1); move(0, -g.tl); if (st[2]) show(st[2].s); break;
        case 'TJ':
          (Array.isArray(st[0]) ? st[0] : []).forEach(function (x) {
            if (typeof x === 'number') tm = mul([1, 0, 0, 1, -x / 1000 * g.z * g.th, 0], tm); else show(x.s);
          });
          break;
        case 'Do':
          var xo = st[0] && me.key(me.key(res, 'XObject'), st[0].n);
          if (xo && me.name(xo, 'Subtype') === 'Form' && deep < 5) {
            var mx = me.key(xo, 'Matrix');
            await me.draw(await me.data(xo), me.key(xo, 'Resources') || res,
              Array.isArray(mx) && mx.length === 6 ? mul(mx.map(Number), g.m) : g.m, out, deep + 1);
          }
          break;
        case 'BI': var e = lx.s.slice(lx.p).search(/[\0\t\n\f\r ]EI[\0\t\n\f\r ]/); lx.p = e < 0 ? lx.s.length : lx.p + e + 3; break;
      }
      st = [];
    }
  };
  // letters into lines of text, top to bottom; a gap is a space
  function linesOf(a, turn) {
    var spin = turn === 90 ? function (x, y) { return [y, -x]; } : turn === 180 ? function (x, y) { return [-x, -y]; }
      : turn === 270 ? function (x, y) { return [-y, x]; } : function (x, y) { return [x, y]; };
    a = a.map(function (g) { var p = spin(g.x, g.y), q = spin(g.x1, g.y1); return { x: p[0], y: p[1], x1: q[0], h: g.h || 1, c: g.c, up: Math.abs(q[1] - p[1]) > Math.abs(q[0] - p[0]) + 0.01 }; })
      .filter(function (g) { return !g.up && isFinite(g.x) && isFinite(g.y) && isFinite(g.x1); });
    a.sort(function (p, q) { return q.y - p.y; });
    var lines = [], cur = [];
    a.forEach(function (g) {
      if (cur.length && cur[0].y - g.y > Math.max(cur[0].h, g.h) * 0.35) { lines.push(cur); cur = []; }
      cur.push(g);
    });
    if (cur.length) lines.push(cur);
    return lines.map(function (l) {
      l.sort(function (p, q) { return p.x - q.x; });
      var out = '', last = null;
      l.forEach(function (g) {
        if (last && g.c === last.c && Math.abs(g.x - last.x) < last.h * 0.08) return;      // bold, by drawing it twice
        if (last && g.x - last.x1 > Math.min(g.h, last.h) * 0.18) out += ' ';
        out += g.c; last = g;
      });
      return out.replace(/[\u2010-\u2014\u2212]/g, '-').replace(/\s+/g, ' ').trim();
    }).filter(Boolean);
  }
  async function pdfText(bytes, budget) {
    var pdf = new Pdf(bytes, budget || { left: MAX_OUT }), pages = [], seen = new Set(), all = [];
    await pdf.scan();
    (function walk(ref, res, turn, deep) {
      var o = pdf.get(ref);
      if (!o || !o.d || seen.has(o) || deep > 60) return;
      seen.add(o);
      res = pdf.key(o, 'Resources') || res;
      var r = pdf.key(o, 'Rotate');
      if (typeof r === 'number') turn = ((r % 360) + 360) % 360;
      var kids = pdf.key(o, 'Kids');
      if (Array.isArray(kids)) kids.forEach(function (k) { walk(k, res, turn, deep + 1); });
      else pages.push({ o: o, res: res, turn: turn });
    })(pdf.key(pdf.root, 'Pages'), undefined, 0, 0);
    if (!pages.length) bad('a damaged PDF file');
    for (var i = 0; i < pages.length; i++) {
      var c = pdf.get(pages[i].o.d.Contents), parts = [], got = [];
      c = Array.isArray(c) ? c : [c];
      for (var k = 0; k < c.length; k++) parts.push(await pdf.data(c[k]));
      await pdf.draw(parts.join('\n'), pages[i].res, [1, 0, 0, 1, 0, 0], got, 0);
      all = all.concat(linesOf(got, pages[i].turn));
    }
    return all.join('\n');
  }

  // ---------------------------------------------------------------- a file
  // The directory in a file, or null when it is none. Rejects with
  // {message} for one that should be but cannot be read.
  async function read(name, bytes) {
    if (bytes.length > MAX_FILE) bad('too big for this page');
    var budget = { left: MAX_OUT }, head = str(bytes, 0, Math.min(bytes.length, 1024)), base = name.replace(/^.*[\\/]/, '').replace(/\.[^.]*$/, '');
    if (head.indexOf('%PDF-') >= 0) {
      var t = await pdfText(bytes, budget);
      if (t.trim() === '') bad('a PDF of pictures (a scan): it has no text to read');
      return list(t, base);
    }
    if (head.startsWith('PK\x03\x04')) {
      var out = newList(base), files = await unzip(bytes, function (n) { return /\.(kml|kmz)$/i.test(n) && !/__MACOSX/.test(n); }, budget);
      if (!files.length) return null;
      for (var i = 0; i < files.length; i++) {
        var kmz = /\.kmz$/i.test(files[i].name);
        var ks = kmz ? await unzip(files[i].bytes, function (n) { return /\.kml$/i.test(n); }, budget) : [files[i]];
        ks.forEach(function (k) { kml(utf8(k.bytes), kmz ? files[i].name : k.name === 'doc.kml' ? base : k.name, out); });
      }
      return out;
    }
    if (/<kml[\s>]/i.test(head)) return kml(utf8(bytes), name);
    if (head.indexOf('\0') >= 0) return null;
    var l = list(utf8(bytes), base);
    return l.reps.length ? l : null;
  }

  // ---------------------------------------------------------------- which of them
  // "FN42", "FN42ab" or "42.1, -71.5": [lat, lon], null when it is neither
  function place(s) {
    s = s.trim();
    var m = /^([-+]?\d{1,2}(?:\.\d+)?)[\s,]+([-+]?\d{1,3}(?:\.\d+)?)$/.exec(s);
    if (m) return Math.abs(+m[1]) <= 90 && Math.abs(+m[2]) <= 180 ? [+m[1], +m[2]] : null;
    if (!/^[A-R]{2}\d\d([A-X]{2})?$/i.test(s)) return null;
    s = s.toUpperCase();
    var c = function (i) { return s.charCodeAt(i) - 65; }, six = s.length === 6;
    return [c(1) * 10 + +s[3] - 90 + (six ? (c(5) + 0.5) / 24 : 0.5), c(0) * 20 + s[2] * 2 - 180 + (six ? (c(4) + 0.5) / 12 : 1)];
  }
  function miles(a, b, c, d) {
    var r = Math.PI / 180, h = Math.pow(Math.sin((c - a) * r / 2), 2) + Math.cos(a * r) * Math.cos(c * r) * Math.pow(Math.sin((d - b) * r / 2), 2);
    return 7917.5 * Math.asin(Math.min(1, Math.sqrt(h)));
  }
  // pick: {at: [lat, lon] or null, miles, areas: a list or null for all}.
  // Nearest first; one with no position is kept, after those that have one.
  function choose(reps, pick) {
    var l = reps.filter(function (r) { return !pick.areas || pick.areas.indexOf(r.area) >= 0; });
    if (!pick.at) return l;
    return l.map(function (r) { return [r, r.lat === null ? Infinity : miles(pick.at[0], pick.at[1], r.lat, r.lon)]; })
      .filter(function (p) { return p[1] === Infinity || p[1] <= pick.miles; })
      .sort(function (p, q) { return p[1] === q[1] ? 0 : p[1] - q[1]; })
      .map(function (p) { return p[0]; });
  }

  var api = { read: read, entry: entry, list: list, kml: kml, pdfText: pdfText, unzip: unzip, place: place, miles: miles, choose: choose };
  if (typeof module !== 'undefined' && module.exports) module.exports = api; else root.repdir = api;
})(typeof self !== 'undefined' ? self : this);
