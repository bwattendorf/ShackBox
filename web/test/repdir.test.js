// node web/test/repdir.test.js : repeater directory files (web/repdir.js),
// with lists, KML, ZIP and PDF files made up here. No real directory is in
// this repository. web/test/repdir_browser.js does it on the page, with a
// PDF the browser prints.
'use strict';
const assert = require('assert'), zlib = require('zlib');
const rd = require('../repdir.js'), cp = require('../codeplug.js');
let n = 0;
const T = [];
const t = (name, fn) => T.push([name, fn]);
const one = (l, swap) => { const r = rd.entry(l, swap); return r.rep ? [r.rep.call, r.rep.city, r.rep.rx / 1e6, r.rep.tx / 1e6, r.rep.tone, r.rep.note] : r.why; };
const B = (s) => Uint8Array.from(Buffer.from(s, 'latin1'));

t('lines, in the orders clubs print them', () => {
  // town, output, call, tone, mode
  assert.deepStrictEqual(one('Mill Valley 146.835 W1AAA 103.5 FM wide area'), ['W1AAA', 'Mill Valley', 146.835, 146.235, '103.5', 'usual offset assumed']);
  // TOWN REGION output call club tone
  assert.deepStrictEqual(one('OLD HARBOR NE 147.18000 K1BBB Harbor Club 127.3 9/2026'), ['K1BBB', 'Old Harbor', 147.18, 147.78, '127.3', 'usual offset assumed']);
  // output input tone town grid call
  assert.deepStrictEqual(one('443.1250 448.1250 88.5 Pine Hill EN90 N3CCC N3CCC Club E'), ['N3CCC', 'Pine Hill', 443.125, 448.125, '88.5', '']);
  // output with its sign, tone, town, county, call, state of it
  assert.deepStrictEqual(one('145.2700- 110.9 Bend Deschutes W7DDD OPEN'), ['W7DDD', 'Bend Deschutes', 145.27, 144.67, '110.9', '']);
  // channel, receive, transmit, tone, call, town, state
  assert.deepStrictEqual(one('12 146.610 146.010 110.9 W2EEE Lake Town NY club net'), ['W2EEE', 'Lake Town', 146.61, 146.01, '110.9', '']);
  assert.deepStrictEqual(one('Dry Creek 147.94 147.34 W1AAA', true).slice(2, 4), [147.34, 147.94]);
  assert.strictEqual(one('Hill 146.94 - W1AAA D023')[4], 'D023N');
  assert.strictEqual(one('Hill 146.94 - W1AAA DCS 71')[4], 'D071N');
  assert.strictEqual(one('Hill 146.94- 100 W1AAA/R')[4], '100.0');
  assert.strictEqual(one('Hill 53.03 W1AAA')[3], 0, 'no usual offset on 6 m: receive only');
  assert.strictEqual(one('Hill 53.03- W1AAA')[3], 0);
  assert.strictEqual(one('Hill 146.94 443.10 W1AAA')[3], 146.34, 'an input is on the same band');
  assert.strictEqual(one('Hill 449.90 W1AAA')[3], 444.9);
});

t('lines left out, and why', () => {
  for (const [l, why] of [['146.940 146.340 Hill W1AAA DMR CC1', 'digital'], ['443.1 Hill', 'none'], ['Hill 443.10 448.10 W1AAA D-Star', 'digital'],
    ['145.2700- 110.9 Hill County W7DDD CLOSED', 'closed'], ['146.520s 100.0 Hill W1AAA', 'simplex'], ['Hill 224.94 223.34 W1AAA', 'band'],
    ['146.94 Hill no call here', 'unread'], ['Hill 146.94 W1AAA 100.0 Dale 147.03 K1BBB 88.5', 'unread'], ['Updated 12.30.2026', 'none'],
    ['', 'none'], ['Page 3 of 12', 'none'], ['Dues are 20.00 a year', 'none']])
    assert.strictEqual(one(l), why, l);
  const l = rd.list('Input Output Call\r\n147.60 147.00 W1AAA\r\n146.94 nobody\r\n', 'Club');
  assert.deepStrictEqual([l.reps.length, l.reps[0].rx, l.reps[0].line, l.left.unread, l.unread[0]], [1, 147e6, 2, 1, '146.94 nobody']);
});

const mark = (call, d, lon, lat) => `<Placemark><name>${call}</name><description><![CDATA[${d}]]></description><Point><coordinates>${lon},${lat},0</coordinates></Point></Placemark>`;
const KML = (...m) => `<?xml version="1.0"?><kml><Document><name>x</name>${m.join('\n')}</Document></kml>`;
const NORTH = KML(mark('W1AAA', 'Mill Valley <br> 147.03000+ 103.5 <br> On-air: Yes', -80.5, 40.5),
  mark('K1BBB', 'Old Harbor <br> 146.76000- <br> On-air: Yes', -81.5, 41.5), mark('N3CCC', 'Gone <br> 146.70000- <br> On-air: No', -81, 41));
const SOUTH = KML(mark('W4DDD', 'Sand &amp; Sea <br> 444.10000+ 88.5 <br> On-air: Yes', -80.6, 40.4), mark('W4DDD', 'nothing', 0, 0));
function zip(files) {
  const parts = [], dir = [];
  let at = 0;
  files.forEach(([name, data, stored]) => {
    data = Buffer.from(data); name = Buffer.from(name);
    const c = stored ? data : zlib.deflateRawSync(data), h = Buffer.alloc(30), d = Buffer.alloc(46);
    h.writeUInt32LE(0x04034b50, 0); h.writeUInt16LE(stored ? 0 : 8, 8); h.writeUInt32LE(c.length, 18); h.writeUInt16LE(name.length, 26);
    d.writeUInt32LE(0x02014b50, 0); d.writeUInt16LE(stored ? 0 : 8, 10); d.writeUInt32LE(c.length, 20); d.writeUInt16LE(name.length, 28); d.writeUInt32LE(at, 42);
    parts.push(h, name, c); dir.push(d, name); at += 30 + name.length + c.length;
  });
  const cd = Buffer.concat(dir), e = Buffer.alloc(22);
  e.writeUInt32LE(0x06054b50, 0); e.writeUInt16LE(files.length, 10); e.writeUInt32LE(cd.length, 12); e.writeUInt32LE(at, 16);
  return new Uint8Array(Buffer.concat([...parts, cd, e]));
}

t('Google Earth files: KML, KMZ, a ZIP by state', async () => {
  const a = await rd.read('North 2M.kml', B(NORTH));
  assert.deepStrictEqual(a.reps.map((r) => [r.call, r.city, r.rx, r.tx, r.tone, r.lat, r.lon, r.area]), [
    ['W1AAA', 'Mill Valley', 147030000, 147630000, '103.5', 40.5, -80.5, 'North'], ['K1BBB', 'Old Harbor', 146760000, 146160000, '', 41.5, -81.5, 'North']]);
  assert.strictEqual(a.left.offair, 1);
  const z = await rd.read('all.zip', zip([['North/2 Meters/North 2M.kml', NORTH], ['South Bay/70 Centimeters/South Bay 70CM.kml', SOUTH, true],
    ['South Bay/readme.txt', 'hello'], ['West 2M.kmz', zip([['doc.kml', NORTH]])]]));
  assert.deepStrictEqual(z.reps.map((r) => r.area), ['North', 'North', 'South Bay', 'West', 'West']);
  assert.strictEqual(z.reps[2].city, 'Sand & Sea');
  assert.strictEqual(await rd.read('photos.zip', zip([['a.jpg', 'x']])), null);
  await assert.rejects(rd.read('cut.zip', zip([['a.kml', NORTH]]).slice(0, 200)), (e) => /ZIP/.test(e.message));
});

// A small PDF: objects, then a trailer (readers here do not need the xref).
function pdf(objs, trailer) {
  return Buffer.concat([Buffer.from('%PDF-1.4\n'), ...objs.map(([k, d, s]) => Buffer.concat([Buffer.from(`${k} 0 obj\n${d}`, 'latin1'),
    s === undefined ? Buffer.alloc(0) : Buffer.concat([Buffer.from('\nstream\r\n'), Buffer.from(s, 'latin1'), Buffer.from('\nendstream')]), Buffer.from('\nendobj\n')])),
    Buffer.from(`trailer\n<< /Root 1 0 R ${trailer || ''}>>\n%%EOF`)]);
}
const PAGE = '<< /Type /Page /Parent 2 0 R /Contents 4 0 R >>', TREE = '<< /Type /Pages /Kids [3 0 R] /Count 1 /Resources << /Font << /F1 5 0 R >> >> >>';
const FONT = '<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>';
const WANT = 'Mill Valley 146.835 W1AAA 103.5\nOld (Harbor) 147.18 K1BBB 127.3';

t('PDF: plain, deflated, base 85, a table drawn cell by cell', async () => {
  const s = 'BT /F1 10 Tf 40 700 Td (Mill V) Tj 25 0 Td (alley) Tj 100 0 Td (146.835) Tj 80 0 Td (W1AAA) Tj 80 0 Td [(10) 20 (3.5)] TJ ET\n' +
    'q 1 0 0 1 0 -20 cm BT /F1 10 Tf 325 700 Td <3132372E33> Tj ET BT /F1 10 Tf 1 0 0 1 165 700 Tm (147.18) Tj 80 0 Td (K1BBB) Tj ET Q\n' +
    'BT /F1 10 Tf 12 TL 40 692 Td T* (Old \\(Harb\\157r\\)) Tj ET';
  const mk = (d, body) => new Uint8Array(pdf([[1, '<< /Type /Catalog /Pages 2 0 R >>'], [2, TREE], [3, PAGE], [4, d, body], [5, FONT]]));
  assert.strictEqual(await rd.pdfText(mk(`<< /Length ${s.length} >>`, s)), WANT);
  const z = zlib.deflateSync(Buffer.from(s, 'latin1')).toString('latin1');
  assert.strictEqual(await rd.pdfText(mk(`<< /Filter /FlateDecode /Length ${z.length} >>`, z)), WANT);
  assert.strictEqual(await rd.pdfText(mk('<< /Filter [/FlateDecode] /Length 9 0 R >>', z)), WANT, 'a length that is not given');
  let a = '';
  for (let i = 0; i < s.length; i += 4) {
    const g = s.slice(i, i + 4), k = g.length;
    let v = 0;
    for (let j = 0; j < 4; j++) v = v * 256 + (j < k ? g.charCodeAt(j) : 0);
    let o = '';
    for (let j = 0; j < 5; j++) { o = String.fromCharCode(33 + v % 85) + o; v = Math.floor(v / 85); }
    a += k === 4 && o === '!!!!!' ? 'z' : o.slice(0, k + 1);
  }
  assert.strictEqual(await rd.pdfText(mk('<< /Filter /ASCII85Decode >>', a + '~>')), WANT);
  const l = await rd.read('Club list.pdf', mk(`<< /Length ${s.length} >>`, s));
  assert.deepStrictEqual(l.reps.map((r) => [r.call, r.rx, r.tone, r.area]), [['W1AAA', 146835000, '103.5', 'Club list'], ['K1BBB', 147180000, '127.3', 'Club list']]);
});

t('PDF: two-byte fonts, packed objects, a page on its side', async () => {
  const map = '/CIDInit begin 1 begincodespacerange <0000> <FFFF> endcodespacerange 2 beginbfrange <0001> <001A> <0041> <0030> <0039> <0030> endbfrange 2 beginbfchar <0040> <002E> <0041> <00660066> endbfchar';
  const code = (s) => '<' + [...s].map((c) => ({ '.': '0040' }[c] || (c >= 'A' ? (c.charCodeAt(0) - 64) : c.charCodeAt(0)).toString(16).padStart(4, '0'))).join('') + '>';
  const s = `BT /F1 10 Tf 0 1 -1 0 100 50 Tm ${code('HILL')} Tj 60 0 Td ${code('146.94')} Tj 60 0 Td ${code('W')} Tj ${code('1AAA')} Tj ET`;
  const packed = [[2, TREE], [3, PAGE.replace('/Page ', '/Page /Rotate 90 ')], [5, '<< /Type /Font /Subtype /Type0 /Encoding /Identity-H /DescendantFonts [6 0 R] /ToUnicode 7 0 R >>'],
    [6, '<< /Type /Font /Subtype /CIDFontType2 /DW 600 /W [1 [600 600] 48 57 600] >>']];
  let head = '', body = '';
  packed.forEach(([k, d]) => { head += `${k} ${body.length} `; body += d + ' '; });
  const z = zlib.deflateSync(Buffer.from(head + body)).toString('latin1');
  const f = pdf([[1, '<< /Type /Catalog /Pages 2 0 R >>'], [8, `<< /Type /ObjStm /N 4 /First ${head.length} /Filter /FlateDecode /Length ${z.length} >>`, z],
    [4, `<< /Length ${s.length} >>`, s], [7, `<< /Length ${map.length} >>`, map]]);
  assert.strictEqual(await rd.pdfText(new Uint8Array(f)), 'HILL 146.94 W1AAA');
});

t('PDF: what cannot be read says so', async () => {
  const mk = (s, tr) => new Uint8Array(pdf([[1, '<< /Type /Catalog /Pages 2 0 R >>'], [2, TREE], [3, PAGE], [4, '<< >>', s], [5, FONT]], tr));
  await assert.rejects(rd.read('a.pdf', mk('BT ET')), (e) => /scan/.test(e.message));
  await assert.rejects(rd.read('a.pdf', mk('BT ET', '/Encrypt 9 0 R ')), (e) => /password/.test(e.message));
  await assert.rejects(rd.read('a.pdf', B('%PDF-1.4\nnothing')), (e) => /damaged/.test(e.message));
});

t('damaged files stop with a message, soon', async () => {
  const s = 'BT /F1 10 Tf 40 700 Td (Mill Valley 146.835 W1AAA) Tj ET', z = zlib.deflateSync(Buffer.from(s)).toString('latin1');
  const seeds = [new Uint8Array(pdf([[1, '<< /Type /Catalog /Pages 2 0 R >>'], [2, TREE], [3, PAGE], [4, `<< /Filter /FlateDecode /Length ${z.length} >>`, z], [5, FONT]])),
    zip([['North/2 Meters/a.kml', NORTH]]), B(NORTH), B(WANT)];
  let x = 12345;
  const rnd = (k) => { x = (Math.imul(x, 1103515245) + 12345) >>> 0; return (x >>> 8) % k; };
  const t0 = Date.now();
  for (let i = 0; i < 3000; i++) {
    const b = seeds[i % 4].slice(0, i % 9 === 0 ? rnd(seeds[i % 4].length) : undefined);
    for (let k = 0; k < 1 + rnd(6) && b.length; k++) b[rnd(b.length)] = rnd(256);
    try { await rd.read('x', b); } catch (e) { assert.ok(!(e instanceof Error) || e instanceof RangeError === false, e.stack); assert.ok(typeof e.message === 'string' && !(e instanceof TypeError), e.stack); }
  }
  assert.ok(Date.now() - t0 < 60000);
});

t('near a place, by area', async () => {
  assert.deepStrictEqual(rd.place('EN90'), [40.5, -81]);
  assert.deepStrictEqual(rd.place(' 40.5, -80.5 '), [40.5, -80.5]);
  assert.ok(Math.abs(rd.place('EN90ax')[0] - 40.979) < 0.001);
  for (const s of ['', 'hello', '91, 0', 'ZZ00']) assert.strictEqual(rd.place(s), null);
  assert.ok(Math.abs(rd.miles(40, -80, 41, -80) - 69.1) < 0.1);
  const l = (await rd.read('North 2M.kml', B(NORTH))).reps.concat((await rd.read('South 70CM.kml', B(SOUTH))).reps, rd.list(WANT, 'Club').reps);
  const calls = (p) => rd.choose(l, p).map((r) => r.call + ' ' + r.area);
  assert.deepStrictEqual(calls({ at: [40.4, -80.6], miles: 20, areas: null }), ['W4DDD South', 'W1AAA North', 'W1AAA Club', 'K1BBB Club']);
  assert.deepStrictEqual(calls({ at: null, miles: 1, areas: ['North'] }), ['W1AAA North', 'K1BBB North']);
});

t('into the code plug: channels, zones, one line when full', () => {
  const reps = rd.kml(NORTH, 'North 2M.kml').reps.concat(rd.list('Hill 53.03 W1AAA\n' + WANT, 'Club').reps);
  const probs = [], r = cp.build([{ name: 'x', text: '', reps }], 'us', (p) => probs.push(p));
  assert.deepStrictEqual(r.book.chans.map((c) => [c.name, c.site, c.rx, c.tx]), [['Mill Valley', 'W1AAA', 147030000, 147630000], ['Old Harbor', 'K1BBB', 146760000, 146160000],
    ['Hill', 'W1AAA', 53030000, 0], ['Mill Valley', 'W1AAA', 146835000, 146235000], ['Old (Harbor)', 'K1BBB', 147180000, 147780000]]);
  assert.deepStrictEqual(r.book.zones.map((z) => [z.name, z.chans.length]).sort(), [['Club', 3], ['North', 2]]);
  assert.strictEqual(r.book.chans[2].comment, 'no input in the list');
  assert.strictEqual(probs.filter((p) => p.why < 40).length, 0);
  const many = [];
  for (let i = 0; i < 10010; i++) many.push({ call: 'W' + (i % 10) + 'A' + String.fromCharCode(65 + i % 26, 65 + Math.floor(i / 26) % 26), city: 'T' + i, rx: 146e6 + i * 100, tx: 0, tone: '', lat: null, lon: null, note: '', line: i, area: 'A very long state name' });
  const p2 = [], b = cp.build([{ name: 'x', text: '', reps: many }], 'us', (p) => p2.push(p));
  assert.strictEqual(b.book.chans.length, 10000);
  assert.strictEqual(p2.filter((p) => p.why === 18).length, 1);
  assert.deepStrictEqual([b.book.zones.length, b.book.zones[1].name, b.sum.zone_members], [40, 'A very long s 2', 10000]);
});

(async () => {
  for (const [name, fn] of T) { try { await fn(); n++; console.log('ok ' + name); } catch (e) { console.log('FAIL ' + name + '\n' + (e.stack || JSON.stringify(e))); process.exitCode = 1; } }
  console.log(`${n} of ${T.length} passed`);
})();
