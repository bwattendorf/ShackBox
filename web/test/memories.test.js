// node web/test/memories.test.js
// The memory editor (web/memories.js): the files' text by the radio's own
// rules, and the cable's get and put against a stand-in for the console.
'use strict';
const assert = require('assert');
const fs = require('fs');
const path = require('path');
const mm = require('../memories.js');
const ROOT = path.join(__dirname, '..', '..');
let passed = 0;
async function t(name, fn) { await fn(); passed++; console.log('ok ' + name); }

const MEM = 'CH,FREQUENCY,MODE,NAME\r\n12,7.074000,USB,FT8 40m\r\n1,146.520000,FM,Calling\r\n';
const EXT = 'CH,FREQUENCY,DUPLEX,OFFSET,TXSQ,RXSQ,SKIP,NARROW,TX,COMMENT\r\n1,146.520000,-,0.600000,T100.0,,S,N,,note\r\n12,7.100000,+,,,,,,,\r\n';

// The console: echo, prompt, the two files; pieces of @cut bytes; @old: before rc.3.
function fake(files, o = {}) {
  let out = [], line = '', want = null, got = [], log = o.log || '';
  const say = (s) => { for (let i = 0; i < s.length; i += o.cut || 7) out.push(mm.bytes(s.slice(i, i + (o.cut || 7)))); };
  if (log) say(log);
  function run(l) {
    const a = l.replace(/\x15/g, '').split(' ');
    say(a.join(' ') + '\r\n');
    if (a[0] === 'echo') say(a[1] + '\r\n');
    else if (a[0] === 'get') {
      const d = files[a[1]];
      if (d === undefined) say('error: ' + a[1] + ': file not found\r\n');
      else say(`get ${a[1]} ${d.length} 0 ${d.length}\r\n${d}crc ${o.bad ? '00000000' : mm.crc32(mm.bytes(d))}\r\n`);
    } else if (a[0] === 'put') {
      if (o.old) say('usage: put NAME SIZE CRC [DATE TIME]\r\n');
      else { want = { name: a[1], n: +a[2], crc: a[3] }; got = []; say('ready\r\n'); return; }
    }
    say('ic705> ');
  }
  return {
    files, puts: [],
    async write(b) {
      for (const c of b) {
        if (want) {
          got.push(c);
          if (got.length === want.n) {
            const w = want; want = null;
            assert.strictEqual(mm.crc32(Uint8Array.from(got)), w.crc);
            if (o.refuse) say(`error: ${w.name}: ${o.refuse}; not written\r\nic705> `);
            else {
              files[w.name] = mm.text(Uint8Array.from(got)); this.puts.push(w.name);
              say(`ok ${w.name} ${w.n} bytes written\r\n${o.note ? 'note: ' + o.note + '\r\n' : ''}ic705> `);
            }
          }
        } else if (c === 13) { const l = line; line = ''; run(l); } else line += String.fromCharCode(c);
      }
    },
    async read() { return out.length ? out.shift() : null; },
  };
}
const M = 'CONFIG\\MEMORY.CSV', X = 'CONFIG\\MEMEXT.CSV';

(async () => {
  await t('the radio\'s tones and modes', () => {
    const c = fs.readFileSync(path.join(ROOT, 'firmware/src/drivers/tone_sql.c'), 'utf8');
    const list = (name) => new RegExp(name + '\\[\\w+\\] = \\{([^}]*)\\}').exec(c)[1].replace(/\/\*.*?\*\//gs, '').split(',').map((x) => x.trim()).filter(Boolean);
    assert.deepStrictEqual(list('tone_ctcss_dhz').map(Number), mm.CTCSS);
    assert.deepStrictEqual(list('tone_dcs_codes').map((x) => x.slice(1)), mm.DCS);
    const m = /names\[RADIO_MODES\] = \{([^}]*)\}/.exec(fs.readFileSync(path.join(ROOT, 'firmware/src/app/memory.c'), 'utf8'))[1];
    assert.deepStrictEqual(m.match(/"[^"]+"/g).map((x) => x.slice(1, -1)), mm.MODES);
  });
  await t('frequencies and tones as typed', () => {
    assert.strictEqual(mm.hz('146.52'), 146520000);
    assert.strictEqual(mm.hz('.5'), 500000);
    assert.strictEqual(mm.hz('7074000'), 7074000);
    for (const s of ['', '.', '0', '1.2345678', '1,5', '-1', '1001.0', 'abc']) assert.strictEqual(mm.hz(s), null, s);
    assert.strictEqual(mm.tone('100'), 'T100.0');
    assert.strictEqual(mm.tone('t88.5'), 'T88.5');
    assert.strictEqual(mm.tone('d023'), 'D023N');
    assert.strictEqual(mm.tone('D754R'), 'D754R');
    assert.strictEqual(mm.tone(''), '');
    for (const s of ['101', 'D024N', 'D999N', '88.55', 'x']) assert.strictEqual(mm.tone(s), null, s);
  });
  await t('the two files read, and written back the same', () => {
    const p = mm.parse(MEM, EXT);
    assert.deepStrictEqual(p.bad, []);
    assert.deepStrictEqual(p.rows.map((c) => c.ch), [1, 12]);
    assert.deepStrictEqual([p.rows[0].dup, p.rows[0].tx, p.rows[0].narrow, p.rows[0].skip, p.rows[0].comment], ['-', 'T100.0', true, 'S', 'note']);
    assert.strictEqual(p.rows[1].dup, '', 'extras for another frequency left out');
    const w = mm.write(p.rows);
    assert.ok(w.mem.endsWith('\r\n1,146.520000,FM,Calling\r\n12,7.074000,USB,FT8 40m\r\n'));
    assert.ok(w.ext.endsWith('\r\n1,146.520000,-,0.600000,T100.0,,S,N,,note\r\n'));
    assert.deepStrictEqual(mm.parse(w.mem, w.ext).rows, p.rows);
    assert.deepStrictEqual(mm.parse('x,1.0,FM,\n101,1.0,FM,\n5,1.0,XX,\n6,1.0,FM,a,b\n', '5,1.0,?,,,,,,,\n').bad.length, 5);
  });
  await t('what the radio would refuse is said first', () => {
    const ok = mm.parse(MEM, EXT).rows;
    assert.deepStrictEqual(mm.check(ok), []);
    const why = (o) => mm.check([Object.assign({}, ok[0], o)]).length;
    for (const o of [{ ch: 0 }, { ch: 101 }, { hz: null }, { mode: 'XX' }, { name: 'a,b' }, { name: '12345678901234567' }, { name: 'é' },
      { tx: null }, { offset: 'abc' }]) assert.strictEqual(why(o), 1, JSON.stringify(o));
    assert.strictEqual(mm.check([ok[0], ok[0]]).length, 1);
    assert.strictEqual(mm.check([]).length, 1);
  });
  await t('read from the radio, whatever the pieces and the log before', async () => {
    for (const cut of [1, 3, 64, 5000]) {
      const r = new mm.Radio(fake({ [M]: MEM, [X]: EXT }, { cut, log: 'ShackBox\r\n[mem] 2 channels\r\nic705> ' }));
      await r.sync();
      assert.deepStrictEqual(await r.read(), { mem: MEM, ext: EXT });
    }
    const r = new mm.Radio(fake({ [M]: MEM }));
    await r.sync();
    assert.deepStrictEqual(await r.read(), { mem: MEM, ext: '' });
  });
  await t('sent back: the extras first, then read back', async () => {
    const f = fake({ [M]: MEM, [X]: EXT }), r = new mm.Radio(f);
    await r.sync();
    const was = await r.read(), rows = mm.parse(was.mem, was.ext).rows;
    rows[0].name = 'Home';
    const w = mm.write(rows);
    assert.strictEqual(await r.store(w, was), '');
    assert.deepStrictEqual(f.puts, [X, M]);
    assert.strictEqual(f.files[M], w.mem);
    assert.strictEqual(f.files[X], w.ext);
    await assert.rejects(r.store(w, was), /changed on the radio/);
    assert.strictEqual(f.puts.length, 2);
  });
  await t('nothing is called sent that was not', async () => {
    const go = async (o) => {
      const f = fake({ [M]: MEM, [X]: EXT }, o), r = new mm.Radio(f);
      await r.sync();
      return r.store(mm.write(mm.parse(MEM, EXT).rows), { mem: MEM, ext: EXT });
    };
    await assert.rejects(go({ old: true }), /rc\.3/);
    await assert.rejects(go({ refuse: '1 lines are not right' }), /1 lines are not right/);
    await assert.rejects(go({ bad: true }), /damaged/);
    assert.match(await go({ note: 'in use from the radio\'s next start' }), /next start/);
    await assert.rejects(new mm.Radio({ async write() {}, async read() { return null; } }).sync(), /no answer/);
  });
  await t('the page: no inline script, nothing fetched, every id there', () => {
    const h = fs.readFileSync(path.join(ROOT, 'web/memories.html'), 'utf8');
    const j = fs.readFileSync(path.join(ROOT, 'web/memories.js'), 'utf8');
    assert.deepStrictEqual(h.match(/<script[^>]*>/g), ['<script src="memories.js">']);
    assert.ok(/connect-src 'none'/.test(h) && !/innerHTML|fetch\(|XMLHttp|WebSocket/.test(j));
    for (const m of j.matchAll(/\$\('([\w-]+)'\)/g)) assert.ok(h.includes(`id="${m[1]}"`), m[1]);
  });
  console.log(`memories: ${passed} passed`);
})().catch((e) => { console.error(e); process.exit(1); });
