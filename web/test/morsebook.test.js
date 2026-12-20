// node web/test/morsebook.test.js
// Checks the Morse book page's pure parts (web/morsebook.js) on EPUB, PDF,
// HTML and text files made up here (zips written with node's own zlib, not
// the page's inflate; PDFs written by hand from the PDF 1.7 layout), and
// that its output keeps the rules the radio's reader (book.rs) relies on.
// It also checks the output for the sample EPUB against the golden file
// morsebook_sample.txt, which the Rust test
// crates/morse_trainer/tests/web_book.rs reads with the real Book.
// With --write it rewrites that golden file.
'use strict';
const assert = require('assert');
const fs = require('fs');
const path = require('path');
const zlib = require('zlib');
const M = require('../morsebook.js');

let checks = 0;
const ok = (c, msg) => { assert(c, msg); checks++; };
const eq = (a, b, msg) => { assert.deepStrictEqual(a, b, msg); checks++; };
const near = (a, b, tol, msg) => { assert(Math.abs(a - b) <= tol, `${msg}: ${a} vs ${b}`); checks++; };
const throwsMsg = (fn, re, msg) => {
  let e = null;
  try { fn(); } catch (x) { e = x; }
  assert(e && re.test(e.message), `${msg}: ${e ? e.message : 'no error'}`);
  checks++;
};
const enc = (s) => new Uint8Array(Buffer.from(s, 'utf8'));

// --- random source (made-up data, repeatable) ---
let seed = 12345;
const rnd = () => { seed = (seed * 1103515245 + 12345) >>> 0; return seed / 4294967296; };

// --- inflate against node's deflate --------------------------------------
{
  const samples = [
    Buffer.alloc(0),
    Buffer.from('a'),
    Buffer.from('hello hello hello hello hello world '.repeat(200)),
    Buffer.from(Array.from({ length: 70000 }, () => Math.floor(rnd() * 256))),
    Buffer.from(Array.from({ length: 50000 }, () => 'ETAOIN SHRDLU'[Math.floor(rnd() * 13)]).join(''))
  ];
  for (const s of samples) {
    for (const o of [{ level: 0 }, { level: 1 }, { level: 9 }, { strategy: zlib.constants.Z_FIXED }, { strategy: zlib.constants.Z_HUFFMAN_ONLY }]) {
      const raw = zlib.deflateRawSync(s, o);
      eq(Buffer.from(M.inflateRaw(raw, 0, false)), s, `inflateRaw ${s.length} ${JSON.stringify(o)}`);
      const z = zlib.deflateSync(s, o);
      eq(Buffer.from(M.inflateZlib(z, false)), s, `inflateZlib ${s.length}`);
    }
  }
  // Cut short: an error, or what was decoded with `partial`.
  const big = Buffer.from('The quick brown fox. '.repeat(500));
  const raw = zlib.deflateRawSync(big);
  throwsMsg(() => M.inflateRaw(raw.subarray(0, raw.length >> 1), 0, false), /cut short|bad/, 'cut deflate refused');
  const part = Buffer.from(M.inflateRaw(raw.subarray(0, raw.length >> 1), 0, true));
  ok(part.length > 0 && big.subarray(0, part.length).equals(part), 'partial inflate is a true prefix');
  // Random bytes: an Error, never anything else.
  for (let k = 0; k < 300; k++) {
    const b = Uint8Array.from({ length: 1 + Math.floor(rnd() * 300) }, () => Math.floor(rnd() * 256));
    try { M.inflateRaw(b, 0, false); } catch (e) { assert(e instanceof Error); }
    checks++;
  }
}

// --- zip writer (test only) ------------------------------------------------
function makeZip(files, opts) {
  opts = opts || {};
  const locals = [], central = [];
  let off = 0;
  for (const [name, content, method0] of files) {
    const data = typeof content === 'string' ? Buffer.from(content, 'utf8') : Buffer.from(content);
    const method = method0 !== undefined ? method0 : (name === 'mimetype' ? 0 : 8);
    const comp = method === 8 ? zlib.deflateRawSync(data) : data;
    const nm = Buffer.from(name, 'utf8');
    const crc = zlib.crc32(data);
    const flags = (opts.encrypt === name ? 1 : 0) | 0x800;
    const lh = Buffer.alloc(30);
    lh.writeUInt32LE(0x04034b50, 0); lh.writeUInt16LE(20, 4); lh.writeUInt16LE(flags, 6); lh.writeUInt16LE(method, 8);
    lh.writeUInt32LE(crc, 14); lh.writeUInt32LE(comp.length, 18); lh.writeUInt32LE(data.length, 22);
    lh.writeUInt16LE(nm.length, 26); lh.writeUInt16LE(0, 28);
    const ch = Buffer.alloc(46);
    ch.writeUInt32LE(0x02014b50, 0); ch.writeUInt16LE(20, 4); ch.writeUInt16LE(20, 6); ch.writeUInt16LE(flags, 8);
    ch.writeUInt16LE(method, 10); ch.writeUInt32LE(crc, 16); ch.writeUInt32LE(comp.length, 20);
    ch.writeUInt32LE(data.length, 24); ch.writeUInt16LE(nm.length, 28); ch.writeUInt32LE(off, 42);
    locals.push(lh, nm, comp);
    central.push(ch, nm);
    off += 30 + nm.length + comp.length;
  }
  const cd = Buffer.concat(central);
  const e = Buffer.alloc(22);
  e.writeUInt32LE(0x06054b50, 0); e.writeUInt16LE(files.length, 8); e.writeUInt16LE(files.length, 10);
  e.writeUInt32LE(cd.length, 12); e.writeUInt32LE(off, 16);
  return new Uint8Array(Buffer.concat([...locals, cd, e]));
}

{
  const z = M.unzip(makeZip([['a.txt', 'alpha'], ['dir/b.txt', 'beta '.repeat(100)], ['c.bin', Buffer.from([0, 1, 2]), 0]]));
  eq(z.names().sort(), ['a.txt', 'c.bin', 'dir/b.txt'], 'zip names');
  eq(z.text('a.txt'), 'alpha', 'zip deflated entry');
  eq(z.text('DIR/B.TXT'), 'beta '.repeat(100), 'zip name case-insensitive');
  eq(Array.from(z.read('c.bin')), [0, 1, 2], 'zip stored entry');
  throwsMsg(() => z.read('nope'), /missing/, 'missing entry');
  throwsMsg(() => M.unzip(enc('not a zip at all')), /not a zip/, 'not a zip');
  const ez = M.unzip(makeZip([['x', 'secret']], { encrypt: 'x' }));
  throwsMsg(() => ez.read('x'), /encrypted/, 'encrypted entry');
}

// --- markup ---------------------------------------------------------------
{
  eq(M.decodeEntities('a &amp; b &lt;c&gt; &#8212; &#x2019; &eacute; &Uuml; &nbsp;&bogus;'), 'a & b <c> \u2014 \u2019 \u00E9 \u00DC \u00A0', 'entities');
  const t = M.parseMarkup('<?xml version="1.0"?><!DOCTYPE html [<!ENTITY x "y">]><html xmlns:epub="e"><body>' +
    '<p class="a" id=\'q\'>One<br/>two<img src="x.png" alt="pic">three</p><!-- c --><script>if (a<b) {}</script>' +
    '<opf:item href="a b.xhtml" /><p>x < y</p></body></html>');
  const ps = [];
  (function walk(n) { if (n.name === 'p') ps.push(n); (n.children || []).forEach(walk); })(t);
  eq(ps.length, 2, 'two paragraphs');
  eq(ps[0].attrs, { class: 'a', id: 'q' }, 'attributes');
  eq(ps[0].children.map((c) => c.text !== undefined ? c.text : c.name), ['One', 'br', 'two', 'img', 'three'], 'void elements');
  eq(ps[1].children[0].text, 'x < y', 'stray < kept as text');
  eq(M.resolveHref('OEBPS/text/', '../css/../ch%201.xhtml#s2'), { file: 'OEBPS/ch 1.xhtml', frag: 's2' }, 'href resolve');
  eq(M.resolveHref('OEBPS/', '#top'), { file: null, frag: 'top' }, 'fragment only');
}

// --- characters and wrapping ------------------------------------------------
{
  const c = new M.Cleaner();
  eq(c.clean('\u201CCaf\u00E9 na\u00EFve\u201D\u2014she said; \u2018ok\u2019\u2026 50% [sic] \uFB01ne \u00BD #1 * _x_'),
    '"Cafe naive" - she said, \'ok\'... 50 percent (sic) fine 1/2 1 x', 'mapped and dropped');
  const mapped = Object.fromEntries(c.mapped.entries());
  eq(mapped['\u00E9'], { to: 'e', n: 1 }, 'accent mapped and counted');
  eq(mapped[';'], { to: ',', n: 1 }, 'semicolon to comma');
  eq(Object.fromEntries(c.dropped.entries()), { '#': { to: '', n: 1 }, '*': { to: '', n: 1 }, '_': { to: '', n: 2 } }, 'dropped counted');
  const out = c.clean('\u4E2D\u6587 \u00AD\u200B ok');
  eq(out, 'ok', 'CJK dropped, invisible silent');
  ok(!c.dropped.has('\u00AD') && c.dropped.get('\u4E2D').n === 1, 'invisible not reported, CJK reported');
  // Every character the cleaner gives is one Morse can send (or a space).
  const every = Array.from({ length: 0x3000 }, (_, i) => String.fromCodePoint(i)).join('');
  ok(Array.from(new M.Cleaner().clean(every)).every((ch) => ch === ' ' || M.sendable(ch)), 'cleaner output always sendable');

  eq(M.build({ title: '', author: '', notes: [], items: [{ kind: 'chapter', title: 'Book IV. Mr. Smith? Yes! "Go." 3.5 Last.' }] }, { title: false }).text,
    '# Book IV: Mr Smith Yes "Go" 3.5 Last.\n', 'title marks that would end a sentence on the radio');
  eq(M.wrap('aa bb cc dd', 5), ['aa bb', 'cc dd'], 'wrap');
  eq(M.wrap('one two chapter three', 8), ['one two chapter', 'three'], '"chapter" never starts a line');
  eq(M.wrap('Chapters of history', 40), ['_Chapters of history'], 'paragraph opening with "Chapter" guarded');
  eq(M.wrap('x ' + 'y'.repeat(30), 10), ['x', 'y'.repeat(30)], 'long word on its own line');
}

// --- timing -------------------------------------------------------------------
{
  near(M.morseSeconds('PARIS ', 20, 20), 3.0, 1e-9, 'PARIS at 20 WPM');
  near(M.morseSeconds('PARIS PARIS', 10, 10), 12.0, 1e-9, 'two PARIS at 10 WPM');
  // Farnsworth 20/10 (as crates/cw sidetone's test): 6 s.
  near(M.morseSeconds('paris', 10, 20), 6.0, 1e-9, 'Farnsworth 20/10');
  // E = 1 dit + word gap 7 = 8 dits; unsendable characters add nothing.
  near(M.morseSeconds('E', 12, 12), 8 * 0.1, 1e-9, 'E');
  near(M.morseSeconds('#E_ ', 12, 12), 8 * 0.1, 1e-9, 'unsendable skipped');
  near(M.morseSeconds('', 20), 0, 0, 'empty');
  eq([M.fmtTime(30), M.fmtTime(600), M.fmtTime(3 * 3600 + 5 * 60)], ['30 s', '10 min', '3 h 05 min'], 'time text');
}

// Rules book.rs depends on, checked on any output.
function radioRules(text, what) {
  ok(/^[\x20-\x7E\n]*$/.test(text), what + ': ASCII only');
  const lines = text.split('\n');
  for (const l of lines) {
    if (l.startsWith('#')) {
      ok(/^# \S/.test(l), what + ': heading form ' + l);
      ok(!/[.?!]+["')]* /.test(l), what + ': a heading is one sentence on the radio: ' + l);
      continue;
    }
    ok(!/^chapter/i.test(l), what + ': no line starts with CHAPTER: ' + l);
    ok(!/^\s/.test(l), what + ': no indentation');
    ok(Array.from(l).every((c, i) => c === ' ' || M.sendable(c) || (c === '_' && i === 0)), what + ': sendable: ' + l);
  }
  ok(text.endsWith('\n') && !text.endsWith('\n\n'), what + ': one final newline');
  ok(!/\n\n\n/.test(text), what + ': at most one blank line');
}

// --- EPUB 3 sample (the golden file) --------------------------------------------
const NAV = `<?xml version="1.0" encoding="utf-8"?>
<html xmlns="http://www.w3.org/1999/xhtml" xmlns:epub="http://www.idpf.org/2007/ops"><head><title>Contents</title></head>
<body><nav epub:type="toc" id="toc"><h1>Contents</h1><ol>
<li><a href="text/ch1.xhtml">Chapter 1. The Harbour</a></li>
<li><a href="text/ch1.xhtml#c2">Chapter 2. The Storm</a></li>
<li><span>Part Two</span><ol><li><a href="text/ch3.xhtml">III</a></li></ol></li>
<li><a href="text/pgfooter.xhtml">THE FULL LICENSE</a></li>
</ol></nav><nav epub:type="landmarks"><ol><li><a href="text/ch1.xhtml">Start</a></li></ol></nav></body></html>`;
const CH1 = `<?xml version="1.0" encoding="utf-8"?><!DOCTYPE html>
<html xmlns="http://www.w3.org/1999/xhtml" xmlns:epub="http://www.idpf.org/2007/ops"><head><title>x</title><style>p{}</style></head><body>
<section><h2>CHAPTER 1.</h2><h3>The Harbour.</h3>
<p>It was a calm night at the quay; the boats rocked\u2014slowly\u2014in the swell.<a epub:type="noteref" href="#n1">1</a> \u201CDo you hear it?\u201D asked Ann.</p>
<p>&#8220;No,&#8221; said Tom &mdash; and the caf&eacute; closed&hellip; at ten.</p>
<p>* * *</p>
<p>The chapter ended quietly, and the next chapter began with weather.</p>
<aside epub:type="footnote" id="n1"><p>A footnote that is never sent.</p></aside>
</section>
<section id="c2"><h2>Chapter 2. The Storm</h2>
<p>Chapter and verse were read aloud as the storm came in. Wind: 40 knots @ 2 am!</p>
<div><span>Rain</span> fell <i>hard</i>.<br/>Then it stopped.</div>
</section></body></html>`;
const CH3 = `<html><body><h1>CHAPTER III. HOME AGAIN</h1><p>They came home. The end.</p></body></html>`;
const PGHEAD = `<html><body><section id="pg-header"><p>The Project Gutenberg eBook of Test, by Nobody</p>
<p>This ebook is for the use of anyone anywhere.</p><div>*** START OF THE PROJECT GUTENBERG EBOOK TEST ***</div></section></body></html>`;
const PGFOOT = `<html><body><section id="pg-footer"><div>*** END OF THE PROJECT GUTENBERG EBOOK TEST ***</div>
<h2>THE FULL PROJECT GUTENBERG LICENSE</h2><p>Licence text that the radio never needs.</p></section></body></html>`;
const OPF = `<?xml version="1.0" encoding="UTF-8"?>
<package xmlns="http://www.idpf.org/2007/opf" version="3.0" unique-identifier="id">
<metadata xmlns:dc="http://purl.org/dc/elements/1.1/"><dc:title>The Quiet Harbour</dc:title><dc:creator>A. N. Author</dc:creator></metadata>
<manifest>
<item id="nav" href="nav.xhtml" media-type="application/xhtml+xml" properties="nav"/>
<item id="cover" href="text/cover.xhtml" media-type="application/xhtml+xml"/>
<item id="pgh" href="text/pgheader.xhtml" media-type="application/xhtml+xml"/>
<item id="c1" href="text/ch1.xhtml" media-type="application/xhtml+xml"/>
<item id="c3" href="text/ch3.xhtml" media-type="application/xhtml+xml"/>
<item id="pgf" href="text/pgfooter.xhtml" media-type="application/xhtml+xml"/>
<item id="img" href="img/cover.jpg" media-type="image/jpeg"/>
</manifest>
<spine><itemref idref="cover" linear="no"/><itemref idref="pgh"/><itemref idref="nav"/><itemref idref="c1"/><itemref idref="img"/><itemref idref="c3"/><itemref idref="pgf"/></spine>
</package>`;
const CONTAINER = `<?xml version="1.0"?><container version="1.0" xmlns="urn:oasis:names:tc:opendocument:xmlns:container">
<rootfiles><rootfile full-path="OEBPS/content.opf" media-type="application/oebps-package+xml"/></rootfiles></container>`;
function sampleEpub(extra) {
  return makeZip([
    ['mimetype', 'application/epub+zip'],
    ['META-INF/container.xml', CONTAINER],
    ['OEBPS/content.opf', OPF],
    ['OEBPS/nav.xhtml', NAV],
    ['OEBPS/text/cover.xhtml', '<html><body><p>COVER PAGE</p></body></html>'],
    ['OEBPS/text/pgheader.xhtml', PGHEAD],
    ['OEBPS/text/ch1.xhtml', CH1],
    ['OEBPS/text/ch3.xhtml', CH3],
    ['OEBPS/text/pgfooter.xhtml', PGFOOT],
    ['OEBPS/img/cover.jpg', Buffer.from([0xFF, 0xD8, 0xFF])]
  ].concat(extra || []));
}

const GOLDEN = path.join(__dirname, 'morsebook_sample.txt');
{
  const r = M.convert(sampleEpub(), 'quiet.epub', { width: 60, wpm: 20 });
  eq(r.kind, 'epub', 'kind');
  if (process.argv.includes('--write')) fs.writeFileSync(GOLDEN, r.text);
  const want = fs.readFileSync(GOLDEN, 'utf8').replace(/\r\n/g, '\n');
  eq(r.text, want, 'sample EPUB matches morsebook_sample.txt');
  radioRules(r.text, 'epub3');
  eq(r.title, 'The Quiet Harbour', 'title');
  eq(r.author, 'A. N. Author', 'author');
  // Chapters: 1 and 2 (2 by fragment in the same file), III from under a
  // label-only "Part Two", renamed from its heading; the licence chapter
  // goes with the Gutenberg footer.
  eq(r.chapters.map((c) => [c.n, c.title]), [[0, '(before the first chapter)'], [1, 'Chapter 1: The Harbour'], [2, 'Chapter 2: The Storm'], [3, 'CHAPTER III: HOME AGAIN']], 'chapter list');
  ok(!/COVER PAGE|Gutenberg|footnote|Contents|Licence|LICENSE/i.test(r.text), 'cover (linear=no), nav, header, footnote, licence left out');
  ok(!/CHAPTER 1\.\n|The Harbour\.\n/.test(r.text.replace(/^# .*$/mg, '')), 'headings repeating the TOC title dropped');
  ok(/^_Chapter and verse/m.test(r.text), 'body paragraph opening with "Chapter" guarded');
  ok(/the next chapter began/.test(r.text), '"chapter" kept on the line before');
  ok(/"Do you hear it\?" asked Ann\./.test(r.text) && /the cafe closed\.\.\. at ten\./.test(r.text), 'quotes, accent and ellipsis mapped');
  ok(/Wind: 40 knots @ 2 am!/.test(r.text), 'sendable punctuation kept');
  ok(/Rain fell hard\. Then it stopped\./.test(r.text), 'inline elements and br joined');
  ok(r.text.split('\n').every((l) => l.length <= 60 || !l.includes(' ')), 'width 60 kept');
  ok(r.notes.some((n) => /Gutenberg header and licence removed/.test(n)), 'Gutenberg note');
  eq(r.dropped.map((d) => d.ch).sort(), ['*'], 'only * dropped');
  ok(r.mapped.some((m) => m.ch === '\u2014' && m.n === 3), 'em dashes counted');
  const total = r.chapters.reduce((s, c) => s + c.seconds, 0);
  near(r.seconds, total, 1e-9, 'total is the sum of the chapters');
  near(r.seconds, M.morseSeconds(r.text.replace(/^# /mg, '').replace(/^_/mg, ''), 20, 20), 2, 'total about the whole text');
  // Slower speed takes longer, in proportion.
  const r10 = M.convert(sampleEpub(), 'quiet.epub', { width: 60, wpm: 10 });
  near(r10.seconds, 2 * r.seconds, 1e-6, '10 WPM twice as long as 20');
  // Gutenberg kept on request.
  const keep = M.convert(sampleEpub(), 'q.epub', { gutenberg: false });
  ok(/START OF THE PROJECT GUTENBERG/.test(keep.text) && keep.chapters.length === 5, 'Gutenberg kept when asked');
  // Converting the output again gives the same text (already in the radio's form).
  const again = M.convert(enc(r.text), 'QUIET.TXT', { width: 60, title: false });
  eq(again.text, r.text, 'output read back as text gives the same book');
  eq(M.fileName(r.title), 'THEQUIET.TXT', 'card file name');
}

// --- EPUB 2 with NCX, OPF in a subfolder, a wrapper entry, encoded names ---
{
  const opf = `<package xmlns="http://www.idpf.org/2007/opf" version="2.0"><metadata><dc:title xmlns:dc="x">Two</dc:title></metadata>
<manifest><item id="ncx" href="toc.ncx" media-type="application/x-dtbncx+xml"/>
<item id="a" href="Text/Part%20One.html" media-type="application/xhtml+xml"/>
<item id="b" href="Text/b.html" media-type="application/xhtml+xml"/></manifest>
<spine toc="ncx"><itemref idref="a"/><itemref idref="b"/></spine></package>`;
  const ncx = `<?xml version="1.0"?><ncx xmlns="http://www.daisy.org/z3986/2005/ncx/"><navMap>
<navPoint id="w"><navLabel><text>Two</text></navLabel><content src="Text/Part%20One.html"/>
<navPoint id="p1"><navLabel><text>First</text></navLabel><content src="Text/Part%20One.html#one"/></navPoint>
<navPoint id="p2"><navLabel><text>Second</text></navLabel><content src="Text/b.html"/></navPoint>
<navPoint id="p3"><navLabel><text>Lost anchor</text></navLabel><content src="Text/b.html#nowhere"/></navPoint>
</navPoint></navMap></ncx>`;
  const z = makeZip([
    ['META-INF/container.xml', '<container><rootfiles><rootfile full-path="book/OPS/pkg.opf"/></rootfiles></container>'],
    ['book/OPS/pkg.opf', opf], ['book/OPS/toc.ncx', ncx],
    ['book/OPS/Text/Part One.html', '<html><body><p>Front words.</p><h1 id="one">First</h1><p>Alpha text.</p></body></html>'],
    ['book/OPS/Text/b.html', '<html><body><p>Beta text.</p></body></html>']
  ]);
  const r = M.convert(z, 'two.epub', {});
  radioRules(r.text, 'epub2');
  eq(r.chapters.map((c) => c.title), ['(before the first chapter)', 'First', 'Second', 'Lost anchor'], 'NCX chapters under a wrapper');
  ok(/^Two\n\nFront words\.\n\n# First\n\nAlpha text\.\n\n# Second\n\n# Lost anchor\n\nBeta text\.\n$/.test(r.text), 'NCX book text:\n' + r.text);
}

// --- EPUB without a TOC: headings make the chapters ---
{
  const z = makeZip([
    ['META-INF/container.xml', '<container><rootfiles><rootfile full-path="c.opf"/></rootfiles></container>'],
    ['c.opf', '<package><metadata/><manifest><item id="x" href="x.xhtml" media-type="application/xhtml+xml"/></manifest><spine><itemref idref="x"/></spine></package>'],
    ['x.xhtml', '<html><body><h1>Book</h1><h2>Chapter One</h2><h3>Morning</h3><p>Text one.</p><h2>Chapter Two</h2><p>Text two.</p></body></html>']
  ]);
  const r = M.convert(z, 'x.epub', { title: false });
  eq(r.chapters.map((c) => c.title), ['(before the first chapter)', 'Chapter One Morning', 'Chapter Two'], 'lone h1 is a title, h2 chapters');
  ok(/^Book\n\n# Chapter One Morning\n/.test(r.text), 'lone h1 kept as text');
  const z2 = makeZip([
    ['META-INF/container.xml', '<container><rootfiles><rootfile full-path="c.opf"/></rootfiles></container>'],
    ['c.opf', '<package><metadata/><manifest><item id="x" href="x.xhtml" media-type="application/xhtml+xml"/></manifest><spine><itemref idref="x"/></spine></package>'],
    ['x.xhtml', '<html><body><h2>Chapter One</h2><h3>Morning</h3><p>Text one.</p><h2>Chapter Two</h2><p>Text two.</p></body></html>']
  ]);
  const r2 = M.convert(z2, 'x.epub', { title: false });
  eq(r2.chapters.map((c) => c.title), ['Chapter One Morning', 'Chapter Two'], 'h2 chapters, sub-heading joined');
  radioRules(r2.text, 'no-toc');
}

// --- EPUB errors ---
{
  throwsMsg(() => M.convert(makeZip([['a.txt', 'x']]), 'a.epub'), /not an EPUB/, 'zip without container');
  throwsMsg(() => M.convert(sampleEpub([['META-INF/encryption.xml',
    '<encryption><EncryptedData><CipherData><CipherReference URI="OEBPS/text/ch1.xhtml"/></CipherData></EncryptedData></encryption>']]), 'd.epub'),
  /DRM/, 'DRM refused');
  // Obfuscated fonts only: still read.
  const fontOnly = sampleEpub([['META-INF/encryption.xml', '<encryption><CipherReference URI="OEBPS/fonts/f.otf"/></encryption>']]);
  ok(M.convert(fontOnly, 'f.epub').chapters.length === 4, 'font obfuscation is fine');
  // Every cut and many flipped bytes: a book or an Error, never a crash of another kind.
  const good = sampleEpub();
  for (let cut = 0; cut < good.length; cut += 97) {
    try { M.convert(good.subarray(0, cut), 'cut.epub'); } catch (e) { assert(e instanceof Error, 'cut ' + cut); }
    checks++;
  }
  for (let k = 0; k < 400; k++) {
    const b = Uint8Array.from(good);
    b[Math.floor(rnd() * b.length)] ^= 1 << Math.floor(rnd() * 8);
    try { radioRules(M.convert(b, 'f.epub').text, 'flipped'); } catch (e) { assert(e instanceof Error && !(e instanceof assert.AssertionError), e.stack); }
    checks++;
  }
}

// --- PDF writer (test only) ---------------------------------------------------------
// objs: array of strings or {dict, stream} (dict text without << >>).
function makePdf(objs, rootNum, opts) {
  opts = opts || {};
  const parts = [Buffer.from('%PDF-1.5\n%\xE2\xE3\xCF\xD3\n', 'latin1')];
  let off = parts[0].length;
  const xref = [];
  objs.forEach((o, i) => {
    if (o === null) { xref.push(-1); return; }
    xref.push(off);
    let b;
    if (typeof o === 'string') b = Buffer.from(`${i + 1} 0 obj\n${o}\nendobj\n`, 'latin1');
    else {
      const data = Buffer.isBuffer(o.stream) ? o.stream : Buffer.from(o.stream, 'latin1');
      b = Buffer.concat([Buffer.from(`${i + 1} 0 obj\n<< ${o.dict} /Length ${data.length} >>\nstream\n`, 'latin1'), data,
        Buffer.from('\nendstream\nendobj\n', 'latin1')]);
    }
    parts.push(b);
    off += b.length;
  });
  let x = `xref\n0 ${objs.length + 1}\n0000000000 65535 f \n`;
  xref.forEach((o) => { x += o < 0 ? '0000000000 65535 f \n' : String(o).padStart(10, '0') + ' 00000 n \n'; });
  x += `trailer\n<< /Size ${objs.length + 1} /Root ${rootNum} 0 R ${opts.trailer || ''} >>\nstartxref\n${off}\n%%EOF\n`;
  parts.push(Buffer.from(x, 'latin1'));
  return new Uint8Array(Buffer.concat(parts));
}
const pdfLit = (s) => '(' + s.replace(/[\\()]/g, '\\$&') + ')';

// PDF 1: plain content, WinAnsi Helvetica with widths, outline, Info,
// page numbers, hyphenation, kerning, paragraph gaps and indents.
function pdfOne() {
  const W = Array.from({ length: 224 }, (_, i) => (i + 32 === 32 ? 278 : 556)).join(' ');
  const line = (x, y, s) => `BT /F1 12 Tf ${x} ${y} Td ${pdfLit(s)} Tj ET\n`;
  const p1 = line(300, 750, '1') +
    line(72, 700, 'CHAPTER I.') +
    line(72, 670, 'It was a dark and stormy night; the rain fell in tor-') +
    line(72, 656, 'rents, except at occasional intervals.') +
    line(90, 642, 'A new paragraph starts indented here and runs to the') +
    line(72, 628, 'margin of the page.') +
    `BT /F1 12 Tf 72 600 Td [(K)120(erned) -300 (words) -250 (here)] TJ ET\n` +
    `BT /F1 12 Tf 72 586 Td (Don\\222t stop.) Tj 0 -14 Td (Next line) Tj ( joined.) Tj ET\n` +
    line(300, 40, '2');
  const p2 = line(300, 750, '3') +
    line(72, 700, 'CHAPTER II.') +
    `BT /F1 12 Tf 14 TL 72 670 Td (The second chapter) Tj T* (has two lines.) Tj ET\n` +
    `q 1 0 0 1 0 -100 cm BT /F1 12 Tf 72 640 Td (Moved by the cm matrix.) Tj ET Q\n` +
    line(300, 40, 'iv');
  return makePdf([
    '<< /Type /Catalog /Pages 2 0 R /Outlines 7 0 R >>',
    '<< /Type /Pages /Kids [3 0 R 4 0 R] /Count 2 /Resources << /Font << /F1 5 0 R >> >> >>',
    '<< /Type /Page /Parent 2 0 R /Contents 10 0 R >>',
    '<< /Type /Page /Parent 2 0 R /Contents 11 0 R >>',
    `<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica /Encoding /WinAnsiEncoding /FirstChar 32 /LastChar 255 /Widths [${W}] >>`,
    '<< /Title (A PDF Book) /Author <FEFF00C9006D0069006C0065> >>',
    '<< /Type /Outlines /First 8 0 R /Last 9 0 R /Count 2 >>',
    '<< /Title (CHAPTER I. The Night) /Parent 7 0 R /Next 9 0 R /Dest [3 0 R /XYZ 0 792 0] >>',
    '<< /Title <FEFF004300480041005000540045005200200049004900> /Parent 7 0 R /Prev 8 0 R /A << /S /GoTo /D (second) >> >>',
    { dict: '', stream: p1 },
    { dict: '', stream: p2 },
    '<< /Names [(first) [3 0 R /Fit] (second) [4 0 R /Fit]] >>'
  ].map((o, i) => (i === 0 ? '<< /Type /Catalog /Pages 2 0 R /Outlines 7 0 R /Names << /Dests 12 0 R >> >>' : o)), 1, { trailer: '/Info 6 0 R' });
}
{
  const r = M.convert(pdfOne(), 'one.pdf', { width: 72 });
  eq(r.kind, 'pdf', 'pdf kind');
  radioRules(r.text, 'pdf1');
  eq(r.title, 'A PDF Book', 'pdf title');
  eq(r.author, 'Emile', 'UTF-16 author, accent mapped');
  eq(r.chapters.map((c) => c.title), ['(before the first chapter)', 'CHAPTER I: The Night', 'CHAPTER II'], 'outline chapters (dest array and named)');
  const body = r.text.replace(/([^\n])\n(?=[^\n])/g, '$1 ');
  ok(/the rain fell in torrents, except at occasional intervals\./.test(body), 'hyphen joined: ' + body);
  ok(/\n\nA new paragraph starts indented here and runs to the margin of the page\.\n/.test(body), 'indent starts a paragraph');
  ok(/Kerned words here/.test(body), 'TJ kerning vs space');
  ok(/Don't stop\./.test(body), 'WinAnsi 0x92 apostrophe');
  ok(/Next line joined\./.test(body), 'Tj after Tj on one line');
  ok(/The second chapter has two lines\./.test(body), 'T* with TL');
  ok(/Moved by the cm matrix\./.test(body), 'cm applied');
  ok(!/^(1|2|3|iv)$/m.test(body), 'page numbers removed');
  ok(!/^CHAPTER I\.$/m.test(body), 'heading repeating the outline title dropped');
  ok(r.notes.some((n) => /page numbers removed: 4/.test(n)), 'page number note');
}

// PDF 2: compressed object stream, Type0 font with a ToUnicode CMap
// (bfchar + bfrange, 2-byte codes), a Form XObject, ASCII85 content, no
// outline: chapters from "Chapter" lines.
function pdfTwo() {
  // Codes: 0x0001.. map to letters by a bfrange; 0x0100 is a space.
  const cmap = `/CIDInit /ProcSet findresource begin 12 dict begin begincmap
1 begincodespacerange <0000> <FFFF> endcodespacerange
1 beginbfchar <0100> <0020> endbfchar
2 beginbfrange <0001> <001A> <0041> <0021> <003A> <0061> endbfrange
1 beginbfrange <0040> <0042> [<002E> <2019> <004300480041005000540045005200200031>] endbfrange
endcmap CMapName currentdict /CMap defineresource pop end end`;
  const code = (s) => '<' + Array.from(s).map((ch) => {
    if (ch === ' ') return '0100';
    if (ch === '.') return '0040';
    if (ch === '\u2019') return '0041';
    const c = ch.charCodeAt(0);
    return (c >= 97 ? c - 97 + 0x21 : c - 65 + 1).toString(16).padStart(4, '0');
  }).join('') + '>';
  const content = `BT /F2 11 Tf 72 700 Td <0042> Tj ET\nBT /F2 11 Tf 72 670 Td ${code('Hello there')} Tj 0 -13 Td ${code('it\u2019s me.')} Tj ET\n/X1 Do\n`;
  const a85 = zlib.deflateSync(Buffer.from(content, 'latin1'));
  const form = 'BT /F2 11 Tf 72 600 Td ' + code('Inside a form.') + ' Tj ET';
  const inner = [
    '<< /Type /Page /Parent 3 0 R /Contents 5 0 R /Resources << /Font << /F2 6 0 R >> /XObject << /X1 9 0 R >> >> >>',
    '<< /Type /Pages /Kids [2 0 R] /Count 1 >>'
  ];
  let hdr = '', body = '';
  inner.forEach((o, i) => { hdr += `${i + 2} ${body.length} `; body += o + '\n'; });
  const objstm = zlib.deflateSync(Buffer.from(hdr + body, 'latin1'));
  return makePdf([
    '<< /Type /Catalog /Pages 3 0 R >>',
    null, null,
    { dict: `/Type /ObjStm /N 2 /First ${hdr.length} /Filter /FlateDecode`, stream: objstm },
    { dict: '/Filter [/ASCIIHexDecode /FlateDecode]', stream: a85.toString('hex').toUpperCase() + '>' },
    '<< /Type /Font /Subtype /Type0 /BaseFont /X /Encoding /Identity-H /DescendantFonts [7 0 R] /ToUnicode 8 0 R >>',
    '<< /Type /Font /Subtype /CIDFontType2 /DW 500 /W [1 [600 600] 256 [250]] >>',
    { dict: '', stream: cmap },
    { dict: '/Type /XObject /Subtype /Form /BBox [0 0 600 800] /Matrix [1 0 0 1 0 -20] /Filter /FlateDecode', stream: zlib.deflateSync(Buffer.from(form, 'latin1')) }
  ], 1);
}
{
  // Objects 2 and 3 live only in the object stream.
  const r = M.convert(pdfTwo(), 'two.pdf', {});
  radioRules(r.text, 'pdf2');
  eq(r.chapters.map((c) => c.title), ['CHAPTER 1'], 'chapter from a "CHAPTER 1" line (bfrange array)');
  ok(/Hello there it's me\./.test(r.text.replace(/\n/g, ' ')), 'ToUnicode text: ' + r.text);
  ok(/Inside a form\./.test(r.text), 'form XObject text');
  ok(r.notes.some((n) => /no PDF outline/.test(n)), 'no-outline note');
  const cm = M.parseCMap('1 beginbfrange <0010> <0012> <00410042> endbfrange');
  eq([cm.map.get(16), cm.map.get(18)], ['AB', 'AD'], 'bfrange increments the last unit');
  // ASCII85 against an encoder written here from the PDF reference's rule
  // (4 bytes as a base-85 number, '!' = 0, 'z' for four zeros, a short last group).
  const a85 = (b) => {
    let out = '<~';
    for (let i = 0; i < b.length; i += 4) {
      const g = b.subarray(i, i + 4), n = g.length;
      const full = Buffer.concat([g, Buffer.alloc(4 - n)]);
      let v = full.readUInt32BE(0);
      if (n === 4 && v === 0) { out += 'z'; continue; }
      const d = [];
      for (let k = 0; k < 5; k++) { d.unshift(String.fromCharCode(33 + v % 85)); v = Math.floor(v / 85); }
      out += d.join('').slice(0, n + 1);
    }
    return Buffer.from(out + '~>', 'latin1');
  };
  for (let k = 0; k < 50; k++) {
    const b = Buffer.from(Array.from({ length: Math.floor(rnd() * 40) }, () => (rnd() < 0.3 ? 0 : Math.floor(rnd() * 256))));
    eq(Buffer.from(M.ascii85(a85(b))), b, 'ASCII85 round trip ' + b.length);
  }
}

// PDF errors.
{
  throwsMsg(() => M.convert(makePdf(['<< /Type /Catalog /Pages 2 0 R >>', '<< /Type /Pages /Kids [] >>'], 1, { trailer: '/Encrypt 3 0 R' }), 'e.pdf'), /encrypted/, 'encrypted PDF');
  throwsMsg(() => M.convert(makePdf(['<< /Type /Catalog /Pages 2 0 R >>', '<< /Type /Pages /Kids [] >>'], 1), 'e.pdf'), /no pages/, 'no pages');
  const scanned = M.convert(makePdf(['<< /Type /Catalog /Pages 2 0 R >>', '<< /Type /Pages /Kids [3 0 R] >>', '<< /Type /Page /Contents 4 0 R >>',
    { dict: '', stream: 'q 100 0 0 100 0 0 cm BI /W 1 /H 1 /BPC 8 /CS /G ID \x00EI Q' }], 1), 's.pdf');
  ok(scanned.notes.some((n) => /scanned/.test(n)) && scanned.chapters.length === 0, 'no text: scanned note');
  const good = pdfOne();
  for (let cut = 0; cut < good.length; cut += 53) {
    try { radioRules(M.convert(good.subarray(0, cut), 'c.pdf').text, 'pdf cut'); } catch (e) { assert(e instanceof Error && !(e instanceof assert.AssertionError), e.stack); }
    checks++;
  }
  for (let k = 0; k < 400; k++) {
    const b = Uint8Array.from(k & 1 ? good : pdfTwo());
    for (let j = 0; j < 3; j++) b[Math.floor(rnd() * b.length)] = Math.floor(rnd() * 256);
    try { radioRules(M.convert(b, 'f.pdf').text, 'pdf flipped'); } catch (e) { assert(e instanceof Error && !(e instanceof assert.AssertionError), e.stack); }
    checks++;
  }
}

// --- plain text (Gutenberg-style, made up) and HTML ---------------------------------
{
  const txt = 'The Project Gutenberg eBook of A Made-up Tale\r\n\r\nTitle: A Made-up Tale\r\nAuthor: Nobody Real\r\n\r\n' +
    '*** START OF THE PROJECT GUTENBERG EBOOK A MADE-UP TALE ***\r\n\r\n\r\nA MADE-UP TALE\r\n\r\n' +
    'CHAPTER I.\r\nIn which nothing happens.\r\n\r\nThe morning was grey. It stayed grey\r\nall day long.\r\n\r\n' +
    'Chapter and verse.\r\n\r\nCHAPTER II\r\n\r\nThe end came.\r\n\fPrologue\r\nOdd place for a prologue.\r\n' +
    '*** END OF THE PROJECT GUTENBERG EBOOK A MADE-UP TALE ***\r\n\r\nLicence words.\r\n';
  const r = M.convert(enc(txt), 'tale.txt', {});
  radioRules(r.text, 'gutenberg txt');
  eq(r.title, 'A Made-up Tale', 'title from the Gutenberg header');
  eq(r.author, 'Nobody Real', 'author from the Gutenberg header');
  eq(r.chapters.map((c) => c.title), ['(before the first chapter)', 'CHAPTER I.', 'CHAPTER II', 'Prologue'], 'text chapters');
  ok(/^In which nothing happens\.$/m.test(r.text) && /The morning was grey\. It stayed grey all day long\./.test(r.text), 'lines joined');
  ok(/^_Chapter and verse\.$/m.test(r.text), '"Chapter and verse" not a chapter, guarded');
  ok(!/Licence|Gutenberg|START/.test(r.text), 'header and licence gone');
  eq(M.isHeadingLine('Chapter 12: The River'), true, 'heading with a title');
  eq(M.isHeadingLine('Chapter and verse were quoted at length in the long passage.'), false, 'not a heading');
  eq(M.isHeadingLine('LETTER IV'), true, 'letter heading');
  // Windows-1252 bytes (not UTF-8) are read as such.
  const w = M.convert(new Uint8Array([0x93, 0x48, 0x69, 0x94, 0x20, 0x96, 0x20, 0x63, 0x61, 0x66, 0xE9]), 'w.txt', { title: false });
  eq(w.text, '"Hi" - cafe\n', 'Windows-1252 text');
  const h = M.convert(enc('<html><head><title>Page</title></head><body><h1>Part One</h1><p>Hi &amp; bye.</p><h1>Part Two</h1><p>More.</p></body></html>'), 'p.html', {});
  eq(h.text, 'Page\n\n# Part One\n\nHi & bye.\n\n# Part Two\n\nMore.\n', 'HTML file');
  // Random text never breaks the rules.
  const pool = 'aZ09 .,;:!?\'"#*_-\u2014\u201C\u00E9\u4E2D\n\n\f\tchapter CHAPTER Chapter 1 # ';
  for (let k = 0; k < 200; k++) {
    let s = '';
    for (let j = 0; j < 400; j++) s += pool[Math.floor(rnd() * pool.length)];
    radioRules(M.convert(enc(s), 'r.txt', { width: 20 + Math.floor(rnd() * 60) }).text, 'random text');
  }
}

// --- nothing in the page or its script talks to the network ------------------------
{
  for (const f of ['morsebook.js', 'morsebook.html']) {
    const src = fs.readFileSync(path.join(__dirname, '..', f), 'utf8');
    ok(!/fetch\s*\(|XMLHttpRequest|WebSocket|sendBeacon|EventSource|navigator\.share|<link[^>]+href=["']?https?:|src=["']?https?:/i.test(src), f + ' makes no network request');
  }
}

console.log(`morsebook: ${checks} checks passed`);
