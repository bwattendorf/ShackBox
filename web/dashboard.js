// ShackBox control dashboard, page side. Talks to the radio's existing
// Wi-Fi web console (firmware/src/wifi/web.c): POST /login for the cookie,
// an EventSource on /stream for the console text and the front-panel LEDs,
// POST /type to run a console command, POST /ui to turn a dial or press a
// key. It reads the radio's state from the "smeter" command's one line
// (app/ui_cmd.c cmd_smeter) and shows the TX LED's STATE only; it has no
// transmit controls. MIT licence. No framework, no CDN; CSP script-src
// 'self'. The pure parsing and formatting below are exported so a Node
// test can check them against a mock radio.
(function (root) {
  'use strict';

  // Mode numbers, in the order of the firmware's enum (drivers/radio.h);
  // the names as the radio shows them (app/radio_ui.c mode_names[]).
  var MODES = ['LSB', 'USB', 'CW', 'CW-R', 'RTTY', 'AM', 'FM', 'WFM',
               'DV', 'DMR', 'YSF', 'P25', 'M17', 'NXDN-N', 'NXDN', 'FreeDV'];

  // The band keys, their ranges and short names (app/radio_ui.c keys[]),
  // used only to name the band a frequency falls in. "GENE" (general
  // coverage) is not a range, so it is left out of the lookup.
  var BANDS = [
    { name: '160M', lo: 1800000, hi: 2000000 },
    { name: '80M', lo: 3500000, hi: 4000000 },
    { name: '40M', lo: 7000000, hi: 7300000 },
    { name: 'BC', lo: 76000000, hi: 108000000 },
    { name: '30M', lo: 10100000, hi: 10150000 },
    { name: '20M', lo: 14000000, hi: 14350000 },
    { name: '17M', lo: 18068000, hi: 18168000 },
    { name: 'AIR', lo: 108000000, hi: 137000000 },
    { name: '15M', lo: 21000000, hi: 21450000 },
    { name: '12M', lo: 24890000, hi: 24990000 },
    { name: '10M', lo: 28000000, hi: 29700000 },
    { name: '6M', lo: 50000000, hi: 54000000 },
    { name: '2M', lo: 144000000, hi: 148000000 },
    { name: '70CM', lo: 430000000, hi: 450000000 }
  ];

  // A band button's console command: "band 20M" (the firmware's "band",
  // app/band_cmd.h: where that band was left, else its default; refused
  // while transmitting; never Transmit or the power). Only a band's own
  // name goes out; anything else gives null.
  function bandCommand(name) {
    name = String(name || '');
    if (name === 'GENE') return 'band GENE';
    for (var i = 0; i < BANDS.length; i++)
      if (BANDS[i].name === name) return 'band ' + name;
    return null;
  }

  function modeName(m) {
    return (m >= 0 && m < MODES.length) ? MODES[m] : ('mode ' + m);
  }

  // The band a frequency is in, or "GEN" (general coverage) when it is in
  // none of the amateur/broadcast ranges.
  function bandName(hz) {
    for (var i = 0; i < BANDS.length; i++)
      if (hz >= BANDS[i].lo && hz <= BANDS[i].hi) return BANDS[i].name;
    return 'GEN';
  }

  // A frequency in Hz as the radio writes it, MHz with dot-grouped kHz and
  // Hz: 14074000 -> "14.074.000". Never throws.
  function fmtHz(hz) {
    hz = Math.max(0, Math.trunc(Number(hz) || 0));
    var mhz = Math.trunc(hz / 1000000);
    var khz = Math.trunc((hz % 1000000) / 1000);
    var rest = hz % 1000;
    return mhz + '.' + String(khz).padStart(3, '0') + '.' + String(rest).padStart(3, '0');
  }

  // The "smeter" command's first line (app/ui_cmd.c):
  //   field 079, S 5, -12 dB over S9; band 3, preamp 1, 14074000 Hz;
  //   mode 1, passband 2400 Hz, stock's FPGA
  // Returns the last such line found in text as an object, or, if the line
  // "no S-meter (receiver not up)" is there instead, { noMeter: true }, or
  // null when neither is present.
  var RE = new RegExp(
    'field ([0-9a-fA-F]+), S (-?\\d+), (-?\\d+) dB over S9; ' +
    'band (-?\\d+), preamp (-?\\d+), (\\d+) Hz; ' +
    'mode (\\d+), passband (\\d+) Hz, (Open705\'s|stock\'s) FPGA', 'g');

  function parseSmeter(text) {
    text = String(text || '');
    var m, last = null;
    RE.lastIndex = 0;
    while ((m = RE.exec(text)) !== null) {
      last = {
        field: parseInt(m[1], 16),
        s: parseInt(m[2], 10),
        db: parseInt(m[3], 10),
        band: parseInt(m[4], 10),
        preamp: parseInt(m[5], 10),
        hz: parseInt(m[6], 10),
        mode: parseInt(m[7], 10),
        passband: parseInt(m[8], 10),
        ourFpga: m[9] === "Open705's"
      };
    }
    if (last) return last;
    if (text.indexOf('no S-meter') >= 0) return { noMeter: true };
    return null;
  }

  // The data of an "led" event: "RX TX CHARGE STEREO", 0 or 1 each
  // (web.c fill_events). Returns the four as booleans, or null if the line
  // is not four 0/1 words.
  function parseLed(dataLine) {
    var p = String(dataLine || '').trim().split(/\s+/);
    if (p.length !== 4) return null;
    for (var i = 0; i < 4; i++) if (p[i] !== '0' && p[i] !== '1') return null;
    return { rx: p[0] === '1', tx: p[1] === '1', charge: p[2] === '1', stereo: p[3] === '1' };
  }

  // Undo web.c's escaping of the console text on the event stream: '%' and
  // control bytes come as %XX.
  function unescapeConsole(s) {
    return String(s || '').replace(/%([0-9A-Fa-f]{2})/g, function (_, h) {
      return String.fromCharCode(parseInt(h, 16));
    });
  }

  // The S-meter bar/scope scale: dB over S9 to a 0..1 fraction. S0 is about
  // 54 dB below S9 (6 dB a unit); the scale runs to S9+60.
  var DB_MIN = -54, DB_MAX = 60;
  function smeterFrac(db) {
    db = Number(db);
    if (!isFinite(db)) return 0;
    var f = (db - DB_MIN) / (DB_MAX - DB_MIN);
    return f < 0 ? 0 : f > 1 ? 1 : f;
  }

  // The S value as the radio shows it, from dB over S9: S0..S9 then "S9+N".
  function sLabel(db) {
    db = Number(db);
    if (!isFinite(db)) return '--';
    if (db >= 0) return 'S9+' + Math.round(db);
    var s = 9 + Math.round(db / 6);
    if (s < 0) s = 0;
    return 'S' + s;
  }

  // A fixed-length ring of the latest dB readings, for the signal scope.
  function Scope(n) {
    this.n = n;
    this.buf = new Array(n).fill(null);
    this.at = 0;
  }
  Scope.prototype.push = function (db) {
    this.buf[this.at % this.n] = (typeof db === 'number' && isFinite(db)) ? db : null;
    this.at++;
  };
  // The readings oldest-first, length n (nulls for slots not yet written).
  Scope.prototype.series = function () {
    var out = [], start = this.at >= this.n ? this.at - this.n : 0;
    for (var i = 0; i < this.n; i++) {
      var idx = start + i;
      out.push(idx < this.at ? this.buf[idx % this.n] : null);
    }
    return out;
  };

  var api = {
    MODES: MODES, BANDS: BANDS,
    modeName: modeName, bandName: bandName, fmtHz: fmtHz, bandCommand: bandCommand,
    parseSmeter: parseSmeter, parseLed: parseLed, unescapeConsole: unescapeConsole,
    smeterFrac: smeterFrac, sLabel: sLabel, Scope: Scope,
    DB_MIN: DB_MIN, DB_MAX: DB_MAX
  };

  if (typeof module !== 'undefined' && module.exports) module.exports = api;
  else root.dashboard = api;

  // ---- browser side only (no DOM in a Node test) --------------------
  if (typeof document === 'undefined') return;

  var $ = function (id) { return document.getElementById(id); };
  var sid = -1, tok = 0, es = null, scope = new Scope(240), pollTimer = null;
  var connected = false, lastFreqSet = 0;

  function q() { return 's=' + sid + '&t=' + tok; }

  // One request at a time per path, so a later one never overtakes an
  // earlier (same idea as the radio's own page).
  function poster(path) {
    var queue = [], busy = false;
    function run() {
      busy = true;
      (function step() {
        if (!queue.length) { busy = false; return; }
        var body = queue.join('\n'); queue = [];
        fetch(path + '?' + q(), { method: 'POST', body: body, credentials: 'same-origin' })
          .then(step, step);
      })();
    }
    return function (s) { if (sid < 0) return; queue.push(s); if (!busy) run(); };
  }
  var ui, type;

  function setState(txt) { var e = $('state'); if (e) e.textContent = txt; }

  function showSmeter(v) {
    if (!v || v.noMeter) {
      $('freq').textContent = '—';
      $('mode').textContent = v && v.noMeter ? 'receiver off' : '—';
      $('band').textContent = '—';
      $('sval').textContent = '--';
      $('sdb').textContent = '';
      $('pass').textContent = '';
      $('fpga').textContent = '';
      bar(0);
      scope.push(null);
      drawScope();
      return;
    }
    $('freq').textContent = fmtHz(v.hz);
    $('mode').textContent = modeName(v.mode);
    $('band').textContent = bandName(v.hz);
    $('sval').textContent = sLabel(v.db);
    $('sdb').textContent = v.db + ' dB over S9';
    $('pass').textContent = v.passband ? ('PBW ' + v.passband + ' Hz') : '';
    $('fpga').textContent = (v.ourFpga ? "Open705 FPGA" : 'stock FPGA');
    bar(smeterFrac(v.db));
    hiBand(bandName(v.hz));
    scope.push(v.db);
    drawScope();
  }

  function bar(frac) {
    var e = $('sbar'); if (e) e.style.width = Math.round(frac * 100) + '%';
  }

  function hiBand(name) {
    var row = $('bands'); if (!row) return;
    var kids = row.children;
    for (var i = 0; i < kids.length; i++)
      kids[i].classList.toggle('on', kids[i].dataset.band === name);
  }

  function drawScope() {
    var c = $('scope'); if (!c || !c.getContext) return;
    var g = c.getContext('2d'), w = c.width, h = c.height;
    g.clearRect(0, 0, w, h);
    // S9 line and a couple of grid lines
    g.strokeStyle = '#223'; g.lineWidth = 1;
    [-48, -36, -24, -12, 0, 20, 40].forEach(function (db) {
      var y = h - smeterFrac(db) * h;
      g.beginPath(); g.moveTo(0, y); g.lineTo(w, y); g.stroke();
    });
    g.strokeStyle = '#3ad'; g.lineWidth = 1.5; g.beginPath();
    var s = scope.series(), step = w / (s.length - 1), started = false;
    for (var i = 0; i < s.length; i++) {
      if (s[i] === null) { started = false; continue; }
      var x = i * step, y = h - smeterFrac(s[i]) * h;
      if (!started) { g.moveTo(x, y); started = true; } else g.lineTo(x, y);
    }
    g.stroke();
  }

  function onConsole(ev) {
    // The console's output, for the panel and the smeter parser.
    var text = unescapeConsole(ev.data) + '\n';
    var log = $('log');
    if (log) {
      log.textContent = (log.textContent + text).slice(-4000);
      log.scrollTop = log.scrollHeight;
    }
    var v = parseSmeter(text);
    if (v) showSmeter(v);
  }

  function onLed(ev) {
    var l = parseLed(ev.data);
    if (!l) return;
    $('tx').classList.toggle('on', l.tx);
    $('rx').classList.toggle('on', l.rx);
    $('chg').classList.toggle('on', l.charge);
    $('stereo').classList.toggle('on', l.stereo);
  }

  function poll() { type('smeter'); }

  function connect() {
    var pw = $('pw').value;
    setState('connecting…');
    fetch('/login', { method: 'POST', body: pw, cache: 'no-store', credentials: 'same-origin' })
      .then(function (r) {
        if (!r.ok) { setState('login failed'); return; }
        openStream();
      }, function () { setState('login failed'); });
  }

  function openStream() {
    if (es) es.close();
    es = new EventSource('/stream', { withCredentials: true });
    es.addEventListener('hello', function (ev) {
      var p = String(ev.data).trim().split(/\s+/);
      sid = parseInt(p[0], 10); tok = parseInt(p[1], 10) >>> 0;
      ui = poster('/ui'); type = poster('/type');
      connected = true;
      setState('connected');
      $('login').style.display = 'none';
      $('panel').style.display = 'block';
      if (pollTimer) clearInterval(pollTimer);
      poll();
      pollTimer = setInterval(poll, 700);
    });
    es.addEventListener('led', onLed);
    es.onmessage = onConsole;
    es.onerror = function () { if (connected) setState('reconnecting…'); };
  }

  function dial(name, n) { if (ui) ui('dial ' + name + ' ' + n); }
  function key(name) { if (ui) ui('key ' + name); }

  function wire() {
    $('connect').onclick = connect;
    $('pw').addEventListener('keydown', function (e) { if (e.key === 'Enter') connect(); });

    var step = function () { return parseInt($('step').value, 10) || 1; };
    $('down').onclick = function () { dial('MAIN', -step()); };
    $('up').onclick = function () { dial('MAIN', step()); };

    [['pbtd', 'PBT', -1], ['pbtu', 'PBT', 1], ['afd', 'AF', -1], ['afu', 'AF', 1],
     ['muld', 'MULTI', -1], ['mulu', 'MULTI', 1]].forEach(function (d) {
      var e = $(d[0]); if (e) e.onclick = function () { dial(d[1], d[2]); };
    });

    // The radio's real keys (drivers/keys.c); '_' stands for a space.
    var KEYS = [['MENU', 'MENU'], ['FUNCTION', 'FUNCTION'], ['M.SCOPE', 'M.SCOPE'],
      ['QUICK', 'QUICK'], ['EXIT', 'EXIT'], ['AUTO TUNE', 'AUTO_TUNE'], ['SPEECH', 'SPEECH'],
      ['SCAN', 'SCAN'], ['CALL', 'CALL'], ['VOX', 'VOX'], ['RIT/ΔTX', 'RIT/dTX'],
      ['XFC', 'XFC'], ['MPAD', 'MPAD']];
    var kr = $('keys');
    if (kr) KEYS.forEach(function (k) {
      var b = document.createElement('button');
      b.className = 'key'; b.textContent = k[0];
      b.onclick = function () { key(k[1]); };
      kr.appendChild(b);
    });

    // The band row: the band the radio is on, lit; a tap sends "band NAME"
    // (the console's band command: where that band was left; the radio
    // refuses it while transmitting).
    var br = $('bands');
    if (br) BANDS.forEach(function (bd) {
      var e = document.createElement('button');
      e.className = 'band'; e.dataset.band = bd.name; e.textContent = bd.name;
      e.onclick = function () { var c = bandCommand(bd.name); if (c && type) type(c); };
      br.appendChild(e);
    });

    drawScope();
  }

  if (document.readyState === 'loading')
    document.addEventListener('DOMContentLoaded', wire);
  else wire();

})(typeof self !== 'undefined' ? self : this);
