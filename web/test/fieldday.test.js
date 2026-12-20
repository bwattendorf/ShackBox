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
  assert.deepStrictEqual(st[1], ['1', '2', '3', '1', '12:46z', 'this radio']);
  assert.deepStrictEqual(st[2], ['2', '3', '6', '0', '13:10z', '10 s ago']);
  assert.deepStrictEqual(st[3], ['4', '0', '0', '0', '--', '16 min ago']);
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
