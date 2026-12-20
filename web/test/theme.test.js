// node web/test/theme.test.js
// The theme editor's readers (web/theme.js, web/layout.js) give the
// firmware's answers:
//  - every record of the corpus (web/test/theme_corpus.js: the firmware
//    tests' fixtures, the card examples, cuts, the firmware fuzz test's
//    three kinds of junk, the built-in layout cut and changed) read the same
//    as the firmware's own C readers read it (golden: web/test/theme_golden.txt
//    from web/test/ref/thm_ref.c): .THM result, counts, line of the first
//    bad line, contrast mending, every colour; JSONC tree or error line,
//    column and message;
//  - the built-in themes written byte for byte as the radio's SAVE writes
//    them, and the integer contrast on 20000 colour pairs;
//  - the firmware tests' own expectations restated (test_themes.c,
//    test_theme_card.c, test_json.c), so a wrong golden file cannot hide a bug;
//  - layout.c's refusals with its messages, and the editor's own rules.
'use strict';
const assert = require('assert');
const fs = require('fs');
const path = require('path');
const Th = require('../theme.js');
const L = require('../layout.js');
const Pk = require('../pack.js');
const { corpus } = require('./theme_corpus.js');

let checks = 0;
const ok = (c, m) => { assert(c, m); checks++; };
const eq = (a, b, m) => { assert.deepStrictEqual(a, b, m); checks++; };
const fx = (name) => fs.readFileSync(path.join(__dirname, 'fixtures', name));

// ---------------------------------------------------------------- FNV-1a as thm_ref.c
const fnv = (h, bytes) => { for (const x of bytes) h = Math.imul(h ^ x, 16777619) >>> 0; return h; };
const u32 = (h, v) => fnv(h, [v & 255, v >>> 8 & 255, v >>> 16 & 255, v >>> 24 & 255]);
const fstr = (h, b) => (b == null ? u32(h, 0xFFFFFFFF) : fnv(u32(h, b.length), b));
const hex8 = (h) => (h >>> 0).toString(16).padStart(8, '0');
function tree(h, nodes) {
  for (const j of nodes) {
    h = u32(h, j.type);
    h = u32(h, j.line);
    h = u32(h, j.number >>> 0);
    h = fstr(h, j.sb);
    h = fstr(h, j.kb);
    h = u32(h, j.children.length);
    h = tree(h, j.children);
  }
  return h;
}

// ---------------------------------------------------------------- against the C readers
function golden() {
  const want = fs.readFileSync(path.join(__dirname, 'theme_golden.txt'), 'utf8').split('\n').filter(Boolean);
  const recs = corpus();
  ok(want.length === recs.length + 5, `golden has ${want.length} lines for ${recs.length} records: run web/test/ref/make_golden.sh`);
  let t = 0, jn = 0, refused = 0, jerr = 0, pn = 0, perr = 0;
  recs.forEach(([kind, bytes], i) => {
    let got;
    if (kind === 'T') {
      const r = Th.parseThm(new Uint8Array(bytes));
      let h = 2166136261;
      for (const c of r.theme.c) h = u32(h, c);
      got = `T ${r.ok ? 0 : -1} ${r.set} ${r.unknown} ${r.bad} ${r.firstBad} ${r.fixed} ${r.theme.wf} ${r.theme.radius} ` +
            `${r.theme.shape} ${r.theme.list} ${hex8(h)}`;
      t++;
      if (!r.ok) refused++;
    } else if (kind === 'P') {
      const r = Pk.parsePack(new Uint8Array(bytes));
      const p = r.pack || { name: '', version: '', author: '', licence: '', kind: 0 };
      let h = 2166136261;
      for (const f of ['name', 'version', 'author', 'licence']) h = fstr(h, Buffer.from(p[f], 'utf8'));
      got = `P ${r.error} ${p.kind} ${hex8(h)}`;
      pn++;
      if (r.error) perr++;
    } else {
      const r = L.parseJsonc(new Uint8Array(bytes), 768);
      got = r.root ? `J ok ${hex8(tree(2166136261, [r.root]))}` : `J err ${r.error.line} ${r.error.column} ${r.error.what}`;
      jn++;
      if (!r.root) jerr++;
    }
    if (got !== want[i]) {
      assert.fail(`record ${i} (${kind}): ${JSON.stringify(bytes.toString('latin1').slice(0, 200))}\n  C:  ${want[i]}\n  JS: ${got}`);
    }
    checks++;
  });
  Th.BUILT_IN_ORDER.forEach((k, i) => {
    const w = Buffer.from(Th.writeThm(Th.BUILT_IN[k], k), 'latin1');
    eq(`W ${i} ${w.length} ${hex8(fnv(2166136261, w))}`, want[recs.length + i], `written ${k}`);
  });
  let x = 12345, h = 2166136261;
  for (let i = 0; i < 20000; i++) {
    x = (Math.imul(x, 1103515245) + 12345) >>> 0;
    const a = x >>> 8;
    x = (Math.imul(x, 1103515245) + 12345) >>> 0;
    const b = x >>> 8;
    h = u32(h, Th.contrast(a, b));
    h = u32(h, Th.luminance(a));
  }
  eq(`C ${hex8(h)}`, want[recs.length + 4], 'contrast of 20000 pairs');
  // the corpus must exercise both sides of each reader
  ok(refused > 50 && refused < t - 50, `themes refused ${refused} of ${t}`);
  ok(jerr > 50 && jerr < jn - 50, `JSONC refused ${jerr} of ${jn}`);
  ok(perr > 50 && perr < pn - 20, `PACK.TXT refused ${perr} of ${pn}`);   // (most junk is broken UTF-8)
  return { t, jn, refused, jerr, pn, perr };
}

// ---------------------------------------------------------------- the firmware tests restated
function firmwareExpectations() {
  const P = (s) => Th.parseThm(Buffer.from(s, 'latin1'));
  const C = Th.BUILT_IN.classic.c, R = Th.ROLE;
  // test_themes.c good_files
  let r = P('\xEF\xBB\xBF# a theme\r\n\r\n  Text = #FFFFFF  \r\nbackground=#000000 # black\r\naccent=#00ff80\r\n' +
            'waterfall = amber\r\nsparkle=#123456\r\ntile_off_pressed=#010203');
  eq([r.ok, r.set, r.unknown, r.bad, r.firstBad, r.fixed], [true, 5, 1, 0, 0, 0]);
  eq([r.theme.c[R.text], r.theme.c[R.background], r.theme.c[R.accent], r.theme.c[R.tile_off_pressed], r.theme.wf],
     [0xFFFFFF, 0, 0x00FF80, 0x010203, 1]);
  eq(r.theme.c[R.tx], C[R.tx], 'not named: Classic');
  r = P('panel=#111111\nno equals here\ntext=#GGGGGG\ndata=#123\n=#123456\nedge=\nwaterfall=pink\ngood=#00FF00 junk\ntext_dim=#808080\n');
  eq([r.set, r.bad, r.firstBad, r.theme.c[R.panel], r.theme.c[R.text_dim], r.theme.c[R.text]], [2, 7, 2, 0x111111, 0x808080, C[R.text]]);
  // tile style
  r = P('text=#FFFFFF\nTile_Radius = 12 # rounder\ntile_shape=FLAT\nlist_style=tiles\n');
  eq([r.set, r.bad + r.unknown, r.theme.radius, r.theme.shape, r.theme.list], [4, 0, 12, 1, 1]);
  r = P('tile_radius=17\ntile_radius=-1\ntile_radius=99\ntile_radius=007\ntile_radius=1x\ntile_radius=\ntile_shape=round\n' +
        'tile_shape=#123456\nlist_style=grid\nlist_style=tiles junk\naccent=#00FF80\n');
  eq([r.bad, r.firstBad, r.set, r.theme.radius, r.theme.shape, r.theme.list], [10, 1, 1, 7, 0, 0]);
  ok(!P('tile_radius=40\nlist_style=grid\n').ok, 'only bad style lines: not a theme');
  // not themes
  for (const s of ['', '# nothing but a comment\n\n', 'sparkle=#123456\n', 'text=#FFFFFF\0\x01\x02']) ok(!P(s).ok, JSON.stringify(s));
  const big = Buffer.alloc(Th.THM_MAX + 1, 0x23);
  big.write('text=#FFFFFF\n');
  ok(!Th.parseThm(big).ok, 'over 4096 bytes');
  ok(Th.parseThm(big.subarray(0, Th.THM_MAX)).ok, '4096 bytes');
  // contrast mended
  r = P('text=#777777\nbackground=#707070\naccent=#00FF00\n');
  ok(r.fixed & Th.FIX_TEXT);
  eq([r.theme.c[R.text], r.theme.c[R.background], r.theme.c[R.accent]], [C[R.text], C[R.background], 0x00FF00]);
  eq(P('tx=#400000\n').fixed, Th.FIX_TX);
  eq(P('tx=#ECF0F5\n').fixed, Th.FIX_TX);
  const white = 'background=#FFFFFF\nbackground_top=#FFFFFF\npanel=#FFFFFF\npanel_top=#FFFFFF\nkey=#FFFFFF\nkey_top=#FFFFFF\n' +
                'popup=#FFFFFF\npopup_top=#FFFFFF\ntext=#000000\n';
  eq(P(white + 'tx=#FFC0C0\n').fixed, Th.FIX_TX | Th.FIX_TEXT);
  r = P(white + 'tx=#C00000\n');
  eq([r.fixed, r.theme.c[R.tx]], [0, 0xC00000]);
  // integer contrast's ends
  eq([Th.luminance(0), Th.luminance(0xFFFFFF), Th.contrast(0, 0xFFFFFF), Th.contrast(0x808080, 0x808080)], [0, 65535, 2100, 100]);
  // round trip: every role, waterfall and style back as written
  for (const k of Th.BUILT_IN_ORDER) {
    const w = Th.writeThm(Th.BUILT_IN[k], k);
    r = Th.parseThm(w);
    eq([r.ok, r.set, r.bad + r.unknown + r.fixed], [true, Th.ROLES + 4, 0], k);
    eq(r.theme, Th.BUILT_IN[k], k);
    ok(Th.contrastReport(Th.BUILT_IN[k]).saveable, `${k} needs no mending`);
  }
  const t = Th.copy(Th.BUILT_IN.night);
  Object.assign(t, { radius: 12, shape: 1, list: 1 });
  ok(Th.writeThm(t, 'x').endsWith('\r\ntile_radius=12\r\ntile_shape=flat\r\nlist_style=tiles\r\n'));
  eq(Th.parseThm(Th.writeThm(t, 'x')).theme, t);
  // test_theme_card.c
  r = P('# mine\r\ntext=#FFFFFF\r\nbackground=#000000\r\naccent=#00FF80\r\noops\r\nwaterfall=green\r\n');
  eq([r.set, r.bad, r.firstBad, r.theme.c[R.accent], r.theme.wf], [4, 1, 5, 0x00FF80, 2]);
  r = P('text=#202020\ntx=#300000\n');
  eq(r.fixed, Th.FIX_TEXT | Th.FIX_TX);
  // raw: the file's own colours before the mending (the editor shows those to fix)
  eq([r.theme.c[R.text], r.raw.c[R.text], r.raw.c[R.tx], r.raw.c[R.panel]], [C[R.text], 0x202020, 0x300000, C[R.panel]]);
  ok(!P('').raw, 'no raw when not a theme');
  for (const s of ['', '\x01\x02\x00\x03 binary', '# only\nsparkle=#123456\n']) ok(!P(s).ok);
  for (const n of ['NIGHT2', 'A', 'MY_THM-1']) ok(Th.nameOk(n), n);
  for (const n of ['', 'TOOLONGNM', 'night', 'A.B', 'A B', '..\\X']) ok(!Th.nameOk(n), n);
  // the card examples: SUNSET has one bad line and one unknown role, and
  // (found here, as the C reader agrees) its tx #FF3040 is 4.41 : 1 on its
  // panel_top #2A1840, under 4.5: the radio mends it to Classic's red
  r = Th.parseThm(fx('SUNSET.THM'));
  eq([r.ok, r.bad, r.unknown, r.fixed], [true, 1, 1, Th.FIX_TX]);
  r = Th.parseThm(fx('TILES.THM'));
  eq([r.ok, r.bad, r.fixed, r.theme.radius, r.theme.shape, r.theme.list], [true, 0, 0, 12, 1, 1]);
  // the editor's report: DIM fails, and says by how much
  const dim = Th.classic();
  dim.c[R.text] = 0x202020;
  const rep = Th.contrastReport(dim);
  ok(!rep.saveable && rep.fixed === Th.FIX_TEXT && rep.lowestText < Th.MIN_TEXT);
  eq(dim.c[R.text], 0x202020, 'the report changes nothing');
}

function jsonExpectations() {
  const J = (s) => L.parseJsonc(s, 64);
  let r = J('{ "n": -42, "s": "hi", "t": true, "f": false, "z": null,  "a": [1, 2, 3], "o": { "x": 7 } }').root;
  eq([L.int(L.get(r, 'n'), 0), L.str(L.get(r, 's'), '?'), L.get(r, 't').number, L.get(r, 'f').number, L.get(r, 'z').type],
     [-42, 'hi', 1, 0, L.T.NULL]);
  eq(L.get(r, 'a').children[1].number, 2);
  r = J('// the layout\n{\n  /* two\n     lines */ "a": 1,\n  "b": [ "x", ],   // more\n}\n').root;
  eq([L.get(r, 'a').line, L.get(r, 'b').line, L.get(r, 'b').children.length], [4, 5, 1]);
  r = J('["a\\"b\\\\c\\n", "\\u00b1", "\\u4e2d"]').root;
  eq(r.children.map((c) => c.str), ['a"b\\c\n', '\u00b1', '\u4e2d']);
  eq(J('{ "a" 1 }').error, { line: 1, column: 7, what: "expected ':'" });
  eq(J('{\n  "a": 1\n  "b": 2\n}').error.line, 3);
  eq(J('[1.5]').error.what, 'only whole numbers');
  for (const s of ['[1, 2', '"open', '{} x', '']) ok(!J(s).root, s);
  eq(J('[' + '0,'.repeat(100) + ']').error.what, 'too many values for the node pool');
}

// ---------------------------------------------------------------- layouts
function layouts() {
  const main = fx('MAIN.JSONC');
  const m = L.checkLayout(main);
  ok(m.ok, `the built-in layout: ${m.error}`);
  eq(m.rules.filter((x) => x.level === 'error'), [], 'the built-in layout breaks no editor rule');
  ok(m.widgets.length > 20);
  const at = (type, id) => m.widgets.find((w) => w.type === type && (!id || L.str(L.get(w.node, 'id'), '') === id));
  eq(at('status_bar').box, { x: 0, y: 0, w: 480, h: 22 });
  eq(at('chip').box, { x: 3, y: 24, w: 80, h: 28 });
  eq(at('scope').box, { x: 0, y: 144, w: 480, h: 95 });
  eq(at('softkeys').box, { x: 480 - 3 * 96, y: 241, w: 288, h: 30 });
  eq(at('meter').box, { x: 38, y: 41 + 67, w: 249, h: 40 }, 'meter inside its panel');
  const freq = at('freq');
  eq(freq.box.x + freq.box.w, 380, 'top_right, x -100: the digits end 100 px from the right');
  // the scope enlarged: from expd_y to the same bottom; panels flip
  L.layoutBoxes(m, { expd: true });
  eq(at('scope').box, { x: 0, y: 88, w: 480, h: 151 });
  ok(!m.widgets.find((w) => L.str(L.get(w.node, 'bind'), '') === 'scope_normal').visible);
  ok(m.widgets.find((w) => L.str(L.get(w.node, 'bind'), '') === 'scope_expd').visible);
  L.layoutBoxes(m, {});

  // written back, read again: the same layout (lines aside)
  const again = L.checkLayout(L.writeJsonc(m.root, 'test'));
  ok(again.ok, again.error);
  eq(L.plain(again.root), L.plain(m.root), 'written and read back');

  // layout.c's refusals, its words and lines
  const bad = (body, msg) => {
    const r = L.checkLayout(body);
    ok(!r.ok, `refused: ${body}`);
    eq(r.error, msg);
  };
  const W = (w) => `{\n"main": [\n${w}\n]\n}`;
  bad('', 'empty: the radio uses its built-in layout');
  bad('{ "main": 3 }', 'no "main": [ ... ] list of widgets');
  bad('[1]', 'no "main": [ ... ] list of widgets');
  bad('{ "main": [ }', 'line 1, column 13: expected a value');
  bad(W('{ "type": "lable" }'), 'line 3: unknown type "lable"');
  bad(W('{ "x": 1 }'), 'line 3: a widget needs "type"');
  bad(W('7'), 'line 3: a widget needs "type"');
  bad(W('{ "type": 5 }'), 'line 3: a widget needs "type"');
  bad(W('{ "type": "label",\n "font": "comic" }'), 'line 4: unknown font "comic"');
  bad(W('{ "type": "label", "font": 12 }'), 'line 3: unknown font "?"');
  bad(W('{ "type": "label", "color": "pink" }'), 'line 3: unknown colour "pink"');
  bad(W('{ "type": "label", "color": "#12345" }'), 'line 3: unknown colour "#12345"');
  bad(W('{ "type": "label", "align": "middle" }'), 'line 3: unknown align "middle"');
  bad(W('{ "type": "label", "align": "" }'), 'line 3: unknown align ""');
  bad(W('{ "type": "label", "bind": "freqq" }'), 'line 3: unknown bind "freqq"');
  bad(W('{ "type": "chip", "tap": "jump" }'), 'line 3: unknown tap "jump"');
  bad(W('{ "type": "chip", "look": "shiny" }'), 'line 3: unknown look "shiny"');
  bad(W('{ "type": "panel", "bg": "nope" }'), 'line 3: unknown colour "nope"');
  bad(W('{ "type": "panel", "bg": "none",\n "bg_top": "nope" }'), 'line 4: unknown colour "nope"');
  bad(W('{ "type": "panel",\n "border": "nope" }'), 'line 4: unknown colour "nope"');
  bad(W('{ "type": "panel", "children": {} }'), 'line 3: "children" is not a list');
  bad(W('{ "type": "panel", "children": [\n{ "type": "freq", "bind": "x" }] }'), 'line 4: unknown bind "x"');
  bad(W('{ "type": "softkeys", "keys": [] }'), 'line 3: "keys": a list of 1 to 8');
  bad(W('{ "type": "softkeys", "keys": [' + '{},'.repeat(9) + '] }'), 'line 3: "keys": a list of 1 to 8');
  bad(W('{ "type": "softkeys", "keys": [{ "name": "A",\n "hold": "zz" }] }'), 'line 4: unknown hold "zz"');
  bad(W('{ "type": "scope", "id": "scope" },\n{ "type": "scope" }'), 'line 4: only one scope');
  bad('{ "background": { "top": "sky" }, "main": [] }', 'line 1: unknown colour "sky"');
  bad(W('{ "type": "label" },\n{ "type": "nope" },\n{ "type": "nope2" }'), 'line 4: unknown type "nope"');
  bad(W(Array(97).fill('{ "type": "label", "bind": "vfo" }').join(',\n')), 'line 99: too many bound widgets');
  // allowed by layout.c: a style's colour, a named colour naming a name, an
  // align that is not a string (top_left), "bg": "none", values left out
  const good = (body) => {
    const r = L.checkLayout(body);
    ok(r.ok, `${body}: ${r.error}`);
    return r;
  };
  good('{ "colors": { "a": "b", "b": "#102030" }, "styles": { "s": { "color": "a" } }, "main": [\n' +
       '{ "type": "label", "style": "s", "align": 5 }, { "type": "panel", "bg": "none" }, { "type": "smeter" } ] }');
  bad('{ "colors": { "a": "b", "b": "c", "c": "d", "d": "e", "e": "#102030" }, "main": [{ "type": "label", "color": "a" }] }',
      'line 1: unknown colour "e"');
  ok(!L.checkLayout('x'.repeat(L.MAX_TEXT + 1)).ok);
  eq(L.radioMessage('line 3: unknown type "' + 'x'.repeat(100) + '"').length, 79, 'the radio shows 79 bytes');

  // the editor's rules (not in the firmware): on the screen, mode and frequency
  const rules = (body) => good(body).rules;
  const base = '{ "type": "freq", "y": 40 }, { "type": "chip", "w": 80, "h": 28, "tap": "mode" }, { "type": "scope", "id": "scope", "y": 144, "h": 95 }';
  eq(rules(`{ "main": [${base}] }`).filter((x) => x.level === 'error'), []);
  let rr = rules(`{ "main": [${base}, { "type": "panel", "x": 450, "w": 40, "h": 20 }] }`);
  ok(rr.some((x) => x.level === 'error' && /off the screen/.test(x.msg)), 'a panel past the right edge');
  rr = rules(`{ "main": [${base}, { "type": "panel", "x": 0, "y": 0, "w": 50, "h": 20, "children": [{ "type": "meter", "y": 260 }] }] }`);
  ok(rr.some((x) => x.level === 'error' && /meter reaches off/.test(x.msg)), 'a child placed off the screen through its panel');
  rr = rules('{ "main": [{ "type": "freq" }] }');
  ok(rr.some((x) => x.level === 'error' && /mode/.test(x.msg)), 'no mode tap');
  rr = rules('{ "main": [{ "type": "chip", "tap": "mode", "w": 40, "h": 20 }] }');
  ok(rr.some((x) => x.level === 'error' && /frequency/.test(x.msg)), 'no frequency');
  rr = rules(`{ "main": [{ "type": "label", "bind": "freq_text" }, { "type": "softkeys", "keys": [{ "name": "MODE", "tap": "mode" }] }] }`);
  eq(rr.filter((x) => x.level === 'error'), [], 'a soft key may give the mode, a label the frequency');
  rr = rules(`{ "main": [${base.replace('"id": "scope", ', '')}] }`);
  ok(rr.some((x) => x.level === 'error' && /id must be "scope"/.test(x.msg)));
  rr = rules(`{ "main": [${base}, { "type": "softkeys", "keys": [{ "name": "A LONG NAME!" }] }] }`);
  ok(rr.some((x) => x.level === 'warn' && /cut to 11/.test(x.msg)));
  // moving a widget changes its x, y in the file and the box follows
  const mv = good(`{ "main": [${base}] }`);
  const chip = mv.widgets.find((w) => w.type === 'chip');
  L.set(chip.node, 'x', 100);
  L.set(chip.node, 'y', 30);
  const mv2 = L.checkLayout(L.writeJsonc(mv.root));
  eq(mv2.widgets.find((w) => w.type === 'chip').box, { x: 100, y: 30, w: 80, h: 28 });
}

// ---------------------------------------------------------------- PACK.TXT
function packs() {
  const good = '# ShackBox icon pack\nNAME=Wires look\nVERSION=1.0\nAUTHOR=N0CALL\nLICENCE=CC-BY-4.0\nKIND=icons\n';
  let r = Pk.parsePack(good);
  eq(r.pack, { name: 'Wires look', version: '1.0', author: 'N0CALL', licence: 'CC-BY-4.0', kind: 3 });
  eq(Pk.usePack(good, 4).error, Pk.E.WRONG, 'an icon pack is not a theme pack');
  eq(Pk.usePack(null, 4).error, Pk.E.NOFILE);
  r = Pk.parsePack(Buffer.from('\xEF\xBB\xBFname = \xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E \r\n\r\n  version=2.3.1\r\nAuthor=JA1XYZ\r\n' +
                               'License=MIT\r\nCOLOURS=dark\r\n# comment = with equals\r\nkind=LANG', 'latin1'));
  eq([r.error, r.pack.name, r.pack.version, r.pack.licence, r.pack.kind, r.extra.COLOURS], [0, '\u65e5\u672c\u8a9e', '2.3.1', 'MIT', 1, 'dark']);
  eq(Pk.parsePack('NAME=a=b\nVERSION=1\nAUTHOR=x\nLICENCE=MIT\nKIND=themes\n').pack.name, 'a=b');
  const k5 = 'VERSION=1\nAUTHOR=x\nLICENCE=MIT\nKIND=icons\n';
  eq(Pk.parsePack('').error, Pk.E.MISSING);
  eq(Pk.parsePack('NAME=n\nNAME=m\n' + k5).error, Pk.E.TWICE);
  eq(Pk.parsePack('NAME n\n' + k5).error, Pk.E.SYNTAX);
  eq(Pk.parsePack('NAME=a\tb\n' + k5).error, Pk.E.VALUE);
  eq(Pk.parsePack('NAME=' + 'n'.repeat(32) + '\n' + k5).error, Pk.E.VALUE);
  eq(Pk.parsePack('NAME=n\nVERSION=1\nAUTHOR=x\nLICENCE=MIT\nKIND=icon\n').error, Pk.E.KIND);
  eq(Pk.parsePack(Buffer.from('NAME=n\xC0\x80\n' + k5, 'latin1')).error, Pk.E.BINARY);
  // the editor's manifest: a theme pack the firmware takes, its own keys kept
  const m = { name: 'Sunset', version: '1', author: 'N0CALL', licence: 'MIT', theme: 'SUNSET', layout: true, icons: 'solid' };
  eq(Pk.packProblems(m), []);
  r = Pk.usePack(Pk.writePack(m), 4);
  eq([r.error, r.pack.name, r.extra.THEME, r.extra.LAYOUT, r.extra.ICONS], [0, 'Sunset', 'SUNSET.THM', 'LAYOUT.JSN', 'solid']);
  ok(Pk.packProblems({ ...m, name: 'n'.repeat(32) }).length === 1, 'name too long');
  ok(Pk.packProblems({ ...m, author: '' }).length === 1, 'author empty');
  ok(Pk.packProblems({ ...m, icons: 'brand' }).length === 1, 'unknown icon set');
  assert.throws(() => Pk.writePack({ ...m, licence: 'x'.repeat(24) }), /PACK.TXT/);
  checks++;
}

const g = golden();
firmwareExpectations();
jsonExpectations();
layouts();
packs();
console.log(`theme.test: ${checks} checks ok (${g.t} .THM texts, ${g.refused} refused; ${g.jn} JSONC texts, ${g.jerr} refused; ` +
            `${g.pn} PACK.TXT texts, ${g.perr} refused; all as the firmware C readers)`);
