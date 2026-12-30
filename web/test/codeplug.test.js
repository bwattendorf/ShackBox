// node web/test/codeplug.test.js
// The browser builder (web/codeplug.js) against crates/codeplug: the same
// fixtures (crates/codeplug/tests/data) must give the same problems, the
// same CSV and the same CODEPLUG.BIN, byte for byte, as the Rust goldens
// in crates/codeplug/tests/golden (written by `UPDATE_GOLDEN=1 cargo test
// -p codeplug`). Also: the card file's CRC and header, and the page's
// script rules (no inline script, nothing fetched).
'use strict';
const assert = require('assert');
const fs = require('fs');
const path = require('path');
const cp = require('../codeplug.js');

const ROOT = path.join(__dirname, '..', '..');
const DATA = path.join(ROOT, 'crates', 'codeplug', 'tests', 'data');
const GOLDEN = path.join(ROOT, 'crates', 'codeplug', 'tests', 'golden');

let passed = 0;
function t(name, fn) {
  fn();
  passed++;
  console.log('ok ' + name);
}
const data = (p) => cp.fromBytes(fs.readFileSync(path.join(DATA, p)));
const golden = (p) => fs.readFileSync(path.join(GOLDEN, p));
const opts = cp.options('us');

function dump(book) {
  return '==> CHANNELS.CSV\r\n' + cp.writeChannels(book) +
    '==> DESTINATIONS.CSV\r\n' + cp.writeDests(book) +
    '==> RXGROUPS.CSV\r\n' + cp.writeRxgroups(book) +
    '==> ZONES.CSV\r\n' + cp.writeZones(book) +
    '==> PEOPLE.CSV\r\n' + cp.writePeople(book);
}
function shared(book) {
  let s = '';
  cp.sharedIds(book, (l) => { s += 'people:' + l + ': 45 ID on two callsigns\n'; });
  return s;
}
function sameBytes(name, got, want) {
  if (Buffer.compare(Buffer.from(got), want) !== 0) {
    let i = 0;
    while (i < got.length && i < want.length && got[i] === want[i]) i++;
    assert.fail(name + ': differs from the Rust golden at byte ' + i + ' (' + got.length + ' vs ' + want.length + ' bytes)');
  }
}
function sameText(name, got, want) {
  const w = want.toString('latin1');
  if (got !== w) {
    const g = got.split('\n'), x = w.split('\n');
    let i = 0;
    while (i < g.length && g[i] === x[i]) i++;
    assert.fail(name + ': line ' + (i + 1) + ' differs:\n  js:   ' + JSON.stringify(g[i]) + '\n  rust: ' + JSON.stringify(x[i]));
  }
}

function ownFiles() {
  return {
    channels: data('own/CHANNELS.CSV'), dests: data('own/DESTINATIONS.CSV'), rxgroups: data('own/RXGROUPS.CSV'),
    zones: data('own/ZONES.CSV'), people: data('own/PEOPLE.CSV')
  };
}

t('own files: problems, CSV and card file as Rust', () => {
  const book = new cp.Book();
  let probs = '';
  const sum = cp.load(ownFiles(), book, opts, (p) => { probs += cp.problemText(p) + '\n'; });
  probs += shared(book) + cp.summaryText(sum) + '\n';
  sameText('own.problems', probs, golden('own.problems'));
  const text = dump(book);
  sameText('own.csv', text, golden('own.csv'));
  const bin = cp.compile(book);
  sameBytes('own.bin', bin, golden('own.bin'));

  // round trip: what we write loads again to the same files
  const again = {
    channels: cp.writeChannels(book), dests: cp.writeDests(book), rxgroups: cp.writeRxgroups(book),
    zones: cp.writeZones(book), people: cp.writePeople(book)
  };
  const b2 = new cp.Book();
  const p2 = [];
  cp.load(again, b2, opts, (p) => p2.push(p));
  assert.ok(p2.every((p) => p.why >= 50), 'round trip refused rows: ' + p2.map(cp.problemText).join('; '));
  assert.strictEqual(dump(b2), text);
  sameBytes('own.bin again', cp.compile(b2), golden('own.bin'));
});

function importText(fn) {
  const book = new cp.Book();
  let probs = '';
  const sink = new cp.Sink((p) => { probs += cp.problemText(p) + '\n'; });
  fn(book, sink);
  book.finish(sink);
  probs += shared(book) + cp.summaryText(sink.sum) + '\n';
  return { text: probs + dump(book), bin: cp.compile(book) };
}

t('AnyTone import as Rust', () => {
  const r = importText((b, s) => cp.anytone({
    channel: data('anytone/Channel.CSV'), talkgroups: data('anytone/TalkGroups.CSV'), zone: data('anytone/Zone.CSV'),
    digital_contacts: data('anytone/DigitalContactList.CSV')
  }, b, opts, s));
  sameText('anytone.txt', r.text, golden('anytone.txt'));
  sameBytes('anytone.bin', r.bin, golden('anytone.bin'));
});

t('DM-32UV import as Rust', () => {
  const files = {
    channels: data('dm32/Channels.csv'), talkgroups: data('dm32/Talkgroups.csv'), contacts: data('dm32/Contacts.csv'),
    rx_groups: data('dm32/RXGroupLists.csv'), zones: data('dm32/Zones.csv')
  };
  const r = importText((b, s) => cp.dm32(files, b, opts, s));
  sameText('dm32.txt', r.text, golden('dm32.txt'));
  sameBytes('dm32.bin', r.bin, golden('dm32.bin'));
  // dropped in, under the CPS's names and under Codeplugger's: the same code plug
  for (const n of [['Channels', 'Talkgroups', 'RXGroupLists', 'Zones', 'DMR-ID', 'Contacts'],
    ['channels', 'talk_groups', 'rx_group_lists', 'zones', 'dmr_id', 'digital_contacts']]) {
    const text = [files.channels, files.talkgroups, files.rx_groups, files.zones, data('dm32/DMR-ID.csv'), files.contacts];
    assert.deepStrictEqual(n.map((x, i) => cp.classify(x + '.csv', text[i])),
      ['dm_channels', 'contacts', 'dm_rxgroups', 'dm_zones', 'dm_ids', 'contacts']);
    const built = cp.build(n.map((x, i) => ({ name: x + '.csv', text: text[i] })), 'us', () => {});
    assert.strictEqual(built.unknown.length, 0);
    sameBytes('dm32.bin dropped', cp.compile(built.book), golden('dm32.bin'));
  }
});

t('OpenGD77 import as Rust', () => {
  const r = importText((b, s) => cp.gd77({
    channels: data('gd77/Channels.csv'), contacts: data('gd77/Contacts.csv'), tg_lists: data('gd77/TG_Lists.csv'),
    zones: data('gd77/Zones.csv')
  }, b, opts, s));
  sameText('gd77.txt', r.text, golden('gd77.txt'));
});

t('Icom repeater list import as Rust', () => {
  const r = importText((b, s) => cp.icom(data('icom/RPT.csv'), b, opts, s));
  sameText('icom.txt', r.text, golden('icom.txt'));
});

t('CHIRP import as Rust', () => {
  const r = importText((b, s) => cp.chirp(data('chirp/chirp.csv'), b, opts, s));
  sameText('chirp.txt', r.text, golden('chirp.txt'));
  sameBytes('chirp.bin', r.bin, golden('chirp.bin'));
});

t('Icom memory CSV import as Rust', () => {
  const r = importText((b, s) => cp.icomMem(data('icommem/MEM.csv'), b, opts, s));
  sameText('icommem.txt', r.text, golden('icommem.txt'));
});

t('CHIRP export as Rust', () => {
  const book = new cp.Book();
  cp.load(ownFiles(), book, opts, () => {});
  const csv = cp.writeChirp(book);
  sameText('own.chirp.csv', csv, golden('own.chirp.csv'));
  // round trip: re-import refuses nothing (only notes >= 40)
  const b2 = new cp.Book();
  const whys = [];
  const sink = new cp.Sink((p) => whys.push(p.why));
  cp.chirp(csv, b2, opts, sink);
  b2.finish(sink);
  assert.ok(whys.every((w) => w >= 40), 'CHIRP round trip refused a row: ' + whys.join(','));
});

t('AnyTone export as Rust', () => {
  const book = new cp.Book();
  cp.load(ownFiles(), book, opts, () => {});
  const chan = cp.anytoneChannels(book), tg = cp.anytoneTalkgroups(book), zone = cp.anytoneZones(book);
  const out = '==> Channel.CSV\r\n' + chan + '==> TalkGroups.CSV\r\n' + tg + '==> Zone.CSV\r\n' + zone;
  sameText('own.anytone.txt', out, golden('own.anytone.txt'));
  // round trip: re-import refuses nothing (notes >= 40 ok)
  const b2 = new cp.Book();
  const whys = [];
  const sink = new cp.Sink((p) => whys.push(p.why));
  cp.anytone({ channel: chan, talkgroups: tg, zone: zone, digital_contacts: '' }, b2, opts, sink);
  b2.finish(sink);
  assert.ok(whys.every((w) => w >= 40), 'AnyTone round trip refused a row: ' + whys.join(','));
});

t('OpenGD77 export as Rust', () => {
  const book = new cp.Book();
  cp.load(ownFiles(), book, opts, () => {});
  const chan = cp.gd77Channels(book), ct = cp.gd77Contacts(book), tgl = cp.gd77TgLists(book), zn = cp.gd77Zones(book);
  const out = '==> Channels.csv\r\n' + chan + '==> Contacts.csv\r\n' + ct + '==> TG_Lists.csv\r\n' + tgl +
    '==> Zones.csv\r\n' + zn;
  sameText('own.gd77.txt', out, golden('own.gd77.txt'));
  // round trip: re-import refuses nothing (notes >= 40 ok)
  const b2 = new cp.Book();
  const whys = [];
  const sink = new cp.Sink((p) => whys.push(p.why));
  cp.gd77({ channels: chan, contacts: ct, tg_lists: tgl, zones: zn }, b2, opts, sink);
  b2.finish(sink);
  assert.ok(whys.every((w) => w >= 40), 'OpenGD77 round trip refused a row: ' + whys.join(','));
});

t('Icom repeater list export as Rust', () => {
  const book = new cp.Book();
  cp.load(ownFiles(), book, opts, () => {});
  const csv = cp.icomWrite(book);
  sameText('own.icom.csv', csv, golden('own.icom.csv'));
  // round trip: re-import refuses nothing (notes >= 40 ok)
  const b2 = new cp.Book();
  const whys = [];
  const sink = new cp.Sink((p) => whys.push(p.why));
  cp.icom(csv, b2, opts, sink);
  b2.finish(sink);
  assert.ok(whys.every((w) => w >= 40), 'Icom round trip refused a row: ' + whys.join(','));
});

t('Icom memory CSV export as Rust', () => {
  const book = new cp.Book();
  cp.load(ownFiles(), book, opts, () => {});
  const csv = cp.icomMemWrite(book);
  sameText('own.icommem.csv', csv, golden('own.icommem.csv'));
  // round trip: re-import through our own importer refuses nothing
  const b2 = new cp.Book();
  const whys = [];
  const sink = new cp.Sink((p) => whys.push(p.why));
  cp.icomMem(csv, b2, opts, sink);
  b2.finish(sink);
  assert.ok(whys.every((w) => w >= 40), 'Icom memory round trip refused a row: ' + whys.join(','));
});

t('Yaesu FTM-6000 ADMS export as Rust', () => {
  const book = new cp.Book();
  cp.load(ownFiles(), book, opts, () => {});
  const csv = cp.admsWrite(book);
  sameText('own.adms.csv', csv, golden('own.adms.csv'));
  // no Yaesu importer: check the documented shape (19 fields a line, last 0)
  const lines = csv.split('\r\n').filter((l) => l.length);
  assert.ok(lines.length > 0, 'ADMS export has lines');
  lines.forEach((l, i) => {
    const fields = l.split(',');
    assert.strictEqual(fields.length, 19, 'line ' + i + ' has 19 fields: ' + l);
    assert.strictEqual(fields[0], String(i + 1), 'channel numbered from 1');
    assert.strictEqual(fields[18], '0', 'line ' + i + ' ends in zero');
  });
});

t('export report as Rust', () => {
  const book = new cp.Book();
  cp.load(ownFiles(), book, opts, () => {});
  sameText('own.export_report.txt', cp.exportReport(book), golden('own.export_report.txt'));
});

t('DVRef reflector lists into DESTINATIONS as Rust', () => {
  const r = importText((b, s) => {
    cp.dvref(data('dvref/YSFHosts.txt'), 'ysf', b, s);
    cp.dvref(data('dvref/P25Hosts.txt'), 'p25', b, s);
    cp.dvref(data('dvref/NXDNHosts.txt'), 'nxdn', b, s);
  });
  sameText('dvref.txt', r.text, golden('dvref.txt'));
});

t('every source merged into one book as Rust', () => {
  const r = importText((b, s) => {
    cp.anytone({
      channel: data('anytone/Channel.CSV'), talkgroups: data('anytone/TalkGroups.CSV'), zone: '',
      digital_contacts: data('anytone/DigitalContactList.CSV')
    }, b, opts, s);
    cp.icom(data('icom/RPT.csv'), b, opts, s);
    cp.chirp(data('chirp/chirp.csv'), b, opts, s);
    cp.importPeople(data('own/PEOPLE.CSV'), 'dmr', b, s);
  });
  sameText('merged.txt', r.text, golden('merged.txt'));
});

t('card file header and CRC', () => {
  const bin = golden('own.bin');
  assert.strictEqual(bin.slice(0, 4).toString('latin1'), 'SBCP');
  const crc = bin.readUInt32LE(12);
  const z = Buffer.from(bin);
  z.writeUInt32LE(0, 12);
  assert.strictEqual(cp.crc32(0, z), crc);
  assert.strictEqual(bin.length % 512, 0);
  assert.strictEqual(bin.readUInt32LE(8) * 512, bin.length);
});

t('delimiter sniffing and bad files', () => {
  assert.strictEqual(cp.sniffDelim('a;b;c\n1,5;2;3'), ';');
  assert.strictEqual(cp.sniffDelim('a\tb\tc'), '\t');
  assert.strictEqual(cp.sniffDelim('\xEF\xBB\xBFa,b'), ',');
  const book = new cp.Book();
  const got = [];
  cp.load({ channels: 'NAME,RX\r\nx,146.52\r\n', dests: 'NAME,MODE\r\n"open,DMR\r\n' }, book, opts, (p) => got.push([p.file, p.line, p.why]));
  assert.deepStrictEqual(got, [[1, 2, 2], [0, 1, 1]]);
});

t('dropped files are recognised and built into one book', () => {
  const L = ['anytone/Channel.CSV', 'anytone/TalkGroups.CSV', 'anytone/Zone.CSV', 'anytone/DigitalContactList.CSV',
    'gd77/Channels.csv', 'gd77/Contacts.csv', 'gd77/TG_Lists.csv', 'gd77/Zones.csv', 'icom/RPT.csv', 'chirp/chirp.csv',
    'own/CHANNELS.CSV', 'own/DESTINATIONS.CSV', 'own/RXGROUPS.CSV', 'own/ZONES.CSV', 'own/PEOPLE.CSV'];
  const want = ['at_channel', 'at_talkgroups', 'at_zone', 'at_contacts', 'gd_channels', 'contacts', 'gd_tglists', 'gd_zones',
    'icom', 'chirp', 'channels', 'dests', 'rxgroups', 'zones', 'people'];
  const files = L.map((p) => ({ name: p.split('/')[1], text: data(p) }));
  assert.deepStrictEqual(files.map((f) => cp.classify(f.name, f.text)), want);
  assert.strictEqual(cp.classify('nxdn.csv', 'RADIO_ID,CALLSIGN,FIRST_NAME\n1,Q1AAA,A\n'), 'people_nxdn');
  assert.strictEqual(cp.classify('x.csv', 'hello,world\n'), null);
  const probs = [];
  const r = cp.build(files.concat([{ name: 'junk.csv', text: 'a,b\n' }]), 'us', (p) => probs.push(p));
  assert.strictEqual(r.unknown.length, 1);
  assert.ok(r.book.chans.length > 20 && r.sum.merged > 0);
  assert.ok(probs.every((p) => typeof p.source === 'string' && p.source.length));
  assert.ok(probs.some((p) => p.why === 45), 'a shared ID is reported');
});

t('page: no inline script, no remote script, nothing fetched', () => {
  const html = fs.readFileSync(path.join(ROOT, 'web', 'codeplug.html'), 'utf8');
  const scripts = html.match(/<script\b[^>]*>/g) || [];
  assert.ok(scripts.length >= 1);
  scripts.forEach((s) => assert.match(s, /src="[a-z0-9_.-]+\.js"/, 'script must be a local file: ' + s));
  assert.ok(!/<script\b[^>]*>[^<\s]/.test(html), 'inline script');
  assert.ok(!/\son[a-z]+=/.test(html), 'inline event handler');
  const js = fs.readFileSync(path.join(ROOT, 'web', 'codeplug.js'), 'utf8');
  assert.ok(!/fetch\(|XMLHttpRequest|sendBeacon|WebSocket|eval\(|new Function/.test(js), 'the builder must not fetch or eval');
});

(async () => {
  // sent by the cable (memories.js's Radio against the stand-in console)
  const fake = require('./fake_radio.js'), mm = require('../memories.js');
  const P = 'CONFIG\\CODEPLUG.BIN', bin = cp.compile(cp.build([{ name: 'CHANNELS.CSV', text: data('own/CHANNELS.CSV') }], 'us', () => {}).book);
  const go = async (files, o) => {
    const f = fake(files, Object.assign({ cut: 512 }, o)), r = new mm.Radio(f), kept = [];
    await r.sync();
    const note = await cp.sendPlug(r, bin, (b) => kept.push(cp.fromBytes(b)), () => {});
    return { f, kept, note };
  };
  let r = await go({ [P]: 'the old one' });
  assert.deepStrictEqual([r.kept, r.f.puts, r.note], [['the old one'], [P], '']);
  assert.strictEqual(r.f.files[P], cp.fromBytes(bin));
  r = await go({});
  assert.deepStrictEqual([r.kept, r.f.puts], [[], [P]]);
  await assert.rejects(go({}, { old: true }), /rc\.3/);
  await assert.rejects(go({}, { refuse: 'writing: card full' }), /card full/);
  await assert.rejects(go({ [P]: 'x' }, { bad: true }), /damaged/);        // the old one could not be kept: nothing sent
  passed++; console.log('ok sent to the radio by the cable');
  console.log(passed + ' passed');
})().catch((e) => { console.error(e); process.exit(1); });
