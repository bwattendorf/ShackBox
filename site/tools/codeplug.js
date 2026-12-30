// ShackBox code plug builder (docs/CODEPLUG.md): the rules of
// crates/codeplug ported to plain JavaScript, so the page reads the same
// files, refuses the same rows for the same reasons, writes the same CSV
// and compiles the same CODEPLUG.BIN, byte for byte
// (web/test/codeplug.test.js checks it against the Rust goldens).
//
// Texts are handled as "byte strings": each char code is one byte of the
// file (latin1), so lengths and comparisons are the Rust code's. Nothing
// is fetched or uploaded. No dependencies.
//
// The page part at the end runs only in a browser with codeplug.html.
(function (root) {
  'use strict';

  // ---------------------------------------------------------------- limits
  var MAX_CHANNELS = 10000, MAX_DESTS = 20000, MAX_PEOPLE = 500000, PERSON_DMR_IDS = 8;
  var MAX_RXGROUPS = 250, GROUP_MEMBERS = 32, MAX_ZONES = 250, ZONE_CHANNELS = 250;
  var NAME_LEN = 16, COMMENT_LEN = 24, CALL_LEN = 8, M17_LEN = 9, SITE_LEN = 10;
  var PERSON_CALL = 10, PERSON_NAME = 24, PERSON_CITY = 16, PERSON_STATE = 12, PERSON_COUNTRY = 16;
  var NETWORK_LEN = 8, HOST_LEN = 30, FIELD = 40, DMR_ID_MAX = 16777215;
  var REC_BYTES = 16384, MAX_FIELDS = 128;
  var NO_GROUP = 0xFF;

  // ---------------------------------------------------------------- modes
  var MODES = [['LSB', 0], ['USB', 1], ['CW', 2], ['CW-R', 3], ['RTTY', 4], ['AM', 5], ['FM', 6], ['WFM', 7],
    ['DV', 8], ['DMR', 9], ['YSF', 10], ['P25', 11], ['M17', 12], ['NXDN-N', 13], ['NXDN', 14]];
  var M = { LSB: 0, USB: 1, CW: 2, CWR: 3, RTTY: 4, AM: 5, FM: 6, WFM: 7, DV: 8, DMR: 9, YSF: 10, P25: 11, M17: 12, NXDNN: 13, NXDN: 14 };
  function modeName(m) { for (var i = 0; i < MODES.length; i++) if (MODES[i][1] === m) return MODES[i][0]; return '?'; }
  function lower(s) { return s.replace(/[A-Z]/g, function (c) { return String.fromCharCode(c.charCodeAt(0) + 32); }); }
  function upper(s) { return s.replace(/[a-z]/g, function (c) { return String.fromCharCode(c.charCodeAt(0) - 32); }); }
  function ieq(a, b) { return a.length === b.length && lower(a) === lower(b); }
  function parseMemory(s) { for (var i = 0; i < MODES.length; i++) if (ieq(s, MODES[i][0])) return MODES[i][1]; return null; }
  function parseChirpMode(s) {
    if (s === '') return [M.FM, false];
    if (ieq(s, 'NFM')) return [M.FM, true];
    if (ieq(s, 'DN')) return [M.YSF, false];
    var m = parseMemory(s);
    if (m === null || m === M.CWR) return null;
    return [m, false];
  }
  function canTransmit(m) { return m !== M.WFM; }

  // ---------------------------------------------------------------- bands
  var US = [[1800000, 2000000], [3500000, 4000000], [7000000, 7300000], [10100000, 10150000], [14000000, 14350000],
    [18068000, 18168000], [21000000, 21450000], [24890000, 24990000], [28000000, 29700000], [50000000, 54000000],
    [144000000, 148000000], [430000000, 450000000]];
  var JP = [[1800000, 1875000], [1907500, 1912500], [3500000, 3580000], [3599000, 3612000], [3662000, 3687000],
    [3702000, 3716000], [3745000, 3770000], [3791000, 3805000], [7000000, 7200000], [10100000, 10150000],
    [14000000, 14350000], [18068000, 18168000], [21000000, 21450000], [24890000, 24990000], [28000000, 29700000],
    [50000000, 54000000], [144000000, 146000000], [430000000, 440000000]];
  function bandsAllow(region, hz) {
    var t = region === 'jp' ? JP : US;
    for (var i = 0; i < t.length; i++) if (t[i][0] <= hz && hz <= t[i][1]) return true;
    return false;
  }
  function stockCoverage(hz) { return (hz >= 30000 && hz <= 199999999) || (hz >= 400000000 && hz <= 470000000); }

  var CTCSS = [670, 693, 719, 744, 770, 797, 825, 854, 885, 915, 948, 974, 1000, 1035, 1072, 1109, 1148, 1188, 1230, 1273,
    1318, 1365, 1413, 1462, 1514, 1567, 1598, 1622, 1655, 1679, 1713, 1738, 1773, 1799, 1835, 1862, 1899, 1928, 1966, 1995,
    2035, 2065, 2107, 2181, 2257, 2291, 2336, 2418, 2503, 2541];
  var DCS = [19, 21, 22, 25, 26, 30, 35, 39, 41, 43, 44, 53, 57, 58, 59, 60, 76, 77, 78, 82, 85, 89, 90, 92, 99, 101, 106, 109, 110,
    114, 117, 122, 124, 133, 138, 147, 149, 150, 163, 164, 165, 166, 169, 170, 173, 177, 179, 181, 182, 185, 188, 198, 201,
    205, 213, 217, 218, 227, 230, 233, 238, 244, 245, 249, 265, 266, 267, 275, 281, 282, 293, 294, 298, 300, 301, 306, 308,
    309, 310, 323, 326, 334, 339, 342, 346, 358, 373, 390, 394, 404, 407, 409, 410, 428, 434, 436, 451, 458, 467, 473, 474,
    476, 483, 492];

  // ---------------------------------------------------------------- why
  var WHYS = [[1, 'header'], [2, 'bad CSV'], [3, 'channel number'], [4, 'channel again'], [5, 'name'], [6, 'mode'],
    [7, 'RX frequency'], [8, 'not receivable'], [9, 'TX'], [10, 'code'], [11, 'destination'], [12, 'RX group'],
    [13, 'repeater call'], [14, 'tone'], [15, 'skip'], [16, 'position'], [17, 'comment'], [18, 'no room'],
    [19, 'destination name'], [20, 'destination again'], [21, 'destination mode'], [22, 'destination ID'],
    [23, 'destination type'], [24, 'group name'], [25, 'unknown destination'], [26, 'group mode'], [27, 'group full'],
    [28, 'zone name'], [29, 'unknown channel'], [30, 'zone full'], [31, 'callsign'], [32, 'station ID'],
    [33, 'network or host'], [34, 'site'], [35, 'transmit rule'], [40, 'text cut'], [41, 'value dropped'], [42, 'destination dropped'],
    [43, 'merged'], [44, 'differs from earlier row'], [45, 'ID on two callsigns'], [50, 'RX only: TX off'],
    [51, 'RX only: mode'], [52, 'RX only: RX outside band plan'], [53, 'RX only: TX outside band plan']];
  var W = {
    Header: 1, Fields: 2, Ch: 3, ChRepeat: 4, Name: 5, Mode: 6, Rx: 7, NotCovered: 8, Tx: 9, Code: 10, Dest: 11, RxGroup: 12,
    Rpt: 13, Tone: 14, Skip: 15, Position: 16, Comment: 17, Full: 18, DestName: 19, DestRepeat: 20, DestMode: 21, DestId: 22,
    DestType: 23, GroupName: 24, GroupMember: 25, GroupMode: 26, GroupFull: 27, ZoneName: 28, ZoneChannel: 29, ZoneFull: 30,
    PersonCall: 31, PersonId: 32, DestNetwork: 33, Site: 34, TxRule: 35, NameCut: 40, Dropped: 41, DestDropped: 42, Merged: 43,
    PersonConflict: 44, IdShared: 45, RxOnlyOff: 50, RxOnlyMode: 51, RxOnlyRxBand: 52, RxOnlyTxBand: 53
  };
  function whyText(w) { for (var i = 0; i < WHYS.length; i++) if (WHYS[i][0] === w) return WHYS[i][1]; return '?'; }
  var FILES = ['channels', 'destinations', 'rxgroups', 'zones', 'people'];
  var F = { Channels: 0, Destinations: 1, RxGroups: 2, Zones: 3, People: 4 };

  // A thrown refusal inside the checks.
  function Refuse(w) { this.w = w; }
  function no(w) { throw new Refuse(w); }

  // ---------------------------------------------------------------- text
  function isBlank(c) { return c === ' ' || c === '\t'; }
  function trim(s) {
    var a = 0, z = s.length;
    while (a < z && isBlank(s[a])) a++;
    while (z > a && isBlank(s[z - 1])) z--;
    return s.slice(a, z);
  }
  function printable(s) { for (var i = 0; i < s.length; i++) { var c = s.charCodeAt(i); if (c < 32 || c > 126) return false; } return true; }
  // Text::cut: [text, changed]
  function cut(s, n) {
    s = trim(s);
    var out = '', changed = false;
    for (var i = 0; i < s.length; i++) {
      var c = s.charCodeAt(i);
      if (c < 32 || c > 126) { changed = true; continue; }
      if (out.length >= n) { changed = true; break; }
      out += s[i];
    }
    while (out.length && out[out.length - 1] === ' ') out = out.slice(0, -1);
    return [out, changed];
  }

  // ---------------------------------------------------------------- csv
  function Records(s, delim, comments) {
    this.s = s; this.pos = s.charCodeAt(0) === 0xEF && s.charCodeAt(1) === 0xBB && s.charCodeAt(2) === 0xBF ? 3 : 0;
    this.line = 1; this.delim = delim; this.comments = comments;
  }
  Records.prototype.skipLine = function () {
    var s = this.s;
    while (this.pos < s.length) {
      var c = s[this.pos++];
      if (c === '\n') { this.line++; return; }
      if (c === '\r') { this.line++; if (s[this.pos] === '\n') this.pos++; return; }
    }
  };
  // {line, f: [fields]} | {line, bad: true} | null
  Records.prototype.next = function () {
    for (;;) {
      if (this.pos >= this.s.length) return null;
      var start = this.line;
      if (this.s[this.pos] === '#' && (this.comments || this.s[this.pos + 1] === ' ')) { this.skipLine(); continue; }
      var r = this.record();
      if (r === null) return { line: start, bad: true };
      if (r.every(function (f) { return f === ''; })) continue;
      return { line: start, f: r };
    }
  };
  Records.prototype.record = function () {
    var s = this.s, fields = [], buf = '', len = 0, bad = false, quoted = false, wasQuoted = false, afterQuote = false;
    for (;;) {
      var c = this.pos < s.length ? s[this.pos] : null;
      var endRec = c === null || ((c === '\n' || c === '\r') && !quoted);
      var endField = endRec || (!quoted && c === this.delim);
      if (endField) {
        var v = wasQuoted ? buf : trim(buf);
        if (fields.length < MAX_FIELDS) fields.push(v); else bad = true;
        buf = ''; wasQuoted = false; afterQuote = false;
        if (endRec) {
          if (c === '\r') { this.pos++; if (s[this.pos] === '\n') this.pos++; this.line++; }
          else if (c !== null) { this.pos++; this.line++; }
          else if (quoted) bad = true;
          return bad ? null : fields;
        }
        this.pos++;
        continue;
      }
      this.pos++;
      if (quoted) {
        if (c === '"') {
          if (s[this.pos] === '"') this.pos++;
          else { quoted = false; afterQuote = true; continue; }
        } else if (c === '\n' || (c === '\r' && s[this.pos] !== '\n')) this.line++;
      } else if (c === '"' && !afterQuote && trim(buf) === '' && !/[^ \t]/.test(buf)) {
        quoted = true; wasQuoted = true; len -= buf.length; buf = ''; continue;
      } else if (afterQuote && isBlank(c)) continue;
      if (len < REC_BYTES) { buf += c; len++; } else bad = true;
    }
  };
  function looseEq(a, b) {
    var x = lower(a).replace(/[^a-z0-9]/g, ''), y = lower(b).replace(/[^a-z0-9]/g, '');
    return x === y;
  }
  function findCol(rec, names, loose) {
    for (var i = 0; i < rec.length; i++) {
      for (var k = 0; k < names.length; k++) {
        if (loose ? looseEq(rec[i], names[k]) : ieq(rec[i], names[k])) return i;
      }
    }
    return null;
  }
  function sniffDelim(s) {
    if (s.charCodeAt(0) === 0xEF && s.charCodeAt(1) === 0xBB && s.charCodeAt(2) === 0xBF) s = s.slice(3);
    var nl = s.indexOf('\n'), line = nl < 0 ? s : s.slice(0, nl);
    var cnt = function (d) { return line.split(d).length - 1; };
    var comma = cnt(','), semi = cnt(';'), tab = cnt('\t');
    if (semi > comma && semi >= tab) return ';';
    if (tab > comma && tab > semi) return '\t';
    return ',';
  }

  // ---------------------------------------------------------------- parsers
  function parseU32(s) {
    if (s === '' || s.length > 9 || !/^[0-9]+$/.test(s)) return null;
    return parseInt(s, 10);
  }
  function parseYes(s) {
    if (s === '' || ieq(s, 'N') || ieq(s, 'NO') || s === '0') return false;
    if (ieq(s, 'Y') || ieq(s, 'YES') || s === '1' || ieq(s, 'S')) return true;
    return null;
  }
  function parseMhz(s) {
    var i = s.indexOf('.'), whole = i < 0 ? s : s.slice(0, i), frac = i < 0 ? '' : s.slice(i + 1);
    if (whole === '' && frac === '') return null;
    if (!/^[0-9]*$/.test(whole) || !/^[0-9]*$/.test(frac)) return null;
    if (frac.length > 6 && /[1-9]/.test(frac.slice(6))) return null;
    var mhz = whole === '' ? 0 : parseInt(whole, 10);
    var f = parseInt((frac.slice(0, 6) + '000000').slice(0, 6), 10);
    var v = mhz * 1000000 + f;
    return v > 4294967295 ? null : v;
  }
  function parseTone(s) {
    var i = s.indexOf('.'), whole = i < 0 ? s : s.slice(0, i), frac = i < 0 ? '' : s.slice(i + 1);
    if (whole === '' || whole.length > 3 || !/^[0-9]+$/.test(whole) || !/^[0-9]*$/.test(frac)) return null;
    if (frac.length > 1 && /[1-9]/.test(frac.slice(1))) return null;
    var d = parseInt(whole, 10) * 10 + (frac.length ? frac.charCodeAt(0) - 48 : 0);
    return CTCSS.indexOf(d) >= 0 ? d : null;
  }
  function parseDcs(s) {
    if (s === '' || s.length > 3 || !/^[0-7]+$/.test(s)) return null;
    var v = parseInt(s, 8);
    return DCS.indexOf(v) >= 0 ? v : null;
  }
  // Sq: null none, {t: dhz}, {d: code, i: inverted}
  function parseSq(s) {
    if (s === '') return null;
    if (s[0] === 'D' || s[0] === 'd') {
      var rest = s.slice(1), last = rest[rest.length - 1], code = rest, inv = false;
      if (last === 'N' || last === 'n') code = rest.slice(0, -1);
      else if ('IiRr'.indexOf(last) >= 0 && last !== undefined) { code = rest.slice(0, -1); inv = true; }
      var c = parseDcs(code);
      if (c === null) no(W.Tone);
      return { d: c, i: inv };
    }
    var t = parseTone(s);
    if (t === null) no(W.Tone);
    return { t: t };
  }
  function sqEq(a, b) {
    if (a === null || b === null) return a === b;
    return a.t === b.t && a.d === b.d && a.i === b.i;
  }
  function parseMode(s) {
    if (ieq(s, 'NFM')) return [M.FM, true];
    var m = parseMemory(s);
    if (m === null || m === M.CWR) return null;
    return [m, false];
  }
  function parseTx(s, rx) {
    if (s === '') return rx;
    if (s[0] === '+') { var o = parseMhz(s.slice(1)); if (o === null || rx + o > 4294967295) return null; return rx + o; }
    if (s[0] === '-') { var p = parseMhz(s.slice(1)); if (p === null || rx - p <= 0) return null; return rx - p; }
    if (ieq(s, 'OFF')) return 0;
    var f = parseMhz(s);
    return f === null || f === 0 ? null : f;
  }
  function small(s, max) { var v = parseU32(s); return v === null || v > max ? null : v; }
  // Code: {k:'none'|'dmr'|'ysf'|'p25'|'nxdn'|'m17', a, b}
  function parseCode(mode, s) {
    var i = s.indexOf('/'), a = i < 0 ? s : s.slice(0, i), b = i < 0 ? null : s.slice(i + 1);
    if (mode === M.DMR) {
      if (s === '') return { k: 'dmr', a: 1, b: 1 };
      var cc = small(a, 15); if (cc === null) return null;
      var ts = 1;
      if (b !== null) { ts = small(b, 2); if (ts === null || ts < 1) return null; }
      return { k: 'dmr', a: cc, b: ts };
    }
    if (mode === M.YSF) {
      if (s === '') return { k: 'ysf', a: 0, b: 0 };
      var tx = small(a, 99); if (tx === null) return null;
      var rx = tx;
      if (b !== null) { rx = small(b, 99); if (rx === null) return null; }
      return { k: 'ysf', a: tx, b: rx };
    }
    if (mode === M.P25) {
      if (s === '') return { k: 'p25', a: 0x293, b: 0 };
      if (s.length > 3 || !/^[0-9a-fA-F]+$/.test(s)) return null;
      return { k: 'p25', a: parseInt(s, 16), b: 0 };
    }
    if (mode === M.NXDN || mode === M.NXDNN) {
      if (b !== null) return null;
      if (s === '') return { k: 'nxdn', a: 0, b: 0 };
      var r = small(s, 63); return r === null ? null : { k: 'nxdn', a: r, b: 0 };
    }
    if (mode === M.M17) {
      if (b !== null) return null;
      if (s === '') return { k: 'm17', a: 0, b: 0 };
      var c = small(s, 15); return c === null ? null : { k: 'm17', a: c, b: 0 };
    }
    return s === '' ? { k: 'none', a: 0, b: 0 } : null;
  }
  function codeEq(x, y) { return x.k === y.k && x.a === y.a && x.b === y.b; }
  function parseCall(s, n) {
    if (s.length > n) return null;
    var t = upper(s);
    return /^[A-Z0-9/ ]*$/.test(t) ? t : null;
  }
  function parseM17(s) {
    if (s.length > M17_LEN) return null;
    var t = upper(s);
    for (var i = 0; i < t.length; i++) {
      var c = t[i];
      if (!(/[A-Z0-9\-/.]/.test(c) || (c === '@' && i === 0))) return null;
    }
    return t;
  }
  function parsePersonCall(s) {
    if (s === '' || s.length > PERSON_CALL) return null;
    var t = upper(s);
    return /^[A-Z0-9/\-]+$/.test(t) ? t : null;
  }
  function parseDeg(s) {
    var neg = false;
    if (s[0] === '-') { neg = true; s = s.slice(1); } else if (s[0] === '+') s = s.slice(1);
    var i = s.indexOf('.'), w = i < 0 ? s : s.slice(0, i), f = i < 0 ? '' : s.slice(i + 1);
    if (w === '' || w.length > 3 || !/^[0-9]+$/.test(w) || !/^[0-9]*$/.test(f)) return null;
    var v = parseInt(w, 10) * 1000000 + parseInt((f.slice(0, 6) + '000000').slice(0, 6), 10);
    return neg ? -v : v;
  }
  function family(m) {
    if (m === M.DMR || m === M.P25 || m === M.DV || m === M.YSF || m === M.M17) return m;
    if (m === M.NXDN || m === M.NXDNN) return M.NXDN;
    return null;
  }
  function rxOnlyOf(mode, rx, tx, region) {
    if (tx === 0) return W.RxOnlyOff;
    if (!canTransmit(mode)) return W.RxOnlyMode;
    if (!bandsAllow(region, rx)) return W.RxOnlyRxBand;
    if (!bandsAllow(region, tx)) return W.RxOnlyTxBand;
    return null;
  }

  // ---------------------------------------------------------------- rows
  // a channel's transmit rule (TXRULE), as CODEPLUG.BIN numbers them: asked
  // at a key-up, and only ever refuses one
  var RULES = ['ALWAYS', 'FREE', 'CCFREE'], RULE_FREE = 1, RULE_CC = 2;
  var CHAN_HEADS = ['CH', 'NAME', 'SITE', 'MODE', 'RX', 'TX', 'CODE', 'DEST', 'RXGROUP', 'RPT1', 'RPT2', 'TXTONE',
    'RXTONE', 'SKIP', 'LAT', 'LON', 'COMMENT', 'TXRULE'];
  var C = {}; CHAN_HEADS.forEach(function (h, i) { C[h] = i; });
  var DEST_HEADS = ['NAME', 'MODE', 'ID', 'TYPE', 'NETWORK', 'MODULE', 'HOST', 'PORT'];
  var D = {}; DEST_HEADS.forEach(function (h, i) { D[h] = i; });
  var RXGROUP_HEADS = ['GROUP', 'DEST'], ZONE_HEADS = ['ZONE', 'CH'];
  var PEOPLE_HEADS = ['CALL', 'DMR_ID', 'NXDN_ID', 'P25_ID', 'NAME', 'CITY', 'STATE', 'COUNTRY'];

  // A Row: values; a value longer than FIELD reads as null (refused).
  function Row(n) { this.v = []; for (var i = 0; i < n; i++) this.v.push(''); }
  Row.prototype.set = function (i, s) { this.v[i] = s.length > FIELD ? null : s; };
  Row.prototype.get = function (i, w) { var v = this.v[i]; if (v === null) no(w); return v; };
  Row.prototype.setCut = function (i, s, max) {
    var t = cut(s, FIELD), b = t[0], n = Math.min(b.length, max);
    var v = b.slice(0, n);
    while (v.length && v[v.length - 1] === ' ') v = v.slice(0, -1);
    this.set(i, v);
    return t[1] || b.length > max;
  };
  function rowFrom(f) { var r = new Row(f.length); for (var i = 0; i < f.length; i++) r.set(i, f[i]); return r; }

  // ---------------------------------------------------------------- the book
  var KIND_TEXT = { 1: 'GROUP', 2: 'PRIVATE', 3: 'ALL', 4: 'REFLECTOR' };
  var DSTAR_NETS = ['REF', 'XRF', 'DCS', 'XLX'];

  function Book() { this.clear(); }
  Book.prototype.clear = function () {
    this.chans = []; this.used = {}; this.sorted = true; this.dests = []; this.groups = []; this.zones = []; this.people = [];
  };
  Book.prototype.freeCh = function (from) {
    for (var c = Math.max(from, 1); c <= MAX_CHANNELS; c++) if (!this.used[c]) return c;
    return null;
  };
  Book.prototype.sortChannels = function () {
    if (!this.sorted) { this.chans.sort(function (a, b) { return a.ch - b.ch; }); this.sorted = true; }
  };
  Book.prototype.channel = function (ch) {
    if (!this.used[ch]) return null;
    for (var i = 0; i < this.chans.length; i++) if (this.chans[i].ch === ch) return this.chans[i];
    return null;
  };
  Book.prototype.channelNamed = function (name, rx) {
    var best = null;
    this.chans.forEach(function (c) {
      if (ieq(c.name, name) && (rx === 0 || c.rx === rx) && (best === null || c.ch < best.ch)) best = c;
    });
    return best;
  };
  function indexNamed(list, name) { for (var i = 0; i < list.length; i++) if (ieq(list[i].name, name)) return i; return null; }
  Book.prototype.destIndex = function (n) { return indexNamed(this.dests, n); };
  Book.prototype.groupIndex = function (n) { return indexNamed(this.groups, n); };
  Book.prototype.zoneIndex = function (n) { return indexNamed(this.zones, n); };

  Book.prototype.addDest = function (row) {
    var name = row.get(D.NAME, W.DestName);
    if (name === '' || name.length > NAME_LEN || !printable(name)) no(W.DestName);
    if (this.destIndex(name) !== null) no(W.DestRepeat);
    var mode = parseMemory(row.get(D.MODE, W.DestMode));
    if ([M.DMR, M.P25, M.NXDN, M.DV, M.YSF, M.M17].indexOf(mode) < 0) no(W.DestMode);
    var idT = row.get(D.ID, W.DestId);
    var id = 0;
    if (idT !== '') { id = parseU32(idT); if (id === null) no(W.DestId); }
    var refl = mode === M.DV || mode === M.YSF || mode === M.M17;
    var t = row.get(D.TYPE, W.DestType), kind;
    if (t === '') kind = refl ? 4 : 1;
    else if (ieq(t, 'GROUP') && !refl) kind = 1;
    else if (ieq(t, 'PRIVATE') && !refl) kind = 2;
    else if (ieq(t, 'ALL') && mode === M.DMR) kind = 3;
    else if (ieq(t, 'REFLECTOR') && mode !== M.DMR) kind = 4;
    else no(W.DestType);
    var lo, hi;
    if (mode === M.DMR) { lo = 1; hi = DMR_ID_MAX; }
    else if (mode === M.P25 && kind === 2) { lo = 1; hi = DMR_ID_MAX; }
    else if (mode === M.P25 || mode === M.NXDN) { lo = 1; hi = 65535; }
    else if (mode === M.DV) { lo = 1; hi = 999; }
    else if (mode === M.YSF) { lo = 0; hi = 99999; }
    else { lo = 0; hi = 0; }
    if (id < lo || id > hi || (mode === M.YSF && idT === '')) no(W.DestId);
    var netT = row.get(D.NETWORK, W.DestNetwork);
    if (netT.length > NETWORK_LEN) no(W.DestNetwork);
    var net = upper(netT);
    if (!/^[A-Z0-9\-]*$/.test(net)) no(W.DestNetwork);
    var modT = row.get(D.MODULE, W.DestNetwork), module = 0;
    if (modT.length === 1 && /[A-Za-z]/.test(modT)) module = upper(modT).charCodeAt(0);
    else if (modT !== '') no(W.DestNetwork);
    var host = row.get(D.HOST, W.DestNetwork);
    if (host.length > HOST_LEN || !/^[\x21-\x7e]*$/.test(host)) no(W.DestNetwork);
    var portT = row.get(D.PORT, W.DestNetwork), port = 0;
    if (portT !== '') { port = parseU32(portT); if (port === null || port > 65535) no(W.DestNetwork); }
    var ok = true;
    if (mode === M.DV) ok = DSTAR_NETS.indexOf(net) >= 0 && module !== 0;
    else if (mode === M.YSF) ok = net === '' || net === 'YSF' || net === 'FCS';
    else if (mode === M.M17) ok = module !== 0;
    if (!ok) no(W.DestNetwork);
    if (this.dests.length >= MAX_DESTS) no(W.Full);
    this.dests.push({ name: name, mode: mode, kind: kind, id: id, network: net, module: module, host: host, port: port });
    return this.dests.length - 1;
  };

  Book.prototype.addPerson = function (f, line) {
    var call = parsePersonCall(trim(f[0]));
    if (call === null) no(W.PersonCall);
    var p = { call: call, dmr: [], nxdn: 0, p25: 0, name: '', city: '', state: '', country: '', line: line };
    f[1].split(/[ |;]/).forEach(function (id) {
      if (id === '') return;
      var v = parseU32(id);
      if (v === null || v === 0 || v > DMR_ID_MAX) no(W.PersonId);
      if (p.dmr.indexOf(v) < 0) { if (p.dmr.length >= PERSON_DMR_IDS) no(W.PersonId); p.dmr.push(v); }
    });
    function opt(s, max) {
      s = trim(s);
      if (s === '') return 0;
      var v = parseU32(s);
      if (v === null || v === 0 || v > max) no(W.PersonId);
      return v;
    }
    p.nxdn = opt(f[2], 65535);
    p.p25 = opt(f[3], DMR_ID_MAX);
    p.name = cut(f[4], PERSON_NAME)[0]; p.city = cut(f[5], PERSON_CITY)[0];
    p.state = cut(f[6], PERSON_STATE)[0]; p.country = cut(f[7], PERSON_COUNTRY)[0];
    if (this.people.length >= MAX_PEOPLE) no(W.Full);
    this.people.push(p);
    return this.people.length - 1;
  };

  Book.prototype.addGroupMember = function (group, member) {
    if (group === '' || group.length > NAME_LEN || !printable(group)) no(W.GroupName);
    var ci = this.destIndex(member);
    if (ci === null) no(W.GroupMember);
    var c = this.dests[ci];
    if ([M.DMR, M.P25, M.NXDN].indexOf(c.mode) < 0 || c.kind === 4) no(W.GroupMode);
    var gi = this.groupIndex(group);
    if (gi === null) {
      if (this.groups.length >= MAX_RXGROUPS) no(W.Full);
      this.groups.push({ name: group, mode: c.mode, members: [] });
      gi = this.groups.length - 1;
    }
    var g = this.groups[gi];
    if (g.mode !== c.mode) no(W.GroupMode);
    if (g.members.indexOf(ci) >= 0) return gi;
    if (g.members.length >= GROUP_MEMBERS) no(W.GroupFull);
    g.members.push(ci);
    return gi;
  };

  Book.prototype.addZoneMember = function (zone, chT) {
    if (zone === '' || zone.length > NAME_LEN || !printable(zone)) no(W.ZoneName);
    this.sortChannels();
    var ch = parseU32(chT);
    if (ch === null || ch > 65535 || this.channel(ch) === null) no(W.ZoneChannel);
    var zi = this.zoneIndex(zone);
    if (zi === null) {
      if (this.zones.length >= MAX_ZONES) no(W.Full);
      this.zones.push({ name: zone, chans: [] });
      zi = this.zones.length - 1;
    }
    var z = this.zones[zi];
    if (z.chans.indexOf(ch) >= 0) return zi;
    if (z.chans.length >= ZONE_CHANNELS) no(W.ZoneFull);
    z.chans.push(ch);
    return zi;
  };

  Book.prototype.pushChannel = function (c) {
    if (this.used[c.ch]) no(W.ChRepeat);
    if (this.chans.length >= MAX_CHANNELS) no(W.Full);
    var n = this.chans.length;
    if (n > 0 && this.chans[n - 1].ch > c.ch) this.sorted = false;
    this.chans.push(c);
    this.used[c.ch] = true;
    return n;
  };

  Book.prototype.checkChannel = function (row, opts) {
    var chT = row.get(C.CH, W.Ch), ch = parseU32(chT);
    if (ch === null || ch < 1 || ch > MAX_CHANNELS) no(W.Ch);
    if (this.used[ch]) no(W.ChRepeat);
    var name = row.get(C.NAME, W.Name);
    if (name.length > NAME_LEN || !printable(name)) no(W.Name);
    var siteT = row.get(C.SITE, W.Site), site = '';
    if (siteT !== '') { site = parsePersonCall(siteT); if (site === null) no(W.Site); }
    var mn = parseMode(row.get(C.MODE, W.Mode));
    if (mn === null) no(W.Mode);
    var mode = mn[0], narrow = mn[1];
    var rx = parseMhz(row.get(C.RX, W.Rx));
    if (rx === null || rx === 0) no(W.Rx);
    if (!opts.cover(rx)) no(W.NotCovered);
    var tx = parseTx(row.get(C.TX, W.Tx), rx);
    if (tx === null) no(W.Tx);
    var code = parseCode(mode, row.get(C.CODE, W.Code));
    if (code === null) no(W.Code);
    var dest = this.parseTarget(mode, row.get(C.DEST, W.Dest));
    var gT = row.get(C.RXGROUP, W.RxGroup), rxgroup = NO_GROUP;
    if (gT !== '') {
      var fam = family(mode);
      if (fam === null) no(W.RxGroup);
      var gi = this.groupIndex(gT);
      if (gi === null || this.groups[gi].mode !== fam) no(W.RxGroup);
      rxgroup = gi;
    }
    var rpt1 = parseCall(row.get(C.RPT1, W.Rpt), CALL_LEN); if (rpt1 === null) no(W.Rpt);
    var rpt2 = parseCall(row.get(C.RPT2, W.Rpt), CALL_LEN); if (rpt2 === null) no(W.Rpt);
    if (((rpt1 !== '' || rpt2 !== '') && mode !== M.DV) || (rpt1 === '' && rpt2 !== '')) no(W.Rpt);
    var txSq = parseSq(row.get(C.TXTONE, W.Tone)), rxSq = parseSq(row.get(C.RXTONE, W.Tone));
    if ((txSq !== null || rxSq !== null) && mode !== M.FM) no(W.Tone);
    var skip = parseYes(row.get(C.SKIP, W.Skip)); if (skip === null) no(W.Skip);
    var lat = row.get(C.LAT, W.Position), lon = row.get(C.LON, W.Position), pos = null;
    if (lat !== '' && lon !== '') {
      var la = parseDeg(lat), lo = parseDeg(lon);
      if (la === null || Math.abs(la) > 90000000 || lo === null || Math.abs(lo) > 180000000) no(W.Position);
      pos = [la, lo];
    } else if (lat !== '' || lon !== '') no(W.Position);
    var comment = row.get(C.COMMENT, W.Comment);
    if (comment.length > COMMENT_LEN || !printable(comment)) no(W.Comment);
    var rule = RULES.indexOf(row.get(C.TXRULE, W.TxRule).toUpperCase() || 'ALWAYS');
    if (rule < 0 || (rule === RULE_CC && mode !== M.DMR)) no(W.TxRule);
    return { ch: ch, name: name, site: site, mode: mode, narrow: narrow, rx: rx, tx: tx, code: code, dest: dest,
      rxgroup: rxgroup, rpt1: rpt1, rpt2: rpt2, txSq: txSq, rxSq: rxSq, skip: skip, pos: pos, comment: comment, rule: rule };
  };

  // Target: {k:'none'} {k:'dest', i} {k:'num', v} {k:'call', s}
  Book.prototype.parseTarget = function (mode, s) {
    if (s === '') return { k: 'none' };
    var fam = family(mode);
    if (fam === null) no(W.Dest);
    var i = this.destIndex(s);
    if (i !== null) { if (this.dests[i].mode !== fam) no(W.Dest); return { k: 'dest', i: i }; }
    if (fam === M.DV) { var c = parseCall(s, CALL_LEN); if (c === null) no(W.Dest); return { k: 'call', s: c }; }
    if (fam === M.M17) { var m = parseM17(s); if (m === null) no(W.Dest); return { k: 'call', s: m }; }
    if (fam === M.YSF) no(W.Dest);
    var max = fam === M.DMR ? DMR_ID_MAX : 65535, v = parseU32(s);
    if (v === null || v === 0 || v > max) no(W.Dest);
    return { k: 'num', v: v };
  };
  function targetEq(a, b) { return a.k === b.k && a.i === b.i && a.v === b.v && a.s === b.s; }
  function sameAs(a, o) {
    return a.mode === o.mode && a.narrow === o.narrow && a.rx === o.rx && a.tx === o.tx && codeEq(a.code, o.code) &&
      targetEq(a.dest, o.dest) && a.rpt1 === o.rpt1 && a.rpt2 === o.rpt2 && sqEq(a.txSq, o.txSq) && sqEq(a.rxSq, o.rxSq) &&
      (a.site === '' || o.site === '' || a.site === o.site);
  }
  Book.prototype.mergeInto = function (i, c) {
    var o = this.chans[i];
    if (o.site === '') o.site = c.site;
    if (o.pos === null) o.pos = c.pos;
    if (o.rule !== c.rule) o.rule = o.rule && c.rule ? RULE_FREE : o.rule || c.rule;   // none lost; two different: FREE
  };

  function byteCmp(a, b) { return a < b ? -1 : a > b ? 1 : 0; }

  Book.prototype.finish = function (sink) {
    this.sortChannels();
    var ps = this.people;
    ps.sort(function (a, b) { return byteCmp(a.call, b.call) || a.line - b.line; });
    var out = [], r = 0;
    function mergeText(p, q, k) {
      if (p[k] === '') { p[k] = q[k]; return false; }
      return q[k] !== '' && !ieq(p[k], q[k]);
    }
    while (r < ps.length) {
      var p = ps[r], k = r + 1;
      while (k < ps.length && ps[k].call === p.call) {
        var q = ps[k], conflict = false, tooMany = false;
        q.dmr.forEach(function (id) {
          if (p.dmr.indexOf(id) < 0) { if (p.dmr.length < PERSON_DMR_IDS) p.dmr.push(id); else tooMany = true; }
        });
        ['nxdn', 'p25'].forEach(function (f) {
          if (p[f] === 0) p[f] = q[f]; else if (q[f] !== 0 && q[f] !== p[f]) conflict = true;
        });
        conflict = mergeText(p, q, 'name') || conflict;
        conflict = mergeText(p, q, 'city') || conflict;
        conflict = mergeText(p, q, 'state') || conflict;
        conflict = mergeText(p, q, 'country') || conflict;
        if (tooMany) sink.put(F.People, q.line, W.PersonId);
        else if (conflict) sink.put(F.People, q.line, W.PersonConflict);
        k++;
      }
      out.push(p);
      r = k;
    }
    this.people = out;
    sink.sum.people = out.length;
  };

  // ---------------------------------------------------------------- sink
  function Sink(f) {
    this.f = f;
    this.sum = { channels: 0, dests: 0, group_members: 0, zone_members: 0, people: 0, refused: 0, notes: 0, rx_only: 0, merged: 0 };
  }
  Sink.prototype.put = function (file, line, why, w) {
    if (why < 40) this.sum.refused++; else if (why >= 50) this.sum.rx_only++; else if (why === W.Merged) this.sum.merged++;
    else this.sum.notes++;
    this.f({ file: file, line: line, why: why, with: w || 0 });
  };
  function summaryText(s) {
    return 'Summary { channels: ' + s.channels + ', dests: ' + s.dests + ', group_members: ' + s.group_members +
      ', zone_members: ' + s.zone_members + ', people: ' + s.people + ', refused: ' + s.refused + ', notes: ' + s.notes +
      ', rx_only: ' + s.rx_only + ', merged: ' + s.merged + ' }';
  }
  function problemText(p) {
    return FILES[p.file] + ':' + p.line + ': ' + p.why + ' ' + whyText(p.why) + (p.with ? ' ' + p.with : '');
  }
  function attempt(fn) {
    try { return { ok: fn() }; } catch (e) { if (e instanceof Refuse) return { w: e.w }; throw e; }
  }

  // ---------------------------------------------------------------- loading our files
  function rowsOf(text, file, heads, need, sink, each) {
    var rs = new Records(text, ',', true), map = null, r;
    while ((r = rs.next()) !== null) {
      if (r.bad) { sink.put(file, r.line, W.Fields); if (map === null) return; continue; }
      if (map === null) {
        map = heads.map(function (h) { return findCol(r.f, [h], false); });
        if (need.some(function (i) { return map[i] === null; })) { sink.put(file, r.line, W.Header); return; }
        continue;
      }
      var f = map.map(function (c) { return c === null ? '' : (r.f[c] === undefined ? '' : r.f[c]); });
      each(r.line, f);
    }
  }
  function addChannelReporting(book, row, opts, file, line, s) {
    var a = attempt(function () { return book.checkChannel(row, opts); });
    if (a.w) { s.put(file, line, a.w); return false; }
    var b = attempt(function () { return book.pushChannel(a.ok); });
    if (b.w) { s.put(file, line, b.w); return false; }
    s.sum.channels++;
    var ro = rxOnlyOf(a.ok.mode, a.ok.rx, a.ok.tx, opts.region);
    if (ro !== null) s.put(file, line, ro);
    return true;
  }
  // files: {channels, dests, rxgroups, zones, people} byte strings
  function load(files, book, opts, report) {
    book.clear();
    var sink = new Sink(report);
    loadInto(files, book, opts, sink);
    book.finish(sink);
    return sink.sum;
  }
  // Our files added to a book (no clear, no finish), for the page.
  function loadInto(files, book, opts, sink) {
    rowsOf(files.dests || '', F.Destinations, DEST_HEADS, [0, 1], sink, function (line, f) {
      var a = attempt(function () { return book.addDest(rowFrom(f)); });
      if (a.w) sink.put(F.Destinations, line, a.w); else sink.sum.dests++;
    });
    rowsOf(files.rxgroups || '', F.RxGroups, RXGROUP_HEADS, [0, 1], sink, function (line, f) {
      var a = attempt(function () { return book.addGroupMember(f[0], f[1]); });
      if (a.w) sink.put(F.RxGroups, line, a.w); else sink.sum.group_members++;
    });
    rowsOf(files.channels || '', F.Channels, CHAN_HEADS, [0, 3, 4], sink, function (line, f) {
      addChannelReporting(book, rowFrom(f), opts, F.Channels, line, sink);
    });
    rowsOf(files.zones || '', F.Zones, ZONE_HEADS, [0, 1], sink, function (line, f) {
      var a = attempt(function () { return book.addZoneMember(f[0], f[1]); });
      if (a.w) sink.put(F.Zones, line, a.w); else sink.sum.zone_members++;
    });
    rowsOf(files.people || '', F.People, PEOPLE_HEADS, [0], sink, function (line, f) {
      var a = attempt(function () { return book.addPerson(f, line); });
      if (a.w) sink.put(F.People, line, a.w);
    });
  }

  // ---------------------------------------------------------------- writing
  function num(v) { return String(v); }
  function frac(f, min) {
    var d = ('000000' + f).slice(-6), n = 6;
    while (n > min && d[n - 1] === '0') n--;
    return d.slice(0, n);
  }
  function mhz(hz) { return Math.floor(hz / 1000000) + '.' + frac(hz % 1000000, 3); }
  function deg(v) { var a = Math.abs(v); return (v < 0 ? '-' : '') + Math.floor(a / 1000000) + '.' + frac(a % 1000000, 1); }
  function field(s) {
    var q = /[",]/.test(s) || s[0] === ' ' || s[s.length - 1] === ' ';
    return q ? '"' + s.replace(/"/g, '""') + '"' : s;
  }
  function sqText(s) {
    if (s === null) return '';
    if (s.t !== undefined) return Math.floor(s.t / 10) + '.' + (s.t % 10);
    return 'D' + ((s.d >> 6) & 7) + ((s.d >> 3) & 7) + (s.d & 7) + (s.i ? 'I' : 'N');
  }
  function modeText(m, narrow) { return m === M.FM && narrow ? 'NFM' : modeName(m); }
  function codeText(c) {
    if (c.k === 'dmr') return c.a + '/' + c.b;
    if (c.k === 'ysf') return c.a === c.b ? String(c.a) : c.a + '/' + c.b;
    if (c.k === 'p25') return ('000' + c.a.toString(16).toUpperCase()).slice(-3);
    if (c.k === 'nxdn' || c.k === 'm17') return String(c.a);
    return '';
  }
  var TITLES = {
    channels: '# ShackBox code plug: channels (docs/CODEPLUG.md)',
    dests: '# ShackBox code plug: destinations (talk groups, reflectors, rooms)',
    rxgroups: '# ShackBox code plug: RX group lists, one member a line',
    zones: '# ShackBox code plug: zones, one channel a line',
    people: '# ShackBox code plug: caller database, one station a line'
  };
  function header(title, heads) { return title + '\r\n' + heads.join(',') + '\r\n'; }
  function channelLine(book, c) {
    var dest = '';
    if (c.dest.k === 'dest') dest = field(book.dests[c.dest.i].name);
    else if (c.dest.k === 'num') dest = String(c.dest.v);
    else if (c.dest.k === 'call') dest = field(c.dest.s);
    var g = c.rxgroup !== NO_GROUP && book.groups[c.rxgroup] ? field(book.groups[c.rxgroup].name) : '';
    return [c.ch, field(c.name), field(c.site), modeText(c.mode, c.narrow), mhz(c.rx),
      c.tx === 0 ? 'OFF' : c.tx !== c.rx ? mhz(c.tx) : '', codeText(c.code), dest, g, field(c.rpt1), field(c.rpt2),
      sqText(c.txSq), sqText(c.rxSq), c.skip ? 'Y' : '', c.pos ? deg(c.pos[0]) : '', c.pos ? deg(c.pos[1]) : '',
      field(c.comment), c.rule ? RULES[c.rule] : ''].join(',') + '\r\n';
  }
  function writeChannels(book) {
    return header(TITLES.channels, CHAN_HEADS) + book.chans.map(function (c) { return channelLine(book, c); }).join('');
  }
  function writeDests(book) {
    return header(TITLES.dests, DEST_HEADS) + book.dests.map(function (d) {
      return [field(d.name), modeName(d.mode), d.id !== 0 || d.mode === M.YSF ? d.id : '', KIND_TEXT[d.kind], d.network,
        d.module ? String.fromCharCode(d.module) : '', field(d.host), d.port ? d.port : ''].join(',') + '\r\n';
    }).join('');
  }
  function writeRxgroups(book) {
    var s = header(TITLES.rxgroups, RXGROUP_HEADS);
    book.groups.forEach(function (g) {
      g.members.forEach(function (m) { s += field(g.name) + ',' + field(book.dests[m].name) + '\r\n'; });
    });
    return s;
  }
  function writeZones(book) {
    var s = header(TITLES.zones, ZONE_HEADS);
    book.zones.forEach(function (z) { z.chans.forEach(function (ch) { s += field(z.name) + ',' + ch + '\r\n'; }); });
    return s;
  }
  function writePeople(book) {
    return header(TITLES.people, PEOPLE_HEADS) + book.people.map(function (p) {
      return [field(p.call), p.dmr.join(' '), p.nxdn || '', p.p25 || '', field(p.name), field(p.city), field(p.state),
        field(p.country)].join(',') + '\r\n';
    }).join('');
  }

  // ---------------------------------------------------------------- export: CHIRP
  var CHIRP_HEADS = ['Location', 'Name', 'Frequency', 'Duplex', 'Offset', 'Tone', 'rToneFreq', 'cToneFreq', 'DtcsCode',
    'DtcsPolarity', 'RxDtcsCode', 'CrossMode', 'Mode', 'Skip', 'Comment', 'URCALL', 'RPT1CALL', 'RPT2CALL'];
  function chirpMode(c) {
    if (c.mode === M.FM) return c.narrow ? 'NFM' : 'FM';
    switch (c.mode) {
      case M.WFM: return 'WFM'; case M.AM: return 'AM'; case M.USB: return 'USB'; case M.LSB: return 'LSB';
      case M.CW: return 'CW'; case M.RTTY: return 'RTTY'; case M.DV: return 'DV'; default: return null;
    }
  }
  function toneVal(t) { return Math.floor(t / 10) + '.' + (t % 10); }
  function dcsVal(code) { return '' + ((code >> 6) & 7) + ((code >> 3) & 7) + (code & 7); }
  function sqKind(s) { return s === null ? 0 : (s.t !== undefined ? 1 : 2); }
  // reverse of chirpSquelch (import): Tone,rToneFreq,cToneFreq,DtcsCode,DtcsPolarity,RxDtcsCode,CrossMode
  function chirpSqCols(tx, rx) {
    var tone = '', rtone = '', ctone = '', dcode = '', dpol = '', rxd = '', cross = '';
    var tk = sqKind(tx), rk = sqKind(rx);
    if (tk === 0 && rk === 0) { /* none */ }
    else if (tk === 1 && rk === 0) { tone = 'Tone'; rtone = toneVal(tx.t); }
    else if (tk === 1 && rk === 1 && tx.t === rx.t) { tone = 'TSQL'; ctone = toneVal(tx.t); }
    else if (tk === 2 && rk === 2 && tx.d === rx.d) { tone = 'DTCS'; dcode = dcsVal(tx.d); }
    else {
      tone = 'Cross';
      var names = { '1,1': 'Tone->Tone', '1,2': 'Tone->DTCS', '2,1': 'DTCS->Tone', '2,2': 'DTCS->DTCS', '0,1': '->Tone', '0,2': '->DTCS', '2,0': 'DTCS->' };
      cross = names[tk + ',' + rk] || '';
      if (tk === 1) rtone = toneVal(tx.t);
      if (rk === 1) ctone = toneVal(rx.t);
      if (tk === 2) dcode = dcsVal(tx.d);
      if (rk === 2) rxd = dcsVal(rx.d);
    }
    if (tk === 2 || rk === 2) dpol = ((tx && tx.i) ? 'R' : 'N') + ((rx && rx.i) ? 'R' : 'N');
    return [tone, rtone, ctone, dcode, dpol, rxd, cross];
  }
  function writeChirp(book) {
    var out = CHIRP_HEADS.join(',') + '\r\n';
    book.chans.forEach(function (c) {
      var mode = chirpMode(c);
      if (mode === null) return;
      var dup, off = '';
      if (c.tx === 0) dup = 'off';
      else if (c.tx === c.rx) dup = '';
      else if (c.tx > c.rx) { dup = '+'; off = mhz(c.tx - c.rx); }
      else { dup = '-'; off = mhz(c.rx - c.tx); }
      var sq = chirpSqCols(c.txSq, c.rxSq);
      var ur = '', r1 = '', r2 = '';
      if (c.mode === M.DV) {
        if (c.dest.k === 'call') ur = field(c.dest.s);
        else if (c.dest.k === 'dest') ur = field(book.dests[c.dest.i].name);
        r1 = field(c.rpt1); r2 = field(c.rpt2);
      }
      out += [c.ch, field(c.name), mhz(c.rx), dup, off, sq[0], sq[1], sq[2], sq[3], sq[4], sq[5], sq[6], mode,
        c.skip ? 'S' : '', field(c.comment), ur, r1, r2].join(',') + '\r\n';
    });
    return out;
  }

  // ---------------------------------------------------------------- export: AnyTone
  var AT_CHANNEL_HEADS = ['No.', 'Channel Name', 'Receive Frequency', 'Transmit Frequency', 'Channel Type', 'Band Width',
    'CTCSS/DCS Decode', 'CTCSS/DCS Encode', 'Contact', 'Contact Call Type', 'Contact TG/DMR ID',
    'Busy Lock/TX Permit', 'Color Code', 'Slot', 'Receive Group List', 'PTT Prohibit'];
  var AT_TALKGROUP_HEADS = ['No.', 'Radio ID', 'Name', 'Call Type', 'Call Alert'];
  var AT_ZONE_HEADS = ['Zone Name', 'Zone Channel Member', 'Zone Channel Member RX Frequency'];
  function atTone(s) { return s === null ? 'Off' : sqText(s); }
  function atCallType(kind) { return kind === 2 ? 'Private Call' : kind === 3 ? 'All Call' : 'Group Call'; }
  function atPermit(c, digital) {
    if (!digital) return c.rule ? 'Busy' : 'Off';
    return ['Always', 'Channel Free', 'Different Color Code'][c.rule];
  }
  function atChannelMode(c) { return c.mode === M.FM || c.mode === M.DMR; }
  function anytoneChannels(book) {
    var out = AT_CHANNEL_HEADS.join(',') + '\r\n', n = 0;
    book.chans.forEach(function (c) {
      if (!atChannelMode(c)) return;
      n++;
      var digital = c.mode === M.DMR;
      var contact = '', callType = '', id = '';
      if (digital) {
        if (c.dest.k === 'dest') { var d = book.dests[c.dest.i]; contact = field(d.name); callType = atCallType(d.kind); id = String(d.id); }
        else if (c.dest.k === 'num') { contact = String(c.dest.v); callType = 'Group Call'; id = String(c.dest.v); }
      }
      var cc = '', ts = '';
      if (c.code.k === 'dmr') { cc = String(c.code.a); ts = String(c.code.b); }
      out += [n, field(c.name), mhz(c.rx), mhz(c.tx === 0 ? c.rx : c.tx), digital ? 'D-Digital' : 'A-Analog',
        (c.narrow || digital) ? '12.5K' : '25K', atTone(c.rxSq), atTone(c.txSq), contact, callType, id, atPermit(c, digital), cc, ts,
        'None', c.tx === 0 ? 'On' : 'Off'].join(',') + '\r\n';
    });
    return out;
  }
  function anytoneTalkgroups(book) {
    var out = AT_TALKGROUP_HEADS.join(',') + '\r\n', n = 0;
    book.dests.forEach(function (d) {
      if (d.mode !== M.DMR || d.kind === 4) return;
      n++;
      out += [n, String(d.id), field(d.name), atCallType(d.kind), 'None'].join(',') + '\r\n';
    });
    return out;
  }
  function anytoneZones(book) {
    var out = AT_ZONE_HEADS.join(',') + '\r\n';
    book.zones.forEach(function (z) {
      var shown = z.chans.map(function (ch) { return book.channel(ch); }).filter(function (c) { return c && atChannelMode(c); });
      if (shown.length === 0) return;
      var names = shown.map(function (c) { return c.name; }).join('|');
      var freqs = shown.map(function (c) { return mhz(c.rx); }).join('|');
      var memberField = /[",]/.test(names) ? '"' + names.replace(/"/g, '""') + '"' : names;
      out += [field(z.name), memberField, freqs].join(',') + '\r\n';
    });
    return out;
  }

  // ---------------------------------------------------------------- export: OpenGD77
  var GD77_CHANNEL_HEADS = ['Channel Number', 'Channel Name', 'Channel Type', 'Rx Frequency', 'Tx Frequency',
    'Bandwidth (kHz)', 'Colour Code', 'Timeslot', 'Contact', 'TG List', 'RX Tone', 'TX Tone', 'Squelch', 'Power',
    'Rx Only', 'Latitude', 'Longitude'];
  var GD77_CONTACT_HEADS = ['Contact Name', 'ID', 'ID Type'];
  function gdChannel(c) { return c.mode === M.FM || c.mode === M.DMR; }
  function gdTone(s) { return s === null ? 'None' : sqText(s); }
  function gdCallType(kind) { return kind === 2 ? 'Private Call' : kind === 3 ? 'All Call' : 'Group Call'; }
  function gd77Channels(book) {
    var out = GD77_CHANNEL_HEADS.join(',') + '\r\n', n = 0;
    book.chans.forEach(function (c) {
      if (!gdChannel(c)) return;
      n++;
      var digital = c.mode === M.DMR;
      var cc = '', ts = '';
      if (c.code.k === 'dmr') { cc = String(c.code.a); ts = String(c.code.b); }
      var contact = '';
      if (digital) {
        if (c.dest.k === 'dest') contact = field(book.dests[c.dest.i].name);
        else if (c.dest.k === 'num') contact = String(c.dest.v);
      }
      var tgl = (digital && c.rxgroup !== NO_GROUP && book.groups[c.rxgroup]) ? field(book.groups[c.rxgroup].name) : '';
      var rxt = digital ? 'None' : gdTone(c.rxSq), txt = digital ? 'None' : gdTone(c.txSq);
      out += [n, field(c.name), digital ? 'Digital' : 'Analogue', mhz(c.rx), mhz(c.tx === 0 ? c.rx : c.tx),
        (c.narrow || digital) ? '12.5' : '25', cc, ts, contact, tgl, rxt, txt, 'Disabled', 'Master',
        c.tx === 0 ? 'Yes' : 'No', c.pos ? deg(c.pos[0]) : '', c.pos ? deg(c.pos[1]) : ''].join(',') + '\r\n';
    });
    return out;
  }
  function gd77Contacts(book) {
    var out = GD77_CONTACT_HEADS.join(',') + '\r\n';
    book.dests.forEach(function (d) {
      if (d.mode !== M.DMR || d.kind === 4) return;
      out += [field(d.name), String(d.id), gdCallType(d.kind)].join(',') + '\r\n';
    });
    return out;
  }
  function gdDmrMembers(book, g) {
    return g.members.filter(function (i) { var d = book.dests[i]; return d && d.mode === M.DMR && d.kind !== 4; })
      .map(function (i) { return book.dests[i].name; });
  }
  function maxDmrMembers(book) {
    var m = 1;
    book.groups.forEach(function (g) { if (g.mode !== M.DMR) return; var n = gdDmrMembers(book, g).length; if (n > m) m = n; });
    return m;
  }
  function gd77TgLists(book) {
    var wide = maxDmrMembers(book), head = 'TG List Name';
    for (var i = 0; i < wide; i++) head += ',Contact' + (i + 1);
    var out = head + '\r\n';
    book.groups.forEach(function (g) {
      if (g.mode !== M.DMR) return;
      var names = gdDmrMembers(book, g);
      if (names.length === 0) return;
      var row = [field(g.name)];
      for (var i = 0; i < wide; i++) row.push(i < names.length ? field(names[i]) : '');
      out += row.join(',') + '\r\n';
    });
    return out;
  }
  function gdZoneChans(book, z) {
    return z.chans.map(function (ch) { return book.channel(ch); }).filter(function (c) { return c && gdChannel(c); });
  }
  function maxZoneMembers(book) {
    var m = 1;
    book.zones.forEach(function (z) { var n = gdZoneChans(book, z).length; if (n > m) m = n; });
    return m;
  }
  function gd77Zones(book) {
    var wide = maxZoneMembers(book), head = 'Zone Name';
    for (var i = 0; i < wide; i++) head += ',Channel' + (i + 1);
    var out = head + '\r\n';
    book.zones.forEach(function (z) {
      var chans = gdZoneChans(book, z);
      if (chans.length === 0) return;
      var row = [field(z.name)];
      for (var i = 0; i < wide; i++) row.push(i < chans.length ? field(chans[i].name) : '');
      out += row.join(',') + '\r\n';
    });
    return out;
  }

  // ---------------------------------------------------------------- export: Icom repeater list
  var ICOM_HEADS = ['Group No', 'Group Name', 'Name', 'Sub Name', 'Repeater Call Sign', 'Gateway Call Sign',
    'Frequency', 'Dup', 'Offset', 'Mode', 'TONE', 'Repeater Tone', 'USE (FROM)', 'Latitude', 'Longitude'];
  function icomChannel(c) { return c.mode === M.FM || c.mode === M.DV; }
  function zoneOf(book, ch) {
    for (var i = 0; i < book.zones.length; i++) if (book.zones[i].chans.indexOf(ch) >= 0) return { no: i + 1, name: book.zones[i].name };
    return null;
  }
  function icomWrite(book) {
    var out = ICOM_HEADS.join(',') + '\r\n';
    book.chans.forEach(function (c) {
      if (!icomChannel(c)) return;
      var dv = c.mode === M.DV, z = zoneOf(book, c.ch);
      var groupNo = z ? String(z.no) : '', groupName = z ? field(z.name) : '';
      var call = dv ? field(c.rpt1) : field(c.site), gw = dv ? field(c.rpt2) : '';
      var dup = '', off = '';
      if (c.tx !== 0 && c.tx > c.rx) { dup = 'DUP+'; off = mhz(c.tx - c.rx); }
      else if (c.tx !== 0 && c.tx < c.rx) { dup = 'DUP-'; off = mhz(c.rx - c.tx); }
      var mode = dv ? 'DV' : (c.narrow ? 'FM-N' : 'FM');
      var tone = '', rptTone = '';
      if (!dv) {
        var isTone = function (s) { return s !== null && s.t !== undefined; };
        if (isTone(c.txSq) && sqEq(c.txSq, c.rxSq)) { tone = 'TSQL'; rptTone = sqText(c.txSq); }
        else if (isTone(c.txSq)) { tone = 'TONE'; rptTone = sqText(c.txSq); }
      }
      var use = (c.skip || c.tx === 0) ? 'NO' : 'YES';
      out += [groupNo, groupName, field(c.name), field(c.comment), call, gw, mhz(c.rx), dup, off, mode, tone, rptTone,
        use, c.pos ? deg(c.pos[0]) : '', c.pos ? deg(c.pos[1]) : ''].join(',') + '\r\n';
    });
    return out;
  }

  // ---------------------------------------------------------------- export: Icom memory CSV
  // Mirrors crates/codeplug/src/icommem.rs write(): byte for byte.
  var MEM_HEADS = ['Group No', 'Group Name', 'CH No', 'Name', 'SEL', 'Frequency', 'Dup', 'Offset', 'Mode', 'DATA',
    'Filter', 'TONE', 'Repeater Tone', 'TSQL Frequency', 'DTCS Code', 'DTCS Polarity', 'DV SQL', 'DV CSQL Code',
    'Your Call Sign', 'RPT1 Call Sign', 'RPT2 Call Sign', 'Split', 'Frequency(2)'];
  function memChannel(c) { return [M.FM, M.WFM, M.AM, M.USB, M.LSB, M.CW, M.RTTY, M.DV].indexOf(c.mode) >= 0; }
  function memMode(c) { return c.mode === M.FM ? (c.narrow ? 'FM-N' : 'FM') : modeName(c.mode); }
  function dcsDigits(code) { return '' + ((code >> 6) & 7) + ((code >> 3) & 7) + (code & 7); }
  function icomMemWrite(book) {
    var out = MEM_HEADS.join(',') + '\r\n';
    book.chans.forEach(function (c) {
      if (!memChannel(c)) return;
      var dv = c.mode === M.DV, z = zoneOf(book, c.ch);
      out += (z ? (z.no + ',' + field(z.name)) : ',') + ',';
      out += c.ch + ',';
      out += field(c.name);
      out += ',OFF,';
      out += mhz(c.rx) + ',';
      if (c.tx !== 0 && c.tx > c.rx) out += 'DUP+,' + mhz(c.tx - c.rx);
      else if (c.tx !== 0 && c.tx < c.rx) out += 'DUP-,' + mhz(c.rx - c.tx);
      else out += 'OFF,';
      out += ',';
      out += memMode(c) + ',OFF,1,';
      var isTone = function (s) { return s !== null && s.t !== undefined; };
      var isDcs = function (s) { return s !== null && s.t === undefined; };
      if (dv) { out += 'OFF,,,,,'; }
      else if (isTone(c.txSq) && sqEq(c.txSq, c.rxSq)) { out += 'TSQL,' + sqText(c.txSq) + ',' + sqText(c.txSq) + ',,'; }
      else if (isTone(c.txSq)) { out += 'TONE,' + sqText(c.txSq) + ',,,,'; }
      else if (isDcs(c.txSq) || isDcs(c.rxSq)) {
        var tcode = isDcs(c.txSq) ? c.txSq.d : null, ti = isDcs(c.txSq) ? !!c.txSq.i : false;
        var rcode = isDcs(c.rxSq) ? c.rxSq.d : null, ri = isDcs(c.rxSq) ? !!c.rxSq.i : false;
        var code = tcode !== null ? tcode : (rcode !== null ? rcode : 0);
        out += 'DTCS,,,' + dcsDigits(code) + ',' + (ti === ri ? (ti ? 'BOTH R' : 'BOTH N') : ('T' + (ti ? 'R' : 'N') + '-R' + (ri ? 'R' : 'N'))) + ',';
      } else { out += 'OFF,,,,,'; }
      out += ',,';
      if (dv) out += 'CQCQCQ,' + field(c.rpt1) + ',' + field(c.rpt2);
      else out += ',,';
      out += ',OFF,';
      out += '\r\n';
    });
    return out;
  }

  // ---------------------------------------------------------------- export: Yaesu FTM-6000 ADMS CSV
  // Mirrors crates/codeplug/src/adms.rs write(): analog FM/AM only, no header.
  function admsChannel(c) { return c.mode === M.FM || c.mode === M.AM; }
  function admsField(s, max) {
    var out = '';
    for (var i = 0; i < s.length && out.length < max; i++) {
      var code = s.charCodeAt(i);
      out += (code === 44 || code === 13 || code === 10 || code < 32 || code > 126) ? ' ' : s[i];
    }
    return out;
  }
  function admsCtcss(t) { return Math.floor(t / 10) + '.' + (t % 10) + ' Hz'; }
  function admsWrite(book) {
    var out = '', slot = 0;
    book.chans.forEach(function (c) {
      if (!admsChannel(c)) return;
      slot++;
      var tx = c.tx === 0 ? c.rx : c.tx, off, dir;
      if (c.tx !== 0 && c.tx > c.rx) { off = c.tx - c.rx; dir = '+RPT'; }
      else if (c.tx !== 0 && c.tx < c.rx) { off = c.rx - c.tx; dir = '-RPT'; }
      else { off = 0; dir = 'OFF'; }
      out += slot + ',' + mhz(c.rx) + ',' + mhz(tx) + ',' + mhz(off) + ',' + dir + ',';
      out += (c.mode === M.AM ? 'AM' : 'FM') + ',OFF,';
      out += admsField(c.name, 6) + ',';
      var isTone = function (s) { return s !== null && s.t !== undefined; };
      var isDcs = function (s) { return s !== null && s.t === undefined; };
      if (isTone(c.txSq)) {
        out += (isTone(c.rxSq) && sqEq(c.txSq, c.rxSq) ? 'TONE SQL,' : 'TONE,') + admsCtcss(c.txSq.t) + ',,';
      } else if (isDcs(c.txSq)) {
        out += 'DCS,,' + dcsDigits(c.txSq.d) + ',';
      } else { out += 'OFF,,,'; }
      out += ',HIGH,';
      out += (c.skip ? 'NO,' : 'YES,');
      out += '25.0KHz,';
      out += (c.narrow ? 'ON,' : 'OFF,');
      out += 'OFF,';
      out += admsField(c.comment, 64) + ',';
      out += '0\r\n';
    });
    return out;
  }

  // ---------------------------------------------------------------- export: what each target leaves out
  var EXPORT_FORMATS = ['anytone', 'gd77', 'chirp', 'icom', 'icommem', 'adms'];
  function fmtLabel(f) {
    return { anytone: 'AnyTone: analog FM and DMR', gd77: 'OpenGD77: analog FM and DMR',
      chirp: 'CHIRP: analog FM/WFM/AM/SSB/CW/RTTY and D-STAR', icom: 'Icom repeater list: analog FM and D-STAR',
      icommem: 'Icom memory CSV: analog FM/WFM/AM/SSB/CW/RTTY and D-STAR', adms: 'Yaesu FTM-6000 ADMS: analog FM and AM' }[f];
  }
  function fmtHolds(f, c) {
    if (f === 'anytone' || f === 'gd77') return c.mode === M.FM || c.mode === M.DMR;
    if (f === 'chirp' || f === 'icommem') return [M.FM, M.WFM, M.AM, M.USB, M.LSB, M.CW, M.RTTY, M.DV].indexOf(c.mode) >= 0;
    if (f === 'adms') return c.mode === M.FM || c.mode === M.AM;
    return c.mode === M.FM || c.mode === M.DV;
  }
  function exportReport(book) {
    var out = '# ShackBox code plug export: what each target leaves out\r\n';
    EXPORT_FORMATS.forEach(function (f) {
      out += fmtLabel(f) + '\r\n';
      var any = false, head = function (c) { return '  CH ' + c.ch + ' ' + c.name + ': '; };
      book.chans.forEach(function (c) {
        if (!fmtHolds(f, c)) { out += head(c) + modeText(c.mode, c.narrow) + ' channel left out\r\n'; any = true; return; }
        if ((f === 'anytone' || f === 'gd77') && c.mode === M.DMR && c.dest.k === 'num') {
          out += head(c) + 'talk group ' + c.dest.v + ' has no contact name\r\n'; any = true;
        }
        if (f === 'icom') {
          if (c.tx === 0) { out += head(c) + 'receive-only kept as transmit\r\n'; any = true; }
          var dcs = function (s) { return s !== null && s.t === undefined; };
          if (dcs(c.rxSq) || dcs(c.txSq)) { out += head(c) + 'DCS tone left out\r\n'; any = true; }
          if (c.mode === M.DV && c.dest.k === 'dest' && book.dests[c.dest.i] && book.dests[c.dest.i].kind === 4) {
            out += head(c) + 'reflector link left out (set to CQCQCQ)\r\n'; any = true;
          }
        }
        if (f === 'icommem') {
          if (c.tx === 0) { out += head(c) + 'receive-only kept as simplex\r\n'; any = true; }
          var isDcs = function (s) { return s !== null && s.t === undefined; };
          if (isDcs(c.txSq) && isDcs(c.rxSq) && c.txSq.d !== c.rxSq.d) {
            out += head(c) + 'DCS receive code left out (transmit code kept)\r\n'; any = true;
          }
          if (c.mode === M.DV && c.dest.k === 'dest' && book.dests[c.dest.i] && book.dests[c.dest.i].kind === 4) {
            out += head(c) + 'reflector link left out (set to CQCQCQ)\r\n'; any = true;
          }
        }
        if (f === 'adms') {
          if (c.tx === 0) { out += head(c) + 'receive-only kept as simplex\r\n'; any = true; }
          if (c.name.length > 6) { out += head(c) + 'name cut to 6 characters\r\n'; any = true; }
          var dcsInv = function (s) { return s !== null && s.t === undefined && !!s.i; };
          if (dcsInv(c.txSq) || dcsInv(c.rxSq)) { out += head(c) + 'DCS polarity left out\r\n'; any = true; }
        }
        if (f !== 'anytone' && c.rule) { out += head(c) + 'transmit rule left out\r\n'; any = true; }
      });
      if (!any) out += '  (nothing left out)\r\n';
    });
    return out;
  }

  // ---------------------------------------------------------------- importers: shared
  function unset(s) {
    s = trim(s);
    return ['None', 'Off', '-', 'N/A'].some(function (u) { return ieq(s, u); }) ? '' : s;
  }
  function numFix(s) {
    s = trim(s);
    var out = '';
    for (var i = 0; i < s.length && out.length < 24; i++) {
      var c = s[i] === ',' ? '.' : s[i];
      if (!/[0-9.+\-]/.test(c)) break;
      out += c;
    }
    return out;
  }
  function name16(s) { return cut(s, NAME_LEN); }
  function rows(text, file, cols, need, sink, each) {
    var delim = sniffDelim(text), rs = new Records(text, delim, false), map = null, r;
    while ((r = rs.next()) !== null) {
      if (r.bad) { sink.put(file, r.line, W.Fields); if (map === null) return delim; continue; }
      if (map === null) {
        map = cols.map(function (names) { return findCol(r.f, names, true); });
        if (need.some(function (i) { return map[i] === null; })) { sink.put(file, r.line, W.Header); return delim; }
        continue;
      }
      var f = map.map(function (c) { return c === null ? '' : (r.f[c] === undefined ? '' : r.f[c]); });
      each(r.line, f, r.f);
    }
    return delim;
  }
  function Notes() { this.w = []; }
  Notes.prototype.add = function (w) { if (this.w.indexOf(w) < 0 && this.w.length < 4) this.w.push(w); };

  function addImported(book, row, notes, opts, file, line, s) {
    var a = attempt(function () { return book.checkChannel(row, opts); });
    if (a.w) { s.put(file, line, a.w); return null; }
    var c = a.ok;
    for (var i = 0; i < book.chans.length; i++) {
      var o = book.chans[i];
      if (sameAs(o, c) && (ieq(o.name, c.name) || o.site !== '' || c.site !== '')) {
        book.mergeInto(i, c);
        s.put(file, line, W.Merged, o.ch);
        return o.ch;
      }
    }
    var b = attempt(function () { return book.pushChannel(c); });
    if (b.w) { s.put(file, line, b.w); return null; }
    s.sum.channels++;
    notes.w.forEach(function (w) { s.put(file, line, w); });
    var ro = rxOnlyOf(c.mode, c.rx, c.tx, opts.region);
    if (ro !== null) s.put(file, line, ro);
    return c.ch;
  }

  var U_ID = ['RADIO_ID', 'Radio ID', 'DMR ID', 'DMRID', 'DMR_ID', 'ID'], U_NXDN = ['NXDN_ID', 'NXDN ID'],
    U_P25 = ['P25_ID', 'P25 ID'], U_CALL = ['CALL', 'CALLSIGN', 'Call Sign'], U_NAME = ['NAME', 'Full Name'],
    U_FIRST = ['FIRST_NAME', 'First Name', 'FNAME'], U_LAST = ['LAST_NAME', 'Last Name', 'SURNAME'], U_CITY = ['CITY'],
    U_STATE = ['STATE', 'Province'], U_COUNTRY = ['COUNTRY'];
  // ids: 'dmr' or 'nxdn'
  function importPeople(text, ids, book, sink) {
    var cols = [U_ID, U_CALL, U_NAME, U_FIRST, U_LAST, U_CITY, U_STATE, U_COUNTRY, U_NXDN, U_P25];
    rows(text, F.People, cols, [1], sink, function (line, f) {
      var name = f[2];
      if (name === '') {
        var first = trim(f[3]), last = trim(f[4]);
        name = (first + (first === '' || last === '' ? '' : ' ') + last).slice(0, 48);
      }
      var dmr = ids === 'dmr' ? f[0] : '', nx = ids === 'dmr' ? f[8] : (f[8] === '' ? f[0] : f[8]);
      var a = attempt(function () { return book.addPerson([f[1], dmr, nx, f[9], name, f[5], f[6], f[7]], line); });
      if (a.w) sink.put(F.People, line, a.w);
    });
  }
  var C_NAME = ['Name', 'Contact Name', 'Contact'], C_ID = ['Radio ID', 'ID', 'Call_ID', 'Call ID', 'TG/DMR ID'],
    C_TYPE = ['Call Type', 'Call_Type', 'ID Type', 'Type'];
  function contactType(s) {
    s = unset(s);
    var is = function (l) { return l.some(function (w) { return ieq(s, w); }); };
    if (s === '' || is(['Group', 'Group Call', 'GROUP'])) return 'GROUP';
    if (is(['Private', 'Private Call'])) return 'PRIVATE';
    if (is(['All', 'AllCall', 'All Call'])) return 'ALL';
    return null;
  }
  function dmrDest(name, id, kind) {
    var r = new Row(8);
    r.set(D.NAME, name); r.set(D.MODE, 'DMR'); r.set(D.ID, trim(id)); r.set(D.TYPE, contactType(kind) || '?');
    return r;
  }
  function addDestMerging(book, row) {
    var a = attempt(function () { return book.addDest(row); });
    if (!a.w) return { i: a.ok, merged: false };
    if (a.w !== W.DestRepeat) no(a.w);
    var name = row.v[D.NAME] || '', i = book.destIndex(name);
    if (i === null) no(W.DestRepeat);
    var idT = row.v[D.ID], id = idT === null ? null : parseU32(idT);
    var d = book.dests[i], ty = row.v[D.TYPE] || '';
    if (id !== null && d.id === id && modeName(d.mode) === (row.v[D.MODE] || '') && ieq(KIND_TEXT[d.kind], ty)) {
      return { i: i, merged: true };
    }
    no(W.DestRepeat);
  }
  function importDests(text, book, sink) {
    rows(text, F.Destinations, [C_NAME, C_ID, C_TYPE], [0, 1], sink, function (line, f) {
      var n = name16(f[0]), row = dmrDest(n[0], f[1], f[2]);
      var a = attempt(function () { return addDestMerging(book, row); });
      if (a.w) { sink.put(F.Destinations, line, a.w); return; }
      if (a.ok.merged) sink.put(F.Destinations, line, W.Merged, a.ok.i + 1);
      else { sink.sum.dests++; if (n[1]) sink.put(F.Destinations, line, W.NameCut); }
    });
  }
  function chText(ch) { return String(ch); }

  // ---------------------------------------------------------------- AnyTone
  var AT_COLS = [['Channel Name'], ['Receive Frequency'], ['Transmit Frequency'], ['Channel Type'], ['Band Width'],
    ['CTCSS/DCS Decode'], ['CTCSS/DCS Encode'], ['Contact', 'Contact/TG'], ['Contact Call Type', 'Contact/TG Call Type'],
    ['Contact TG/DMR ID', 'Contact/TG TG/DMR ID'], ['Color Code', 'RX Color Code'], ['Slot'], ['Receive Group List'],
    ['PTT Prohibit'], ['No.'], ['Busy Lock/TX Permit', 'TX Permit', 'Busy Lock']];
  // the transmit rule nearest a "Busy Lock/TX Permit", and whether it is the
  // same rule (crates/codeplug/src/anytone.rs permit)
  function permit(v, digital) {
    v = v.toLowerCase().replace(/[^a-z0-9]/g, '');
    if (v === '' || v.indexOf('always') >= 0) return [0, true];
    if (v.indexOf('different') >= 0 || v.indexOf('codefree') >= 0) return digital ? [RULE_CC, true] : [RULE_FREE, false];
    return [RULE_FREE, v.indexOf('free') >= 0 || v.indexOf('busy') >= 0];
  }
  function has(s, w) { return lower(s).indexOf(lower(w)) >= 0; }
  function anytone(files, book, opts, sink) {
    importDests(files.talkgroups || '', book, sink);
    var next = 1;
    rows(files.channel || '', F.Channels, AT_COLS, [1, 3], sink, function (line, f) {
      var row = new Row(CHAN_HEADS.length), notes = new Notes(), ch = book.freeCh(next);
      if (ch === null) { sink.put(F.Channels, line, W.Full); return; }
      next = ch + 1;
      row.set(C.CH, chText(ch));
      if (row.setCut(C.NAME, f[0], NAME_LEN)) notes.add(W.NameCut);
      row.set(C.RX, trim(f[1]));
      var ty = trim(f[3]), digital;
      if (has(ty, 'TX A')) digital = false;
      else if (has(ty, 'TX D')) digital = true;
      else digital = ty !== '' && (ty[0] === 'D' || ty[0] === 'd');
      if (ieq(unset(f[13]), 'On')) row.set(C.TX, 'OFF'); else row.set(C.TX, trim(f[2]));
      if (digital) {
        row.set(C.MODE, 'DMR');
        var cc = unset(f[10]), slot = unset(f[11]);
        row.set(C.CODE, (cc === '' ? '1' : cc) + '/' + (slot === '' ? '1' : slot));
        var cname = unset(f[7]);
        if (cname !== '') {
          var n = name16(cname)[0], i = null;
          if (n !== '') {
            i = book.destIndex(n);
            if (i === null) { var a = attempt(function () { return addDestMerging(book, dmrDest(n, f[9], f[8])); }); i = a.w ? null : a.ok.i; }
          }
          if (i !== null) row.set(C.DEST, book.dests[i].name); else notes.add(W.DestDropped);
        }
        if (unset(f[12]) !== '') notes.add(W.Dropped);
      } else {
        var narrow = trim(f[4]).indexOf('12.5') === 0;
        row.set(C.MODE, narrow ? 'NFM' : 'FM');
        row.set(C.TXTONE, unset(f[6]));
        row.set(C.RXTONE, unset(f[5]));
      }
      var p = permit(unset(f[15]), digital);
      row.set(C.TXRULE, RULES[p[0]]);
      if (!p[1]) notes.add(W.Dropped);
      addImported(book, row, notes, opts, F.Channels, line, sink);
    });
    book.sortChannels();
    rows(files.zone || '', F.Zones, [['Zone Name'], ['Zone Channel Member'], ['Zone Channel Member RX Frequency']], [0, 1], sink,
      function (line, f) {
        var zn = name16(f[0]);
        if (zn[1]) sink.put(F.Zones, line, W.NameCut);
        var freqs = f[2].split('|'), members = f[1].split('|');
        members.forEach(function (member, k) {
          var fq = k < freqs.length ? trim(freqs[k]) : '', m = trim(member);
          if (m === '') return;
          var mn = name16(m)[0], rx = parseMhz(fq) || 0;
          var c = book.channelNamed(mn, rx) || book.channelNamed(mn, 0);
          var a = c ? attempt(function () { return book.addZoneMember(zn[0], chText(c.ch)); }) : { w: W.ZoneChannel };
          if (a.w) sink.put(F.Zones, line, a.w); else sink.sum.zone_members++;
        });
      });
    importPeople(files.digital_contacts || '', 'dmr', book, sink);
  }

  // ---------------------------------------------------------------- OpenGD77
  var GD_COLS = [['Channel Name'], ['Channel Type'], ['Rx Frequency'], ['Tx Frequency'], ['Bandwidth (kHz)', 'Bandwidth'],
    ['Colour Code', 'Color Code'], ['Timeslot'], ['Contact'], ['TG List'], ['RX Tone'], ['TX Tone'], ['Rx Only'], ['Lat'],
    ['Long', 'Lon', 'Longitude']];
  function lists(text, file, names, member, sink, each) {
    var nameCol = null, isMember = [], delim = sniffDelim(text), rs = new Records(text, delim, false), header = true, r;
    while ((r = rs.next()) !== null) {
      if (r.bad) { sink.put(file, r.line, W.Fields); continue; }
      var rec = r.f;
      if (header) {
        header = false;
        nameCol = findCol(rec, names, true);
        if (nameCol === null) {
          for (var i = 0; i < rec.length; i++) {
            var h = rec[i];
            if (!(h === '#' || ieq(h, 'No') || ieq(h, 'No.'))) { nameCol = i; break; }
          }
        }
        var nc = nameCol === null ? 0 : nameCol, any = false;
        for (var j = 0; j < Math.min(rec.length, 256); j++) {
          var hh = rec[j];
          if (j !== nc && hh.length >= member.length && ieq(hh.slice(0, member.length), member)) { isMember[j] = true; any = true; }
        }
        if (!any) for (var k = 0; k < 256; k++) isMember[k] = k > nc && k < rec.length;
        continue;
      }
      var nc2 = nameCol === null ? 0 : nameCol;
      var name = trim(rec[nc2] === undefined ? '' : rec[nc2]).slice(0, 40);
      each(r.line, name, rec, isMember);
    }
  }
  function toneText(raw, fixed) { return raw !== '' && (raw[0] === 'D' || raw[0] === 'd') ? raw : fixed; }
  function gd77(files, book, opts, sink) {
    importDests(files.contacts || '', book, sink);
    lists(files.tg_lists || '', F.RxGroups, ['TG List Name', 'Name', 'TG List'], 'Contact', sink, function (line, name, rec, isM) {
      var g = name16(name);
      if (g[1]) sink.put(F.RxGroups, line, W.NameCut);
      for (var i = 0; i < rec.length; i++) {
        if (!isM[i]) continue;
        var m = unset(rec[i]);
        if (m === '') continue;
        var mn = name16(m)[0];
        var a = attempt(function () { return book.addGroupMember(g[0], mn); });
        if (a.w) sink.put(F.RxGroups, line, a.w); else sink.sum.group_members++;
      }
    });
    var next = 1, delim = sniffDelim(files.channels || '');
    var fix = function (s) { return (delim === ';' ? numFix(s) : trim(s)).slice(0, 24); };
    rows(files.channels || '', F.Channels, GD_COLS, [1, 2], sink, function (line, f) {
      var row = new Row(CHAN_HEADS.length), notes = new Notes(), ch = book.freeCh(next);
      if (ch === null) { sink.put(F.Channels, line, W.Full); return; }
      next = ch + 1;
      row.set(C.CH, chText(ch));
      if (row.setCut(C.NAME, f[0], NAME_LEN)) notes.add(W.NameCut);
      row.set(C.RX, fix(f[2]));
      if (parseYes(trim(f[11])) === true) row.set(C.TX, 'OFF'); else row.set(C.TX, fix(f[3]));
      if (ieq(trim(f[1]), 'Digital')) {
        row.set(C.MODE, 'DMR');
        var cc = unset(f[5]), ts = unset(f[6]);
        row.set(C.CODE, (cc === '' ? '1' : cc) + '/' + (ts === '' ? '1' : ts));
        var c = unset(f[7]);
        if (c !== '') { var cn = name16(c)[0]; if (book.destIndex(cn) !== null) row.set(C.DEST, cn); else notes.add(W.DestDropped); }
        var g = unset(f[8]);
        if (g !== '') { var gn = name16(g)[0]; if (book.groupIndex(gn) !== null) row.set(C.RXGROUP, gn); else notes.add(W.Dropped); }
      } else {
        var bw = trim(f[4]), narrow = bw.indexOf('12.5') === 0 || bw.indexOf('12,5') === 0;
        row.set(C.MODE, narrow ? 'NFM' : 'FM');
        row.set(C.TXTONE, toneText(unset(f[10]), fix(unset(f[10]))));
        row.set(C.RXTONE, toneText(unset(f[9]), fix(unset(f[9]))));
      }
      var la = fix(unset(f[12])), lo = fix(unset(f[13])), zero = function (v) { return parseDeg(v) === 0; };
      if (la !== '' && lo !== '' && !(zero(la) && zero(lo))) { row.set(C.LAT, la); row.set(C.LON, lo); }
      addImported(book, row, notes, opts, F.Channels, line, sink);
    });
    book.sortChannels();
    lists(files.zones || '', F.Zones, ['Zone Name', 'Name'], 'Channel', sink, function (line, name, rec, isM) {
      var z = name16(name);
      if (z[1]) sink.put(F.Zones, line, W.NameCut);
      for (var i = 0; i < rec.length; i++) {
        if (!isM[i]) continue;
        var m = unset(rec[i]);
        if (m === '') continue;
        var c = book.channelNamed(name16(m)[0], 0);
        var a = c ? attempt(function () { return book.addZoneMember(z[0], chText(c.ch)); }) : { w: W.ZoneChannel };
        if (a.w) sink.put(F.Zones, line, a.w); else sink.sum.zone_members++;
      }
    });
  }

  // ---------------------------------------------------------------- Baofeng DM-32UV
  // the CPS's CSV files, and those Codeplugger (James Dawdy, KQ9I) makes for it (crates/codeplug/src/dm32.rs)
  var DM_COLS = [['Channel Name'], ['Channel Type'], ['RX Frequency[MHz]'], ['TX Frequency[MHz]'], ['Band Width'], ['TX Admit'],
    ['Forbid TX'], ['TX Contact'], ['RX Group List'], ['Color Code'], ['Time Slot'], ['Encryption'], ['CTC/DCS Decode'],
    ['CTC/DCS Encode']];
  function dm32(files, book, opts, sink) {
    importDests(files.talkgroups || '', book, sink);
    importDests(files.contacts || '', book, sink);
    rows(files.rx_groups || '', F.RxGroups, [['RX Group Name'], ['Contact Members']], [0, 1], sink, function (line, f) {
      var g = name16(f[0]);
      if (g[1]) sink.put(F.RxGroups, line, W.NameCut);
      f[1].split('|').forEach(function (member) {
        var m = trim(member);
        if (m === '') return;
        var a = attempt(function () { return book.addGroupMember(g[0], name16(m)[0]); });
        if (a.w) sink.put(F.RxGroups, line, a.w); else sink.sum.group_members++;
      });
    });
    var next = 1;
    rows(files.channels || '', F.Channels, DM_COLS, [1, 2], sink, function (line, f) {
      var row = new Row(CHAN_HEADS.length), notes = new Notes(), ch = book.freeCh(next);
      if (ch === null) { sink.put(F.Channels, line, W.Full); return; }
      next = ch + 1;
      row.set(C.CH, chText(ch));
      if (row.setCut(C.NAME, f[0], NAME_LEN)) notes.add(W.NameCut);
      var rx = trim(f[2]), hz = parseMhz(rx) || 0;
      row.set(C.RX, rx);
      var digital = has(f[1], 'Digital'), am = !digital && hz >= 108000000 && hz < 137000000;
      if (am || trim(f[6]) === '1') row.set(C.TX, 'OFF'); else row.set(C.TX, trim(f[3]));
      if (digital) {
        row.set(C.MODE, 'DMR');
        var cc = unset(f[9]), slot = unset(f[10]).split(' ').pop();
        row.set(C.CODE, (cc === '' ? '1' : cc) + '/' + (slot === '' ? '1' : slot));
        var c = unset(f[7]);
        if (c !== '') { var cn = name16(c)[0]; if (book.destIndex(cn) !== null) row.set(C.DEST, cn); else notes.add(W.DestDropped); }
        var g = unset(f[8]);
        if (g !== '') { var gn = name16(g)[0]; if (book.groupIndex(gn) !== null) row.set(C.RXGROUP, gn); else notes.add(W.Dropped); }
        if (trim(f[11]) === '1') notes.add(W.Dropped);
      } else if (am) row.set(C.MODE, 'AM');
      else {
        row.set(C.MODE, trim(f[4]).indexOf('12.5') === 0 ? 'NFM' : 'FM');
        row.set(C.RXTONE, unset(f[12]));
        row.set(C.TXTONE, unset(f[13]));
      }
      // "Channel Idle" or "Allow TX"; a word not known here is taken as Channel Idle
      var v = unset(f[5]), always = v === '' || ieq(v, 'Allow TX');
      row.set(C.TXRULE, RULES[always ? 0 : RULE_FREE]);
      if (!always && !ieq(v, 'Channel Idle')) notes.add(W.Dropped);
      addImported(book, row, notes, opts, F.Channels, line, sink);
    });
    book.sortChannels();
    rows(files.zones || '', F.Zones, [['Zone Name'], ['Channel Members']], [0, 1], sink, function (line, f) {
      var z = name16(f[0]);
      if (z[1]) sink.put(F.Zones, line, W.NameCut);
      f[1].split('|').forEach(function (member) {
        var m = trim(member);
        if (m === '') return;
        var c = book.channelNamed(name16(m)[0], 0);
        var a = c ? attempt(function () { return book.addZoneMember(z[0], chText(c.ch)); }) : { w: W.ZoneChannel };
        if (a.w) sink.put(F.Zones, line, a.w); else sink.sum.zone_members++;
      });
    });
  }

  // ---------------------------------------------------------------- Icom repeater list
  var IC_COLS = [['Group No', 'Group Number', 'Group'], ['Group Name'], ['Name'], ['Sub Name'],
    ['Repeater Call Sign', 'Call Sign', 'Callsign', 'Repeater Callsign'], ['Gateway Call Sign', 'GW Call Sign', 'Gateway Callsign'],
    ['Frequency'], ['Dup', 'Duplex'], ['Offset', 'Offset Freq', 'Offset Frequency'], ['Mode', 'Type'], ['TONE'],
    ['Repeater Tone'], ['USE (FROM)', 'RPT1USE', 'USE'], ['Latitude', 'Lat'], ['Longitude', 'Lon', 'Long']];
  // [text, length] with length 9 for one that cannot be a call field
  function normCall(s) {
    s = trim(s);
    var sp = s.lastIndexOf(' ');
    if (sp >= 0 && s.length - sp === 2) {
      var base = trim(s.slice(0, sp));
      if (base.length > 7) return ['', 9];
      return [(base + '       ').slice(0, 7) + s[sp + 1], 8];
    }
    if (s.length > 8) return ['', 9];
    return [s, s.length];
  }
  function icom(text, book, opts, sink) {
    var next = 1;
    rows(text, F.Channels, IC_COLS, [2, 6], sink, function (line, f) {
      var row = new Row(CHAN_HEADS.length), notes = new Notes(), ch = book.freeCh(next);
      if (ch === null) { sink.put(F.Channels, line, W.Full); return; }
      next = ch + 1;
      row.set(C.CH, chText(ch));
      if (row.setCut(C.NAME, f[2], NAME_LEN)) notes.add(W.NameCut);
      if (row.setCut(C.COMMENT, f[3], COMMENT_LEN)) notes.add(W.NameCut);
      var rxT = numFix(f[6]), rx = parseMhz(rxT) || 0;
      row.set(C.RX, rxT);
      var dup = trim(f[7]), off = parseMhz(numFix(f[8])) || 0, tx;
      if (ieq(dup, 'DUP+') || dup === '+') tx = rx + off > 4294967295 ? null : rx + off;
      else if (ieq(dup, 'DUP-') || dup === '-') tx = rx - off > 0 ? rx - off : null;
      else tx = rx;
      if (tx === null) row.set(C.TX, '?'); else if (tx !== rx) row.set(C.TX, mhz(tx));
      var ty = trim(f[9]), fm = has(ty, 'FM') && !has(ty, 'DV');
      var c1 = normCall(f[4]), n1 = c1[1];
      var site = trim(n1 === 8 ? c1[0].slice(0, 7) : c1[0].slice(0, Math.min(n1, 8)));
      row.set(C.SITE, site);
      if (fm) {
        var narrow = has(ty, 'FM-N') || has(ty, 'FMN') || has(ty, 'NFM');
        row.set(C.MODE, narrow ? 'NFM' : 'FM');
        var tone = trim(f[10]), t = numFix(f[11]);
        if (ieq(tone, 'TONE')) row.set(C.TXTONE, t);
        else if (ieq(tone, 'TSQL')) { row.set(C.TXTONE, t); row.set(C.RXTONE, t); }
      } else {
        row.set(C.MODE, 'DV');
        if (n1 > 0) {
          var c2 = normCall(f[5]);
          row.set(C.RPT1, n1 > 8 ? '?' : c1[0]);
          row.set(C.RPT2, c2[1] > 8 ? '?' : c2[0]);
        }
        row.set(C.DEST, 'CQCQCQ');
      }
      if (ieq(unset(f[12]), 'NO')) row.set(C.SKIP, 'Y');
      var la = numFix(unset(f[13])), lo = numFix(unset(f[14])), zero = function (v) { return parseDeg(v) === 0; };
      if (la !== '' && lo !== '' && !(zero(la) && zero(lo))) { row.set(C.LAT, la); row.set(C.LON, lo); }
      var kept = addImported(book, row, notes, opts, F.Channels, line, sink);
      if (kept !== null) {
        var gname = trim(f[1]), zn = gname === '' ? 'GROUP ' + trim(f[0]) : gname;
        var z = name16(zn)[0];
        if (z !== '') {
          var a = attempt(function () { return book.addZoneMember(z, chText(kept)); });
          if (a.w) sink.put(F.Zones, line, a.w); else sink.sum.zone_members++;
        }
      }
    });
  }

  // ---------------------------------------------------------------- Icom memory channels
  var IM_COLS = [['Group No', 'Group Number', 'Group'], ['Group Name'], ['Name'], ['Frequency'], ['Dup', 'Duplex'],
    ['Offset', 'Offset Freq', 'Offset Frequency'], ['Mode'], ['TONE'], ['Repeater Tone'], ['TSQL Frequency', 'TSQL'],
    ['DTCS Code'], ['DTCS Polarity'], ['Your Call Sign', 'UR Call Sign', 'URCALL'], ['RPT1 Call Sign', 'RPT1CALL'],
    ['RPT2 Call Sign', 'RPT2CALL'], ['Split'], ['Frequency(2)']];
  var IM_GN = 0, IM_GNAME = 1, IM_NAME = 2, IM_FREQ = 3, IM_DUP = 4, IM_OFF = 5, IM_MODE = 6, IM_TMODE = 7,
    IM_RTONE = 8, IM_TSQL = 9, IM_DCODE = 10, IM_DPOL = 11, IM_UR = 12, IM_R1 = 13, IM_R2 = 14, IM_SPLIT = 15, IM_FREQ2 = 16;
  function imMode(s) {
    s = trim(s);
    if (s === '') return 'FM';
    var u = s.toUpperCase();
    return (u === 'FM-N' || u === 'FMN') ? 'NFM' : s;
  }
  function imDtcsPol(s) {
    s = trim(s);
    if (ieq(s, 'BOTH R')) return [true, true];
    if (ieq(s, 'BOTH N') || s.indexOf('-') < 0) return [false, false];
    var p = s.split('-'), left = p[0] || '', right = p[1] || '';
    var inv = function (q) { return q.length > 1 && (q[1] === 'R' || q[1] === 'r'); };
    return [inv(left), inv(right)];
  }
  function imSetDtcs(row, col, code, inv) {
    var c = numFix(code);
    if (c === '') return;
    row.set(col, 'D' + c + (inv ? 'I' : 'N'));
  }
  function icomMem(text, book, opts, sink) {
    var next = 1;
    rows(text, F.Channels, IM_COLS, [IM_FREQ], sink, function (line, f) {
      var row = new Row(CHAN_HEADS.length), notes = new Notes(), ch = book.freeCh(next);
      if (ch === null) { sink.put(F.Channels, line, W.Full); return; }
      next = ch + 1;
      row.set(C.CH, chText(ch));
      if (row.setCut(C.NAME, f[IM_NAME], NAME_LEN)) notes.add(W.NameCut);
      var mt = imMode(f[IM_MODE]);
      row.set(C.MODE, mt);
      var dv = ieq(mt, 'DV'), fm = ieq(mt, 'FM') || ieq(mt, 'NFM');
      var rxT = numFix(f[IM_FREQ]), rx = parseMhz(rxT) || 0;
      row.set(C.RX, rxT);
      var split = ieq(unset(f[IM_SPLIT]), 'ON');
      var dup = trim(f[IM_DUP]), off = parseMhz(numFix(f[IM_OFF])) || 0;
      if (split) {
        var tx2 = numFix(f[IM_FREQ2]), t2 = parseMhz(tx2) || 0;
        if (t2 !== 0 && t2 !== rx) row.set(C.TX, tx2);
        else if (t2 === 0) row.set(C.TX, '?');
      } else {
        var tx;
        if (ieq(dup, 'DUP+') || dup === '+') tx = rx + off > 4294967295 ? null : rx + off;
        else if (ieq(dup, 'DUP-') || dup === '-') tx = rx - off > 0 ? rx - off : null;
        else tx = rx;
        if (tx === null) row.set(C.TX, '?'); else if (tx !== rx) row.set(C.TX, mhz(tx));
      }
      if (fm) {
        var tmode = trim(f[IM_TMODE]);
        if (ieq(tmode, 'TONE')) row.set(C.TXTONE, numFix(f[IM_RTONE]));
        else if (ieq(tmode, 'TSQL')) { row.set(C.TXTONE, numFix(f[IM_TSQL])); row.set(C.RXTONE, numFix(f[IM_TSQL])); }
        else if (ieq(tmode, 'DTCS')) {
          var pol = imDtcsPol(f[IM_DPOL]);
          imSetDtcs(row, C.TXTONE, f[IM_DCODE], pol[0]);
          imSetDtcs(row, C.RXTONE, f[IM_DCODE], pol[1]);
        } else if (tmode !== '' && !ieq(tmode, 'OFF')) notes.add(W.Dropped);
      } else if (dv) {
        row.set(C.DEST, trim(f[IM_UR]));
        row.set(C.RPT1, trim(f[IM_R1]));
        row.set(C.RPT2, trim(f[IM_R2]));
      }
      if (split) notes.add(W.Dropped);
      var kept = addImported(book, row, notes, opts, F.Channels, line, sink);
      if (kept !== null) {
        var gname = trim(f[IM_GNAME]), zn = gname === '' ? 'GROUP ' + trim(f[IM_GN]) : gname;
        var z = name16(zn)[0];
        if (z !== '') {
          var a = attempt(function () { return book.addZoneMember(z, chText(kept)); });
          if (a.w) sink.put(F.Zones, line, a.w); else sink.sum.zone_members++;
        }
      }
    });
  }

  // ---------------------------------------------------------------- DVRef reflector lists (via the dvdir line formats)
  var WS_RE = /[\t\n\x0b\x0c\r ]+/g;
  function dvTrim(s) { return s.replace(/^[\t\n\x0b\x0c\r ]+/, '').replace(/[\t\n\x0b\x0c\r ]+$/, ''); }
  function u32dec(s) {
    if (s === '' || !/^[0-9]+$/.test(s)) return null;
    var v = parseInt(s, 10);
    return v > 4294967295 ? null : v;
  }
  function dvPort(s) {
    if (s === '') return 0;
    var v = u32dec(s);
    return (v === null || v > 65535) ? null : v;
  }
  function dvHostOk(h) { return !(h === '' || /[\t\n\x0b\x0c\r ]/.test(h) || h.length > 64); }
  // parse one already-trimmed, comment-stripped line; null = dvdir would refuse it
  function dvParse(source, line) {
    if (source === 'ysf') {
      var f = line.split(';');
      if (f.length > 12 || f.length < 5) return null;
      var host = dvTrim(f[3]);
      if (!dvHostOk(host)) return null;
      var port = dvPort(dvTrim(f[4]));
      if (port === null) return null;
      var num = u32dec(dvTrim(f[0]));
      return { number: num === null ? 0 : num, name: dvTrim(f[1]), host: host, port: port };
    }
    // P25 / NXDN: number host port (whitespace)
    var g = line.split(WS_RE);
    if (g.length > 12 || g.length < 2) return null;
    var number = u32dec(g[0]);
    if (number === null) return null;
    if (!dvHostOk(g[1])) return null;
    var p = g.length > 2 ? dvPort(g[2]) : 0;
    if (p === null) return null;
    return { number: number, name: '' + number, host: g[1], port: p };
  }
  function dvRow(source, e) {
    var row = new Row(DEST_HEADS.length);
    row.set(D.NAME, name16(e.name)[0]);
    row.set(D.HOST, e.host);
    if (e.port !== 0) row.set(D.PORT, String(e.port));
    var num = String(e.number);
    if (source === 'ysf') { row.set(D.MODE, 'YSF'); row.set(D.ID, num); row.set(D.NETWORK, 'YSF'); }
    else if (source === 'p25') { row.set(D.MODE, 'P25'); row.set(D.TYPE, 'REFLECTOR'); row.set(D.ID, num); row.set(D.NETWORK, 'P25'); }
    else { row.set(D.MODE, 'NXDN'); row.set(D.TYPE, 'REFLECTOR'); row.set(D.ID, num); row.set(D.NETWORK, 'NXDN'); }
    return row;
  }
  // source: 'ysf' | 'p25' | 'nxdn'
  function dvref(text, source, book, sink) {
    var lines = text.split('\n'), ln = 0;
    lines.forEach(function (raw) {
      ln++;
      raw = raw.replace(/\r$/, '');
      var hash = raw.indexOf('#');
      if (hash >= 0) raw = raw.slice(0, hash);
      raw = dvTrim(raw);
      if (raw === '') return;
      var e = dvParse(source, raw);
      if (e === null) { sink.put(F.Destinations, ln, W.Fields); return; }
      var row = dvRow(source, e);
      var a = attempt(function () { return addDestMerging(book, row); });
      if (a.w) { sink.put(F.Destinations, ln, a.w); return; }
      if (a.ok.merged) sink.put(F.Destinations, ln, W.Merged, a.ok.i + 1);
      else sink.sum.dests++;
    });
  }

  // ---------------------------------------------------------------- CHIRP
  var CH_HEADS = ['Location', 'Name', 'Frequency', 'Duplex', 'Offset', 'Tone', 'rToneFreq', 'cToneFreq', 'DtcsCode',
    'DtcsPolarity', 'RxDtcsCode', 'CrossMode', 'Mode', 'Skip', 'Comment', 'URCALL', 'RPT1CALL', 'RPT2CALL'];
  function chirpSquelch(f) {
    function tone(k, fb) { var t = parseTone(f[k] === '' ? f[fb] : f[k]); if (t === null) no(W.Tone); return { t: t }; }
    function dcs(k, fb, inv) { var d = parseDcs(f[k] === '' ? f[fb] : f[k]); if (d === null) no(W.Tone); return { d: d, i: inv }; }
    function pol(s) {
      if (s === '') return [false, false];
      if (s.length !== 2) no(W.Tone);
      return [0, 1].map(function (k) { var c = s[k]; if (c === 'N' || c === 'n') return false; if (c === 'R' || c === 'r') return true; no(W.Tone); });
    }
    var mode = f[5];
    if (mode === '') return [null, null];
    if (ieq(mode, 'Tone')) return [tone(6, 6), null];
    if (ieq(mode, 'TSQL')) { var t = tone(7, 6); return [t, t]; }
    if (ieq(mode, 'DTCS')) { var p = pol(f[9]); return [dcs(8, 8, p[0]), dcs(8, 8, p[1])]; }
    if (!ieq(mode, 'Cross')) no(W.Tone);
    var cross = f[11], ar = cross.indexOf('->');
    if (ar < 0) no(W.Tone);
    function kind(s) { if (s === '') return 0; if (ieq(s, 'Tone')) return 1; if (ieq(s, 'DTCS')) return 2; no(W.Tone); }
    var tk = kind(cross.slice(0, ar)), rk = kind(cross.slice(ar + 2));
    if ((tk === 0 && rk === 0) || (tk === 1 && rk === 0)) no(W.Tone);
    var pl = tk === 2 || rk === 2 ? pol(f[9]) : [false, false];
    var tx = tk === 0 ? null : tk === 1 ? tone(6, 6) : dcs(8, 8, pl[0]);
    var rx = rk === 0 ? null : rk === 1 ? tone(7, 6) : dcs(10, 8, pl[1]);
    return [tx, rx];
  }
  function chirpRow(f, book, notes) {
    var loc = parseU32(f[0]);
    if (loc === null || loc > MAX_CHANNELS) no(W.Ch);
    var ch = loc === 0 || book.channel(loc) !== null ? book.freeCh(1) : loc;
    if (ch === null) no(W.Full);
    var rx = parseMhz(f[2]);
    if (rx === null || rx === 0) no(W.Rx);
    var mn = parseChirpMode(f[12]);
    if (mn === null) no(W.Mode);
    var mode = mn[0], narrow = mn[1], dup = f[3];
    function off() { var o = parseMhz(f[4]); if (o === null) no(W.Tx); return o; }
    var tx;
    if (dup === '') tx = rx;
    else if (dup === '+') { tx = rx + off(); if (tx > 4294967295) no(W.Tx); }
    else if (dup === '-') { tx = rx - off(); if (tx <= 0) no(W.Tx); }
    else if (ieq(dup, 'split')) { tx = off(); if (tx === 0) no(W.Tx); }
    else if (ieq(dup, 'off')) tx = null;
    else no(W.Tx);
    var sq = chirpSquelch(f);
    var r = new Row(CHAN_HEADS.length);
    r.set(C.CH, chText(ch));
    if (r.setCut(C.NAME, f[1], NAME_LEN)) notes.add(W.NameCut);
    if (r.setCut(C.COMMENT, f[14], COMMENT_LEN)) notes.add(W.NameCut);
    r.set(C.MODE, modeText(mode, narrow));
    r.set(C.RX, mhz(rx));
    if (tx === null) r.set(C.TX, 'OFF'); else if (tx !== rx) r.set(C.TX, mhz(tx));
    if (mode === M.FM) { r.set(C.TXTONE, sqText(sq[0])); r.set(C.RXTONE, sqText(sq[1])); }
    else if (sq[0] !== null || sq[1] !== null) notes.add(W.Dropped);
    var skip = f[13];
    if (ieq(skip, 'S')) r.set(C.SKIP, 'Y'); else if (ieq(skip, 'P')) notes.add(W.Dropped); else if (skip !== '') no(W.Skip);
    if (mode === M.DV) { r.set(C.DEST, f[15]); r.set(C.RPT1, f[16]); r.set(C.RPT2, f[17]); }
    return r;
  }
  function chirp(text, book, opts, sink) {
    var rs = new Records(text, ',', false), map = null, r;
    while ((r = rs.next()) !== null) {
      if (r.bad) { sink.put(F.Channels, r.line, W.Fields); if (map === null) return; continue; }
      if (map === null) {
        map = CH_HEADS.map(function (h) { return findCol(r.f, [h], false); });
        if (map[0] !== 0 || map[2] === null) { sink.put(F.Channels, r.line, W.Header); return; }
        continue;
      }
      var f = map.map(function (c) { return c === null ? '' : trim(r.f[c] === undefined ? '' : r.f[c]); });
      var notes = new Notes();
      var a = attempt(function () { return chirpRow(f, book, notes); });
      if (a.w) sink.put(F.Channels, r.line, a.w);
      else addImported(book, a.ok, notes, opts, F.Channels, r.line, sink);
    }
  }

  // ---------------------------------------------------------------- the card file
  var BLOCK = 512, VERSION = 1, SECTIONS = 10, TABLE_AT = 32, TABLE_ENTRY = 16;
  var SHAPES = [[128, 2], [24, 0], [2, 0], [148, 0], [64, 6], [96, 10], [8, 4], [32, 10], [2, 0], [16, 6]];
  var S = { CHANNELS: 0, ZONES: 1, ZONE_MEMBERS: 2, GROUPS: 3, DESTS: 4, PEOPLE: 5, IDS: 6, SITES: 7, SITE_CHANNELS: 8, NEAR: 9 };
  var CRC_TABLE = (function () {
    var t = new Int32Array(256);
    for (var n = 0; n < 256; n++) { var c = n; for (var k = 0; k < 8; k++) c = c & 1 ? (c >>> 1) ^ 0xEDB88320 : c >>> 1; t[n] = c; }
    return t;
  })();
  function crc32(crc, b) {
    var c = ~crc;
    for (var i = 0; i < b.length; i++) c = CRC_TABLE[(c ^ b[i]) & 0xFF] ^ (c >>> 8);
    return ~c >>> 0;
  }
  function perBlock(rec) { return Math.floor(BLOCK / rec); }
  function dataBlocks(count, rec) { return Math.ceil(count / perBlock(rec)); }
  function indexLevels(data, key) {
    var out = [];
    if (key === 0 || data <= 1) return out;
    var per = Math.floor(BLOCK / key), l = data;
    while (l > 1 && out.length < 8) { l = Math.ceil(l / per); out.push(l); }
    return out;
  }
  function cell(la, lo) {
    var a = Math.min(Math.max(Math.floor(la / 1e6), -90), 89) + 90;
    var o = Math.min(Math.max(Math.floor(lo / 1e6), -180), 179) + 180;
    return a * 360 + o;
  }
  function idCount(p) { return p.dmr.length + (p.nxdn ? 1 : 0) + (p.p25 ? 1 : 0); }
  function siteOrder(book) {
    var cs = book.chans, idx = [];
    cs.forEach(function (c, i) { if (c.site !== '') idx.push(i); });
    idx.sort(function (a, b) { return byteCmp(cs[a].site, cs[b].site) || cs[a].ch - cs[b].ch; });
    return idx;
  }
  function idOrder(book) {
    var out = [];
    book.people.forEach(function (p, pi) {
      p.dmr.forEach(function (id) { out.push([1, id, pi]); });
      if (p.nxdn) out.push([2, p.nxdn, pi]);
      if (p.p25) out.push([3, p.p25 & 0xFFFFFF, pi]);
    });
    out.sort(function (a, b) { return a[0] - b[0] || a[1] - b[1] || a[2] - b[2]; });
    return out;
  }
  function sharedIds(book, each) {
    var ids = idOrder(book), n = 0;
    for (var i = 1; i < ids.length; i++) {
      var a = ids[i - 1], b = ids[i];
      if (a[0] === b[0] && a[1] === b[1]) { n++; each(Math.max(book.people[a[2]].line, book.people[b[2]].line)); }
    }
    return n;
  }
  function layout(book) {
    var sites = siteOrder(book), nsites = 0;
    for (var i = 0; i < sites.length; i++) if (i === 0 || book.chans[sites[i]].site !== book.chans[sites[i - 1]].site) nsites++;
    var members = 0; book.zones.forEach(function (z) { members += z.chans.length; });
    var ids = 0; book.people.forEach(function (p) { ids += idCount(p); });
    var counts = [book.chans.length, book.zones.length, members, book.groups.length, book.dests.length, book.people.length,
      ids, nsites, sites.length, book.chans.filter(function (c) { return c.pos !== null; }).length];
    var at = 1, out = [];
    for (var s = 0; s < SECTIONS; s++) {
      var rec = SHAPES[s][0], key = SHAPES[s][1], count = counts[s], data = dataBlocks(count, rec), lv = indexLevels(data, key);
      var x = { first: at, count: count, rec: rec, key: key, levels: lv.length, per: perBlock(rec), data: data, lv: lv };
      at += data + lv.reduce(function (a, b) { return a + b; }, 0);
      out.push(x);
    }
    return { sects: out, total: at };
  }
  function size(book) { return layout(book).total * BLOCK; }

  function compile(book) {
    var L = layout(book), sects = L.sects, len = L.total * BLOCK;
    var out = new Uint8Array(len), dv = new DataView(out.buffer);
    function text(at, n, s) { for (var i = 0; i < n; i++) out[at + i] = i < s.length ? s.charCodeAt(i) & 0xFF : 0; }
    function u8(at, v) { out[at] = v & 0xFF; }
    function u16(at, v) { dv.setUint16(at, v & 0xFFFF, true); }
    function u32(at, v) { dv.setUint32(at, v >>> 0, true); }
    function u16be(at, v) { dv.setUint16(at, v & 0xFFFF, false); }
    function u32be(at, v) { dv.setUint32(at, v >>> 0, false); }
    function sq(at, s) {
      if (s === null) { u8(at, 0); u8(at + 1, 0); u16(at + 2, 0); }
      else if (s.t !== undefined) { u8(at, 1); u8(at + 1, 0); u16(at + 2, s.t); }
      else { u8(at, 2); u8(at + 1, s.i ? 1 : 0); u16(at + 2, s.d); }
    }
    text(0, 4, 'SBCP'); u16(4, VERSION); u16(6, BLOCK); u32(8, L.total);
    sects.forEach(function (s, i) {
      var at = TABLE_AT + TABLE_ENTRY * i;
      u32(at, s.first); u32(at + 4, s.count); u16(at + 8, s.rec); u16(at + 10, s.key); u8(at + 12, s.levels); u16(at + 14, s.per);
    });
    var cs = book.chans;
    var destPerm = book.dests.map(function (_, i) { return i; });
    destPerm.sort(function (a, b) {
      var x = book.dests[a], y = book.dests[b];
      return x.mode - y.mode || x.kind - y.kind || x.id - y.id || a - b;
    });
    var ids = idOrder(book), sites = siteOrder(book);
    var near = [];
    cs.forEach(function (c, i) { if (c.pos !== null) near.push(i); });
    near.sort(function (a, b) { return cell(cs[a].pos[0], cs[a].pos[1]) - cell(cs[b].pos[0], cs[b].pos[1]) || cs[a].ch - cs[b].ch; });
    function siteEnd(k) { var e = k + 1; while (e < sites.length && cs[sites[e]].site === cs[sites[k]].site) e++; return e; }

    sects.forEach(function (s, si) {
      var run = 0, zoneK = 0, zoneJ = 0;
      for (var i = 0; i < s.count; i++) {
        var at = (s.first + Math.floor(i / s.per)) * BLOCK + (i % s.per) * s.rec;
        if (si === S.CHANNELS) {
          var c = cs[i], flags = (c.narrow ? 1 : 0) | (c.skip ? 2 : 0) | (c.pos ? 4 : 0) | (c.tx === 0 ? 8 : 0);
          u16be(at, c.ch); u8(at + 2, c.mode); u8(at + 3, flags); u32(at + 4, c.rx); u32(at + 8, c.tx);
          var a = 0, b = 0, nac = 0;
          if (c.code.k === 'p25') nac = c.code.a; else { a = c.code.a; b = c.code.k === 'dmr' || c.code.k === 'ysf' ? c.code.b : 0; }
          u8(at + 12, a); u8(at + 13, b); u16(at + 14, nac);
          var kind = 0, id = 0, txt = '', module = 0, di = 0xFFFF;
          if (c.dest.k === 'num') { kind = 1; id = c.dest.v; }
          else if (c.dest.k === 'call') { kind = 5; txt = c.dest.s; }
          else if (c.dest.k === 'dest') { var d = book.dests[c.dest.i]; kind = d.kind; id = d.id; txt = d.name; module = d.module; di = c.dest.i; }
          u8(at + 16, kind); u8(at + 17, c.rxgroup); u8(at + 18, module); u8(at + 19, c.rule); u32(at + 20, id); text(at + 24, 16, txt);
          text(at + 40, 8, c.rpt1); text(at + 48, 8, c.rpt2); sq(at + 56, c.txSq); sq(at + 60, c.rxSq);
          u32(at + 64, c.pos ? c.pos[0] : 0); u32(at + 68, c.pos ? c.pos[1] : 0);
          text(at + 72, 16, c.name); text(at + 88, 24, c.comment); text(at + 112, 10, c.site); u16(at + 122, di);
        } else if (si === S.ZONES) {
          var z = book.zones[i];
          text(at, 16, z.name); u32(at + 16, run); u16(at + 20, z.chans.length); run += z.chans.length;
        } else if (si === S.ZONE_MEMBERS) {
          while (zoneJ >= book.zones[zoneK].chans.length) { zoneK++; zoneJ = 0; }
          u16(at, book.zones[zoneK].chans[zoneJ++]);
        } else if (si === S.GROUPS) {
          var g = book.groups[i];
          text(at, 16, g.name); u8(at + 16, g.mode); u8(at + 17, g.members.length);
          g.members.forEach(function (m, j) { var k = book.dests[m]; u32(at + 20 + 4 * j, ((k.kind << 24) >>> 0) + (k.id & 0xFFFFFF)); });
        } else if (si === S.DESTS) {
          var e = book.dests[destPerm[i]];
          u8(at, e.mode); u8(at + 1, e.kind); u32be(at + 2, e.id); u8(at + 6, e.module); text(at + 8, 16, e.name);
          text(at + 24, 8, e.network); text(at + 32, 30, e.host); u16(at + 62, e.port);
        } else if (si === S.PEOPLE) {
          var p = book.people[i];
          text(at, 10, p.call); u8(at + 10, p.dmr.length); u32(at + 12, p.dmr[0] || 0); u32(at + 16, p.dmr[1] || 0);
          u32(at + 20, p.nxdn); u32(at + 24, p.p25); text(at + 28, 24, p.name); text(at + 52, 16, p.city);
          text(at + 68, 12, p.state); text(at + 80, 16, p.country);
        } else if (si === S.IDS) {
          var q = ids[i];
          u8(at, q[0]); out[at + 1] = (q[1] >> 16) & 0xFF; out[at + 2] = (q[1] >> 8) & 0xFF; out[at + 3] = q[1] & 0xFF; u32be(at + 4, q[2]);
        } else if (si === S.SITES) {
          var k0 = run, end = siteEnd(k0), first = cs[sites[k0]];
          text(at, 10, first.site);
          for (var t = k0; t < end; t++) {
            var pc = cs[sites[t]];
            if (pc.pos) { u32(at + 12, pc.pos[0]); u32(at + 16, pc.pos[1]); u8(at + 26, 1); break; }
          }
          u32(at + 20, k0); u16(at + 24, end - k0);
          run = end;
        } else if (si === S.SITE_CHANNELS) {
          u16(at, cs[sites[i]].ch);
        } else if (si === S.NEAR) {
          var nc = cs[near[i]];
          u32be(at, cell(nc.pos[0], nc.pos[1])); u16be(at + 4, nc.ch); u32(at + 6, nc.pos[0]); u32(at + 10, nc.pos[1]);
        }
      }
      // the index, root first
      var key = s.key, perK = Math.floor(BLOCK / Math.max(key, 1)), atBlock = s.first + s.data;
      for (var lvl = s.lv.length - 1; lvl >= 0; lvl--) {
        var entries = lvl === 0 ? s.data : s.lv[lvl - 1], stride = Math.pow(perK, lvl);
        for (var j = 0; j < entries; j++) {
          var src = (s.first + j * stride) * BLOCK;
          var dst = (atBlock + Math.floor(j / perK)) * BLOCK + (j % perK) * key;
          out.copyWithin(dst, src, src + key);
        }
        atBlock += s.lv[lvl];
      }
    });
    u32(12, crc32(0, out));
    return out;
  }

  // ---------------------------------------------------------------- bytes
  function toBytes(s) { var b = new Uint8Array(s.length); for (var i = 0; i < s.length; i++) b[i] = s.charCodeAt(i) & 0xFF; return b; }
  function fromBytes(b) {
    var s = '', CH = 8192;
    for (var i = 0; i < b.length; i += CH) s += String.fromCharCode.apply(null, b.subarray(i, Math.min(b.length, i + CH)));
    return s;
  }
  function options(region) { return { region: region || 'us', cover: stockCoverage }; }

  // ---------------------------------------------------------------- a repeater directory
  // Entries read by repdir.js, as FM channels: the town is the name, the call
  // sign the site, and each area gets a zone (a second one past 250).
  function repeaters(reps, book, opts, sink) {
    var next = 1, zones = {}, got = [];
    for (var i = 0; i < reps.length; i++) {
      var r = reps[i], row = new Row(CHAN_HEADS.length), notes = new Notes(), ch = book.freeCh(next);
      if (ch === null) { sink.put(F.Channels, r.line, W.Full); break; }
      next = ch + 1;
      row.set(C.CH, chText(ch));
      if (row.setCut(C.NAME, r.city || r.call, NAME_LEN)) notes.add(W.NameCut);
      row.set(C.SITE, r.call);
      row.set(C.MODE, 'FM');
      row.set(C.RX, mhz(r.rx));
      row.set(C.TX, r.tx ? mhz(r.tx) : 'OFF');
      row.set(C.TXTONE, r.tone);
      if (r.lat !== null) { row.set(C.LAT, r.lat.toFixed(6)); row.set(C.LON, r.lon.toFixed(6)); }
      row.setCut(C.COMMENT, r.note, COMMENT_LEN);
      var at = addImported(book, row, notes, opts, F.Channels, r.line, sink);
      if (at !== null) got.push([at, r]);
    }
    book.sortChannels();
    got.forEach(function (g) {
      var r = g[1], z = zones[r.area] = zones[r.area] || { n: 1 }, a;
      for (;;) {
        a = attempt(function () { return book.addZoneMember(z.n > 1 ? trim(r.area.slice(0, 13)) + ' ' + z.n : name16(r.area)[0], chText(g[0])); });
        if (a.w !== W.ZoneFull) break;
        z.n++;
      }
      if (a.w) sink.put(F.Zones, r.line, a.w); else sink.sum.zone_members++;
    });
  }

  // ---------------------------------------------------------------- what a dropped file is
  // The kind of a dropped file, from its header line (and its name when the
  // header could be two things): our five files, AnyTone's four, OpenGD77's
  // four, an Icom repeater list, a CHIRP CSV, a RadioID-style people list.
  // null when it is none of them.
  function headerOf(text) {
    var rs = new Records(text, sniffDelim(text), false), r = rs.next();
    return r && !r.bad ? r.f.map(function (h) { return lower(h).replace(/[^a-z0-9]/g, ''); }) : [];
  }
  function classify(name, text) {
    var h = headerOf(text), n = lower(name);
    var hasAll = function () { for (var i = 0; i < arguments.length; i++) if (h.indexOf(arguments[i]) < 0) return false; return true; };
    if (h[0] === 'location' && hasAll('frequency')) return 'chirp';
    if (hasAll('ch', 'mode', 'rx')) return 'channels';
    if (hasAll('name', 'mode', 'id', 'type') || hasAll('name', 'mode', 'network')) return 'dests';
    if (hasAll('group', 'dest')) return 'rxgroups';
    if (hasAll('zone', 'ch')) return 'zones';
    if (hasAll('call', 'dmrid') || hasAll('call', 'nxdnid')) return 'people';
    if (hasAll('channeltype', 'receivefrequency')) return 'at_channel';
    if (hasAll('zonechannelmember')) return 'at_zone';
    if (hasAll('radioid', 'callsign')) return /nxdn/.test(n) ? 'people_nxdn' : 'at_contacts';
    if (hasAll('radioid', 'calltype')) return 'at_talkgroups';
    if (hasAll('channeltype', 'rxfrequencymhz')) return 'dm_channels';
    if (hasAll('rxgroupname', 'contactmembers')) return 'dm_rxgroups';
    if (hasAll('zonename', 'channelmembers')) return 'dm_zones';
    if (hasAll('radioid', 'radioname')) return 'dm_ids';
    if (hasAll('channeltype', 'rxfrequency')) return 'gd_channels';
    if (hasAll('tglistname') || (/tg_?lists?/.test(n) && hasAll('contact1'))) return 'gd_tglists';
    if (hasAll('zonename') && (hasAll('channel1') || /zones/.test(n))) return 'gd_zones';
    if ((hasAll('contactname') || hasAll('name')) && (hasAll('idtype') || hasAll('id', 'type') || hasAll('callid'))) return 'contacts';
    if (/ysfhosts/.test(n)) return 'dvref_ysf';
    if (/p25hosts/.test(n)) return 'dvref_p25';
    if (/nxdnhosts/.test(n)) return 'dvref_nxdn';
    if (hasAll('chno', 'frequency') && !hasAll('repeatercallsign') && (hasAll('tsqlfrequency') || hasAll('dtcspolarity'))) return 'icommem';
    if (hasAll('frequency') && (hasAll('repeatercallsign') || hasAll('gatewaycallsign') || hasAll('groupname', 'dup'))) return 'icom';
    if (hasAll('callsign', 'firstname')) return /nxdn/.test(n) ? 'people_nxdn' : 'people_dmr';
    return null;
  }
  var KIND_LABEL = {
    channels: 'ShackBox CHANNELS', dests: 'ShackBox DESTINATIONS', rxgroups: 'ShackBox RXGROUPS', zones: 'ShackBox ZONES',
    people: 'ShackBox PEOPLE', chirp: 'CHIRP CSV', at_channel: 'AnyTone Channel', at_zone: 'AnyTone Zone',
    at_contacts: 'AnyTone DigitalContactList', at_talkgroups: 'AnyTone TalkGroups', gd_channels: 'OpenGD77 Channels',
    dm_channels: 'DM-32UV Channels', dm_rxgroups: 'DM-32UV RX groups', dm_zones: 'DM-32UV Zones',
    dm_ids: 'DM-32UV radio IDs: not needed (your DMR ID is set on the radio)',
    gd_tglists: 'OpenGD77 TG_Lists', gd_zones: 'OpenGD77 Zones', contacts: 'DMR contact list', icom: 'Icom repeater list',
    icommem: 'Icom memory channels', dvref_ysf: 'DVRef YSF list', dvref_p25: 'DVRef P25 list', dvref_nxdn: 'DVRef NXDN list',
    people_dmr: 'DMR ID list (RadioID style)', people_nxdn: 'NXDN ID list (RadioID style)'
  };

  // Build one book from dropped files [{name, text}]: our files first, then
  // every import, then finish. Each problem is tagged with its source file.
  function build(dropped, region, report) {
    var opts = options(region), book = new Book(), cur = '';
    var sink = new Sink(function (p) { p.source = cur; report(p); });
    var by = {};
    dropped.forEach(function (d) { var k = d.reps ? 'repdir' : classify(d.name, d.text); (by[k] = by[k] || []).push(d); });
    function one(k) { return by[k] && by[k][0]; }
    var own = {};
    ['dests', 'rxgroups', 'channels', 'zones', 'people'].forEach(function (k) { if (one(k)) own[k] = one(k).text; });
    if (Object.keys(own).length) {
      cur = ['dests', 'rxgroups', 'channels', 'zones', 'people'].filter(function (k) { return one(k); })
        .map(function (k) { return one(k).name; }).join(', ');
      loadInto(own, book, opts, sink);
    }
    if (one('at_channel') || one('at_talkgroups')) {
      cur = 'AnyTone export';
      anytone({
        channel: one('at_channel') ? one('at_channel').text : '', talkgroups: one('at_talkgroups') ? one('at_talkgroups').text : '',
        zone: one('at_zone') ? one('at_zone').text : '', digital_contacts: ''
      }, book, opts, sink);
    }
    if (one('gd_channels')) {
      cur = 'OpenGD77 export';
      var ct = (by.contacts || []).filter(function (d) { return /contacts/i.test(d.name); })[0] || one('contacts');
      gd77({
        channels: one('gd_channels').text, contacts: ct ? ct.text : '', tg_lists: one('gd_tglists') ? one('gd_tglists').text : '',
        zones: one('gd_zones') ? one('gd_zones').text : ''
      }, book, opts, sink);
      if (ct) by.contacts = (by.contacts || []).filter(function (d) { return d !== ct; });
    }
    if (one('dm_channels')) {
      cur = 'DM-32UV export';
      var dmText = function (k) { return one(k) ? one(k).text : ''; };
      // Talkgroups.csv and Contacts.csv have the same columns: all of them, before the channels that name them
      (by.contacts || []).forEach(function (d) { importDests(d.text, book, sink); });
      by.contacts = [];
      dm32({ channels: dmText('dm_channels'), rx_groups: dmText('dm_rxgroups'), zones: dmText('dm_zones') }, book, opts, sink);
    }
    (by.contacts || []).forEach(function (d) { cur = d.name; importDests(d.text, book, sink); });
    (by.icom || []).forEach(function (d) { cur = d.name; icom(d.text, book, opts, sink); });
    (by.icommem || []).forEach(function (d) { cur = d.name; icomMem(d.text, book, opts, sink); });
    (by.dvref_ysf || []).forEach(function (d) { cur = d.name; dvref(d.text, 'ysf', book, sink); });
    (by.dvref_p25 || []).forEach(function (d) { cur = d.name; dvref(d.text, 'p25', book, sink); });
    (by.dvref_nxdn || []).forEach(function (d) { cur = d.name; dvref(d.text, 'nxdn', book, sink); });
    (by.chirp || []).forEach(function (d) { cur = d.name; chirp(d.text, book, opts, sink); });
    (by.repdir || []).forEach(function (d) { cur = d.name; repeaters(d.reps, book, opts, sink); });
    (by.at_contacts || []).forEach(function (d) { cur = d.name; importPeople(d.text, 'dmr', book, sink); });
    (by.people_dmr || []).forEach(function (d) { cur = d.name; importPeople(d.text, 'dmr', book, sink); });
    (by.people_nxdn || []).forEach(function (d) { cur = d.name; importPeople(d.text, 'nxdn', book, sink); });
    cur = 'all files';
    book.finish(sink);
    sharedIds(book, function (line) { sink.put(F.People, line, W.IdShared); });
    return { book: book, sum: sink.sum, unknown: by['null'] || [] };
  }

  // ---------------------------------------------------------------- the page
  function page(doc) {
    var $ = function (id) { return doc.getElementById(id); };
    var dropped = [];
    function esc(s) { return String(s).replace(/[&<>"]/g, function (c) { return { '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;' }[c]; }); }
    function listFiles() {
      $('cp-files').innerHTML = dropped.map(function (d, i) {
        var k = classify(d.name, d.text);
        return '<li>' + esc(d.name) + ' <span class="mute">' + (d.dir ? dirText(d.dir) : d.bad ? 'cannot be read: ' + esc(d.bad)
          : k ? esc(KIND_LABEL[k]) : 'not recognised: left out') +
          '</span> <button class="ghost small" data-i="' + i + '">remove</button></li>';
      }).join('');
      $('cp-build').disabled = dropped.length === 0;
      areas();
    }
    // the repeater directories among the files: how many, and which are wanted
    function dirText(l) {
      var n = l.left, why = [[n.digital, 'digital'], [n.closed, 'closed'], [n.offair, 'off the air'], [n.simplex, 'simplex'],
        [n.band, 'on bands the radio does not have'], [n.unread, 'lines not understood']].filter(function (w) { return w[0]; });
      return 'repeater directory: ' + l.reps.length + ' FM repeaters' +
        (why.length ? ' (left out: ' + why.map(function (w) { return w[0] + ' ' + w[1]; }).join(', ') + ')' : '') +
        (l.unread.length ? '<details><summary>Lines not understood</summary>' + l.unread.map(esc).join('<br>') + '</details>' : '');
    }
    function areas() {
      var n = {}, was = {}, dirs = dropped.filter(function (d) { return d.dir; });
      Array.prototype.forEach.call($('cp-areas').querySelectorAll('input'), function (b) { was[b.value] = b.checked; });
      dirs.forEach(function (d) { d.dir.reps.forEach(function (r) { n[r.area] = (n[r.area] || 0) + 1; }); });
      $('cp-dirs').classList.toggle('hide', !dirs.length);
      $('cp-areas').innerHTML = Object.keys(n).sort().map(function (a) {
        return '<label><input type="checkbox" value="' + esc(a) + '"' + (was[a] === false ? '' : ' checked') + '> ' + esc(a) + ' (' + n[a] + ')</label>';
      }).join(' ');
      picked();
    }
    // the dropped files, the directories' repeaters cut to those wanted
    function picked() {
      var dir = root.repdir, s = trim($('cp-near').value), at = s === '' ? null : dir.place(s), total = 0, none = 0;
      var on = Array.prototype.filter.call($('cp-areas').querySelectorAll('input'), function (b) { return b.checked; }).map(function (b) { return b.value; });
      var pick = { at: at, miles: Math.max(1, +$('cp-miles').value || 50), areas: on };
      var out = dropped.map(function (d) {
        if (!d.dir) return d;
        var reps = dir.choose(d.dir.reps, pick);
        total += reps.length;
        if (at) none += reps.filter(function (r) { return r.lat === null; }).length;
        return { name: d.name, text: '', reps: reps };
      });
      $('cp-picked').textContent = s !== '' && !at ? 'That is not a grid square or a latitude and longitude: all are taken.' :
        total + ' repeaters go in' + (none ? ', ' + none + ' of them from a list without positions, so not checked for distance' : '') + '.' +
        (total > MAX_CHANNELS ? ' A code plug holds ' + MAX_CHANNELS + ' channels: choose fewer states or a shorter distance.' : '');
      return out;
    }
    $('cp-dirs').addEventListener('input', picked);
    function add(files) {
      var left = files.length;
      Array.prototype.forEach.call(files, function (f) {
        f.arrayBuffer().then(function (ab) {
          dropped = dropped.filter(function (d) { return d.name !== f.name; });
          var bytes = new Uint8Array(ab), d = { name: f.name, text: fromBytes(bytes.subarray(0, 32e6)) };
          dropped.push(d);
          if (classify(d.name, d.text) || !root.repdir) return null;
          return root.repdir.read(f.name, bytes).then(function (l) { if (l) { d.dir = l; d.text = ''; } },
            function (e) { d.bad = e.message || 'a damaged file'; d.text = ''; });
        }).then(function () {
          if (--left === 0) listFiles();
        });
      });
    }
    var drop = $('cp-drop');
    drop.addEventListener('click', function () { $('cp-pick').click(); });
    drop.addEventListener('dragover', function (e) { e.preventDefault(); drop.classList.add('over'); });
    drop.addEventListener('dragleave', function () { drop.classList.remove('over'); });
    drop.addEventListener('drop', function (e) { e.preventDefault(); drop.classList.remove('over'); add(e.dataTransfer.files); });
    $('cp-pick').addEventListener('change', function (e) { add(e.target.files); e.target.value = ''; });
    $('cp-files').addEventListener('click', function (e) {
      var i = e.target.getAttribute && e.target.getAttribute('data-i');
      if (i !== null && i !== undefined) { dropped.splice(+i, 1); listFiles(); }
    });
    var urls = [], made = null;         // made: the CODEPLUG.BIN last built
    function link(name, bytes, type) {
      var u = URL.createObjectURL(new Blob([bytes], { type: type }));
      urls.push(u);
      return '<a class="btn" download="' + esc(name) + '" href="' + u + '">' + esc(name) + '</a>';
    }
    $('cp-build').addEventListener('click', function () {
      urls.forEach(function (u) { URL.revokeObjectURL(u); });
      urls = [];
      var probs = [];
      var r = build(picked(), $('cp-region').value, function (p) { probs.push(p); });
      var b = r.book, s = r.sum;
      var bin = compile(b);
      var refused = probs.filter(function (p) { return p.why < 40; });
      var notes = probs.filter(function (p) { return p.why >= 40 && p.why < 50; });
      var rx = probs.filter(function (p) { return p.why >= 50; });
      var row = function (p) {
        return '<tr><td>' + esc(p.source) + '</td><td>' + esc(FILES[p.file]) + '</td><td>' + p.line + '</td><td>' +
          esc(whyText(p.why)) + (p.with ? ' (into ' + (p.why === W.Merged && p.file === F.Destinations ? 'destination ' : 'channel ') + p.with + ')' : '') + '</td></tr>';
      };
      var table = function (list) {
        return list.length ? '<table><tr><th>From</th><th>Kind</th><th>Line</th><th>What</th></tr>' + list.map(row).join('') + '</table>' : '<p class="mute">None.</p>';
      };
      $('cp-report').innerHTML =
        '<p id="cp-counts"><b>' + b.chans.length + '</b> channels, <b>' + b.dests.length + '</b> destinations, <b>' +
        b.groups.length + '</b> RX groups, <b>' + b.zones.length + '</b> zones, <b>' + b.people.length + '</b> stations. ' +
        s.merged + ' merged, ' + refused.length + ' refused, ' + rx.length + ' receive-only.</p>' +
        (r.unknown.length ? '<p class="bad">Not recognised and left out: ' + r.unknown.map(function (d) { return esc(d.name); }).join(', ') + '</p>' : '') +
        '<h3>Refused (not in the code plug)</h3>' + table(refused) +
        '<h3>Changed or merged</h3>' + table(notes) +
        '<h3>Receive-only</h3><p class="mute">The radio checks every channel again when you key up.</p>' + table(rx);
      $('cp-save').innerHTML = '<p>' + link('CODEPLUG.BIN', bin, 'application/octet-stream') +
        ' <span class="mute">' + (bin.length / 1e6).toFixed(2) + ' MB: copy to \\SHACKBOX\\CONFIG\\ on the card</span></p>' +
        '<p>' + link('CHANNELS.CSV', toBytes(writeChannels(b)), 'text/csv') + ' ' + link('DESTINATIONS.CSV', toBytes(writeDests(b)), 'text/csv') +
        ' ' + link('RXGROUPS.CSV', toBytes(writeRxgroups(b)), 'text/csv') + ' ' + link('ZONES.CSV', toBytes(writeZones(b)), 'text/csv') +
        ' ' + link('PEOPLE.CSV', toBytes(writePeople(b)), 'text/csv') + '</p>' +
        '<p class="mute">Export to other radios:</p>' +
        '<p>' + link('chirp.csv', toBytes(writeChirp(b)), 'text/csv') +
        ' <span class="mute">CHIRP (analog + D-STAR)</span></p>' +
        '<p>' + link('Channel.CSV', toBytes(anytoneChannels(b)), 'text/csv') + ' ' +
        link('TalkGroups.CSV', toBytes(anytoneTalkgroups(b)), 'text/csv') + ' ' +
        link('Zone.CSV', toBytes(anytoneZones(b)), 'text/csv') +
        ' <span class="mute">AnyTone (analog + DMR)</span></p>' +
        '<p>' + link('GD77_Channels.csv', toBytes(gd77Channels(b)), 'text/csv') + ' ' +
        link('GD77_Contacts.csv', toBytes(gd77Contacts(b)), 'text/csv') + ' ' +
        link('GD77_TG_Lists.csv', toBytes(gd77TgLists(b)), 'text/csv') + ' ' +
        link('GD77_Zones.csv', toBytes(gd77Zones(b)), 'text/csv') +
        ' <span class="mute">OpenGD77 (analog + DMR)</span></p>' +
        '<p>' + link('RPT.csv', toBytes(icomWrite(b)), 'text/csv') +
        ' <span class="mute">Icom repeater list (analog + D-STAR)</span></p>' +
        '<p>' + link('MEMORY.csv', toBytes(icomMemWrite(b)), 'text/csv') +
        ' <span class="mute">Icom memory CSV (analog + D-STAR)</span></p>' +
        '<p>' + link('ADMS.csv', toBytes(admsWrite(b)), 'text/csv') +
        ' <span class="mute">Yaesu FTM-6000 ADMS (analog FM/AM)</span></p>' +
        '<p>' + link('export-report.txt', toBytes(exportReport(b)), 'text/plain') +
        ' <span class="mute">what each radio leaves out</span></p>';
      made = bin;
      $('cp-say').textContent = ''; $('cp-say').className = '';
      $('cp-out').classList.remove('hide');
    });
    function say(s, bad) { $('cp-say').textContent = s; $('cp-say').className = bad ? 'bad' : ''; }
    function keepOld(b) {
      var d = new Date(), two = function (n) { return ('0' + n).slice(-2); }, a = doc.createElement('a');
      a.download = 'CODEPLUG-old-' + d.getFullYear() + two(d.getMonth() + 1) + two(d.getDate()) + '-' + two(d.getHours()) + two(d.getMinutes()) + '.BIN';
      a.href = URL.createObjectURL(new Blob([b], { type: 'application/octet-stream' }));
      doc.body.appendChild(a); a.click(); a.remove();
      setTimeout(function () { URL.revokeObjectURL(a.href); }, 60000);
    }
    $('cp-send').addEventListener('click', async function () {
      var port = null, bin = made;
      if (!bin) return;
      $('cp-send').disabled = $('cp-build').disabled = true;
      try {
        port = await root.memories.openPort();
        var r = new root.memories.Radio(port);
        say('Talking to the radio...');
        await r.sync();
        var note = await sendPlug(r, bin, keepOld, say);
        say('The radio has the code plug' + (note ? ' (' + note + ').' : '. It checks it, then uses it: MENU > DIGITAL > CODE PLUG.'));
      } catch (e) {
        if (e.name === 'NotFoundError') say('No radio picked.');
        else say(e.message + '.', true);
      } finally {
        if (port) await port.close().catch(function () {});
        $('cp-send').disabled = false; $('cp-build').disabled = !dropped.length;
      }
    });
    if (typeof navigator === 'undefined' || !('serial' in navigator)) { $('cp-usb').classList.add('hide'); $('cp-no-usb').classList.remove('hide'); }
    listFiles();
  }
  var PLUG = 'CONFIG\\CODEPLUG.BIN';
  /**
   * @bin to the radio (memories.js's Radio, synced); what it has now goes to
   * @keep(bytes) first, always; read back after. The radio's own note.
   */
  async function sendPlug(radio, bin, keep, say) {
    say('Reading the code plug the radio has now...');
    var old = await radio.get(PLUG, true);
    if (old) keep(toBytes(old));
    say('Sending ' + (bin.length / 1e6).toFixed(2) + ' MB. Leave the cable in...');
    var s = fromBytes(bin), note = await radio.put(PLUG, s);
    say('Checking...');
    if ((await radio.get(PLUG)) !== s) throw new Error('the radio has something else than what was sent: send it again');
    return note;
  }
  if (typeof document !== 'undefined' && document.getElementById && document.getElementById('cp-drop')) page(document);

  var api = {
    sendPlug: sendPlug, Book: Book, Sink: Sink, load: load, options: options, anytone: anytone, dm32: dm32, repeaters: repeaters, gd77: gd77, icom: icom, icomMem: icomMem, chirp: chirp,
    importPeople: importPeople, importDests: importDests, dvref: dvref, compile: compile, size: size, sharedIds: sharedIds,
    writeChannels: writeChannels, writeDests: writeDests, writeRxgroups: writeRxgroups, writeZones: writeZones, writeChirp: writeChirp, anytoneChannels: anytoneChannels, anytoneTalkgroups: anytoneTalkgroups, anytoneZones: anytoneZones,
    gd77Channels: gd77Channels, gd77Contacts: gd77Contacts, gd77TgLists: gd77TgLists, gd77Zones: gd77Zones, icomWrite: icomWrite, icomMemWrite: icomMemWrite, admsWrite: admsWrite, exportReport: exportReport,
    writePeople: writePeople, problemText: problemText, summaryText: summaryText, whyText: whyText, FILES: FILES,
    toBytes: toBytes, fromBytes: fromBytes, crc32: crc32, sniffDelim: sniffDelim, classify: classify, build: build,
    loadInto: loadInto
  };
  if (typeof module !== 'undefined' && module.exports) module.exports = api; else root.codeplug = api;
})(typeof self !== 'undefined' ? self : this);
