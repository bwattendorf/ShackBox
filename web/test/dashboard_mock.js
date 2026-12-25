// A tiny mock of the radio's Wi-Fi web console (firmware/src/wifi/web.c),
// enough to drive web/dashboard.js in a Node test: POST /login, the /stream
// event source (hello, led, and the console's output), POST /type (runs a
// console command, here only "smeter"), POST /ui (a dial or a key). It is a
// stand-in, not the firmware; it mirrors the endpoints and the exact text
// of the "smeter" line so the page's parser can be checked. MIT licence.
'use strict';
const http = require('http');
const fs = require('fs');
const path = require('path');

function startMock() {
  const state = {
    hz: 14074000, mode: 1, band: 3, preamp: 1,
    field: 0x079, db: -12, passband: 2400, ourFpga: false,
    leds: { rx: true, tx: false, charge: false, stereo: false },
    lastKey: null, dials: { MAIN: 0, MULTI: 0, PBT: 0, AF: 0 }
  };
  const STEP = 10;                 // Hz a MAIN step, for the mock only
  const streams = new Set();

  function smeterLine() {
    const f = (state.field & 0xfff).toString(16).padStart(3, '0');
    const fpga = state.ourFpga ? "Open705's" : "stock's";
    return 'field ' + f + ', S ' + state.s() + ', ' + state.db + ' dB over S9; ' +
      'band ' + state.band + ', preamp ' + state.preamp + ', ' + state.hz + ' Hz; ' +
      'mode ' + state.mode + ', passband ' + state.passband + ' Hz, ' + fpga + ' FPGA';
  }
  state.s = function () { return this.db >= 0 ? 9 : Math.max(0, 9 + Math.round(this.db / 6)); };

  // web.c escapes '%' and control bytes as %XX on the stream.
  function esc(s) {
    let o = '';
    for (const ch of s) {
      const c = ch.charCodeAt(0);
      if (c === 37 || c < 32 || c === 127)
        o += '%' + c.toString(16).toUpperCase().padStart(2, '0');
      else o += ch;
    }
    return o;
  }
  function pushConsole(text) {
    for (const res of streams) res.write('data: ' + esc(text) + '\n\n');
  }
  function pushLed() {
    const l = state.leds;
    const d = (l.rx ? 1 : 0) + ' ' + (l.tx ? 1 : 0) + ' ' + (l.charge ? 1 : 0) + ' ' + (l.stereo ? 1 : 0);
    for (const res of streams) res.write('event: led\ndata: ' + d + '\n\n');
  }
  function setTx(on) { state.leds.tx = !!on; pushLed(); }

  function runType(line) {
    line = line.trim();
    if (line === 'smeter') pushConsole(smeterLine());
    // "band NAME" (the firmware's app/band_cmd.c): a band's default here
    // (the radio goes where the band was left); refused while transmitting
    const b = /^band (\S+)$/.exec(line);
    if (b) {
      const DEF = { '160M': 1840000, '80M': 3700000, '40M': 7100000, '30M': 10120000, '20M': 14200000,
        '17M': 18130000, '15M': 21250000, '12M': 24950000, '10M': 28500000, '6M': 50100000,
        '2M': 145000000, '70CM': 433000000, 'BC': 88100000, 'AIR': 118100000, 'GENE': 9500000 };
      const hz = DEF[b[1].toUpperCase()];
      if (state.leds.tx) pushConsole('refused: transmitting (nothing retuned)');
      else if (!hz) pushConsole('not a band');
      else { state.hz = hz; pushConsole('ok'); }
    }
    // other commands are ignored by the mock
  }
  function runUi(line) {
    const p = line.trim().split(/\s+/);
    if (p[0] === 'dial' && p.length === 3) {
      const name = p[1], n = parseInt(p[2], 10);
      if (!Number.isFinite(n)) return;
      if (name in state.dials) state.dials[name] += n;
      if (name === 'MAIN') { state.hz += n * STEP; if (state.hz < 0) state.hz = 0; }
    } else if (p[0] === 'key' && p.length === 2) {
      state.lastKey = p[1];
    }
  }

  function readBody(req, cb) {
    let b = '';
    req.on('data', (d) => { b += d; });
    req.on('end', () => cb(b));
  }

  const server = http.createServer((req, res) => {
    const u = new URL(req.url, 'http://x');
    const p = u.pathname;

    if (req.method === 'POST' && p === '/login') {
      return readBody(req, () => {
        res.writeHead(200, { 'Set-Cookie': 'sbx=1; Path=/; HttpOnly', 'Content-Type': 'text/plain' });
        res.end('ok');
      });
    }
    if (req.method === 'GET' && p === '/stream') {
      res.writeHead(200, { 'Content-Type': 'text/event-stream', 'Cache-Control': 'no-store', Connection: 'keep-alive' });
      res.write('retry: 2000\nevent: hello\ndata: 0 12345\n\n');
      streams.add(res);
      pushLed();
      req.on('close', () => streams.delete(res));
      return;
    }
    if (req.method === 'POST' && p === '/type') {
      return readBody(req, (b) => {
        for (const line of b.split('\n')) if (line) runType(line);
        res.writeHead(204); res.end();
      });
    }
    if (req.method === 'POST' && p === '/ui') {
      return readBody(req, (b) => {
        for (const line of b.split('\n')) if (line) runUi(line);
        res.writeHead(204); res.end();
      });
    }
    if (req.method === 'GET' && (p === '/dashboard.html' || p === '/' || p === '/dashboard.js')) {
      const file = p === '/dashboard.js' ? 'dashboard.js' : 'dashboard.html';
      const body = fs.readFileSync(path.join(__dirname, '..', file));
      res.writeHead(200, { 'Content-Type': file.endsWith('.js') ? 'application/javascript' : 'text/html' });
      return res.end(body);
    }
    res.writeHead(404); res.end('not found');
  });

  return new Promise((resolve) => {
    server.listen(0, '127.0.0.1', () => {
      const port = server.address().port;
      resolve({ server, port, state, setTx, pushConsole, smeterLine });
    });
  });
}

module.exports = { startMock };
