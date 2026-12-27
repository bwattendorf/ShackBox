// web/presets.js
// Offline editor logic for \SHACKBOX\CONFIG\PRESETS.TXT (one-tap activity
// presets), shared by the browser page (web/presets.html) and the node
// tests. No network, no eval. The parse, validation, error reasons and the
// canonical writer follow docs/PRESETS.md and crates/presets/src/lib.rs
// exactly: the same lines refuse with the same reason, and a valid preset
// written out reads back identical.
//
// A preset only tunes and opens a page. It never keys, never changes power
// or the transmit switch: there is no such field or key, and tx=/ptt=/
// power= are refused as unknown settings, as in the crate.
'use strict';
(function (root) {
  var NAME_LEN = 24, MAX_LINE = 200, MAX_HZ = 999999999, MAX_PRESETS = 32;
  var MODES = ['LSB', 'USB', 'CW', 'CW-R', 'RTTY', 'AM', 'FM', 'WFM', 'DV', 'DMR', 'YSF', 'P25', 'M17', 'NXDN48', 'NXDN96'];
  var PAGES = ['MAIN', 'FT8', 'FT4', 'WSPR', 'KEYER', 'RTTY', 'PSK', 'APRS', 'WINLINK', 'POTA', 'SSTV', 'RPTDIR', 'SAT', 'SCANNER', 'CLOCK', 'DV'];
  var HEADER = '# ShackBox presets v1: name;frequency;mode;filter;page[;key=value]... (docs/PRESETS.md)';

  // The refusal reasons, keyed by the crate's LineError value, worded as
  // docs/PRESETS.md lists them.
  var REASON = {
    1: 'line too long', 2: 'missing fields', 3: 'bad name', 4: 'bad frequency',
    5: 'bad mode', 6: 'bad filter', 7: 'bad page', 8: 'setting not key=value',
    9: 'unknown setting', 10: 'value out of range', 11: 'setting repeated',
    12: 'duplicate name', 13: 'list full'
  };
  function Err(code) { return { code: code, reason: REASON[code] }; }

  function trim(s) { return s.replace(/^[\s]+|[\s]+$/g, ''); }
  function isDigits(s) { return s.length >= 1 && s.length <= 9 && /^[0-9]+$/.test(s); }
  function parseU32(s) { return isDigits(s) ? parseInt(s, 10) : null; }
  function parseI32(s) {
    var sign = 1, body = s;
    if (s[0] === '-') { sign = -1; body = s.slice(1); }
    else if (s[0] === '+') { body = s.slice(1); }
    var v = parseU32(body);
    if (v === null) return null;
    v = sign * v;
    return (v >= -2147483648 && v <= 2147483647) ? v : null;
  }
  // "14074000" (Hz) or "14.074" (MHz, at most six decimals), result 1..MAX_HZ.
  function parseFreq(s) {
    var dot = s.indexOf('.'), hz;
    if (dot < 0) { hz = parseU32(s); if (hz === null) return null; }
    else {
      var intS = s.slice(0, dot), fracS = s.slice(dot + 1);
      var intV = parseU32(intS);
      if (intV === null || intV > 999 || fracS.length < 1 || fracS.length > 6) return null;
      var f = parseU32(fracS);
      if (f === null) return null;
      for (var i = fracS.length; i < 6; i++) f *= 10;
      hz = intV * 1000000 + f;
    }
    return (hz >= 1 && hz <= MAX_HZ) ? hz : null;
  }
  // CTCSS "100.0"/"88.5"/"100" Hz to tenths, 600..2600.
  function parseTone(s) {
    var dot = s.indexOf('.'), intV, frac;
    if (dot < 0) { intV = parseU32(s); frac = 0; if (intV === null) return null; }
    else {
      var f = s.slice(dot + 1);
      if (f.length !== 1) return null;
      intV = parseU32(s.slice(0, dot)); frac = parseU32(f);
      if (intV === null || frac === null) return null;
    }
    var d = intV * 10 + frac;
    return (d >= 600 && d <= 2600) ? d : null;
  }
  function parseName(s) {
    if (s.length < 1 || s.length > NAME_LEN || s[0] === '#') return null;
    for (var i = 0; i < s.length; i++) { var c = s.charCodeAt(i); if (c < 0x20 || c >= 0x7F || c === 0x3B) return null; }
    return s;
  }
  function hopOk(hop) {
    var dash = hop.indexOf('-');
    var call = dash < 0 ? hop : hop.slice(0, dash);
    if (call.length < 1 || call.length > 6 || !/^[A-Za-z0-9]+$/.test(call)) return false;
    if (dash < 0) return true;
    var ssid = hop.slice(dash + 1);
    if (ssid.length < 1 || ssid.length > 2 || !isDigits(ssid)) return false;
    return parseInt(ssid, 10) <= 15;
  }
  function parsePath(s) {
    if (s.length < 1 || s.length > 40) return null;
    var hops = s.split(',');
    if (hops.length > 8) return null;
    for (var i = 0; i < hops.length; i++) if (!hopOk(hops[i])) return null;
    return s.toUpperCase();
  }

  // Apply one key=value to a settings object, or an Err. value already trimmed.
  function setKey(s, key, val) {
    key = key.toLowerCase();
    function put(name, v) { if (s[name] !== undefined) return Err(11); if (v === null) return Err(10); s[name] = v; return null; }
    if (key === 'ft8off') { var v = parseU32(val); return put('ft8off', (v !== null && v >= 100 && v <= 3000) ? v : null); }
    if (key === 'wpm') { var w = parseU32(val); return put('wpm', (w !== null && w >= 5 && w <= 60) ? w : null); }
    if (key === 'pitch') { var p = parseU32(val); return put('pitch', (p !== null && p >= 300 && p <= 1000) ? p : null); }
    if (key === 'path') { return put('path', parsePath(val)); }
    if (key === 'duplex') { var d = parseI32(val); return put('duplex', (d !== null && d !== 0 && Math.abs(d) <= 20000000) ? d : null); }
    if (key === 'tone') { return put('tone', parseTone(val)); }
    if (key === 'dcs') {
      var octal = val.length === 3 && /^[0-7]{3}$/.test(val);
      var n = parseU32(val);
      return put('dcs', (octal && n !== null && n > 0) ? n : null);
    }
    return Err(9);
  }

  // Parse one raw line. Returns { preset } , { error:{code,reason} }, or null
  // for a blank line or a # comment. Mirrors Preset::parse.
  function parseLine(raw) {
    if (raw.charCodeAt(raw.length - 1) === 13) raw = raw.slice(0, -1); // strip trailing \r
    if (raw.length > MAX_LINE) return { error: Err(1) };
    var line = trim(raw);
    if (line.length === 0 || line[0] === '#') return null;
    var fields = line.split(';').map(trim);
    if (fields.length < 5) return { error: Err(2) };
    var name = parseName(fields[0]); if (name === null) return { error: Err(3) };
    var freq = parseFreq(fields[1]); if (freq === null) return { error: Err(4) };
    var mi = MODES.map(function (m) { return m.toUpperCase(); }).indexOf(fields[2].toUpperCase());
    if (mi < 0 && fields[2].toUpperCase() === 'CWR') mi = MODES.indexOf('CW-R');
    if (mi < 0) return { error: Err(5) };
    var filterS = fields[3];
    if (/^fil/i.test(filterS)) filterS = filterS.slice(3);
    var filter = parseU32(filterS);
    if (filter === null || filter < 1 || filter > 3) return { error: Err(6) };
    var pi = PAGES.indexOf(fields[4].toUpperCase());
    if (pi < 0) return { error: Err(7) };
    var settings = {};
    var count = 0;
    for (var k = 5; k < fields.length; k++) {
      var kv = fields[k];
      if (kv.length === 0) continue;
      count++;
      if (count > 7) return { error: Err(2) };
      var eq = kv.indexOf('=');
      if (eq < 0) return { error: Err(8) };
      var key = trim(kv.slice(0, eq)), val = trim(kv.slice(eq + 1));
      if (key.length === 0 || val.length === 0) return { error: Err(8) };
      var e = setKey(settings, key, val);
      if (e) return { error: e };
    }
    return { preset: { name: name, freq_hz: freq, mode: MODES[mi], filter: filter, page: PAGES[pi], settings: settings } };
  }

  // Load a whole file. Returns { presets, problems:[{line,reason,text}] }.
  // Names are unique (any case); at most MAX_PRESETS kept, as in the crate.
  function loadFile(text) {
    var lines = text.split('\n');
    var presets = [], problems = [], names = Object.create(null);
    for (var i = 0; i < lines.length; i++) {
      var raw = lines[i];
      // skip a final empty line from a trailing newline
      if (i === lines.length - 1 && raw === '') continue;
      var r = parseLine(raw);
      if (r === null) continue;
      if (r.error) { problems.push({ line: i + 1, reason: r.error.reason, text: raw }); continue; }
      var lc = r.preset.name.toLowerCase();
      if (lc in names) { problems.push({ line: i + 1, reason: REASON[12], text: raw }); continue; }
      if (presets.length >= MAX_PRESETS) { problems.push({ line: i + 1, reason: REASON[13], text: raw }); continue; }
      names[lc] = 1;
      presets.push(r.preset);
    }
    return { presets: presets, problems: problems };
  }

  // Canonical single line (no EOL), as Preset::write.
  function writePreset(p) {
    var out = p.name + ';' + p.freq_hz + ';' + p.mode + ';' + p.filter + ';' + p.page;
    var s = p.settings || {};
    if (s.ft8off !== undefined) out += ';ft8off=' + s.ft8off;
    if (s.wpm !== undefined) out += ';wpm=' + s.wpm;
    if (s.pitch !== undefined) out += ';pitch=' + s.pitch;
    if (s.path !== undefined) out += ';path=' + s.path;
    if (s.duplex !== undefined) out += ';duplex=' + (s.duplex > 0 ? '+' : '') + s.duplex;
    if (s.tone !== undefined) out += ';tone=' + Math.floor(s.tone / 10) + '.' + (s.tone % 10);
    if (s.dcs !== undefined) { var d = ('00' + s.dcs).slice(-3); out += ';dcs=' + d; }
    return out;
  }
  function writeFile(presets) {
    return HEADER + '\n' + presets.map(writePreset).join('\n') + (presets.length ? '\n' : '');
  }

  // Human-readable one-line summary of a preset's settings, for the table.
  function settingsText(p) {
    var s = p.settings || {}, parts = [];
    if (s.ft8off !== undefined) parts.push('FT8 offset ' + s.ft8off + ' Hz');
    if (s.wpm !== undefined) parts.push(s.wpm + ' WPM');
    if (s.pitch !== undefined) parts.push('pitch ' + s.pitch + ' Hz');
    if (s.path !== undefined) parts.push('path ' + s.path);
    if (s.duplex !== undefined) parts.push('offset ' + (s.duplex > 0 ? '+' : '') + (s.duplex / 1000) + ' kHz');
    if (s.tone !== undefined) parts.push('tone ' + (s.tone / 10).toFixed(1));
    if (s.dcs !== undefined) parts.push('DCS ' + ('00' + s.dcs).slice(-3));
    return parts.join(', ');
  }
  function freqText(hz) {
    var mhz = hz / 1000000;
    return mhz.toFixed(6).replace(/0+$/, '').replace(/\.$/, '.0');
  }

  // Band-limit check (Preset::check): the frequency must lie inside one
  // limit (Hz, inclusive), and with a duplex offset the repeater input too.
  // Returns null if inside, else a reason string. limits = [{lo,hi}, ...].
  function check(p, limits) {
    if (!limits || !limits.length) return 'no band limits given';
    function inside(hz) { for (var i = 0; i < limits.length; i++) if (hz >= limits[i].lo && hz <= limits[i].hi) return true; return false; }
    if (!inside(p.freq_hz)) return 'frequency out of band';
    if (p.settings && p.settings.duplex !== undefined && !inside(p.freq_hz + p.settings.duplex)) return 'repeater input out of band';
    return null;
  }

  // ---- browser page ----
  function page(doc) {
    function $(id) { return doc.getElementById(id); }
    function esc(s) { return String(s).replace(/&/g, '&amp;').replace(/</g, '&lt;').replace(/>/g, '&gt;'); }

    function render() {
      var text = $('pr-text').value;
      var r = loadFile(text);
      var rows = r.presets.map(function (p) {
        return '<tr><td>' + esc(p.name) + '</td><td>' + esc(freqText(p.freq_hz)) + '</td><td>' + esc(p.mode) +
          '</td><td>' + p.filter + '</td><td>' + esc(p.page) + '</td><td class="mute">' + esc(settingsText(p)) + '</td></tr>';
      }).join('');
      $('pr-rows').innerHTML = rows;
      $('pr-table-wrap').classList.toggle('hide', r.presets.length === 0);
      var probs = r.problems.map(function (pb) {
        return '<li>Line ' + pb.line + ': <b>' + esc(pb.reason) + '</b> <span class="mute">' + esc(pb.text) + '</span></li>';
      }).join('');
      $('pr-problems').innerHTML = probs;
      $('pr-problems-wrap').classList.toggle('hide', r.problems.length === 0);
      $('pr-count').textContent = r.presets.length + ' preset' + (r.presets.length === 1 ? '' : 's') +
        (r.presets.length >= MAX_PRESETS ? ' (the ' + MAX_PRESETS + '-preset limit)' : '') +
        (r.problems.length ? ', ' + r.problems.length + ' line' + (r.problems.length === 1 ? '' : 's') + ' refused' : '');

      // Download the canonical rewrite of the valid presets.
      var out = writeFile(r.presets);
      var a = $('pr-save');
      if (a.href && a.href.indexOf('blob:') === 0 && root.URL && root.URL.revokeObjectURL) root.URL.revokeObjectURL(a.href);
      a.href = root.URL.createObjectURL(new Blob([out], { type: 'text/plain' }));
      a.download = 'PRESETS.TXT';
      a.classList.toggle('disabled', r.presets.length === 0);
      root.__pr = { presets: r.presets, problems: r.problems };
    }

    $('pr-text').addEventListener('input', render);
    $('pr-reformat').addEventListener('click', function () {
      var r = loadFile($('pr-text').value);
      $('pr-text').value = writeFile(r.presets);
      render();
    });
    $('pr-sample').addEventListener('click', function () {
      $('pr-text').value = HEADER + '\n' +
        'POTA 20m CW;14062000;CW;2;POTA;wpm=20;pitch=600\n' +
        'FT8 40m;7074000;USB;1;FT8;ft8off=1500\n' +
        '2m APRS;144390000;FM;1;APRS;path=WIDE1-1,WIDE2-1\n' +
        'Club repeater;146.94;FM;1;MAIN;duplex=-600000;tone=100.0\n';
      render();
    });
    var pick = $('pr-pick'), drop = $('pr-drop');
    function openFile(file) {
      var fr = new FileReader();
      fr.onload = function () { $('pr-text').value = String(fr.result); render(); };
      fr.readAsText(file);
    }
    drop.addEventListener('click', function () { pick.click(); });
    drop.addEventListener('dragover', function (e) { e.preventDefault(); drop.classList.add('over'); });
    drop.addEventListener('dragleave', function () { drop.classList.remove('over'); });
    drop.addEventListener('drop', function (e) { e.preventDefault(); drop.classList.remove('over'); if (e.dataTransfer && e.dataTransfer.files[0]) openFile(e.dataTransfer.files[0]); });
    pick.addEventListener('change', function () { if (pick.files && pick.files[0]) openFile(pick.files[0]); });
    render();
  }

  if (typeof document !== 'undefined' && document.getElementById && document.getElementById('pr-text')) page(document);

  var api = {
    parseLine: parseLine, loadFile: loadFile, writePreset: writePreset, writeFile: writeFile,
    check: check, settingsText: settingsText, freqText: freqText,
    MODES: MODES, PAGES: PAGES, HEADER: HEADER, REASON: REASON, MAX_PRESETS: MAX_PRESETS
  };
  if (typeof module !== 'undefined' && module.exports) module.exports = api; else root.presets = api;
})(typeof self !== 'undefined' ? self : this);
