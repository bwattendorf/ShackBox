// The pure parts of the Field Day web page (web/fieldday.html), testable in
// node (web/test/fieldday.test.js): reading and checking the radio's feed
// (crates/fdnet/src/feed.rs, docs/cloud/fd-web.md), joining the dupe sheet's
// pages, the dupe check, and the HTML for the score board, the station
// list, the band/mode grid and the bonus list. MIT.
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
    if (!Array.isArray(j.stations)) fail('stations');
    f.stations = j.stations.map(function (t, i) {
      if (!isObj(t)) fail('stations[' + i + ']');
      var w = 'stations[' + i + ']';
      return {
        node: count(t, 'node', w), me: t.me === true, entries: count(t, 'entries', w),
        contacts: count(t, 'contacts', w), dupes: count(t, 'dupes', w), voided: count(t, 'voided', w),
        points: count(t, 'points', w), lastQso: optCount(t, 'last_qso', w), heard: optCount(t, 'heard', w)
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
        '</td><td class="n">' + esc(t.points) + '</td><td class="n">' + esc(t.dupes) + '</td><td>' + esc(hhmm(t.lastQso)) +
        '</td><td' + (stale ? ' class="stale"' : '') + '>' + esc(heard) + '</td></tr>';
    });
    return '<table><thead><tr><th>Stn</th><th class="n">QSOs</th><th class="n">Pts</th><th class="n">Dupes</th><th>Last QSO</th><th>Heard</th></tr></thead><tbody>' +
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

  var api = {
    BANDS: BANDS, FD_BANDS: FD_BANDS, MODES: MODES, MODE_NAMES: MODE_NAMES,
    parseFeed: parseFeed, newSheet: newSheet, addPage: addPage, pageUrl: pageUrl, dupeCheck: dupeCheck,
    partial: partial, cleanCall: cleanCall, splitSlot: splitSlot, fmtAge: fmtAge, hhmm: hhmm, esc: esc,
    boardHtml: boardHtml, stationsHtml: stationsHtml, gridHtml: gridHtml, bonusHtml: bonusHtml, dupeHtml: dupeHtml
  };
  if (typeof module !== 'undefined' && module.exports) module.exports = api; else root.fieldday = api;
})(typeof self !== 'undefined' ? self : this);
