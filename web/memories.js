// The memory editor (web/memories.html): the radio's 100 memory channels
// over its USB cable (Web Serial: Chrome or Edge on a computer), or from
// the card's files. The text rules are the radio's own (firmware/src/app/
// memory.c); the transfer is the console's get and put (remote/transfer.c),
// as firmware/tools/ic705_update.py speaks them. Nothing is sent anywhere
// but to the radio picked.
(function (root) {
  'use strict';
  var N = 100, NAME = 16, EXT_COLS = 10, DV_COLS = 13;
  var MODES = ['LSB', 'USB', 'CW', 'CW-R', 'RTTY', 'AM', 'FM', 'WFM', 'DV', 'DMR', 'YSF', 'P25', 'M17', 'NXDN-N', 'NXDN',
    'RTTY-R', 'FreeDV'];
  // drivers/tone_sql.c tone_ctcss_dhz and tone_dcs_codes (web/test/memories.test.js compares them)
  var CTCSS = [670, 693, 719, 744, 770, 797, 825, 854, 885, 915, 948, 974, 1000, 1035, 1072, 1109, 1148, 1188, 1230, 1273,
    1318, 1365, 1413, 1462, 1514, 1567, 1598, 1622, 1655, 1679, 1713, 1738, 1773, 1799, 1835, 1862, 1899, 1928, 1966, 1995,
    2035, 2065, 2107, 2181, 2257, 2291, 2336, 2418, 2503, 2541];
  var DCS = '023 025 026 031 032 036 043 047 051 053 054 065 071 072 073 074 114 115 116 122 125 131 132 134 143 145 152 155 156 162 165 172 174 205 212 223 225 226 243 244 245 246 251 252 255 261 263 265 266 271 274 306 311 315 325 331 332 343 346 351 356 364 365 371 411 412 413 423 431 432 445 446 452 454 455 462 464 465 466 503 506 516 523 526 532 546 565 606 612 624 627 631 632 654 662 664 703 712 723 731 732 734 743 754'.split(' ');
  var MEM = 'CONFIG\\MEMORY.CSV', EXT = 'CONFIG\\MEMEXT.CSV', EXT_MAX = 14151;
  var MEM_HEAD = '# Open705 memory channels: CH,FREQUENCY (MHz),MODE,NAME\r\n' +
    '# CH 1..100; MODE as the radio shows it; NAME up to 16 characters,\r\n' +
    '# no commas. The radio rewrites this file when they are changed on it.\r\nCH,FREQUENCY,MODE,NAME\r\n';
  var EXT_HEAD = '# ShackBox memory channel extras: a line counts only if CH and FREQUENCY match MEMORY.CSV\r\n' +
    'CH,FREQUENCY,DUPLEX,OFFSET,TXSQ,RXSQ,SKIP,NARROW,TX,COMMENT\r\n';

  // ---------------------------------------------------------------- the text

  /** "146.52" (MHz) or "146520000" (Hz, as the radio reads it) in Hz; null if it is not one. */
  function hz(s) {
    var m;
    s = String(s).trim();
    if (/^\d+$/.test(s)) { m = +s; return m > 0 && m <= 1e9 ? m : null; }
    m = /^(\d*)\.(\d{0,6})$/.exec(s);
    if (!m || !(m[1] + m[2]) || +m[1] > 1000) return null;
    return (+m[1] * 1000000 + +(m[2] + '000000').slice(0, 6)) || null;
  }
  function mhz(v) { return Math.floor(v / 1e6) + '.' + ('000000' + v % 1e6).slice(-6); }
  function mode(s) {
    for (var i = 0; i < MODES.length; i++) if (MODES[i].toUpperCase() === String(s).trim().toUpperCase()) return MODES[i];
    return null;
  }
  /** A tone as typed ("100", "88.5", "T88.5", "D023", "D023R") as the file has it; '' none, null not one. */
  function tone(s) {
    var m;
    s = String(s).trim().toUpperCase();
    if (!s) return '';
    if ((m = /^T?(\d{2,3})(?:\.(\d))?$/.exec(s))) return CTCSS.indexOf(m[1] * 10 + +(m[2] || 0)) < 0 ? null : 'T' + +m[1] + '.' + (m[2] || 0);
    if ((m = /^D([0-7]{3})([NR]?)$/.exec(s))) return DCS.indexOf(m[1]) < 0 ? null : 'D' + m[1] + (m[2] || 'N');
    return null;
  }
  /**
   * A D-STAR field ('ur', 'r1' or 'r2') as typed, as the file has it (the radio's own rules, firmware/src/app/dv_cs.c):
   * '' not set, null not one.
   */
  function call(k, s) {
    var m;
    s = String(s).toUpperCase().replace(/ +$/, '');
    if (s.length > 8 || /[^A-Z0-9 \/]/.test(s)) return null;
    if (k === 'ur') return s.trim().length !== 1 || s.length === 8 ? s : /^[EIU]$/.test(s.trim()) ? s.trim() : null;
    if (!s.trim() || s.trim() === 'DIRECT') return '';
    if (s.length < 8) {
      m = /^([^ ]*) ([^ ])$/.exec(s);
      if (!m) return null;
      s = (m[1] + '       ').slice(0, 7) + m[2];
    }
    m = /^([A-Z0-9]{3,7}) *([A-Z])$/.exec(s);
    if (!m || !/[A-Z]/.test(s.slice(0, 7)) || !/[0-9]/.test(s.slice(0, 7))) return null;
    return (s[7] === 'G') === (k === 'r2') ? s : null;
  }
  /** What is wrong with a channel's D-STAR route, or ''. */
  function route(c) {
    if (c.ur === null) return 'UR is not one (CQCQCQ, a call sign, or U, E or I)';
    if (c.r1 === null) return 'RPT1 is a repeater and its module (W1AW B)';
    if (c.r2 === null) return 'RPT2 is that repeater with G (W1AW G)';
    if (c.r2 && !c.r1) return 'RPT2 needs RPT1';
    if (c.r2 && c.r2.slice(0, 7) !== c.r1.slice(0, 7)) return "RPT2 is another station's than RPT1";
    return '';
  }
  function lines(text) { return text.split('\n').map(function (l) { return l.replace(/\r/g, '').trim(); }); }

  /** The two files as { rows, bad }: rows in channel order, bad the lines left out ("MEMORY.CSV line 7"). */
  function parse(memText, extText) {
    var at = {}, bad = [];
    lines(memText).forEach(function (l, i) {
      if (!l || l[0] === '#') return;
      var f = l.split(',').map(function (x) { return x.trim(); });
      if (f[0].toUpperCase() === 'CH') return;
      var h = f.length >= 3 && f.length <= 4 ? hz(f[1]) : null, m = h && mode(f[2]);
      if (!/^\d+$/.test(f[0]) || +f[0] < 1 || +f[0] > N || !h || !m) { bad.push('MEMORY.CSV line ' + (i + 1)); return; }
      at[+f[0]] = { ch: +f[0], hz: h, mode: m, name: (f[3] || '').replace(/[^ -~]/g, '').slice(0, NAME),
        dup: '', offset: '', tx: '', rx: '', narrow: false, skip: '', rxonly: '', comment: '', ur: '', r1: '', r2: '' };
    });
    lines(extText || '').forEach(function (l, i) {
      if (!l || l[0] === '#') return;
      var f = l.split(',').map(function (x) { return x.trim(); });
      if (f[0].toUpperCase() === 'CH') return;
      var h = hz(f[1] || ''), t = tone(f[4] || ''), r = tone(f[5] || ''), d = (f[2] || '').toLowerCase();
      var dv = { ur: call('ur', f[10] || ''), r1: call('r1', f[11] || ''), r2: call('r2', f[12] || '') };
      if ((f.length !== EXT_COLS && f.length !== DV_COLS) || !h || t === null || r === null || route(dv) ||
          ['', '-', '+', 'split', 'off'].indexOf(d) < 0) {
        bad.push('MEMEXT.CSV line ' + (i + 1));
        return;
      }
      var c = at[+f[0]];
      if (!c || c.hz !== h) return;             // another frequency: the radio leaves it out too
      c.dup = d; c.offset = f[3]; c.tx = t; c.rx = r; c.skip = f[6]; c.narrow = f[7] === 'N'; c.rxonly = f[8]; c.comment = f[9];
      c.ur = dv.ur; c.r1 = dv.r1; c.r2 = dv.r2;
    });
    return { rows: Object.keys(at).map(Number).sort(function (a, b) { return a - b; }).map(function (k) { return at[k]; }), bad: bad };
  }

  /** One line of a CSV file, quotes and doubled quotes read; @sep a comma, or a semicolon as Icom writes it in Europe. */
  function cells(l, sep) {
    var out = [], s = '', q = false;
    for (var i = 0; i < l.length; i++) {
      if (q) { if (l[i] !== '"') s += l[i]; else if (l[i + 1] === '"') { s += '"'; i++; } else q = false; }
      else if (l[i] === '"') q = true;
      else if (l[i] === sep) { out.push(s.trim()); s = ''; }
      else s += l[i];
    }
    return out.concat(s.trim());
  }
  var ICOM = { FREQUENCY: 'hz', MODE: 'mode', NAME: 'name', DUP: 'dup', DUPLEX: 'dup', OFFSET: 'offset', TONE: 'tone', 'REPEATER TONE': 'rt',
    'TSQL FREQUENCY': 'ts', 'DTCS CODE': 'code', 'DTCS POLARITY': 'pol', SPLIT: 'split', 'FREQUENCY(2)': 'hz2', SKIP: 'skip', DATA: 'data',
    'YOUR CALL SIGN': 'ur', 'RPT1 CALL SIGN': 'r1', 'RPT2 CALL SIGN': 'r2' };
  /** Is this an Icom memory channel file (the IC-705's own SD card export, or its programming software's)? */
  function icomSep(l) { return l.split(';').length > l.split(',').length ? ';' : ','; }
  function isIcom(s) {
    var l = (lines(s)[0] || '').replace(/^\u00EF\u00BB\u00BF/, '');
    var h = cells(l, icomSep(l)).map(function (x) { return x.toUpperCase(); });
    return h.indexOf('FREQUENCY') >= 0 && h.indexOf('REPEATER TONE') >= 0 && h.indexOf('CH') < 0 && h.indexOf('REPEATER CALL SIGN') < 0;
  }
  /** Why @s is no list of memory channels, a sentence, or '' (a card's file, an Icom memory file, or not known). */
  function notMemory(s) {
    if (isIcom(s)) return '';
    var ls = lines(s), l = (ls[0] || '').replace(/^\u00EF\u00BB\u00BF/, '');
    if (/^PK[\x03\x05]/.test(s)) return 'This is an Excel or ZIP file, not a list this page can read. Save or export the list as a CSV file and open that';
    if (/\0|^%PDF|^\u00FF\u00FE|^\u00FE\u00FF/.test(s)) return 'This is not a text file, so there is no list in it that this page can read. Pick the CSV file';
    if (/^\d{8}$/.test(l) && /^(#\w+=|[0-9A-F]{20,}$)/i.test(ls[1] || '')) {
      return 'This is an Icom settings file (.icf), which this page can not read yet. In Icom\'s CS-705 open it, choose Memory CH, export that list as a CSV file, and open the CSV here';
    }
    var h = cells(l, icomSep(l)).map(function (x) { return x.toUpperCase(); });
    if (h.indexOf('REPEATER CALL SIGN') >= 0) {
      return 'This is a list of repeaters, not of memory channels. In Icom\'s CS-705 choose Memory CH before you export; the code plug builder reads repeater lists';
    }
    if (h.indexOf('LATITUDE') >= 0 && h.indexOf('FREQUENCY') < 0) {
      return 'This is a list of positions (GPS memories), not of memory channels. In Icom\'s CS-705 choose Memory CH before you export';
    }
    if (h.indexOf('LOCATION') >= 0 && h.indexOf('RTONEFREQ') >= 0) {
      return 'This is a CHIRP file. This page can not read it; the radio can, at MEMORY > CHIRP, and so can the code plug builder';
    }
    if (h.indexOf('CALL SIGN') >= 0 && h.indexOf('FREQUENCY') < 0) {
      return 'This is a list of call signs, not of memory channels. In Icom\'s CS-705 choose Memory CH before you export';
    }
    return '';
  }
  /**
   * An Icom memory file as { rows, bad, notes }: channels numbered from 1 in the file's order, at most 100; bad the
   * lines left out; notes what the radio's 100 memories can not hold, a sentence each.
   */
  function icom(s, first) {
    var ls = lines(s), at = {}, rows = [], bad = [], ch = first || 1, full = 0, data = 0;
    var sep = icomSep(ls[0]);
    cells(ls[0].replace(/^\u00EF\u00BB\u00BF/, ''), sep).forEach(function (x, i) {
      var k = ICOM[x.toUpperCase()];
      if (k && at[k] === undefined) at[k] = i;
    });
    ls.slice(1).forEach(function (l, i) {
      if (!l) return;
      var f = cells(l, sep), g = function (k) {
        var v = at[k] === undefined ? '' : f[at[k]] || '';
        return /^(hz|hz2|offset|rt|ts)$/.test(k) ? v.replace(',', '.') : v;        // 146,520000
      };
      if (!g('hz')) return;                     // an empty channel of the file
      var no = function () { bad.push('line ' + (i + 2)); };
      var m = g('mode').toUpperCase(), narrow = m === 'FM-N' || m === 'FMN', h = hz(g('hz')), md = mode(narrow ? 'FM' : m);
      if (!h || !md) { no(); return; }
      if (ch > N) { full++; return; }
      var c = { ch: ch, hz: h, mode: md, name: g('name').replace(/[^ -~]|,/g, ' ').trim().slice(0, NAME),
        dup: '', offset: '', tx: '', rx: '', narrow: narrow, skip: '', rxonly: '', comment: '', ur: '', r1: '', r2: '' };
      var d = g('dup').toUpperCase().replace('DUP', '');
      if (g('split').toUpperCase() === 'ON') {
        c.dup = 'split';
        c.offset = hz(g('hz2')) ? mhz(hz(g('hz2'))) : '';
        if (!c.offset) { no(); return; }        // never where to transmit by a guess
      } else if (d === '-' || d === '+') {
        c.dup = d;
        c.offset = hz(g('offset')) ? mhz(hz(g('offset'))) : '';
        if (!c.offset) { no(); return; }        // never a shift that is only guessed
      }
      if (md === 'FM') {
        var t = g('tone').toUpperCase(), num = function (k) { return g(k).toUpperCase().replace(/HZ$/, '').trim(); };
        if (t === 'TONE') c.tx = tone(num('rt'));
        else if (t === 'TSQL') c.tx = c.rx = tone(num('ts'));
        else if (t === 'DTCS') {
          var p = g('pol').toUpperCase(), code = 'D' + ('00' + g('code')).slice(-3), both = p === 'BOTH R';
          c.tx = tone(code + (both || /^TR/.test(p) ? 'R' : 'N'));
          c.rx = tone(code + (both || /RR$/.test(p) ? 'R' : 'N'));
        }
        if (c.tx === null || c.rx === null) { no(); return; }
      }
      if (/^(SKIP|PSKIP|S|P)$/i.test(g('skip'))) c.skip = /^P/i.test(g('skip')) ? 'P' : 'S';
      if (/^(ON|1)$/i.test(g('data'))) data++;
      if (md === 'DV') {
        ['ur', 'r1', 'r2'].forEach(function (k) { c[k] = call(k, g(k)); });
        if (route(c)) { no(); return; }
      }
      rows.push(c);
      ch++;
    });
    var many = function (n) { return n + (n === 1 ? ' channel' : ' channels'); };
    var notes = [];
    if (full) notes.push(many(full) + ' more than the 100 memories hold were left out');
    if (data) notes.push(many(data) + ' in data mode came in as plain ' + 'voice mode');
    return { rows: rows, bad: bad, notes: notes };
  }

  /** Why the picked files { mem, ext, icom } hold no list to open, a sentence, or '' (they do, or it is a card's file with nothing stored). */
  function noList(f) {
    if (f.icom) return icom(f.icom).rows.length ? '' : 'This is an Icom memory file, but it has no channel stored that this page can read';
    if (!f.mem.trim()) {
      return f.ext.trim() ? 'This is MEMEXT.CSV, which has only the shifts and tones. Pick MEMORY.CSV together with it' : 'This file is empty';
    }
    if (parse(f.mem, '').rows.length || /^CH,FREQUENCY,MODE/im.test(f.mem)) return '';
    return 'There are no memory channels in this file. This page opens the card\'s MEMORY.CSV, or the Memory CH list exported from Icom\'s CS-705 as a CSV file';
  }

  /** What is wrong with @rows, a sentence each with its channel; [] if the radio takes them. */
  function check(rows) {
    var out = [], seen = {};
    rows.forEach(function (c) {
      function no(why) { out.push({ ch: c.ch, why: why }); }
      if (!(c.ch >= 1 && c.ch <= N) || Math.floor(c.ch) !== c.ch) no('the channel is 1 to ' + N);
      else if (seen[c.ch]) no('this channel is there twice');
      seen[c.ch] = 1;
      if (!c.hz) no('the frequency is not one (146.520)');
      if (!mode(c.mode)) no('pick a mode');
      if (c.name.length > NAME || /[^ -~]|,/.test(c.name)) no('the name: up to ' + NAME + ' plain letters, no comma');
      if (c.tx === null || c.rx === null) no('a tone is not a standard one (100.0 or D023N)');
      if ((c.dup === '-' || c.dup === '+') && c.offset !== '' && hz(c.offset) === null) no('the shift is not a frequency in MHz (0.600)');
      if (c.dup === 'split' && !hz(c.offset)) no('split needs the frequency to transmit on, in MHz');
      if (c.mode === 'DV' && route(c)) no(route(c));
    });
    if (!rows.length) out.push({ ch: 0, why: 'there are no channels' });
    return out;
  }

  /** The two files' text from @rows (checked first). */
  function write(rows) {
    var mem = MEM_HEAD, ext = EXT_HEAD;
    rows.slice().sort(function (a, b) { return a.ch - b.ch; }).forEach(function (c) {
      mem += [c.ch, mhz(c.hz), c.mode, c.name].join(',') + '\r\n';
      var dv = c.mode === 'DV' && (c.ur || c.r1);
      if (c.dup || c.tx || c.rx || c.narrow || c.skip || c.rxonly || c.comment || dv) {
        ext += [c.ch, mhz(c.hz), c.dup, c.dup && c.offset !== '' ? (hz(c.offset) ? mhz(hz(c.offset)) : c.offset) : '',
          c.tx, c.rx, c.skip, c.narrow ? 'N' : '', c.rxonly, c.comment].concat(dv ? [c.ur || 'CQCQCQ', c.r1, c.r2] : []).join(',') + '\r\n';
      }
    });
    return { mem: mem, ext: ext };
  }

  // ---------------------------------------------------------------- the radio

  function crc32(b) {
    var c = 0xFFFFFFFF;
    for (var i = 0; i < b.length; i++) { c ^= b[i]; for (var k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320 ^ (c >>> 1) : c >>> 1; }
    return ('00000000' + ((c ^ 0xFFFFFFFF) >>> 0).toString(16)).slice(-8);
  }
  function bytes(s) { var b = new Uint8Array(s.length); for (var i = 0; i < s.length; i++) b[i] = s.charCodeAt(i) & 0xFF; return b; }
  function text(b) { var s = ''; for (var i = 0; i < b.length; i++) s += String.fromCharCode(b[i]); return s; }

  /**
   * The radio's console on @port: { write(bytes), read(ms) } where read gives
   * the next bytes, or null when none came in time. The answers are kept as
   * a string of bytes.
   */
  function Radio(port) { this.port = port; this.buf = ''; }
  Radio.PROMPT = 'ic705> ';
  Radio.prototype.until = async function (ends, ms) {
    var end = Date.now() + ms;
    for (;;) {
      var best = -1;
      for (var i = 0; i < ends.length; i++) {
        var p = this.buf.indexOf(ends[i]);
        if (p >= 0 && (best < 0 || p + ends[i].length < best)) best = p + ends[i].length;
      }
      if (best >= 0) { var out = this.buf.slice(0, best); this.buf = this.buf.slice(best); return out; }
      var left = end - Date.now(), got = left > 0 ? await this.port.read(left) : null;
      if (!got) throw new Error('no answer from the radio');
      this.buf += text(got);
    }
  };
  Radio.prototype.send = function (s) { return this.port.write(bytes(s)); };
  Radio.prototype.mark = async function (ms) {
    var m = 'SYNC' + ('0000000' + Math.floor(Math.random() * 0x100000000).toString(16).toUpperCase()).slice(-8);
    await this.send('echo ' + m + '\r');
    await this.until(['\n' + m + '\r\n'], ms);
    await this.until([Radio.PROMPT], ms);
  };
  /** To an empty prompt, past the log the radio prints as the port opens, and no more log lines. */
  Radio.prototype.sync = async function () {
    var end = Date.now() + 30000, got;
    while (Date.now() < end && (got = await this.port.read(500))) this.buf += text(got);
    await this.send('\x15');
    await this.mark(20000);
    await this.send('log off\r');
    await this.mark(5000);
  };
  function reason(s) {
    return s.replace(/\r/g, '').split(Radio.PROMPT).join('').split('\n').filter(Boolean).pop() || 'no reason given';
  }
  /** The file @name as text; '' if there is none and @orNone. */
  Radio.prototype.get = async function (name, orNone) {
    await this.send('get ' + name + '\r');
    await this.until(['\r\n'], 5000);
    var line = await this.until(['\r\n', Radio.PROMPT], 10000);
    var m = /^get (\S+) (\d+) (\d+) (\d+)\r\n$/.exec(line);
    if (!m) {
      if (line.slice(-Radio.PROMPT.length) !== Radio.PROMPT) await this.until([Radio.PROMPT], 5000);
      if (orNone && /no such file|not found|no file/i.test(line)) return '';
      throw new Error('the radio did not send ' + name + ': ' + reason(line));
    }
    var n = +m[4];
    while (this.buf.length < n) {
      var got = await this.port.read(10000);
      if (!got) throw new Error(name + ' stopped part way: try again');
      this.buf += text(got);
    }
    var data = this.buf.slice(0, n);
    this.buf = this.buf.slice(n);
    var tail = await this.until([Radio.PROMPT], 10000);
    if (+m[2] !== n || +m[3] !== 0 || tail.replace(/\r/g, '').indexOf('crc ' + crc32(bytes(data)) + '\n') < 0) {
      throw new Error(name + ' came damaged: try again (' + reason(tail) + ')');
    }
    return data;
  };
  /** @s to the radio as @name: the radio's own note ('' none). It checks every line, then writes. */
  Radio.prototype.put = async function (name, s) {
    var b = bytes(s), d = new Date();
    var date = (d.getFullYear() - 1980) << 9 | (d.getMonth() + 1) << 5 | d.getDate();
    var time = d.getHours() << 11 | d.getMinutes() << 5 | d.getSeconds() >> 1;
    await this.send('put ' + name + ' ' + b.length + ' ' + crc32(b) + ' ' + date.toString(16) + ' ' + time.toString(16) + '\r');
    var out = await this.until(['ready\r\n', Radio.PROMPT], 5000);
    if (!/ready\r\n$/.test(out)) {
      throw new Error(/usage/i.test(out) ? 'this ShackBox does not take this file over USB yet: update it to v1.0.0-rc.3 or later'
        : 'the radio said no: ' + reason(out));
    }
    await this.port.write(b);
    out = (await this.until([Radio.PROMPT], 30000 + b.length / 50)).replace(/\r/g, '');
    if (out.indexOf('ok ' + name + ' ' + b.length + ' bytes written') < 0) throw new Error('not written: ' + reason(out));
    var note = /note: (.*)/.exec(out);
    return note ? note[1] : '';
  };
  /** Both files as the radio has them now. */
  Radio.prototype.read = async function () { return { mem: await this.get(MEM, true), ext: await this.get(EXT, true) }; };
  /** @files to the radio, only if it still has @was (what the page read); read back after. The note. */
  Radio.prototype.store = async function (files, was) {
    if (files.mem.length > EXT_MAX || files.ext.length > EXT_MAX) throw new Error('too much text for the radio: shorten the comments');
    var now = await this.read();
    if (now.mem !== was.mem || now.ext !== was.ext) {
      throw new Error('the memories were changed on the radio since you read them. Nothing sent: save a copy here, then read again');
    }
    await this.put(EXT, files.ext);             // first: MEMORY.CSV puts both in use
    var note = await this.put(MEM, files.mem);
    if ((await this.get(MEM)) !== files.mem) throw new Error('the radio has something else than what was sent: read again');
    return note;
  };

  /** The radio the user picks, on its USB cable, for Radio (Chrome and Edge). */
  async function openPort() {
    var p = await navigator.serial.requestPort({ filters: [{ usbVendorId: 0x1209, usbProductId: 0x0001 }] });
    await p.open({ baudRate: 115200, bufferSize: 65536 });
    await p.setSignals({ dataTerminalReady: true });      // our firmware talks once DTR is high
    var rd = p.readable.getReader(), wr = p.writable.getWriter(), next = null;
    return {
      write: function (b) { return wr.write(b); },
      read: async function (ms) {
        next = next || rd.read();             // one read at a time; a slow one is kept for the next call
        var t, late = new Promise(function (done) { t = setTimeout(done, ms, null); });
        var r = await Promise.race([next, late]);
        clearTimeout(t);
        if (!r) return null;
        next = null;
        if (r.done) throw new Error('the cable was unplugged');
        return r.value;
      },
      close: async function () {
        await rd.cancel().catch(function () {});
        rd.releaseLock(); wr.releaseLock();
        await p.close().catch(function () {});
      }
    };
  }

  // ---------------------------------------------------------------- the page

  function page(doc) {
    var $ = function (id) { return doc.getElementById(id); };
    var rows = [], was = null, radio = null, serial = null, dirty = false;
    function say(s, bad) { $('mm-say').textContent = s; $('mm-say').className = bad ? 'bad' : ''; }
    function el(tag, cls) { var e = doc.createElement(tag); if (cls) e.className = cls; return e; }
    function show() {
      var body = $('mm-rows');
      body.textContent = '';
      rows.forEach(function (c) {
        var tr = el('tr');
        function cell(e, label) { var td = el('td'); e.setAttribute('aria-label', label); td.appendChild(e); tr.appendChild(td); return e; }
        function box(label, v, size, set) {
          var i = cell(el('input'), label);
          i.value = v; i.size = size;
          i.addEventListener('change', function () { set(i.value.trim(), i); changed(); });
          return i;
        }
        function pick(label, list, v, set) {
          var s = cell(el('select'), label);
          list.forEach(function (o) { var x = el('option'); x.value = o[0]; x.textContent = o[1]; s.appendChild(x); });
          s.value = v;
          s.addEventListener('change', function () { set(s.value); changed(); });
        }
        box('Channel', c.ch, 3, function (v) { c.ch = /^\d+$/.test(v) ? +v : 0; });
        box('Frequency, MHz', c.hz ? mhz(c.hz) : '', 11, function (v, i) {
          c.hz = hz(v);
          if (c.hz) i.value = mhz(c.hz);
        });
        pick('Mode', MODES.map(function (m) { return [m, m]; }), c.mode, function (v) { c.mode = v; show(); });
        box('Name', c.name, 16, function (v) { c.name = v; });
        var dups = [['', 'none'], ['-', '−'], ['+', '+'], ['split', 'split']];
        if (c.dup === 'off') dups.push(['off', 'off']);
        pick('Repeater shift', dups, c.dup, function (v) { c.dup = v; });
        box('Shift, or with split the transmit frequency, MHz', c.offset, 9, function (v) { c.offset = v; });
        ['tx', 'rx'].forEach(function (k) {
          box(k === 'tx' ? 'Tone sent' : 'Tone wanted', c[k], 6, function (v, i) {
            c[k] = tone(v);
            if (c[k] !== null) i.value = c[k];
          });
        });
        var nar = cell(el('input'), 'Narrow FM');
        nar.type = 'checkbox'; nar.checked = c.narrow;
        nar.addEventListener('change', function () { c.narrow = nar.checked; changed(); });
        [['ur', 'D-STAR UR'], ['r1', 'D-STAR RPT1'], ['r2', 'D-STAR RPT2']].forEach(function (k) {
          box(k[1], c[k[0]] || '', 8, function (v, i) {
            c[k[0]] = call(k[0], v);
            if (c[k[0]] !== null) i.value = c[k[0]];
          }).disabled = c.mode !== 'DV';
        });
        var del = cell(el('button', 'ghost small'), 'Remove channel ' + c.ch);
        del.type = 'button'; del.textContent = 'remove';
        del.addEventListener('click', function () { rows.splice(rows.indexOf(c), 1); changed(); show(); });
        body.appendChild(tr);
      });
      $('mm-edit').classList.remove('hide');
      verdict();
    }
    function changed() { dirty = true; verdict(); }
    function verdict() {
      var bad = check(rows), ul = $('mm-bad');
      ul.textContent = '';
      bad.slice(0, 12).forEach(function (b) { var li = el('li'); li.textContent = (b.ch ? 'Channel ' + b.ch + ': ' : '') + b.why; ul.appendChild(li); });
      $('mm-count').textContent = rows.length + ' of ' + N + ' channels' + (bad.length ? '. Put these right first:' : '');
      $('mm-send').disabled = !radio || !was || bad.length > 0;
      $('mm-save').disabled = bad.length > 0;
      $('mm-add').disabled = rows.length >= N;
    }
    function take(files) {
      var p = files.icom ? icom(files.icom) : parse(files.mem, files.ext);
      rows = p.rows; dirty = false;
      show();
      return (p.notes || []).map(function (n) { return ' ' + n + '.'; }).join('') + (p.bad.length ? ' Not understood and left out: ' + p.bad.slice(0, 6).join(', ') + (p.bad.length > 6 ? '...' : '') + '.' : '');
    }
    function save(name, s) {
      var a = el('a'), u = URL.createObjectURL(new Blob([bytes(s)], { type: 'text/csv' }));
      a.href = u; a.download = name;
      doc.body.appendChild(a); a.click(); a.remove();
      setTimeout(function () { URL.revokeObjectURL(u); }, 60000);
    }
    /** What the radio had, as last read or sent, to this computer's downloads, named by date and time. */
    function keepOld() {
      var d = new Date(), two = function (n) { return ('0' + n).slice(-2); };
      var at = d.getFullYear() + two(d.getMonth() + 1) + two(d.getDate()) + '-' + two(d.getHours()) + two(d.getMinutes()) + two(d.getSeconds());
      save('MEMORY-old-' + at + '.CSV', was.mem);
      if (was.ext) save('MEMEXT-old-' + at + '.CSV', was.ext);
    }
    async function drop() {
      if (serial) await serial.close().catch(function () {});
      serial = radio = null;
    }
    function working(on) { ['mm-read', 'mm-send', 'mm-open', 'mm-save'].forEach(function (id) { $(id).disabled = on; }); if (!on) verdict(); }
    async function job(fn) {
      working(true);
      try { await fn(); } catch (e) {
        if (e.name === 'NotFoundError') say('No radio picked.');
        else { await drop(); say(e.message + '.', true); }
      } finally { working(false); }
    }
    $('mm-read').addEventListener('click', function () {
      if (dirty && !$('mm-lose').checked) { $('mm-lose-row').classList.remove('hide'); say('You have changes that are not sent. Tick the box to drop them.', true); return; }
      job(async function () {
        if (!radio) {
          serial = await openPort();
          var r = new Radio(serial);
          say('Talking to the radio...');
          await r.sync();
          radio = r;
        }
        was = await radio.read();
        $('mm-old').classList.remove('hide');
        $('mm-lose').checked = false; $('mm-lose-row').classList.add('hide');
        var left = take(was);
        say('Read ' + rows.length + ' channels from the radio.' + left);
      });
    });
    $('mm-send').addEventListener('click', function () {
      job(async function () {
        keepOld();                      // always, before anything is written
        say('Sending...');
        var files = write(rows), note = await radio.store(files, was);
        was = files; dirty = false;
        say('The radio has the ' + rows.length + ' channels' + (note ? ' (' + note + ').' : ' and uses them now.') +
          ' Its old list went to your downloads first.');
      });
    });
    $('mm-old').addEventListener('click', keepOld);
    $('mm-save').addEventListener('click', function () { var f = write(rows); save('MEMORY.CSV', f.mem); save('MEMEXT.CSV', f.ext); });
    $('mm-open').addEventListener('change', async function (e) {
      var f = { mem: '', ext: '' }, list = Array.prototype.slice.call(e.target.files), wrong = '';
      for (var i = 0; i < list.length; i++) {
        var s = text(new Uint8Array(await list[i].arrayBuffer()));
        wrong = wrong || notMemory(s);
        if (isIcom(s)) f.icom = s; else if (/DUPLEX/i.test(s)) f.ext = s; else f.mem = s;
      }
      e.target.value = '';
      if (list.length) wrong = wrong || noList(f);
      if (wrong) { say(wrong + '. Nothing here was changed.', true); return; }
      var left = take(f);
      dirty = true;
      say('Opened ' + rows.length + ' channels from your files.' + left);
    });
    $('mm-add').addEventListener('click', function () {
      var used = rows.map(function (c) { return c.ch; }), ch = 1;
      while (used.indexOf(ch) >= 0) ch++;
      rows.push({ ch: ch, hz: null, mode: 'FM', name: '', dup: '', offset: '', tx: '', rx: '', narrow: false, skip: '', rxonly: '', comment: '', ur: '', r1: '', r2: '' });
      changed(); show();
    });
    window.addEventListener('beforeunload', function (e) { if (dirty) e.preventDefault(); });
    if (!('serial' in navigator)) { $('mm-usb').classList.add('hide'); $('mm-no-usb').classList.remove('hide'); }
  }
  if (typeof document !== 'undefined' && document.getElementById && document.getElementById('mm-rows')) page(document);

  var api = { hz: hz, mhz: mhz, mode: mode, tone: tone, call: call, parse: parse, isIcom: isIcom, notMemory: notMemory, noList: noList, icom: icom, check: check, write: write, crc32: crc32, bytes: bytes,
    text: text, Radio: Radio, openPort: openPort, MODES: MODES, CTCSS: CTCSS, DCS: DCS };
  if (typeof module !== 'undefined' && module.exports) module.exports = api; else root.memories = api;
})(typeof self !== 'undefined' ? self : this);
