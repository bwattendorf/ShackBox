// web/logview.js
// Offline ADIF log viewer logic, shared by the browser page (web/logview.html)
// and the node tests (web/test/logview.test.js). No network, no eval: the
// page opens an ADIF file the user picks, reads it in the browser, and the
// file itself is never changed. Everything here is pure string work.
//
// ADIF 3 text, as the ShackBox log writes and reads it (crates/logbook,
// src/adif.rs): a field is <NAME:length[:type]>value, length counts bytes;
// a record ends with <EOR>, the optional header with <EOH>; names are not
// case sensitive. A record cut short (no <EOR>) is dropped, the same as the
// firmware reader. The band names and edges are ADIF 3.1.8's Band
// Enumeration (section III.B.4, https://adif.org/318/ADIF_318.htm; see
// docs/PROVENANCE.md), the same table as crates/logbook/src/band.rs.
'use strict';
(function (root) {
  // (name, low Hz, high Hz) inclusive, for deriving a band from FREQ when a
  // record has no BAND. Only the bands a u32 of Hz can hold, as in the crate.
  var BANDS = [
    ['2190M', 135700, 137800], ['630M', 472000, 479000], ['560M', 501000, 504000],
    ['160M', 1800000, 2000000], ['80M', 3500000, 4000000], ['60M', 5060000, 5450000],
    ['40M', 7000000, 7300000], ['30M', 10100000, 10150000], ['20M', 14000000, 14350000],
    ['17M', 18068000, 18168000], ['15M', 21000000, 21450000], ['12M', 24890000, 24990000],
    ['10M', 28000000, 29700000], ['8M', 40000000, 45000000], ['6M', 50000000, 54000000],
    ['5M', 54000001, 69900000], ['4M', 70000000, 71000000], ['2M', 144000000, 148000000],
    ['1.25M', 222000000, 225000000], ['70CM', 420000000, 450000000], ['33CM', 902000000, 928000000],
    ['23CM', 1240000000, 1300000000], ['13CM', 2300000000, 2450000000], ['9CM', 3300000000, 3500000000]
  ];

  // Whole Hz from ADIF MHz text ("144.489", "14.0955"); digits past the
  // sixth decimal are dropped; null for anything else. Mirrors parse_mhz.
  function parseMhz(s) {
    var whole = 0, frac = 0, fracDigits = 0, seenDot = false, any = false;
    for (var i = 0; i < s.length; i++) {
      var c = s.charCodeAt(i);
      if (c >= 48 && c <= 57) {
        any = true;
        if (!seenDot) { whole = whole * 10 + (c - 48); if (whole > 5000) return null; }
        else if (fracDigits < 6) { frac = frac * 10 + (c - 48); fracDigits++; }
      } else if (c === 46 && !seenDot) { seenDot = true; }
      else { return null; }
    }
    if (!any) return null;
    while (fracDigits < 6) { frac *= 10; fracDigits++; }
    return whole * 1000000 + frac;
  }

  function bandForHz(hz) {
    for (var i = 0; i < BANDS.length; i++) if (hz >= BANDS[i][1] && hz <= BANDS[i][2]) return BANDS[i][0];
    return '';
  }

  // Byte length of a string in UTF-8, so a field's declared length matches
  // what the firmware (which counts bytes) wrote and will read.
  var enc = (typeof TextEncoder !== 'undefined') ? new TextEncoder() : null;
  function byteLen(s) {
    if (enc) return enc.encode(s).length;
    return Buffer.byteLength(s, 'utf8'); // node fallback
  }

  function up(s) { return s.toUpperCase(); }

  // A record: fields by upper-case name (last wins) plus the order they came
  // in, so export can keep a stable, faithful layout.
  function makeRec() { return { f: Object.create(null), order: [] }; }
  function recGet(r, name) { var v = r.f[name.toUpperCase()]; return v === undefined ? '' : v; }
  function recSet(r, name, value) {
    var k = name.toUpperCase();
    if (!(k in r.f)) r.order.push(k);
    r.f[k] = value;
  }

  // Parse ADIF text. Returns { header, records, truncated }. header is the
  // header fields (before <EOH>, if any). A record with no closing <EOR>
  // (file cut short) is dropped and truncated is set. Length counts bytes:
  // we walk a byte view so a value may hold '<', '>' or multibyte text.
  function parseAdif(text) {
    var bytes;
    if (enc) bytes = enc.encode(text);
    else bytes = Buffer.from(text, 'utf8');
    var dec = (typeof TextDecoder !== 'undefined') ? new TextDecoder() : null;
    function slice(a, b) {
      if (dec) return dec.decode(bytes.slice(a, b));
      return bytes.slice(a, b).toString('utf8');
    }
    var pos = 0, n = bytes.length;
    var header = null, inHeader = false, sawEoh = false;
    var records = [];
    var cur = makeRec(), curDirty = false, truncated = false;
    // If the file opens with text before the first '<', and that leading
    // text ends at an <EOH>, it is a header; otherwise there is no header.
    var firstLt = -1;
    for (var i = 0; i < n; i++) if (bytes[i] === 60) { firstLt = i; break; } // '<'
    // Decide header mode: scan tags until the first <EOR> or <EOH>.
    (function sniff() {
      var p = (firstLt < 0) ? n : firstLt;
      while (p < n) {
        if (bytes[p] !== 60) { p++; continue; }
        var gt = p + 1; while (gt < n && bytes[gt] !== 62) gt++;
        if (gt >= n) break;
        var tag = slice(p + 1, gt);
        var name = tag.split(':')[0].toUpperCase();
        if (name === 'EOH') { inHeader = true; return; }
        if (name === 'EOR') { inHeader = false; return; }
        // step past this field's value using its declared length
        var parts = tag.split(':');
        var len = parts.length > 1 ? parseInt(parts[1], 10) : NaN;
        p = gt + 1 + (isFinite(len) && len >= 0 ? len : 0);
      }
    })();
    if (inHeader) header = makeRec();

    while (pos < n) {
      // find next '<'
      var lt = -1;
      for (var j = pos; j < n; j++) if (bytes[j] === 60) { lt = j; break; }
      if (lt < 0) break;
      var g = lt + 1; while (g < n && bytes[g] !== 62) g++;
      if (g >= n) break; // unterminated tag
      var tagStr = slice(lt + 1, g);
      pos = g + 1;
      var tp = tagStr.split(':');
      var fname = (tp[0] || '').toUpperCase();
      if (fname === 'EOH') { sawEoh = true; inHeader = false; continue; }
      if (fname === 'EOR') {
        records.push(cur); cur = makeRec(); curDirty = false; continue;
      }
      var flen = tp.length > 1 ? parseInt(tp[1], 10) : NaN;
      if (!isFinite(flen) || flen < 0) continue; // malformed length: skip tag, keep going
      var vend = pos + flen;
      if (vend > n) { truncated = true; break; } // value runs off the end
      var val = slice(pos, vend);
      pos = vend;
      if (inHeader && !sawEoh) { if (header) recSet(header, fname, val); }
      else { recSet(cur, fname, val); curDirty = true; }
    }
    if (curDirty) truncated = true; // trailing fields with no <EOR>
    return { header: header, records: records, truncated: truncated };
  }

  // The band a record counts under: its BAND field, else derived from FREQ.
  function bandOf(r) {
    var b = recGet(r, 'BAND');
    if (b) return up(b);
    var f = recGet(r, 'FREQ');
    if (f) { var hz = parseMhz(f); if (hz !== null) return bandForHz(hz); }
    return '';
  }
  // The mode a record counts under: MODE, with SUBMODE shown when it adds
  // information (e.g. DIGITALVOICE/DMR, MFSK/FT4).
  function modeOf(r) {
    var m = up(recGet(r, 'MODE')), sm = up(recGet(r, 'SUBMODE'));
    if (m && sm && sm !== m) return m + '/' + sm;
    return m || sm;
  }

  function distinct(records, fn) {
    var seen = Object.create(null), out = [];
    for (var i = 0; i < records.length; i++) { var v = fn(records[i]); if (v && !(v in seen)) { seen[v] = 1; out.push(v); } }
    out.sort();
    return out;
  }
  function bands(records) { return distinct(records, bandOf); }
  function modes(records) { return distinct(records, modeOf); }

  // Filter by free-text search (any field), band, mode, and a QSO_DATE
  // range (YYYYMMDD strings, inclusive; blank ends open). Band and mode
  // match the derived band/mode above.
  function filterRecords(records, q) {
    q = q || {};
    var needle = (q.search || '').toLowerCase();
    var band = q.band ? up(q.band) : '';
    var mode = q.mode ? up(q.mode) : '';
    var from = q.dateFrom || '', to = q.dateTo || '';
    var out = [];
    for (var i = 0; i < records.length; i++) {
      var r = records[i];
      if (band && bandOf(r) !== band) continue;
      if (mode && modeOf(r) !== mode) continue;
      if (from || to) {
        var d = recGet(r, 'QSO_DATE');
        if (!d) continue;
        if (from && d < from) continue;
        if (to && d > to) continue;
      }
      if (needle) {
        var hit = false;
        for (var k = 0; k < r.order.length; k++) {
          if (r.f[r.order[k]].toLowerCase().indexOf(needle) >= 0) { hit = true; break; }
        }
        if (!hit) continue;
      }
      out.push(r);
    }
    return out;
  }

  var SORT_KEYS = {
    datetime: function (r) { return recGet(r, 'QSO_DATE') + (recGet(r, 'TIME_ON') + '000000').slice(0, 6); },
    call: function (r) { return up(recGet(r, 'CALL')); },
    band: function (r) { return bandOf(r); },
    mode: function (r) { return modeOf(r); },
    freq: function (r) { var f = recGet(r, 'FREQ'); var hz = f ? parseMhz(f) : null; return hz === null ? -1 : hz; },
    name: function (r) { return recGet(r, 'NAME').toLowerCase(); },
    grid: function (r) { return up(recGet(r, 'GRIDSQUARE')); }
  };
  // Stable sort by a known key; dir 'asc' or 'desc'. Unknown key: unchanged.
  function sortRecords(records, key, dir) {
    var fn = SORT_KEYS[key];
    var out = records.slice();
    if (!fn) return out;
    var sign = dir === 'desc' ? -1 : 1;
    out.map(function (r, i) { return [r, i]; })
      .sort(function (a, b) {
        var x = fn(a[0]), y = fn(b[0]);
        if (x < y) return -sign; if (x > y) return sign; return a[1] - b[1];
      })
      .forEach(function (p, i) { out[i] = p[0]; });
    return out;
  }

  // The duplicate key: call, band, mode and UTC day, the log's own dupe rule
  // (crates/logbook dupe check). Records sharing a key are duplicates.
  function dupeKey(r) {
    return up(recGet(r, 'CALL')) + '|' + bandOf(r) + '|' + modeOf(r) + '|' + recGet(r, 'QSO_DATE');
  }
  // Returns an array the same length as records: true where the record shares
  // its dupe key with at least one other record.
  function dupeFlags(records) {
    var count = Object.create(null), i;
    for (i = 0; i < records.length; i++) { var k = dupeKey(records[i]); count[k] = (count[k] || 0) + 1; }
    var out = [];
    for (i = 0; i < records.length; i++) out.push(count[dupeKey(records[i])] > 1);
    return out;
  }

  function tally(records, fn) {
    var m = Object.create(null);
    for (var i = 0; i < records.length; i++) { var v = fn(records[i]) || '(none)'; m[v] = (m[v] || 0) + 1; }
    var out = Object.keys(m).map(function (k) { return { key: k, count: m[k] }; });
    out.sort(function (a, b) { return b.count - a.count || (a.key < b.key ? -1 : a.key > b.key ? 1 : 0); });
    return out;
  }
  // Totals over the given records: count, unique calls, per-band and
  // per-mode breakdowns, and how many share a dupe key.
  function totals(records) {
    var calls = Object.create(null), i, dupeK = Object.create(null), dupes = 0;
    for (i = 0; i < records.length; i++) {
      var c = up(recGet(records[i], 'CALL')); if (c) calls[c] = 1;
      var k = dupeKey(records[i]); dupeK[k] = (dupeK[k] || 0) + 1;
    }
    for (i = 0; i < records.length; i++) if (dupeK[dupeKey(records[i])] > 1) dupes++;
    return {
      count: records.length,
      calls: Object.keys(calls).length,
      byBand: tally(records, bandOf),
      byMode: tally(records, modeOf),
      dupes: dupes
    };
  }

  // Serialise records back to ADIF, with a header, so a selection can be
  // exported and re-opened. Fields keep each record's own order; the byte
  // length is recomputed, so an exported file round-trips through parseAdif.
  function toAdif(records) {
    var out = 'ShackBox log viewer\n<ADIF_VER:5>3.1.4 <PROGRAMID:8>logview <EOH>\n';
    for (var i = 0; i < records.length; i++) {
      var r = records[i], line = '';
      for (var k = 0; k < r.order.length; k++) {
        var name = r.order[k], v = r.f[name];
        if (v === '') continue;
        line += '<' + name + ':' + byteLen(v) + '>' + v + ' ';
      }
      out += line + '<EOR>\n';
    }
    return out;
  }

  // ---- browser page ----
  function page(doc) {
    function $(id) { return doc.getElementById(id); }
    var state = { records: [], truncated: false, name: '', view: [], sortKey: 'datetime', sortDir: 'desc' };

    function fmtDate(d) { return d && d.length === 8 ? d.slice(0, 4) + '-' + d.slice(4, 6) + '-' + d.slice(6, 8) : d; }
    function fmtTime(t) { t = (t + '000000').slice(0, 6); return t.slice(0, 2) + ':' + t.slice(2, 4) + ':' + t.slice(4, 6); }
    function esc(s) { return String(s).replace(/&/g, '&amp;').replace(/</g, '&lt;').replace(/>/g, '&gt;'); }

    function refillSelectors() {
      function fill(sel, vals) {
        var cur = sel.value;
        sel.innerHTML = '<option value="">(any)</option>' + vals.map(function (v) { return '<option>' + esc(v) + '</option>'; }).join('');
        sel.value = cur;
      }
      fill($('lv-band'), bands(state.records));
      fill($('lv-mode'), modes(state.records));
    }

    function query() {
      return {
        search: $('lv-search').value.trim(),
        band: $('lv-band').value,
        mode: $('lv-mode').value,
        dateFrom: $('lv-from').value.replace(/-/g, ''),
        dateTo: $('lv-to').value.replace(/-/g, '')
      };
    }

    function render() {
      var view = filterRecords(state.records, query());
      view = sortRecords(view, state.sortKey, state.sortDir);
      if ($('lv-dupes').checked) {
        var flags = dupeFlags(view), only = [];
        for (var i = 0; i < view.length; i++) if (flags[i]) only.push(view[i]);
        view = only;
      }
      state.view = view;
      var dflags = dupeFlags(view);
      var rows = view.map(function (r, i) {
        return '<tr' + (dflags[i] ? ' class="dupe"' : '') + '>' +
          '<td>' + esc(fmtDate(recGet(r, 'QSO_DATE'))) + '</td>' +
          '<td>' + esc(fmtTime(recGet(r, 'TIME_ON'))) + '</td>' +
          '<td>' + esc(recGet(r, 'CALL')) + '</td>' +
          '<td>' + esc(bandOf(r)) + '</td>' +
          '<td>' + esc(modeOf(r)) + '</td>' +
          '<td>' + esc(recGet(r, 'FREQ')) + '</td>' +
          '<td>' + esc(recGet(r, 'RST_SENT')) + '/' + esc(recGet(r, 'RST_RCVD')) + '</td>' +
          '<td>' + esc(recGet(r, 'GRIDSQUARE')) + '</td>' +
          '<td>' + esc(recGet(r, 'NAME')) + '</td></tr>';
      }).join('');
      $('lv-rows').innerHTML = rows;
      $('lv-empty').classList.toggle('hide', view.length > 0);

      var t = totals(view);
      $('lv-count').textContent = view.length + ' of ' + state.records.length + ' shown';
      var line = t.count + ' contacts, ' + t.calls + ' unique calls, ' + t.dupes + ' duplicates';
      var bb = t.byBand.map(function (x) { return esc(x.key || '(no band)') + ' ' + x.count; }).join(', ');
      var bm = t.byMode.map(function (x) { return esc(x.key || '(no mode)') + ' ' + x.count; }).join(', ');
      $('lv-totals').innerHTML = esc(line) + '<br><span class="mute">Bands:</span> ' + bb +
        '<br><span class="mute">Modes:</span> ' + bm;

      // Export the current view (what is shown).
      var blob = toAdif(view);
      var a = $('lv-export');
      if (a.href && a.href.indexOf('blob:') === 0 && root.URL && root.URL.revokeObjectURL) root.URL.revokeObjectURL(a.href);
      a.href = root.URL.createObjectURL(new Blob([blob], { type: 'text/plain' }));
      a.download = 'LOGVIEW.ADI';
      a.classList.toggle('disabled', view.length === 0);
    }

    function openFile(file) {
      var fr = new FileReader();
      fr.onload = function () {
        var parsed = parseAdif(String(fr.result));
        state.records = parsed.records;
        state.truncated = parsed.truncated;
        state.name = file.name || 'log.adi';
        $('lv-loaded').textContent = esc(state.name) + ': ' + parsed.records.length + ' records' +
          (parsed.truncated ? ' (file ends mid-record; the rest was skipped)' : '');
        $('lv-loaded').classList.remove('hide');
        $('lv-table-wrap').classList.remove('hide');
        $('lv-controls').classList.remove('hide');
        refillSelectors();
        render();
      };
      fr.readAsText(file);
    }

    var drop = $('lv-drop'), pick = $('lv-pick');
    drop.addEventListener('click', function () { pick.click(); });
    drop.addEventListener('dragover', function (e) { e.preventDefault(); drop.classList.add('over'); });
    drop.addEventListener('dragleave', function () { drop.classList.remove('over'); });
    drop.addEventListener('drop', function (e) {
      e.preventDefault(); drop.classList.remove('over');
      if (e.dataTransfer && e.dataTransfer.files && e.dataTransfer.files[0]) openFile(e.dataTransfer.files[0]);
    });
    pick.addEventListener('change', function () { if (pick.files && pick.files[0]) openFile(pick.files[0]); });

    ['lv-search', 'lv-band', 'lv-mode', 'lv-from', 'lv-to', 'lv-dupes'].forEach(function (id) {
      var el = $(id);
      el.addEventListener('input', render);
      el.addEventListener('change', render);
    });
    Array.prototype.forEach.call(doc.querySelectorAll('th[data-sort]'), function (th) {
      th.addEventListener('click', function () {
        var key = th.getAttribute('data-sort');
        if (state.sortKey === key) state.sortDir = state.sortDir === 'asc' ? 'desc' : 'asc';
        else { state.sortKey = key; state.sortDir = key === 'datetime' ? 'desc' : 'asc'; }
        render();
      });
    });
    // expose for the browser test
    root.__lv = { state: state, render: render };
  }

  if (typeof document !== 'undefined' && document.getElementById && document.getElementById('lv-drop')) page(document);

  var api = {
    parseAdif: parseAdif, parseMhz: parseMhz, bandForHz: bandForHz, bandOf: bandOf, modeOf: modeOf,
    bands: bands, modes: modes, filterRecords: filterRecords, sortRecords: sortRecords,
    dupeKey: dupeKey, dupeFlags: dupeFlags, totals: totals, toAdif: toAdif, byteLen: byteLen,
    recGet: recGet, BANDS: BANDS
  };
  if (typeof module !== 'undefined' && module.exports) module.exports = api; else root.logview = api;
})(typeof self !== 'undefined' ? self : this);
