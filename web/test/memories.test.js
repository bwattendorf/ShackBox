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

const fake = require('./fake_radio.js');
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
  await t('split and the D-STAR route', () => {
    const m = 'CH,FREQUENCY,MODE,NAME\r\n1,14.195000,USB,DX\r\n2,145.670000,DV,Hill\r\n3,145.600000,DV,\r\n';
    const x = '1,14.195000,split,14.205000,,,,,,\r\n2,145.670000,-,0.600000,,,,,,,CQCQCQ,Q1ABC  B,Q1ABC  G\r\n3,145.600000,,,,,,,,,U,,\r\n';
    const p = mm.parse(m, x), w = mm.write(p.rows);
    assert.deepStrictEqual(p.bad, []);
    assert.ok(w.ext.endsWith(x), w.ext);        // the radio's own way to write them (test_memory.c)
    assert.deepStrictEqual(mm.check(p.rows), []);
    const why = (i, o) => mm.check([Object.assign({}, p.rows[i], o)]).length;
    for (const o of [{ offset: '' }, { offset: 'abc' }]) assert.strictEqual(why(0, o), 1);
    for (const o of [{ ur: null }, { r1: null }, { r1: '' }, { r2: 'Q2XYZ  G' }]) assert.strictEqual(why(1, o), 1);
    assert.strictEqual(mm.write([Object.assign({}, p.rows[1], { mode: 'FM' })]).ext.split('\r\n')[2].split(',').length, 10);
    assert.strictEqual(mm.parse(m, x.replace('Q1ABC  G', 'Q2XYZ  G')).bad.length, 1);
    for (const [k, s, v] of [['ur', 'cqcqcq', 'CQCQCQ'], ['ur', 'u', 'U'], ['ur', '       E', '       E'], ['ur', 'x', null], ['ur', 'A#', null],
      ['r1', 'w1aw c', 'W1AW   C'], ['r1', 'Q1ABCDEB', 'Q1ABCDEB'], ['r1', 'DIRECT', ''], ['r1', 'W1AW', null], ['r1', 'W1AW G', null],
      ['r1', 'ABCD B', null], ['r2', 'W1AW G', 'W1AW   G'], ['r2', 'W1AW B', null], ['r2', '123456789', null]]) {
      assert.strictEqual(mm.call(k, s), v, k + ' ' + s);
    }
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
  await t("Icom's memory file", () => {
    const head = 'Group No,Group Name,CH No,Name,SEL,Frequency,Dup,Offset,TS,Mode,DATA,Filter,SKIP,TONE,Repeater Tone,' +
      'TSQL Frequency,DTCS Code,DTCS Polarity,DV SQL,DV CSQL Code,Your Call Sign,RPT1 Call Sign,RPT2 Call Sign,Split,Frequency(2)';
    const file = [head,
      '0,Home,0,"Hill, top",OFF,146.940000,DUP-,0.600000,5kHz,FM,OFF,1,OFF,TONE,100.0Hz,88.5Hz,023,BOTH N,OFF,0,,,,OFF',
      '0,Home,1,Seventy,OFF,442.100000,DUP+,5.000000,5kHz,FM-N,OFF,1,SKIP,TSQL,88.5Hz,131.8Hz,023,BOTH N,OFF,0,,,,OFF',
      '0,Home,2,Codes,OFF,145.500000,OFF,0.000000,5kHz,FM,OFF,1,PSKIP,DTCS,88.5Hz,88.5Hz,023,TN-RR,OFF,0,,,,OFF',
      '1,DV,0,Star,OFF,145.670000,DUP-,0.600000,5kHz,DV,OFF,1,OFF,OFF,88.5Hz,88.5Hz,023,BOTH N,OFF,0,CQCQCQ,W1AAA  B,W1AAA  G,OFF',
      '1,DV,1,Pair,OFF,14.074000,OFF,0.000000,1kHz,USB,ON,1,OFF,OFF,88.5Hz,88.5Hz,023,BOTH N,OFF,0,,,,ON,14.090000',
      '1,DV,3,No TX,OFF,14.074000,OFF,0.000000,1kHz,USB,OFF,1,OFF,OFF,88.5Hz,88.5Hz,023,BOTH N,OFF,0,,,,ON,',
      '1,DV,2,Broken,OFF,146.000000,OFF,0.000000,5kHz,FM,OFF,1,OFF,TONE,99.9Hz,88.5Hz,023,BOTH N,OFF,0,,,,OFF', ''].join('\r\n');
    assert.ok(mm.isIcom(file) && !mm.isIcom(MEM) && !mm.isIcom(EXT));
    const p = mm.icom(file), r = p.rows;
    assert.deepStrictEqual(r.map((c) => [c.ch, mm.mhz(c.hz), c.mode, c.name, c.dup, c.offset, c.tx, c.rx, c.narrow, c.skip]), [
      [1, '146.940000', 'FM', 'Hill  top', '-', '0.600000', 'T100.0', '', false, ''],
      [2, '442.100000', 'FM', 'Seventy', '+', '5.000000', 'T131.8', 'T131.8', true, 'S'],
      [3, '145.500000', 'FM', 'Codes', '', '', 'D023N', 'D023R', false, 'P'],
      [4, '145.670000', 'DV', 'Star', '-', '0.600000', '', '', false, ''],
      [5, '14.074000', 'USB', 'Pair', 'split', '14.090000', '', '', false, '']]);
    assert.deepStrictEqual([r[3].ur, r[3].r1, r[3].r2], ['CQCQCQ', 'W1AAA  B', 'W1AAA  G']);
    assert.deepStrictEqual(p.bad, ['line 7', 'line 8']);     // split with nowhere to transmit; no such tone
    assert.strictEqual(p.notes.length, 1);      // data mode: said, not hidden
    assert.deepStrictEqual(mm.check(r), []);
    const w = mm.write(r), back = mm.parse(w.mem, w.ext);       // and the radio's own rules take it
    assert.deepStrictEqual(back.bad, []);
    assert.deepStrictEqual(back.rows, r);
    const many = [head].concat(Array(103).fill('0,,0,x,OFF,146.520000,OFF,0,5kHz,FM,OFF,1,OFF,OFF')).join('\n');
    assert.strictEqual(mm.icom(many).rows.length, 100);
    assert.match(mm.icom(many).notes[0], /^3 channels more/);
    const own = fs.readFileSync(path.join(ROOT, 'crates/codeplug/tests/data/icommem/MEM.csv'), 'latin1');
    const eu = mm.icom(own);                    // semicolons, 146,520000
    assert.ok(mm.isIcom(own));
    assert.deepStrictEqual(eu.rows.slice(0, 3).map((c) => [mm.mhz(c.hz), c.name, c.dup, c.offset, c.tx, c.rx]), [
      ['146.520000', 'Simplex', '', '', '', ''], ['145.330000', 'Rpt Tone', '-', '0.600000', 'T100.0', ''],
      ['147.000000', 'Rpt TSQL', '+', '0.600000', 'T123.0', 'T123.0']]);
    assert.deepStrictEqual(mm.check(eu.rows), []);
    console.log('   our sample file:', eu.rows.length, 'channels; left out:', eu.bad.join(', ') || 'none', '|', eu.notes.join(' | '));
  });
  await t('another file of Icom\'s is named, not read as an empty list', () => {
    const calls = 'No,Name,Call Sign\r\n01,,Q0ABC  B\r\n02,,Q0ABC  G\r\n';      // as CS-705 exports its call sign list
    assert.strictEqual(mm.parse(calls, '').rows.length, 0);
    assert.match(mm.notMemory(calls), /list of call signs.*Memory CH/);
    assert.match(mm.notMemory(calls.replace(/,/g, ';')), /list of call signs/);
    assert.match(mm.notMemory('40750001\r\n#Comment=\r\n#MapRev=6\r\n0000000020' + '00'.repeat(32) + '\r\n'), /\.icf.*Memory CH/);
    // an .icf of another version: no #MapRev line, or none of the remarks
    assert.match(mm.notMemory('40750001\r\n#Comment=Home\r\n'), /\.icf/);
    assert.match(mm.notMemory('40750001\r\n0000000020' + '00'.repeat(32) + '\r\n'), /\.icf/);
    // a repeater list has frequencies and tones too: it is no memory list
    const rpt = fs.readFileSync(path.join(ROOT, 'crates/codeplug/tests/data/icom/RPT.csv'), 'latin1');
    assert.ok(!mm.isIcom(rpt));
    assert.match(mm.notMemory(rpt), /list of repeaters.*Memory CH/);
    assert.match(mm.notMemory('Group No,Group Name,Name,Latitude,Longitude\r\n'), /list of positions.*Memory CH/);
    const chirp = fs.readFileSync(path.join(ROOT, 'crates/codeplug/tests/data/chirp/chirp.csv'), 'latin1');
    assert.match(mm.notMemory(chirp), /CHIRP.*MEMORY > CHIRP/);
    assert.match(mm.notMemory('PK\x03\x04\x14\0\0'), /Excel or ZIP.*CSV/);
    assert.match(mm.notMemory('%PDF-1.7\n'), /not a text file/);
    assert.match(mm.notMemory('\xFF\xFEG\0r\0'), /not a text file/);
    for (const s of [MEM, EXT, '', 'Group No,Group Name,CH No,Name,Frequency,Repeater Tone,Your Call Sign\r\n']) assert.strictEqual(mm.notMemory(s), '');
  });
  await t('files with no channel in them say so, and the open list stays', () => {
    assert.strictEqual(mm.noList({ mem: MEM, ext: EXT }), '');
    assert.strictEqual(mm.noList({ mem: MEM, ext: '' }), '');
    const empty = MEM.split('\n').filter((l) => /^(#|CH)/.test(l)).join('\n');
    assert.ok(empty);
    assert.strictEqual(mm.noList({ mem: empty, ext: '' }), '');          // the radio's own, with nothing stored
    assert.match(mm.noList({ mem: '', ext: EXT }), /MEMEXT\.CSV.*MEMORY\.CSV/);
    assert.match(mm.noList({ mem: '', ext: '' }), /empty/);
    assert.match(mm.noList({ mem: 'Dear diary\nnothing today\n', ext: '' }), /no memory channels/);
    assert.match(mm.noList({ mem: '', ext: '', icom: 'Group No,CH No,Name,Frequency,Repeater Tone\r\n0,0,,,\r\n' }), /no channel stored/);
    const js = fs.readFileSync(path.join(ROOT, 'web/memories.js'), 'utf8');
    const open = js.slice(js.indexOf("$('mm-open').addEventListener"), js.indexOf("$('mm-add').addEventListener"));
    assert.ok(open.indexOf('noList(f)') > 0 && open.indexOf('noList(f)') < open.indexOf('take(f)'));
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
