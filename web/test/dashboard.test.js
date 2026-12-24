// node web/test/dashboard.test.js
// Checks web/dashboard.js: the pure parsing/formatting (against the exact
// text of the "smeter" line and "led" event the firmware emits), and the
// whole client protocol against a mock radio (web/test/dashboard_mock.js):
// login, open the event stream, run "smeter", read the reply off the
// stream and parse it, turn the MAIN dial and see the frequency move, press
// a key, and see the TX LED's state.
'use strict';
const assert = require('assert');
const d = require('../dashboard.js');
const { startMock } = require('./dashboard_mock.js');

let fails = 0;
function ok(cond, what) { if (!cond) { console.log('FAIL ' + what); fails++; } }
function eq(a, b, what) { if (a !== b) { console.log('FAIL ' + what + ': ' + a + ' != ' + b); fails++; } }

// ---- pure functions ------------------------------------------------
(function pure() {
  const line = "field 079, S 5, -12 dB over S9; band 3, preamp 1, 14074000 Hz; " +
    "mode 1, passband 2400 Hz, stock's FPGA";
  const v = d.parseSmeter(line);
  ok(v && !v.noMeter, 'smeter parses');
  eq(v.field, 0x79, 'field');
  eq(v.s, 5, 's');
  eq(v.db, -12, 'db');
  eq(v.band, 3, 'band');
  eq(v.preamp, 1, 'preamp');
  eq(v.hz, 14074000, 'hz');
  eq(v.mode, 1, 'mode');
  eq(v.passband, 2400, 'passband');
  eq(v.ourFpga, false, 'stock fpga');

  const v2 = d.parseSmeter("field fff, S 9, 40 dB over S9; band 13, preamp 0, 145500000 Hz; " +
    "mode 6, passband 15000 Hz, Open705's FPGA");
  eq(v2.field, 0xfff, 'field fff');
  eq(v2.db, 40, 'db +40');
  eq(v2.hz, 145500000, 'hz 2m');
  eq(v2.ourFpga, true, 'our fpga');

  // the latest line wins when several are in the text
  const multi = d.parseSmeter(line + '\n' +
    "field 100, S 6, -6 dB over S9; band 5, preamp 0, 7100000 Hz; mode 0, passband 2700 Hz, stock's FPGA");
  eq(multi.hz, 7100000, 'latest line wins');

  ok(d.parseSmeter('no S-meter (receiver not up)').noMeter, 'no-meter');
  ok(d.parseSmeter('nothing here') === null, 'no match -> null');

  eq(d.modeName(0), 'LSB', 'mode LSB');
  eq(d.modeName(6), 'FM', 'mode FM');
  eq(d.modeName(15), 'FreeDV', 'mode FreeDV');
  eq(d.modeName(99), 'mode 99', 'mode unknown');

  eq(d.bandName(14074000), '20M', 'band 20M');
  eq(d.bandName(7100000), '40M', 'band 40M');
  eq(d.bandName(145500000), '2M', 'band 2M');
  eq(d.bandName(433000000), '70CM', 'band 70CM');
  eq(d.bandName(9500000), 'GEN', 'band general');
  // the band buttons' console command (the firmware's "band", app/band_cmd.h)
  eq(d.bandCommand('20M'), 'band 20M', 'band command 20M');
  eq(d.bandCommand('70CM'), 'band 70CM', 'band command 70CM');
  eq(d.bandCommand('GENE'), 'band GENE', 'band command GENE');
  eq(d.bandCommand('20M; tx on'), null, 'band command: only a band name');
  eq(d.bandCommand(''), null, 'band command: empty');

  eq(d.fmtHz(14074000), '14.074.000', 'fmt 20m');
  eq(d.fmtHz(7100000), '7.100.000', 'fmt 40m');
  eq(d.fmtHz(145500000), '145.500.000', 'fmt 2m');
  eq(d.fmtHz(500), '0.000.500', 'fmt sub-kHz');

  eq(d.parseLed('1 0 0 1').tx, false, 'led tx off');
  eq(d.parseLed('1 0 0 1').stereo, true, 'led stereo on');
  eq(d.parseLed('0 1 1 0').tx, true, 'led tx on');
  eq(d.parseLed('0 1 1 0').charge, true, 'led charge on');
  ok(d.parseLed('1 0 0') === null, 'led short -> null');
  ok(d.parseLed('1 0 0 2') === null, 'led non-binary -> null');

  eq(d.unescapeConsole('a%25b%0A'), 'a%b\n', 'unescape');

  eq(d.smeterFrac(d.DB_MIN), 0, 'frac min');
  eq(d.smeterFrac(d.DB_MAX), 1, 'frac max');
  ok(d.smeterFrac(-100) === 0 && d.smeterFrac(200) === 1, 'frac clamps');
  ok(Math.abs(d.smeterFrac(0) - (-d.DB_MIN) / (d.DB_MAX - d.DB_MIN)) < 1e-9, 'frac S9');

  eq(d.sLabel(0), 'S9+0', 's9');
  eq(d.sLabel(20), 'S9+20', 's9+20');
  eq(d.sLabel(-54), 'S0', 's0');
  eq(d.sLabel(-12), 'S7', 's7');

  const sc = new d.Scope(4);
  sc.push(1); sc.push(2); sc.push(3); sc.push(4); sc.push(5);   // wrap
  assert.deepStrictEqual(sc.series(), [2, 3, 4, 5], 'scope ring wraps');
  const sc2 = new d.Scope(4);
  sc2.push(1); sc2.push(null); sc2.push(3);
  assert.deepStrictEqual(sc2.series(), [1, null, 3, null], 'scope partial + nulls');
})();

// ---- protocol against the mock radio -------------------------------
async function protocol() {
  const mock = await startMock();
  const base = 'http://127.0.0.1:' + mock.port;
  let cookie = '';
  const events = [];
  let sid = -1, tok = 0;

  // login
  const lr = await fetch(base + '/login', { method: 'POST', body: 'secret' });
  eq(lr.status, 200, 'login 200');
  cookie = (lr.headers.get('set-cookie') || '').split(';')[0];

  // open the stream and collect events. A single-consumer queue: wait()
  // takes the next event matching a predicate, from the backlog or the
  // future, so there is no race between the pump and the waits.
  const sr = await fetch(base + '/stream', { headers: { Cookie: cookie } });
  const q = [];
  let pending = null;
  function tryResolve() {
    if (!pending) return;
    for (let i = 0; i < q.length; i++)
      if (pending.pred(q[i])) {
        const e = q[i]; q.splice(i, 1);
        const p = pending; pending = null; p.resolve(e); return;
      }
  }
  function onEvent(e) { events.push(e); q.push(e); tryResolve(); }
  function wait(pred) { return new Promise((resolve) => { pending = { pred, resolve }; tryResolve(); }); }

  const reader = sr.body.getReader();
  const dec = new TextDecoder();
  let sbuf = '';
  (async function pump() {
    for (;;) {
      let r;
      try { r = await reader.read(); } catch (e) { return; }
      if (r.done) return;
      sbuf += dec.decode(r.value, { stream: true });
      let i;
      while ((i = sbuf.indexOf('\n\n')) >= 0) {
        const raw = sbuf.slice(0, i); sbuf = sbuf.slice(i + 2);
        let ev = 'message', data = [];
        for (const l of raw.split('\n')) {
          if (l.startsWith('event:')) ev = l.slice(6).trim();
          else if (l.startsWith('data:')) data.push(l.slice(5).replace(/^ /, ''));
        }
        if (data.length) onEvent({ ev, data: data.join('\n') });
      }
    }
  })();

  const hello = await wait((e) => e.ev === 'hello');
  const hp = hello.data.trim().split(/\s+/);
  sid = parseInt(hp[0], 10); tok = parseInt(hp[1], 10) >>> 0;
  eq(sid, 0, 'hello sid'); eq(tok, 12345, 'hello token');
  const qs = 's=' + sid + '&t=' + tok;

  // the first led event (receiver up, not transmitting)
  const led0 = await wait((e) => e.ev === 'led');
  const l0 = d.parseLed(led0.data);
  eq(l0.rx, true, 'rx up'); eq(l0.tx, false, 'tx state off');

  // run "smeter", read the reply off the stream, parse it
  await fetch(base + '/type?' + qs, { method: 'POST', body: 'smeter', headers: { Cookie: cookie } });
  const sm = await wait((e) => e.ev === 'message' && /field/.test(e.data));
  const v = d.parseSmeter(d.unescapeConsole(sm.data));
  eq(v.hz, 14074000, 'read freq'); eq(v.mode, 1, 'read mode USB'); eq(v.db, -12, 'read db');
  eq(d.bandName(v.hz), '20M', 'read band 20M');

  // turn the MAIN dial up and see the frequency move (mock: 10 Hz a step)
  await fetch(base + '/ui?' + qs, { method: 'POST', body: 'dial MAIN 100', headers: { Cookie: cookie } });
  await fetch(base + '/type?' + qs, { method: 'POST', body: 'smeter', headers: { Cookie: cookie } });
  const sm2 = await wait((e) => e.ev === 'message' && /14075000 Hz/.test(e.data));
  eq(d.parseSmeter(d.unescapeConsole(sm2.data)).hz, 14075000, 'MAIN +100 -> +1000 Hz');

  // a key press reaches the radio
  await fetch(base + '/ui?' + qs, { method: 'POST', body: 'key MENU', headers: { Cookie: cookie } });
  await new Promise((r) => setTimeout(r, 30));
  eq(mock.state.lastKey, 'MENU', 'key MENU pressed');

  // a band button: "band 40M" tunes where that band was left (mock: its default)
  await fetch(base + '/type?' + qs, { method: 'POST', body: d.bandCommand('40M'), headers: { Cookie: cookie } });
  await wait((e) => e.ev === 'message' && /^ok/.test(d.unescapeConsole(e.data)));
  await fetch(base + '/type?' + qs, { method: 'POST', body: 'smeter', headers: { Cookie: cookie } });
  const sm3 = await wait((e) => e.ev === 'message' && /7100000 Hz/.test(e.data));
  eq(d.bandName(d.parseSmeter(d.unescapeConsole(sm3.data)).hz), '40M', 'band button 40M tunes 40M');

  // the TX LED's state follows the radio (state only; no TX controls here)
  mock.setTx(true);
  const ledTx = await wait((e) => e.ev === 'led' && d.parseLed(e.data).tx === true);
  ok(d.parseLed(ledTx.data).tx, 'tx state goes on');

  // while transmitting a band button is refused: nothing retuned
  await fetch(base + '/type?' + qs, { method: 'POST', body: d.bandCommand('2M'), headers: { Cookie: cookie } });
  await wait((e) => e.ev === 'message' && /refused: transmitting/.test(d.unescapeConsole(e.data)));
  eq(mock.state.hz, 7100000, 'band refused while transmitting: frequency kept');

  reader.cancel().catch(() => {});
  mock.server.close();
}

const guard = setTimeout(() => { console.log('ERROR: timed out'); process.exit(1); }, 15000);
guard.unref();

protocol().then(() => {
  clearTimeout(guard);
  if (fails) { console.log(fails + ' FAILED'); process.exit(1); }
  console.log('PASS dashboard.js: parsing, formatting and the mock-radio protocol');
  process.exit(0);
}).catch((e) => { console.log('ERROR', e); process.exit(1); });
