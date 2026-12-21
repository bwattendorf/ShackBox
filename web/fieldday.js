// The pure parts of the Field Day web page (web/fieldday.html), testable in
// node (web/test/fieldday.test.js): reading and checking the radio's feed
// (crates/fdnet/src/feed.rs, docs/cloud/fd-web.md), joining the dupe sheet's
// pages, the dupe check, the HTML for the score board (with the rate
// meter), the station list, the band/mode grid and the bonus list; and the
// log for download (crates/fdnet/src/export.rs, docs/FIELDDAY_ENDPOINTS.md):
// its pages read and joined, and the Cabrillo and ADIF files built from
// them, byte for byte as the Rust side writes them (web/test/fieldday.cbr,
// fieldday.adi). MIT.
(function (root) {
  'use strict';

  // Band names in frequency order, as the feed writes them.
  var BANDS = ['2190m', '630m', '160m', '80m', '60m', '40m', '30m', '20m', '17m', '15m', '12m', '10m', '6m', '2m', '1.25m', '70cm', '33cm', '23cm'];
  // The Field Day bands offered in the dupe check (others still show when worked).
  var FD_BANDS = ['160m', '80m', '40m', '20m', '15m', '10m', '6m', '2m', '1.25m', '70cm'];
  var MODES = ['CW', 'PH', 'DG'];
  var MODE_NAMES = { CW: 'CW', PH: 'Phone', DG: 'Digital' };

  function fail(what) { throw new Error('fieldday feed: ' + what); }

  function isCount(v) { return typeof v === 'number' && isFinite(v) && v >= 0 && Math.floor(v) === v && v <= 4294967295; }
  function count(o, k, what) {
    if (!isCount(o[k])) fail(what + '.' + k);
    return o[k];
  }
  function optCount(o, k, what) {
    if (o[k] === undefined) return null;
    return count(o, k, what);
  }
  function optText(o, k) {
    return typeof o[k] === 'string' && o[k].length > 0 && o[k].length <= 40 ? o[k] : null;
  }
  function isObj(v) { return v !== null && typeof v === 'object' && !Array.isArray(v); }

  // Upper-case a call for the dupe check: letters, digits and '/' only, or
  // '' if it is not one.
  function cleanCall(s) {
    var c = String(s || '').trim().toUpperCase();
    return /^[A-Z0-9\/]{1,12}$/.test(c) ? c : '';
  }

  // A slot "20m CW" into [band, mode], or null.
  function splitSlot(s) {
    if (typeof s !== 'string') return null;
    var p = s.split(' ');
    if (p.length !== 2 || BANDS.indexOf(p[0]) < 0 || MODES.indexOf(p[1]) < 0) return null;
    return p;
  }

  // Read the feed (text or parsed JSON) into a checked object; throws on
  // anything that is not the feed (so the page keeps its last good one).
  function parseFeed(x) {
    var j = typeof x === 'string' ? JSON.parse(x) : x;
    if (!isObj(j)) fail('not an object');
    if (j.v !== 1) fail('version ' + j.v);
    var f = { v: 1, utc: count(j, 'utc', 'feed'), me: count(j, 'me', 'feed') };
    var c = isObj(j.club) ? j.club : fail('club');
    f.club = {
      call: optText(c, 'call'), cls: optText(c, 'class'), section: optText(c, 'section'),
      powerMw: count(c, 'power_mw', 'club'), natural: c.natural === true
    };
    var s = isObj(j.score) ? j.score : fail('score');
    f.score = {};
    ['contacts', 'dupes', 'voided', 'points', 'mult', 'bonus', 'total', 'cw', 'ph', 'dg', 'entries', 'refused'].forEach(function (k) {
      f.score[k] = count(s, k, 'score');
    });
    f.score.lastQso = optCount(s, 'last_qso', 'score');
    // The rate meter (older radios leave it out: null).
    f.score.rate10 = optCount(s, 'rate10', 'score');
    f.score.rate60 = optCount(s, 'rate60', 'score');
    if (!Array.isArray(j.stations)) fail('stations');
    f.stations = j.stations.map(function (t, i) {
      if (!isObj(t)) fail('stations[' + i + ']');
      var w = 'stations[' + i + ']';
      return {
        node: count(t, 'node', w), me: t.me === true, entries: count(t, 'entries', w),
        contacts: count(t, 'contacts', w), dupes: count(t, 'dupes', w), voided: count(t, 'voided', w),
        points: count(t, 'points', w), lastQso: optCount(t, 'last_qso', w), heard: optCount(t, 'heard', w),
        rate10: optCount(t, 'rate10', w), rate60: optCount(t, 'rate60', w)
      };
    });
    if (!Array.isArray(j.grid)) fail('grid');
    f.grid = j.grid.map(function (g, i) {
      var w = 'grid[' + i + ']';
      if (!isObj(g) || BANDS.indexOf(g.band) < 0) fail(w);
      return { band: g.band, cw: count(g, 'cw', w), ph: count(g, 'ph', w), dg: count(g, 'dg', w), dupes: count(g, 'dupes', w) };
    });
    if (!Array.isArray(j.bonus)) fail('bonus');
    f.bonus = j.bonus.map(function (b, i) {
      var w = 'bonus[' + i + ']';
      if (!isObj(b)) fail(w);
      return { kind: count(b, 'kind', w), name: optText(b, 'name') || ('Bonus ' + b.kind), count: count(b, 'count', w), points: count(b, 'points', w) };
    });
    var wk = isObj(j.worked) ? j.worked : fail('worked');
    if (!Array.isArray(wk.calls)) fail('worked.calls');
    f.worked = {
      from: count(wk, 'from', 'worked'),
      next: optCount(wk, 'next', 'worked'),
      calls: wk.calls.map(function (a, i) {
        if (!Array.isArray(a) || !cleanCall(a[0])) fail('worked.calls[' + i + ']');
        var slots = [];
        for (var k = 1; k < a.length; k++) {
          if (!splitSlot(a[k])) fail('worked.calls[' + i + '] slot');
          slots.push(a[k]);
        }
        return { call: cleanCall(a[0]), slots: slots };
      })
    };
    return f;
  }

  // A new dupe sheet: call -> list of slots.
  function newSheet() { return { calls: Object.create(null), n: 0 }; }

  // Add one page's calls. Returns the entry to ask from next, or null when
  // the sheet is complete; throws if a page made no progress (the radio's
  // buffer is too small for one call).
  function addPage(sheet, f) {
    f.worked.calls.forEach(function (c) {
      if (!sheet.calls[c.call]) sheet.n++;
      sheet.calls[c.call] = c.slots.slice();
    });
    var nx = f.worked.next;
    if (nx === null) return null;
    if (nx <= f.worked.from && f.worked.calls.length === 0) fail('page from ' + f.worked.from + ' holds no call');
    return nx;
  }

  // The feed URL for a page (from = 0: the URL as given).
  function pageUrl(base, from) {
    if (!from) return base;
    var hash = '', i = base.indexOf('#');
    if (i >= 0) { hash = base.slice(i); base = base.slice(0, i); }
    return base + (base.indexOf('?') >= 0 ? '&' : '?') + 'from=' + from + hash;
  }

  // The dupe check: what a call has been worked in, and whether band +
  // mode (each optional) would be a dupe.
  function dupeCheck(sheet, call, band, mode) {
    var c = cleanCall(call);
    if (!c) return { call: '', valid: false, worked: false, slots: [], dupe: false };
    var slots = sheet.calls[c] || [];
    var dupe = false;
    if (band && mode) dupe = slots.indexOf(band + ' ' + mode) >= 0;
    return { call: c, valid: true, worked: slots.length > 0, slots: slots, dupe: dupe };
  }

  // Calls in the sheet starting with a prefix (for the partial check),
  // sorted, at most `max`.
  function partial(sheet, text, max) {
    var p = String(text || '').trim().toUpperCase();
    if (p.length < 2) return [];
    var out = [];
    for (var k in sheet.calls) if (k.indexOf(p) >= 0) out.push(k);
    out.sort();
    return out.slice(0, max || 12);
  }

  // Seconds as "45 s", "12 min", "3 h 05 min".
  function fmtAge(s) {
    if (s === null || s === undefined || !isFinite(s)) return '--';
    s = Math.max(0, Math.round(s));
    if (s < 60) return s + ' s';
    if (s < 3600) return Math.floor(s / 60) + ' min';
    var m = Math.floor(s / 60);
    return Math.floor(m / 60) + ' h ' + ('0' + (m % 60)).slice(-2) + ' min';
  }

  // "HH:MM" UTC of seconds since 1970.
  function hhmm(t) {
    if (t === null || t === undefined) return '--';
    var d = new Date(t * 1000);
    return ('0' + d.getUTCHours()).slice(-2) + ':' + ('0' + d.getUTCMinutes()).slice(-2) + 'z';
  }

  function esc(s) {
    return String(s).replace(/[&<>"']/g, function (c) {
      return { '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[c];
    });
  }

  function fmtPower(mw) {
    return mw >= 1000 ? (mw / 1000) + ' W' : mw + ' mW';
  }

  // The score board.
  function boardHtml(f) {
    var s = f.score, c = f.club;
    var title = [c.call, c.cls, c.section].filter(Boolean).join(' ');
    var tile = function (label, value, cls) {
      return '<div class="tile' + (cls ? ' ' + cls : '') + '"><div class="lbl">' + esc(label) + '</div><div class="num">' + esc(value) + '</div></div>';
    };
    return '<div class="club">' + esc(title || 'Field Day') + ' <span class="muted">' + esc(fmtPower(c.powerMw)) +
      (c.natural ? ', natural power' : '') + '</span></div>' +
      '<div class="tiles">' +
      tile('Score', s.total, 'big') +
      tile('QSO points', s.points + ' x' + s.mult) +
      tile('Bonus', s.bonus) +
      tile('Contacts', s.contacts) +
      tile('CW', s.cw) + tile('Phone', s.ph) + tile('Digital', s.dg) +
      tile('Dupes', s.dupes, s.dupes ? 'warn' : '') +
      (s.rate10 === null ? '' : tile('Last 10 min', s.rate10)) +
      (s.rate60 === null ? '' : tile('Last hour', s.rate60)) +
      '</div>' +
      (s.refused ? '<div class="alert">' + esc(s.refused) + ' entries lost: the radio\'s log is full</div>' : '');
  }

  // The stations on the network; `now` is seconds since 1970 by the feed's clock.
  function stationsHtml(f, now) {
    if (!f.stations.length) return '<p class="muted">No stations yet.</p>';
    var rows = f.stations.slice().sort(function (a, b) { return a.node - b.node; }).map(function (t) {
      var heard = t.me ? 'this radio' : (t.heard === null ? 'not heard' : fmtAge(now - t.heard) + ' ago');
      var stale = !t.me && (t.heard === null || now - t.heard > 120);
      return '<tr' + (t.me ? ' class="me"' : '') + '><td>' + esc(t.node) + '</td><td class="n">' + esc(t.contacts) +
        '</td><td class="n">' + esc(t.points) + '</td><td class="n">' + esc(t.dupes) +
        '</td><td class="n">' + esc(t.rate10 === null ? '--' : t.rate10) + '</td><td class="n">' + esc(t.rate60 === null ? '--' : t.rate60) +
        '</td><td>' + esc(hhmm(t.lastQso)) +
        '</td><td' + (stale ? ' class="stale"' : '') + '>' + esc(heard) + '</td></tr>';
    });
    return '<table><thead><tr><th>Stn</th><th class="n">QSOs</th><th class="n">Pts</th><th class="n">Dupes</th><th class="n" title="QSOs in the last 10 minutes">10 min</th><th class="n" title="QSOs in the last hour">Hour</th><th>Last QSO</th><th>Heard</th></tr></thead><tbody>' +
      rows.join('') + '</tbody></table>';
  }

  // The band x mode grid with totals.
  function gridHtml(f) {
    if (!f.grid.length) return '<p class="muted">No contacts yet.</p>';
    var tot = { cw: 0, ph: 0, dg: 0, dupes: 0 };
    var rows = f.grid.map(function (g) {
      tot.cw += g.cw; tot.ph += g.ph; tot.dg += g.dg; tot.dupes += g.dupes;
      return '<tr><td>' + esc(g.band) + '</td><td class="n">' + g.cw + '</td><td class="n">' + g.ph + '</td><td class="n">' + g.dg +
        '</td><td class="n">' + (g.cw + g.ph + g.dg) + '</td><td class="n muted">' + g.dupes + '</td></tr>';
    });
    rows.push('<tr class="tot"><td>Total</td><td class="n">' + tot.cw + '</td><td class="n">' + tot.ph + '</td><td class="n">' + tot.dg +
      '</td><td class="n">' + (tot.cw + tot.ph + tot.dg) + '</td><td class="n muted">' + tot.dupes + '</td></tr>');
    return '<table><thead><tr><th>Band</th><th class="n">CW</th><th class="n">Phone</th><th class="n">Digital</th><th class="n">All</th><th class="n">Dupes</th></tr></thead><tbody>' +
      rows.join('') + '</tbody></table>';
  }

  // The bonus claims entered at the radio.
  function bonusHtml(f) {
    if (!f.bonus.length) return '<p class="muted">No bonus points entered.</p>';
    var counted = { 0: 'transmitters', 5: 'messages', 12: 'GOTA QSOs', 15: 'youth' };
    var rows = f.bonus.map(function (b) {
      var what = counted[b.kind] ? ' <span class="muted">(' + esc(b.count) + ' ' + counted[b.kind] + ')</span>' : '';
      return '<tr' + (b.points ? '' : ' class="none"') + '><td class="wrap">' + esc(b.name) + what + '</td><td class="n">' +
        (b.points ? esc(b.points) : 'not for this class') + '</td></tr>';
    });
    var sum = f.bonus.reduce(function (a, b) { return a + b.points; }, 0);
    rows.push('<tr class="tot"><td>Total</td><td class="n">' + sum + '</td></tr>');
    return '<table><tbody>' + rows.join('') + '</tbody></table>';
  }

  // The dupe check's answer.
  function dupeHtml(r, band, mode) {
    if (!r.valid) return '<span class="muted">Type a call</span>';
    if (!r.worked) return '<span class="ok">' + esc(r.call) + ': new, not worked yet</span>';
    var head = band && mode
      ? (r.dupe ? '<span class="dupe">DUPE: ' + esc(r.call) + ' on ' + esc(band + ' ' + MODE_NAMES[mode]) + '</span>'
        : '<span class="ok">' + esc(r.call) + ' is new on ' + esc(band + ' ' + MODE_NAMES[mode]) + '</span>')
      : '<span>' + esc(r.call) + ' worked</span>';
    return head + '<div class="slots">' + r.slots.map(function (s) {
      return '<span class="slot' + (s === band + ' ' + mode ? ' hit' : '') + '">' + esc(s) + '</span>';
    }).join('') + '</div>';
  }

  // --- the log for download -------------------------------------------

  // ADIF band names and edges, Hz inclusive (logbook::band), in order.
  var BAND_EDGES = [
    ['2190M', 135700, 137800], ['630M', 472000, 479000], ['160M', 1800000, 2000000], ['80M', 3500000, 4000000],
    ['60M', 5060000, 5450000], ['40M', 7000000, 7300000], ['30M', 10100000, 10150000], ['20M', 14000000, 14350000],
    ['17M', 18068000, 18168000], ['15M', 21000000, 21450000], ['12M', 24890000, 24990000], ['10M', 28000000, 29700000],
    ['6M', 50000000, 54000000], ['2M', 144000000, 148000000], ['1.25M', 222000000, 225000000], ['70CM', 420000000, 450000000],
    ['33CM', 902000000, 928000000], ['23CM', 1240000000, 1300000000]
  ];
  // Cabrillo band designators from 50 MHz (contest::cabrillo).
  var CBR_BAND = { '6M': '50', '4M': '70', '2M': '144', '1.25M': '222', '70CM': '432', '33CM': '902', '23CM': '1.2G' };
  // The log holds only the mode group: what each is written as.
  var MODE_TEXT = { CW: 'CW', PH: 'SSB', DG: 'DATA' };

  function bandOf(hz) {
    for (var i = 0; i < BAND_EDGES.length; i++) if (hz >= BAND_EDGES[i][1] && hz <= BAND_EDGES[i][2]) return BAND_EDGES[i][0];
    return '';
  }

  function okText(v, re) { return typeof v === 'string' && re.test(v); }

  // One page of /fieldday/log.json into a checked object; throws on
  // anything else.
  function parseLogPage(x) {
    var j = typeof x === 'string' ? JSON.parse(x) : x;
    if (!isObj(j)) fail('log: not an object');
    if (j.v !== 1) fail('log: version ' + j.v);
    var c = isObj(j.club) ? j.club : fail('log: club');
    var p = {
      utc: count(j, 'utc', 'log'), me: count(j, 'me', 'log'),
      club: { call: optText(c, 'call'), cls: optText(c, 'class'), section: optText(c, 'section'), powerMw: count(c, 'power_mw', 'log.club'), natural: c.natural === true },
      total: optCount(j, 'total', 'log'), entries: count(j, 'entries', 'log'), from: count(j, 'from', 'log'),
      next: optCount(j, 'next', 'log')
    };
    if (!Array.isArray(j.qsos)) fail('log: qsos');
    p.qsos = j.qsos.map(function (q, i) {
      var w = 'log.qsos[' + i + ']';
      if (!Array.isArray(q) || q.length !== 9) fail(w);
      [0, 1, 2, 3].forEach(function (k) { if (!isCount(q[k])) fail(w); });
      if (q[0] < 1 || q[0] > 255 || MODES.indexOf(q[4]) < 0 || !cleanCall(q[5]) || cleanCall(q[5]) !== q[5] ||
        !okText(q[6], /^[0-9]{1,2}[A-F]$/) || !okText(q[7], /^[A-Z0-9\/]{1,4}$/) || (q[8] !== 0 && q[8] !== 1) || !bandOf(q[3] * 1000)) fail(w);
      return { node: q[0], seq: q[1], time: q[2], khz: q[3], mode: q[4], call: q[5], cls: q[6], section: q[7], counts: q[8] === 1 };
    });
    return p;
  }

  // The joined log: the first page's head and every page's contacts.
  function newLog() { return { head: null, qsos: [] }; }

  // Add one page (in order: from 0, then each page's next). Returns the
  // entry to ask from next, or null when complete; throws if a page is out
  // of order or makes no progress.
  function addLogPage(acc, p) {
    if (!acc.head) {
      if (p.from !== 0) fail('log: the first page starts at ' + p.from);
      acc.head = p;
      acc.want = 0;
    }
    if (p.from !== acc.want) fail('log: page from ' + p.from + ', wanted ' + acc.want);
    Array.prototype.push.apply(acc.qsos, p.qsos);
    if (p.next === null) return null;
    if (p.next <= p.from || p.qsos.length === 0) fail('log: page from ' + p.from + ' makes no progress');
    acc.want = p.next;
    return p.next;
  }

  function pad(n, w, c) { var s = String(n); while (s.length < w) s = (c || '0') + s; return s; }
  function padRight(s, w) { while (s.length < w) s += ' '; return s; }

  // UTC date "YYYYMMDD" and time "HHMMSS" of seconds since 1970.
  function dateTime(t) {
    var d = new Date(t * 1000);
    return {
      date: pad(d.getUTCFullYear(), 4) + pad(d.getUTCMonth() + 1, 2) + pad(d.getUTCDate(), 2),
      time: pad(d.getUTCHours(), 2) + pad(d.getUTCMinutes(), 2) + pad(d.getUTCSeconds(), 2)
    };
  }

  function categoryPower(mw) { return mw <= 5000 ? 'QRP' : mw <= 100000 ? 'LOW' : 'HIGH'; }

  // The Cabrillo file (ARRL-FD), as crates/fdnet/src/export.rs writes it.
  function cabrillo(acc) {
    var h = acc.head;
    if (!h) fail('log: no pages');
    var call = h.club.call || '';
    var sent = [h.club.cls, h.club.section].filter(Boolean).join(' ');
    var out = 'START-OF-LOG: 3.0\r\n';
    var tag = function (k, v) { if (v !== '' && v !== null && v !== undefined) out += k + ': ' + v + '\r\n'; };
    tag('CONTEST', 'ARRL-FD');
    tag('CALLSIGN', call);
    tag('LOCATION', h.club.section || '');
    tag('CATEGORY-POWER', categoryPower(h.club.powerMw));
    tag('CLAIMED-SCORE', h.total);
    tag('CREATED-BY', 'ShackBox');
    acc.qsos.forEach(function (q) {
      var hz = q.khz * 1000, dt = dateTime(q.time);
      var des = hz >= 30000000 ? CBR_BAND[bandOf(hz)] : undefined;
      out += 'QSO: ' + pad(des || q.khz, 5, ' ') + ' ' + q.mode + ' ' +
        dt.date.slice(0, 4) + '-' + dt.date.slice(4, 6) + '-' + dt.date.slice(6) + ' ' + dt.time.slice(0, 4) + ' ' +
        padRight(call, 13) + ' ' + sent + ' ' + padRight(q.call, 13) + ' ' + q.cls + ' ' + q.section + '\r\n';
    });
    return out + 'END-OF-LOG:\r\n';
  }

  // The ADIF file, as crates/fdnet/src/export.rs (logbook::adif) writes it.
  function adif(acc) {
    var h = acc.head;
    if (!h) fail('log: no pages');
    var field = function (k, v) { v = String(v); return v ? '<' + k + ':' + v.length + '>' + v + ' ' : ''; };
    var out = 'ShackBox log\n' + field('ADIF_VER', '3.1.4') + field('PROGRAMID', 'shackbox-modes') + '<EOH>\n';
    acc.qsos.forEach(function (q) {
      var hz = q.khz * 1000, dt = dateTime(q.time);
      out += field('CALL', q.call) + field('QSO_DATE', dt.date) + field('TIME_ON', dt.time) + field('BAND', bandOf(hz)) +
        field('FREQ', Math.floor(hz / 1000000) + '.' + pad(hz % 1000000, 6)) + field('MODE', MODE_TEXT[q.mode]) +
        field('STATION_CALLSIGN', h.club.call || '') + '<EOR>\n';
    });
    return out;
  }

  // A file name for the downloads: "N0CALL-fieldday".
  function fileBase(acc) {
    var c = acc.head && acc.head.club.call;
    return (c ? c.replace(/\//g, '-') + '-' : '') + 'fieldday';
  }

  var api = {
    BANDS: BANDS, FD_BANDS: FD_BANDS, MODES: MODES, MODE_NAMES: MODE_NAMES,
    parseFeed: parseFeed, newSheet: newSheet, addPage: addPage, pageUrl: pageUrl, dupeCheck: dupeCheck,
    partial: partial, cleanCall: cleanCall, splitSlot: splitSlot, fmtAge: fmtAge, hhmm: hhmm, esc: esc,
    boardHtml: boardHtml, stationsHtml: stationsHtml, gridHtml: gridHtml, bonusHtml: bonusHtml, dupeHtml: dupeHtml,
    parseLogPage: parseLogPage, newLog: newLog, addLogPage: addLogPage, dateTime: dateTime, bandOf: bandOf,
    cabrillo: cabrillo, adif: adif, fileBase: fileBase
  };
  if (typeof module !== 'undefined' && module.exports) module.exports = api; else root.fieldday = api;
})(typeof self !== 'undefined' ? self : this);
