// node web/test/fieldday.test.js
// Checks the Field Day page's pure parts (web/fieldday.js): the feed
// example the Rust side writes (fieldday_feed.json, by
// crates/fdnet/tests/feed.rs) read and its numbers; bad feeds refused;
// the dupe sheet joined from pages, with page URLs; the dupe check and the
// partial check; and the HTML for the board, stations, grid, bonus list
// and the dupe answer (numbers in the right cells, text escaped).
'use strict';
const assert = require('assert');
const fs = require('fs');
const path = require('path');
const F = require('../fieldday.js');

const text = fs.readFileSync(path.join(__dirname, 'fieldday_feed.json'), 'utf8');
const f = F.parseFeed(text);

// --- the example feed ---------------------------------------------------
assert.strictEqual(f.me, 1);
assert.deepStrictEqual(f.club, { call: 'N0CALL', cls: '3A', section: 'CT', powerMw: 100000, natural: false });
assert.strictEqual(f.score.total, f.score.points * f.score.mult + f.score.bonus);
assert.strictEqual(f.score.contacts, f.score.cw + f.score.ph + f.score.dg);
assert.strictEqual(f.score.lastQso, 1797599400);
// Stations and grid add up to the score.
const sum = (a, k) => a.reduce((s, x) => s + x[k], 0);
assert.strictEqual(sum(f.stations, 'contacts'), f.score.contacts);
assert.strictEqual(sum(f.stations, 'dupes'), f.score.dupes);
assert.strictEqual(sum(f.stations, 'points'), f.score.points);
assert.strictEqual(sum(f.grid, 'cw') + sum(f.grid, 'ph') + sum(f.grid, 'dg'), f.score.contacts);
assert.strictEqual(sum(f.grid, 'dupes'), f.score.dupes);
assert.strictEqual(sum(f.bonus, 'points'), f.score.bonus);
assert.deepStrictEqual(f.stations.map((s) => [s.node, s.me, s.heard]), [[1, true, null], [2, false, 1797599990], [4, false, 1797599000]]);
assert.strictEqual(f.worked.next, null);
assert.deepStrictEqual(f.worked.calls[0], { call: 'K1ABC', slots: ['40m PH', '20m CW'] });

// --- bad feeds ----------------------------------------------------------
const j = JSON.parse(text);
const bad = (mut, re) => {
  const c = JSON.parse(JSON.stringify(j));
  mut(c);
  assert.throws(() => F.parseFeed(c), re || /fieldday feed/);
};
bad((c) => { c.v = 2; }, /version/);
bad((c) => { delete c.score; }, /score/);
bad((c) => { c.score.total = -1; }, /score.total/);
bad((c) => { c.score.points = 1.5; });
bad((c) => { c.score.points = '9'; });
bad((c) => { c.stations = {}; }, /stations/);
bad((c) => { c.stations[1].contacts = null; }, /stations\[1\]/);
bad((c) => { c.grid[0].band = '11m'; }, /grid\[0\]/);
bad((c) => { c.worked.calls[0][0] = 'K1 ABC'; }, /worked/);
bad((c) => { c.worked.calls[0][1] = '20m SSB'; }, /slot/);
bad((c) => { c.worked = null; }, /worked/);
assert.throws(() => F.parseFeed('{"v":1,'), SyntaxError);
assert.throws(() => F.parseFeed('[]'), /not an object/);
// Optional parts may be missing.
{
  const c = JSON.parse(text);
  delete c.club.call; delete c.club.class; delete c.club.section; delete c.score.last_qso;
  const g = F.parseFeed(c);
  assert.strictEqual(g.club.call, null);
  assert.strictEqual(g.score.lastQso, null);
  assert(F.boardHtml(g).includes('Field Day'));
}

// --- slots and calls ----------------------------------------------------
assert.deepStrictEqual(F.splitSlot('1.25m DG'), ['1.25m', 'DG']);
assert.strictEqual(F.splitSlot('20m'), null);
assert.strictEqual(F.cleanCall(' n0call/p '), 'N0CALL/P');
assert.strictEqual(F.cleanCall('K1<b>'), '');
assert.strictEqual(F.cleanCall('ABCDEFGHIJKLM'), '');

// --- pages --------------------------------------------------------------
assert.strictEqual(F.pageUrl('/fieldday/feed.json', 0), '/fieldday/feed.json');
assert.strictEqual(F.pageUrl('/fieldday/feed.json', 7), '/fieldday/feed.json?from=7');
assert.strictEqual(F.pageUrl('http://x/f.json?k=1#top', 12), 'http://x/f.json?k=1&from=12#top');
const page = (from, next, calls) => {
  const c = JSON.parse(text);
  c.worked = { from, calls };
  if (next !== null) c.worked.next = next;
  return F.parseFeed(c);
};
{
  const s = F.newSheet();
  assert.strictEqual(F.addPage(s, page(0, 4, [['K1ABC', '20m CW'], ['K2XYZ', '40m DG']])), 4);
  assert.strictEqual(F.addPage(s, page(4, 9, [])), 9); // no call fitted yet, but it moved on
  assert.strictEqual(F.addPage(s, page(9, null, [['N0CALL', '2m PH', '70cm PH']])), null);
  assert.strictEqual(s.n, 3);
  assert.deepStrictEqual(s.calls.N0CALL, ['2m PH', '70cm PH']);
  // A page that holds no call and does not move on: the radio's buffer is too small.
  assert.throws(() => F.addPage(F.newSheet(), page(9, 9, [])), /holds no call/);
}

// --- dupe check ---------------------------------------------------------
{
  const s = F.newSheet();
  F.addPage(s, f);
  let r = F.dupeCheck(s, 'k1abc', '20m', 'CW');
  assert.deepStrictEqual([r.call, r.worked, r.dupe], ['K1ABC', true, true]);
  r = F.dupeCheck(s, 'K1ABC', '15m', 'CW');
  assert.deepStrictEqual([r.worked, r.dupe], [true, false]);
  r = F.dupeCheck(s, 'K1ABC', '20m', 'PH');
  assert.strictEqual(r.dupe, false);
  r = F.dupeCheck(s, 'K1ABC', '', '');
  assert.deepStrictEqual([r.worked, r.dupe, r.slots], [true, false, ['40m PH', '20m CW']]);
  r = F.dupeCheck(s, 'N0CALL', '40m', 'PH'); // struck out in the example: not in the sheet
  assert.deepStrictEqual([r.worked, r.dupe], [false, false]);
  assert.strictEqual(F.dupeCheck(s, '', '20m', 'CW').valid, false);
  assert.deepStrictEqual(F.partial(s, 'xy'), ['K2XYZ']);
  assert.deepStrictEqual(F.partial(s, 'ABC'), ['K1ABC', 'K3ABC']);
  assert.deepStrictEqual(F.partial(s, 'K'), []); // one letter: too short to list
  const h = F.dupeHtml(F.dupeCheck(s, 'K1ABC', '20m', 'CW'), '20m', 'CW');
  assert(h.includes('DUPE: K1ABC on 20m CW'), h);
  assert(h.includes('<span class="slot hit">20m CW</span>'), h);
  assert(F.dupeHtml(F.dupeCheck(s, 'K9ZZZ', '20m', 'CW'), '20m', 'CW').includes('new, not worked yet'));
  assert(F.dupeHtml(F.dupeCheck(s, 'K1ABC', '15m', 'DG'), '15m', 'DG').includes('K1ABC is new on 15m Digital'));
}

// --- the HTML -----------------------------------------------------------
const cells = (html) => [...html.matchAll(/<tr[^>]*>(.*?)<\/tr>/g)].map((m) => [...m[1].matchAll(/<t[dh][^>]*>(.*?)<\/t[dh]>/g)].map((c) => c[1].replace(/<[^>]+>/g, '')));
{
  const b = F.boardHtml(f);
  assert(b.includes('N0CALL 3A CT'));
  assert(b.includes('<div class="lbl">Score</div><div class="num">218</div>'), b);
  assert(b.includes('<div class="num">9 x2</div>'));
  assert(!b.includes('alert'));
  const c = JSON.parse(text);
  c.score.refused = 3;
  assert(F.boardHtml(F.parseFeed(c)).includes('3 entries lost'));

  const g = cells(F.gridHtml(f));
  assert.deepStrictEqual(g[0], ['Band', 'CW', 'Phone', 'Digital', 'All', 'Dupes']);
  assert.deepStrictEqual(g[1], ['40m', '2', '1', '0', '3', '0']);
  assert.deepStrictEqual(g[2], ['20m', '1', '0', '1', '2', '1']);
  assert.deepStrictEqual(g[3], ['Total', '3', '1', '1', '5', '1']);

  const st = cells(F.stationsHtml(f, f.utc));
  // Columns: station, QSOs, points, dupes, last 10 min, last hour, last QSO, heard.
  assert.deepStrictEqual(st[1], ['1', '2', '3', '1', '0', '1', '12:46z', 'this radio']);
  assert.deepStrictEqual(st[2], ['2', '3', '6', '0', '0', '3', '13:10z', '10 s ago']);
  assert.deepStrictEqual(st[3], ['4', '0', '0', '0', '0', '0', '--', '16 min ago']);
  assert(F.stationsHtml(f, f.utc).includes('<td class="stale">16 min ago'));

  const bo = cells(F.bonusHtml(f));
  assert.deepStrictEqual(bo[0], ['Media publicity', '100']);
  assert.deepStrictEqual(bo[1], ['Formal messages handled (12 messages)', '100']);
  assert.deepStrictEqual(bo[2], ['Site responsibilities', 'not for this class']);
  assert.deepStrictEqual(bo[3], ['Total', '200']);

  // Empty board.
  const e = JSON.parse(text);
  e.stations = []; e.grid = []; e.bonus = []; e.worked.calls = [];
  const ef = F.parseFeed(e);
  assert(F.stationsHtml(ef, 0).includes('No stations yet'));
  assert(F.gridHtml(ef).includes('No contacts yet'));
  assert(F.bonusHtml(ef).includes('No bonus points entered'));

  // Text from the feed is escaped.
  const x = JSON.parse(text);
  x.bonus[0].name = '<img src=x onerror=alert(1)>';
  const xh = F.bonusHtml(F.parseFeed(x));
  assert(!xh.includes('<img'), xh);
  assert(xh.includes('&lt;img'));
}

// --- the rate meter -----------------------------------------------------
assert.strictEqual(f.score.rate10, 0);
assert.strictEqual(f.score.rate60, 4);
assert.strictEqual(sum(f.stations, 'rate10'), f.score.rate10);
assert.strictEqual(sum(f.stations, 'rate60'), f.score.rate60);
assert(f.score.rate10 <= f.score.rate60 && f.score.rate60 <= f.score.contacts);
{
  const bh = F.boardHtml(f);
  assert(/Last 10 min<\/div><div class="num">0</.test(bh), bh);
  assert(/Last hour<\/div><div class="num">4</.test(bh), bh);
  const sh = F.stationsHtml(f, f.utc);
  // Node 2's row: QSOs 3, points 6, dupes 0, then 10 min 0 and hour 3.
  assert(sh.includes('<td>2</td><td class="n">3</td><td class="n">6</td><td class="n">0</td><td class="n">0</td><td class="n">3</td>'), sh);
  // An older radio without the rate: no tiles, "--" in the table.
  const o = JSON.parse(text);
  delete o.score.rate10; delete o.score.rate60;
  o.stations.forEach((t) => { delete t.rate10; delete t.rate60; });
  const of = F.parseFeed(o);
  assert.strictEqual(of.score.rate10, null);
  assert(!F.boardHtml(of).includes('Last hour'));
  assert(F.stationsHtml(of, of.utc).includes('<td class="n">--</td>'));
  bad((c) => { c.score.rate10 = -1; }, /score.rate10/);
  bad((c) => { c.stations[0].rate60 = 'x'; }, /stations\[0\]/);
}

// --- the log for download -----------------------------------------------
{
  const lines = fs.readFileSync(path.join(__dirname, 'fieldday_log_pages.txt'), 'utf8').split('\n').filter(Boolean);
  const cbr = fs.readFileSync(path.join(__dirname, 'fieldday.cbr'), 'utf8');
  const adi = fs.readFileSync(path.join(__dirname, 'fieldday.adi'), 'utf8');
  assert(lines.length > 2);
  const acc = F.newLog();
  let want = 0;
  lines.forEach((l, i) => {
    const p = F.parseLogPage(l);
    assert.strictEqual(p.from, want);
    const nx = F.addLogPage(acc, p);
    if (i === lines.length - 1) assert.strictEqual(nx, null); else want = nx;
  });
  assert.strictEqual(acc.qsos.length, 9);
  assert.strictEqual(acc.head.total, 226);
  // Byte for byte as the Rust side writes them (crates/fdnet/tests/export.rs).
  assert.strictEqual(F.cabrillo(acc), cbr);
  assert.strictEqual(F.adif(acc), adi);
  assert.strictEqual(F.fileBase(acc), 'N0CALL-fieldday');

  // All in one page gives the same files.
  const one = JSON.parse(lines[0]);
  delete one.next;
  one.qsos = lines.reduce((a, l) => a.concat(JSON.parse(l).qsos), []);
  const acc1 = F.newLog();
  assert.strictEqual(F.addLogPage(acc1, F.parseLogPage(one)), null);
  assert.strictEqual(F.cabrillo(acc1), cbr);
  assert.strictEqual(F.adif(acc1), adi);

  // Pages out of order, a first page not from 0, no progress: refused.
  const p0 = F.parseLogPage(lines[0]);
  const p2 = F.parseLogPage(lines[2]);
  assert.throws(() => F.addLogPage(F.newLog(), p2), /first page/);
  { const a = F.newLog(); F.addLogPage(a, p0); assert.throws(() => F.addLogPage(a, p2), /wanted/); }
  { const s0 = JSON.parse(lines[0]); s0.qsos = []; const a = F.newLog(); assert.throws(() => F.addLogPage(a, F.parseLogPage(s0)), /no progress/); }
  { const s0 = JSON.parse(lines[0]); s0.next = 0; const a = F.newLog(); assert.throws(() => F.addLogPage(a, F.parseLogPage(s0)), /no progress/); }
  assert.throws(() => F.cabrillo(F.newLog()), /no pages/);

  // Bad pages.
  const lj = JSON.parse(lines[0]);
  const badLog = (mut, re) => {
    const c = JSON.parse(JSON.stringify(lj));
    mut(c);
    assert.throws(() => F.parseLogPage(c), re || /fieldday feed: log/);
  };
  badLog((c) => { c.v = 2; }, /version/);
  badLog((c) => { delete c.entries; });
  badLog((c) => { c.qsos = {}; }, /qsos/);
  badLog((c) => { c.qsos[0] = c.qsos[0].slice(0, 8); }, /qsos\[0\]/);
  badLog((c) => { c.qsos[0][4] = 'SSB'; });
  badLog((c) => { c.qsos[0][5] = 'k1abc'; });
  badLog((c) => { c.qsos[0][5] = 'K1<b>'; });
  badLog((c) => { c.qsos[0][6] = '3G'; });
  badLog((c) => { c.qsos[0][7] = 'C T'; });
  badLog((c) => { c.qsos[0][8] = 2; });
  badLog((c) => { c.qsos[0][3] = 27185; }); // not on an amateur band
  badLog((c) => { c.qsos[0][2] = -5; });
  badLog((c) => { c.qsos[0][0] = 0; });

  // Dates against a fixed list, both sides of midnight and a leap day.
  assert.deepStrictEqual(F.dateTime(0), { date: '19700101', time: '000000' });
  assert.deepStrictEqual(F.dateTime(951782400), { date: '20000229', time: '000000' });
  assert.deepStrictEqual(F.dateTime(1797638399), { date: '20261218', time: '235959' });
  assert.deepStrictEqual(F.dateTime(4294967295), { date: '21060207', time: '062815' });
  assert.strictEqual(F.bandOf(146520000), '2M');
  assert.strictEqual(F.bandOf(9000000), '');
  // No call at the radio: no CALLSIGN line, no STATION_CALLSIGN, a plain name.
  const n = JSON.parse(JSON.stringify(lj)); delete n.club.call; delete n.next;
  const an = F.newLog(); F.addLogPage(an, F.parseLogPage(n));
  assert(!F.cabrillo(an).includes('CALLSIGN:') && !F.adif(an).includes('STATION_CALLSIGN'));
  assert.strictEqual(F.fileBase(an), 'fieldday');
}

// --- small helpers ------------------------------------------------------
assert.strictEqual(F.fmtAge(0), '0 s');
assert.strictEqual(F.fmtAge(59.4), '59 s');
assert.strictEqual(F.fmtAge(125), '2 min');
assert.strictEqual(F.fmtAge(3 * 3600 + 5 * 60), '3 h 05 min');
assert.strictEqual(F.fmtAge(null), '--');
assert.strictEqual(F.hhmm(0), '00:00z');
assert.strictEqual(F.esc('a&"b\''), 'a&amp;&quot;b&#39;');
// Every Field Day band is a feed band, in the same order.
let last = -1;
F.FD_BANDS.forEach((b) => { const i = F.BANDS.indexOf(b); assert(i > last, b); last = i; });

console.log('fieldday.test.js: ok');
