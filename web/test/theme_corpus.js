// The inputs the browser's readers (web/theme.js, web/layout.js) are checked
// on against the firmware's own C readers (web/test/ref/thm_ref.c, answers in
// web/test/theme_golden.txt). Deterministic: the same list every run.
//
// 'T' records: .THM texts. The firmware tests' own fixtures (test_themes.c,
//   test_theme_card.c, copied here as strings), the card examples
//   (fixtures/SUNSET.THM, TILES.THM), the built-in themes as written, a
//   written theme cut at every third length, random bytes, random text of
//   the file's characters and good files with a few bytes changed (the three
//   kinds the firmware's own fuzz test uses).
// 'J' records: JSONC texts. test_json.c's cases, the built-in layout
//   (fixtures/MAIN.JSONC, a copy of firmware/src/ui/layout/main.jsonc) cut at
//   many lengths and with bytes changed, random JSON-ish text, the pool and
//   depth limits.
//
//   node web/test/theme_corpus.js OUT.bin     writes the corpus for thm_ref
'use strict';
const fs = require('fs');
const path = require('path');
const Th = require('../theme.js');

const fx = (name) => fs.readFileSync(path.join(__dirname, 'fixtures', name));
const b = (s) => Buffer.from(s, 'latin1');   // test strings: bytes as written in C

function lcg(seed) {
  let x = seed >>> 0;
  return () => { x = (Math.imul(x, 1103515245) + 12345) >>> 0; return x >>> 8; };
}

function thmRecords() {
  const out = [];
  const T = (x) => out.push(['T', Buffer.isBuffer(x) ? x : b(x)]);
  // test_themes.c
  T('\xEF\xBB\xBF# a theme\r\n\r\n  Text = #FFFFFF  \r\nbackground=#000000 # black\r\naccent=#00ff80\r\n' +
    'waterfall = amber\r\nsparkle=#123456\r\ntile_off_pressed=#010203');
  T('panel=#111111\nno equals here\ntext=#GGGGGG\ndata=#123\n=#123456\n' +
    'edge=\nwaterfall=pink\ngood=#00FF00 junk\ntext_dim=#808080\n');
  {
    const t = Buffer.alloc(300, 0x20);
    t.write('text=#FFFFFF\n', 0, 'latin1');
    t.write('data=#', 13, 'latin1');
    t.fill(0x41, 19, 219);
    t[219] = 0x0A;
    t.write('good=#00FF00\n', 220, 'latin1');
    T(t.subarray(0, 233));
  }
  T('text=#FFFFFF\nTile_Radius = 12 # rounder\ntile_shape=FLAT\nlist_style=tiles\n');
  T('tile_radius=0\ntile_shape=raised\nlist_style=lines\n');
  T('tile_radius=16\n');
  T('tile_radius=17\ntile_radius=-1\ntile_radius=99\ntile_radius=007\ntile_radius=1x\n' +
    'tile_radius=\ntile_shape=round\ntile_shape=#123456\nlist_style=grid\n' +
    'list_style=tiles junk\naccent=#00FF80\n');
  T('tile_radius=40\nlist_style=grid\n');
  T('tile_radius=10\ntile_radius=50\n');
  T('');
  T('# nothing but a comment\n\n');
  T('sparkle=#123456\n');
  T(b('text=#FFFFFF\0\x01\x02'));
  {
    const big = Buffer.alloc(Th.THM_MAX + 1, 0x23);
    big.write('text=#FFFFFF\n', 0, 'latin1');
    T(big);                                     // one byte too many: not a theme
    T(big.subarray(0, Th.THM_MAX));             // just fits
  }
  T('text=#777777\nbackground=#707070\naccent=#00FF00\n');
  T('tx=#400000\n');
  T('tx=#ECF0F5\n');
  const white = 'background=#FFFFFF\nbackground_top=#FFFFFF\npanel=#FFFFFF\npanel_top=#FFFFFF\n' +
                'key=#FFFFFF\nkey_top=#FFFFFF\npopup=#FFFFFF\npopup_top=#FFFFFF\ntext=#000000\n';
  T(white + 'tx=#FFC0C0\n');
  T(white + 'tx=#C00000\n');
  // test_theme_card.c
  T('# mine\r\ntext=#FFFFFF\r\nbackground=#000000\r\naccent=#00FF80\r\noops\r\nwaterfall=green\r\n');
  T('text=#202020\ntx=#300000\n');
  T(b('\x01\x02\x00\x03 binary'));
  T('# only\nsparkle=#123456\n');
  T('text=#FFFFFF\n');
  T('text=#FFFF00\n');
  // the card examples, LF and CR LF
  for (const f of ['SUNSET.THM', 'TILES.THM']) {
    T(fx(f));
    T(Buffer.from(fx(f).toString('latin1').replace(/\n/g, '\r\n'), 'latin1'));
  }
  // odd corners of the line rules
  T('text=#FFFFFF\r\r\n');                      // a lone CR: a control byte
  T('text\t=\t#FFFFFF\t# tabbed\n');
  T('text=#FFFFFF#no space\n');
  T('text=#FFFFFF  #\n');
  T('TX=#FF0000\nText=#ffffff\n');
  T('text==#FFFFFF\n');
  T('text=#FFFFFF extra\n');
  T('sparkle=#12345G\nsparkle=red\ntext=#FFFFFF\n');
  T('text=FFFFFF\n');
  T('#\n#text=#000000\n   # indented comment\ntext=#FFFFFF');
  T('text=#FFFFFF\n' + 'x'.repeat(95) + '\n' + 'y'.repeat(96) + '=#000000\n' + 'z'.repeat(97) + '\n');
  T('text=#FFFFFF\nwaterfall=GREY\nwaterfall=Blue # x\n');
  // the 96-byte line limit's edge: 96 bytes an unknown role, 97 a bad line
  T('text=#FFFFFF\n' + 'u'.repeat(88) + '=#123456\n' + 'v'.repeat(89) + '=#123456\n');
  T('text=#FFFFFF\n  ' + 'u'.repeat(88) + '=#123456 \t\n');
  // transmit 95 and 96 apart from Classic's text (|dR|+|dG|+|dB|)
  T('tx=#ECF096\n');
  T('tx=#ECF095\n');
  T(b('text=#FFFFFF\ndata=#80\xC3\xA90FF\n\xEF\xBB\xBFpanel=#101010\n'));
  // every built-in theme as SAVE writes it, and one cut at every third length
  for (const k of Th.BUILT_IN_ORDER) T(Th.writeThm(Th.BUILT_IN[k], k));
  const night = b(Th.writeThm(Th.BUILT_IN.night, 'night'));
  for (let n = 0; n <= night.length; n += 3) T(night.subarray(0, n));
  // the firmware fuzz test's three kinds, 1500 of them
  const rnd = lcg(1);
  const set = '=#\n\r \tabcdefgtxpanelkyroundFf0123456789';
  for (let i = 0; i < 1500; i++) {
    let t;
    if (i % 3 === 0) {
      const n = rnd() % 300;
      t = Buffer.alloc(n);
      for (let k = 0; k < n; k++) t[k] = rnd() & 0xFF;
    } else if (i % 3 === 1) {
      const n = rnd() % 400;
      t = Buffer.alloc(n);
      for (let k = 0; k < n; k++) t[k] = set.charCodeAt(rnd() % set.length);
    } else {
      t = Buffer.from(night);
      for (let c = 1 + rnd() % 4; c > 0; c--) t[rnd() % t.length] = rnd() & 0xFF;
    }
    T(t);
  }
  return out;
}

function jsonRecords() {
  const out = [];
  const J = (x) => out.push(['J', Buffer.isBuffer(x) ? x : b(x)]);
  // test_json.c
  J('{ "n": -42, "s": "hi", "t": true, "f": false, "z": null,  "a": [1, 2, 3], "o": { "x": 7 } }');
  J('// the layout\n{\n  /* two\n     lines */ "a": 1,\n  "b": [ "x", ],   // more\n}\n');
  J('["a\\"b\\\\c\\n", "\\u00b1", "\\u4e2d"]');
  J('{ "a" 1 }');
  J('{\n  "a": 1\n  "b": 2\n}');
  J('[1, 2');
  J('[1.5]');
  J('"open');
  J('{} x');
  J('');
  J('[' + '0,'.repeat(800) + ']');            // more than layout.c's 768 nodes
  J('[' + '0,'.repeat(767) + ']');            // just fits (the array and 767)
  J('[' + '0,'.repeat(766) + '0]');
  // more corners
  J('['.repeat(32) + ']'.repeat(32));
  J('['.repeat(33) + ']'.repeat(33));
  J('{"a":1e5}');
  J('{"a":-}');
  J('{"a":--1}');
  J('{"a":2147483647,"b":2147483648,"c":-2147483648,"d":99999999999}');
  J('{"a":"\\u0041\\u0000hidden","b":"\\x"}');
  J('{"a":"\\u12"}');
  J('{"a":"tab\there"}');
  J('{"a":"two\nlines"}');
  J('{"a":tru}');
  J('{"a":truex}');
  J('{"a":nul}');
  J('/* open comment');
  J('{"a":1} // end\n');
  J('{"a":1,,"b":2}');
  J('{a:1}');
  J('[,]');
  J('{"k":"v",}');
  J('\r\n\t {"crlf":\r\n 1}\r\n');
  J(b('{"utf8":"\xC2\xB7 \xE4\xB8\xAD","\xC3\xA9":1}'));
  J('{"a":"\\/\\b\\f\\r\\t"}');
  J('["\\u007f","\\u0080","\\u07ff","\\u0800","\\uFFFF"]');
  J('["\\u00"]');
  // the built-in layout: whole, cut, changed
  const main = fx('MAIN.JSONC');
  J(main);
  for (let n = 0; n < main.length; n += 11) J(main.subarray(0, n));
  const rnd = lcg(7);
  for (let i = 0; i < 600; i++) {
    const t = Buffer.from(main);
    for (let c = 1 + rnd() % 3; c > 0; c--) t[rnd() % t.length] = '{}[]",:/*\n 0-tfn\\u'.charCodeAt(rnd() % 19);
    J(t);
  }
  const set = '{}[]",: \n0123456789-truefalsnl/*\\ab';
  for (let i = 0; i < 400; i++) {
    const n = rnd() % 120, t = Buffer.alloc(n);
    for (let k = 0; k < n; k++) t[k] = set.charCodeAt(rnd() % set.length);
    J(t);
  }
  return out.map(([k, v]) => {
    const z = v.indexOf(0);                     // the C text ends at a NUL
    return [k, z >= 0 ? v.subarray(0, z) : v];
  });
}

// 'P' records: PACK.TXT manifests (firmware/src/fs/pack.c): test_pack.c's
// cases, the editor's own manifests, cuts, junk bytes, random changes
function packRecords() {
  const out = [];
  const P = (x) => out.push(['P', Buffer.isBuffer(x) ? x : b(x)]);
  const good = '# ShackBox icon pack\nNAME=Wires look\nVERSION=1.0\nAUTHOR=N0CALL\nLICENCE=CC-BY-4.0\nKIND=icons\n';
  P(good);
  P('\xEF\xBB\xBFname = \xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E \r\n\r\n  version=2.3.1\r\nAuthor=JA1XYZ\r\nLicense=MIT\r\n' +
    'COLOURS=dark\r\n# comment = with equals\r\nkind=LANG');
  P('NAME=a=b\nVERSION=1\nAUTHOR=x\nLICENCE=MIT\nKIND=themes\n');
  P('NAME=f\nVERSION=1\nAUTHOR=x\nLICENCE=OFL-1.1\nKIND=fonts\n');
  P('NAME=' + 'n'.repeat(31) + '\nVERSION=' + 'v'.repeat(15) + '\nAUTHOR=' + 'a'.repeat(31) + '\nLICENCE=' + 'l'.repeat(23) +
    '\nKIND=icons\nUNKNOWN=' + 'u'.repeat(120) + '\n');
  P('NAME=n\nVERSION=1\nAUTHOR=x\nLICENCE=MIT\nKIND=icons\nUNKNOWN=' + 'u'.repeat(121) + '\n');
  const k5 = 'VERSION=1\nAUTHOR=x\nLICENCE=MIT\nKIND=icons\n';
  for (const s of ['', '# only a comment\n\n', k5, 'NAME=n\nAUTHOR=x\nLICENCE=MIT\nKIND=icons\n',
    'NAME=n\nVERSION=1\nLICENCE=MIT\nKIND=icons\n', 'NAME=n\nVERSION=1\nAUTHOR=x\nKIND=icons\n',
    'NAME=n\nVERSION=1\nAUTHOR=x\nLICENCE=MIT\n', 'NAME=n\nNAME=m\n' + k5,
    'NAME=n\nVERSION=1\nAUTHOR=x\nLICENCE=MIT\nLICENSE=MIT\nKIND=icons\n', 'NAME n\n' + k5, '=n\n' + k5,
    'NAME=\n' + k5, 'NAME=   \n' + k5, 'NAME=' + 'n'.repeat(32) + '\n' + k5,
    'NAME=n\nVERSION=1234567890123456\nAUTHOR=x\nLICENCE=MIT\nKIND=icons\n',
    'NAME=n\nVERSION=1\nAUTHOR=x\nLICENCE=123456789012345678901234\nKIND=icons\n', 'NAME=a\tb\n' + k5,
    'NAME=n\nVERSION=1\nAUTHOR=x\nLICENCE=MIT\nKIND=iconz\n', 'NAME=n\nVERSION=1\nAUTHOR=x\nLICENCE=MIT\nKIND=icon\n',
    'NAME=n\nVERSION=1\nAUTHOR=x\nLICENCE=MIT\nKIND=iconss\n', 'NAME=n\r\r\n' + k5, ' # spaced comment\nNAME = n \n' + k5,
    'NAME=n\nversion=1\nAUTHOR=x\nlicense=MIT\nKind=Themes']) P(s);
  for (const j of ['\x01', '\x7F', '\x80', '\xC3', '\xC3x', '\xC0\x80', '\xE0\x80\x80', '\xED\xA0\x80',
                   '\xF4\x90\x80\x80', '\xF8\x88\x80\x80\x80', '\xFF', '\xE6\x97', '\xF0\x9F\x93\xBB']) {
    P('NAME=n' + j + '\n' + k5);
    P(good.slice(0, good.length - 1) + j);
  }
  P('\xEF\xBB\xBF');                       // a byte order mark alone: nothing in it
  // the line limit's edge: 128 bytes, then 129
  P('UNKNOWN=' + 'x'.repeat(120) + '\n' + good);
  P('UNKNOWN=' + 'x'.repeat(121) + '\n' + good);
  P('UNKNOWN=' + 'x'.repeat(119) + '  \r\n' + good);
  // the size limit's edge
  const pad = (n) => good + '#'.repeat(n - good.length - 1) + '\n';
  P(pad(2048));
  P(pad(2049));
  // the editor's manifests (web/pack.js writePack)
  const Pk = require('../pack.js');
  P(Pk.writePack({ name: 'Sunset', version: '1', author: 'N0CALL', licence: 'MIT', theme: 'SUNSET', layout: true, icons: 'line' }));
  P(Pk.writePack({ name: '\u65e5\u672c', version: '2.0', author: 'K1ABC', licence: 'CC-BY-4.0' }));
  // cut at every length, random changes, random bytes
  for (let n = 0; n <= good.length; n++) P(good.slice(0, n));
  const rnd = lcg(3);
  for (let i = 0; i < 400; i++) {
    let t;
    if (i % 2) {
      t = Buffer.from(good, 'latin1');
      for (let c = 1 + rnd() % 3; c > 0; c--) t[rnd() % t.length] = rnd() & 0xFF;
    } else {
      const n = rnd() % 200;
      t = Buffer.alloc(n);
      const set = 'NAMEVRSIOUTHLCKD=\n\r #\ticonsthemes1';
      for (let k = 0; k < n; k++) t[k] = set.charCodeAt(rnd() % set.length);
    }
    P(t);
  }
  return out;
}

function corpus() {
  return thmRecords().concat(jsonRecords(), packRecords());
}

function encode(recs) {
  const parts = [];
  for (const [k, v] of recs) {
    const h = Buffer.alloc(5);
    h[0] = k.charCodeAt(0);
    h.writeUInt32LE(v.length, 1);
    parts.push(h, v);
  }
  return Buffer.concat(parts);
}

module.exports = { corpus, encode };

if (require.main === module) {
  const recs = corpus();
  fs.writeFileSync(process.argv[2] || 'corpus.bin', encode(recs));
  console.log(`${recs.length} records`);
}
