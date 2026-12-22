// The pure parts of the Morse book page (web/morsebook.html), testable in
// node (web/test/morsebook.test.js): an EPUB, PDF, HTML or text file turned
// into the plain-text book the radio's Morse audiobook reads
// (crates/morse_trainer/src/book.rs), with a chapter list, a report of the
// characters mapped or dropped, and the sending time at a chosen speed.
// Everything runs in the page; nothing is sent anywhere. MIT, ShackBox's own:
// the inflate is written from RFC 1951, the zip reader from the PKWARE
// APPNOTE layout, the EPUB reader from the EPUB 2/3 container and package
// rules, the PDF reader from the PDF 1.7 reference (ISO 32000-1); no other
// project's code.
//
// The output (what book.rs expects): ASCII only; "# Title" lines start
// chapters; paragraphs wrapped at a set width, a blank line between them;
// no other line starts with "CHAPTER" (book.rs would take it for a chapter
// mark: such a word moves up to the line before, and a paragraph that opens
// with it gets a leading "_", a character the radio skips without a sound).
(function (root) {
  'use strict';

  // ---------------------------------------------------------- inflate
  var LBASE = [3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258];
  var LEXT = [0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0];
  var DBASE = [1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073,
    4097, 6145, 8193, 12289, 16385, 24577];
  var DEXT = [0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13];
  var CLORDER = [16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15];
  var MAX_OUT = 512 * 1024 * 1024;

  function huffman(lengths, n) {
    var count = new Uint16Array(16), offs = new Uint16Array(16), symbol = new Uint16Array(n), i, len;
    for (i = 0; i < n; i++) count[lengths[i]]++;
    count[0] = 0;
    var left = 1;
    for (len = 1; len < 16; len++) {
      left = (left << 1) - count[len];
      if (left < 0) throw new Error('bad deflate data (over-full code)');
    }
    for (len = 1; len < 15; len++) offs[len + 1] = offs[len] + count[len];
    for (i = 0; i < n; i++) if (lengths[i]) symbol[offs[lengths[i]]++] = i;
    return { count: count, symbol: symbol };
  }
  var FIXED = null;
  function fixedTables() {
    if (FIXED) return FIXED;
    var l = new Uint8Array(288), i;
    for (i = 0; i < 144; i++) l[i] = 8;
    for (; i < 256; i++) l[i] = 9;
    for (; i < 280; i++) l[i] = 7;
    for (; i < 288; i++) l[i] = 8;
    var d = new Uint8Array(30).fill(5);
    FIXED = { lit: huffman(l, 288), dist: huffman(d, 30) };
    return FIXED;
  }

  // Raw deflate data from `start`. With `partial`, data cut short gives what
  // was decoded so far instead of an error (some PDF streams end early).
  function inflateRaw(data, start, partial) {
    var pos = start || 0, bitbuf = 0, bitcnt = 0;
    var out = new Uint8Array(Math.max(1024, data.length * 3)), olen = 0;
    function room(n) {
      if (olen + n <= out.length) return;
      if (olen + n > MAX_OUT) throw new Error('deflate data too large');
      var b = new Uint8Array(Math.min(MAX_OUT, Math.max(out.length * 2, olen + n)));
      b.set(out.subarray(0, olen));
      out = b;
    }
    function bits(n) {
      var v = bitbuf;
      while (bitcnt < n) {
        if (pos >= data.length) throw new Error('deflate data cut short');
        v |= data[pos++] << bitcnt;
        bitcnt += 8;
      }
      bitbuf = v >>> n;
      bitcnt -= n;
      return v & ((1 << n) - 1);
    }
    function decode(h) {
      var code = 0, first = 0, index = 0;
      for (var len = 1; len < 16; len++) {
        code |= bits(1);
        var c = h.count[len];
        if (code - c < first) return h.symbol[index + (code - first)];
        index += c;
        first = (first + c) << 1;
        code <<= 1;
      }
      throw new Error('bad deflate code');
    }
    function codes(lit, dist) {
      for (;;) {
        var sym = decode(lit);
        if (sym < 256) {
          room(1);
          out[olen++] = sym;
        } else if (sym === 256) {
          return;
        } else {
          sym -= 257;
          if (sym >= 29) throw new Error('bad deflate length');
          var len = LBASE[sym] + bits(LEXT[sym]);
          var ds = decode(dist);
          if (ds >= 30) throw new Error('bad deflate distance');
          var d = DBASE[ds] + bits(DEXT[ds]);
          if (d > olen) throw new Error('deflate distance too far back');
          room(len);
          for (var k = 0; k < len; k++, olen++) out[olen] = out[olen - d];
        }
      }
    }
    try {
      var last;
      do {
        last = bits(1);
        var type = bits(2);
        if (type === 0) {
          bitbuf = 0;
          bitcnt = 0;
          if (pos + 4 > data.length) throw new Error('deflate data cut short');
          var len = data[pos] | data[pos + 1] << 8, nlen = data[pos + 2] | data[pos + 3] << 8;
          if (len !== (~nlen & 0xFFFF)) throw new Error('bad stored block');
          pos += 4;
          if (pos + len > data.length) throw new Error('deflate data cut short');
          room(len);
          out.set(data.subarray(pos, pos + len), olen);
          olen += len;
          pos += len;
        } else if (type === 1) {
          var f = fixedTables();
          codes(f.lit, f.dist);
        } else if (type === 2) {
          var nl = bits(5) + 257, nd = bits(5) + 1, nc = bits(4) + 4, i;
          if (nl > 286 || nd > 30) throw new Error('bad deflate counts');
          var cl = new Uint8Array(19);
          for (i = 0; i < nc; i++) cl[CLORDER[i]] = bits(3);
          var lc = huffman(cl, 19), l = new Uint8Array(nl + nd), idx = 0;
          while (idx < nl + nd) {
            var s = decode(lc);
            if (s < 16) {
              l[idx++] = s;
            } else {
              var rep, val = 0;
              if (s === 16) {
                if (idx === 0) throw new Error('bad deflate repeat');
                val = l[idx - 1];
                rep = 3 + bits(2);
              } else if (s === 17) rep = 3 + bits(3);
              else rep = 11 + bits(7);
              if (idx + rep > nl + nd) throw new Error('bad deflate lengths');
              while (rep--) l[idx++] = val;
            }
          }
          if (!l[256]) throw new Error('bad deflate (no end code)');
          codes(huffman(l.subarray(0, nl), nl), huffman(l.subarray(nl), nd));
        } else {
          throw new Error('bad deflate block type');
        }
      } while (!last);
    } catch (e) {
      if (!partial || /too large/.test(e.message)) throw e;
    }
    return out.slice(0, olen);
  }

  // zlib wrapper (PDF FlateDecode): header checked, Adler-32 not.
  function inflateZlib(data, partial) {
    if (data.length >= 2 && (data[0] & 0x0F) === 8 && ((data[0] << 8) | data[1]) % 31 === 0) {
      return inflateRaw(data, 2, partial);
    }
    return inflateRaw(data, 0, partial);
  }

  // ---------------------------------------------------------- zip
  function u16(b, p) { return b[p] | b[p + 1] << 8; }
  function u32(b, p) { return (b[p] | b[p + 1] << 8 | b[p + 2] << 16 | b[p + 3] << 24) >>> 0; }

  function utf8(bytes) {
    var s = new TextDecoder('utf-8').decode(bytes);
    return s.charCodeAt(0) === 0xFEFF ? s.slice(1) : s;
  }
  // Text of a file: UTF-8 (or UTF-16 with its BOM); bytes that are not
  // UTF-8 are read as Windows-1252.
  function decodeText(bytes) {
    if (bytes[0] === 0xFF && bytes[1] === 0xFE) return new TextDecoder('utf-16le').decode(bytes.subarray(2));
    if (bytes[0] === 0xFE && bytes[1] === 0xFF) return new TextDecoder('utf-16be').decode(bytes.subarray(2));
    try {
      var s = new TextDecoder('utf-8', { fatal: true }).decode(bytes);
      return s.charCodeAt(0) === 0xFEFF ? s.slice(1) : s;
    } catch (e) {
      // By hand: some TextDecoders read 'windows-1252' as plain Latin-1.
      var out = '';
      for (var i = 0; i < bytes.length; i++) out += winAnsi(bytes[i]);
      return out;
    }
  }

  function unzip(b) {
    var eocd = -1;
    for (var i = b.length - 22; i >= 0 && i >= b.length - 22 - 65535; i--) {
      if (u32(b, i) === 0x06054b50) { eocd = i; break; }
    }
    if (eocd < 0) throw new Error('not a zip file (no end of central directory)');
    var n = u16(b, eocd + 10), off = u32(b, eocd + 16);
    if (off === 0xFFFFFFFF || n === 0xFFFF) throw new Error('zip64 files are not supported');
    var entries = new Map(), p = off;
    for (var k = 0; k < n; k++) {
      if (p + 46 > b.length || u32(b, p) !== 0x02014b50) throw new Error('broken zip central directory');
      var nlen = u16(b, p + 28), xlen = u16(b, p + 30), clen = u16(b, p + 32);
      var e = {
        flags: u16(b, p + 8), method: u16(b, p + 10), csize: u32(b, p + 20), usize: u32(b, p + 24),
        local: u32(b, p + 42), name: utf8(b.subarray(p + 46, p + 46 + nlen))
      };
      entries.set(e.name, e);
      p += 46 + nlen + xlen + clen;
    }
    function find(name) {
      if (entries.has(name)) return entries.get(name);
      var low = name.toLowerCase();
      for (var en of entries.values()) if (en.name.toLowerCase() === low) return en;
      return null;
    }
    return {
      names: function () { return Array.from(entries.keys()); },
      has: function (name) { return !!find(name); },
      read: function (name) {
        var en = find(name);
        if (!en) throw new Error('missing in the zip: ' + name);
        if (en.flags & 1) throw new Error('encrypted zip entry: ' + name);
        var lh = en.local;
        if (lh + 30 > b.length || u32(b, lh) !== 0x04034b50) throw new Error('broken zip entry: ' + name);
        var start = lh + 30 + u16(b, lh + 26) + u16(b, lh + 28);
        if (start + en.csize > b.length) throw new Error('zip entry cut short: ' + name);
        var data = b.subarray(start, start + en.csize);
        if (en.method === 0) return data;
        if (en.method === 8) return inflateRaw(data, 0, false);
        throw new Error('unsupported zip compression ' + en.method + ': ' + name);
      },
      text: function (name) { return decodeText(this.read(name)); }
    };
  }

  // ---------------------------------------------------------- markup
  var VOID = { br: 1, hr: 1, img: 1, meta: 1, link: 1, input: 1, area: 1, base: 1, col: 1, embed: 1, source: 1, wbr: 1, param: 1, track: 1 };
  var NAMED = {
    amp: '&', lt: '<', gt: '>', quot: '"', apos: "'", nbsp: '\u00A0', shy: '\u00AD', mdash: '\u2014', ndash: '\u2013',
    hellip: '\u2026', lsquo: '\u2018', rsquo: '\u2019', sbquo: '\u201A', ldquo: '\u201C', rdquo: '\u201D', bdquo: '\u201E',
    laquo: '\u00AB', raquo: '\u00BB', lsaquo: '\u2039', rsaquo: '\u203A', copy: '\u00A9', reg: '\u00AE', trade: '\u2122',
    deg: '\u00B0', times: '\u00D7', divide: '\u00F7', frac12: '\u00BD', frac14: '\u00BC', frac34: '\u00BE', szlig: '\u00DF',
    aelig: '\u00E6', AElig: '\u00C6', oelig: '\u0153', OElig: '\u0152', oslash: '\u00F8', Oslash: '\u00D8', eth: '\u00F0',
    thorn: '\u00FE', iexcl: '\u00A1', iquest: '\u00BF', sect: '\u00A7', para: '\u00B6', middot: '\u00B7', bull: '\u2022',
    pound: '\u00A3', euro: '\u20AC', cent: '\u00A2', dagger: '\u2020', Dagger: '\u2021', prime: '\u2032', Prime: '\u2033',
    ensp: '\u2002', emsp: '\u2003', thinsp: '\u2009', zwj: '\u200D', zwnj: '\u200C'
  };
  var ACCENTS = { acute: '\u0301', grave: '\u0300', circ: '\u0302', uml: '\u0308', tilde: '\u0303', cedil: '\u0327', ring: '\u030A' };
  function entity(name) {
    if (name[0] === '#') {
      var cp = name[1] === 'x' || name[1] === 'X' ? parseInt(name.slice(2), 16) : parseInt(name.slice(1), 10);
      return cp > 0 && cp <= 0x10FFFF && !(cp >= 0xD800 && cp <= 0xDFFF) ? String.fromCodePoint(cp) : '';
    }
    if (Object.prototype.hasOwnProperty.call(NAMED, name)) return NAMED[name];
    var m = /^([A-Za-z])(acute|grave|circ|uml|tilde|cedil|ring)$/.exec(name);
    return m ? (m[1] + ACCENTS[m[2]]).normalize('NFC') : '';
  }
  function decodeEntities(s) {
    return s.indexOf('&') < 0 ? s : s.replace(/&(#[xX][0-9a-fA-F]+|#[0-9]+|[A-Za-z][A-Za-z0-9]*);/g, function (m, n) { return entity(n); });
  }
  function localName(n) { var c = n.lastIndexOf(':'); return (c >= 0 ? n.slice(c + 1) : n).toLowerCase(); }

  // A forgiving XML/XHTML/HTML reader into a small tree:
  // {name, attrs, children} for elements, {text} for text.
  function parseMarkup(s) {
    var top = { name: '#root', attrs: {}, children: [] }, stack = [top], i = 0, n = s.length;
    function cur() { return stack[stack.length - 1]; }
    function addText(t) {
      if (!t) return;
      var ch = cur().children, last = ch[ch.length - 1];
      if (last && last.text !== undefined) last.text += t; else ch.push({ text: t });
    }
    while (i < n) {
      var lt = s.indexOf('<', i);
      if (lt < 0) lt = n;
      if (lt > i) addText(decodeEntities(s.slice(i, lt)));
      if (lt >= n) break;
      var e;
      if (s.startsWith('<!--', lt)) { e = s.indexOf('-->', lt + 4); i = e < 0 ? n : e + 3; continue; }
      if (s.startsWith('<![CDATA[', lt)) { e = s.indexOf(']]>', lt); addText(s.slice(lt + 9, e < 0 ? n : e)); i = e < 0 ? n : e + 3; continue; }
      if (s[lt + 1] === '?') { e = s.indexOf('?>', lt); i = e < 0 ? n : e + 2; continue; }
      if (s[lt + 1] === '!') {
        var depth = 0, j0 = lt + 2;
        for (; j0 < n; j0++) {
          if (s[j0] === '[') depth++;
          else if (s[j0] === ']') depth--;
          else if (s[j0] === '>' && depth <= 0) break;
        }
        i = j0 + 1;
        continue;
      }
      if (s[lt + 1] === '/') {
        e = s.indexOf('>', lt);
        var cn = localName(s.slice(lt + 2, e < 0 ? n : e).trim());
        for (var k = stack.length - 1; k > 0; k--) {
          if (stack[k].name === cn) { stack.length = k; break; }
        }
        i = e < 0 ? n : e + 1;
        continue;
      }
      var j = lt + 1, q = null;
      for (; j < n; j++) {
        var c = s[j];
        if (q) { if (c === q) q = null; } else if (c === '"' || c === "'") q = c; else if (c === '>') break;
      }
      var body = s.slice(lt + 1, j);
      var m = /^([A-Za-z_][^\s\/>]*)/.exec(body);
      if (!m) { addText('<'); i = lt + 1; continue; }
      i = j + 1;
      var self = /\/\s*$/.test(body);
      var name = localName(m[1]), attrs = {};
      var re = /([^\s=\/>]+)(?:\s*=\s*(?:"([^"]*)"|'([^']*)'|([^\s>]+)))?/g, a;
      re.lastIndex = m[1].length;
      while ((a = re.exec(body))) {
        var v = a[2] !== undefined ? a[2] : a[3] !== undefined ? a[3] : a[4] !== undefined ? a[4] : '';
        attrs[a[1].toLowerCase()] = decodeEntities(v);
      }
      var node = { name: name, attrs: attrs, children: [] };
      cur().children.push(node);
      if (self || VOID[name]) continue;
      if (name === 'script' || name === 'style') {
        var endTag = new RegExp('</\\s*(?:[A-Za-z0-9_-]+:)?' + name + '\\s*>', 'i');
        var rest = s.slice(i), em = endTag.exec(rest);
        i = em ? i + em.index + em[0].length : n;
        continue;
      }
      stack.push(node);
    }
    return top;
  }
  function textOf(node) {
    if (node.text !== undefined) return node.text;
    var t = '';
    for (var c of node.children) t += textOf(c);
    return t;
  }
  function findAll(node, name, out) {
    out = out || [];
    if (!node.children) return out;
    for (var c of node.children) {
      if (c.name === name) out.push(c);
      findAll(c, name, out);
    }
    return out;
  }
  function first(node, name) { return findAll(node, name)[0] || null; }
  function childEls(node, name) { return (node.children || []).filter(function (c) { return c.name && (!name || c.name === name); }); }
  function squash(t) { return t.replace(/\s+/g, ' ').trim(); }

  // ---------------------------------------------------------- paths
  function dirOf(p) { var k = p.lastIndexOf('/'); return k < 0 ? '' : p.slice(0, k + 1); }
  // A link relative to `base` (a directory ending in '/'): {file, frag}.
  function resolveHref(base, href) {
    var frag = null, h = href;
    var hash = h.indexOf('#');
    if (hash >= 0) { frag = h.slice(hash + 1); h = h.slice(0, hash); }
    var qm = h.indexOf('?');
    if (qm >= 0) h = h.slice(0, qm);
    try { h = decodeURIComponent(h); } catch (e) { /* keep as written */ }
    if (frag) { try { frag = decodeURIComponent(frag); } catch (e) { /* keep */ } }
    var full = h === '' ? null : (h[0] === '/' ? h.slice(1) : base + h);
    var file = null;
    if (full !== null) {
      var parts = [];
      full.split('/').forEach(function (seg) {
        if (seg === '..') parts.pop();
        else if (seg !== '.' && seg !== '') parts.push(seg);
      });
      file = parts.join('/');
    }
    return { file: file, frag: frag };
  }

  // ---------------------------------------------------------- items
  // A book is read into {title, author, items, notes}: items are
  // {kind: 'chapter', title} | {kind: 'para', text} | {kind: 'heading', text, level}.

  // Top-level TOC entries; a lone entry that wraps the rest gives way to
  // its children, and an entry with no link to its children.
  function tocLevel(entries) {
    var list = entries;
    while (list.length === 1 && list[0].kids.length) list = list[0].kids;
    var out = [];
    list.forEach(function (e) {
      if (e.target && e.target.file !== null && e.target.file !== undefined) out.push(e);
      else out.push.apply(out, tocLevel(e.kids));
    });
    return out;
  }

  var SKIP_EL = { head: 1, script: 1, style: 1, nav: 1, svg: 1, math: 1, object: 1, audio: 1, video: 1, button: 1, noscript: 1, template: 1, title: 1, rt: 1, rp: 1 };
  var BLOCK_EL = {
    p: 1, div: 1, section: 1, article: 1, header: 1, footer: 1, main: 1, aside: 1, blockquote: 1, pre: 1, li: 1, ul: 1, ol: 1,
    dl: 1, dt: 1, dd: 1, table: 1, tr: 1, td: 1, th: 1, caption: 1, figure: 1, figcaption: 1, hr: 1, address: 1, body: 1,
    h1: 1, h2: 1, h3: 1, h4: 1, h5: 1, h6: 1
  };
  var SKIP_TYPE = /\b(noteref|footnote|endnote|rearnote|pagebreak|doc-noteref|doc-footnote|doc-endnote|doc-pagebreak|doc-backlink)\b/;

  // Paragraphs and headings of an (X)HTML document. `targets` maps element
  // ids to chapter titles: a chapter mark goes in where the id is.
  function htmlItems(tree, targets, items) {
    var buf = '', heading = 0, found = {};
    function flush() {
      var t = squash(buf);
      buf = '';
      if (!t) return;
      items.push(heading ? { kind: 'heading', text: t, level: heading } : { kind: 'para', text: t });
    }
    function walk(node) {
      if (node.text !== undefined) { buf += node.text; return; }
      var nm = node.name, at = node.attrs || {};
      if (SKIP_EL[nm]) return;
      var ty = (at['epub:type'] || '') + ' ' + (at.role || '');
      if (SKIP_TYPE.test(ty) || at.hidden !== undefined || at['aria-hidden'] === 'true') return;
      var id = at.id;
      if (id && targets && targets[id] && !found[id]) {
        found[id] = true;
        flush();
        targets[id].forEach(function (t) { items.push({ kind: 'chapter', title: t }); });
      }
      if (nm === 'br') { buf += ' '; return; }
      var h = /^h([1-6])$/.exec(nm);
      var block = BLOCK_EL[nm];
      if (block) flush();
      var was = heading;
      if (h) heading = +h[1];
      for (var c of node.children) walk(c);
      if (block) flush();
      heading = was;
    }
    walk(tree);
    flush();
    return found;
  }

  function readEpub(bytes) {
    var z = unzip(bytes), notes = [];
    if (!z.has('META-INF/container.xml')) throw new Error('not an EPUB: no META-INF/container.xml');
    var cont = parseMarkup(z.text('META-INF/container.xml'));
    var rf = first(cont, 'rootfile');
    if (!rf || !rf.attrs['full-path']) throw new Error('not an EPUB: no package file named in container.xml');
    var opfPath = rf.attrs['full-path'], base = dirOf(opfPath);
    var opf = parseMarkup(z.text(opfPath));
    var meta = first(opf, 'metadata') || opf;
    var tEl = first(meta, 'title'), aEl = first(meta, 'creator');
    var manifest = {}, byFile = {};
    findAll(first(opf, 'manifest') || opf, 'item').forEach(function (it) {
      if (!it.attrs.id || !it.attrs.href) return;
      var f = resolveHref(base, it.attrs.href).file;
      manifest[it.attrs.id] = { file: f, type: it.attrs['media-type'] || '', props: it.attrs.properties || '' };
      byFile[f] = manifest[it.attrs.id];
    });
    var spineEl = first(opf, 'spine');
    if (!spineEl) throw new Error('EPUB package has no spine (reading order)');
    // DRM: encrypted content documents cannot be read (obfuscated fonts are fine).
    if (z.has('META-INF/encryption.xml')) {
      findAll(parseMarkup(z.text('META-INF/encryption.xml')), 'cipherreference').forEach(function (cr) {
        var f = resolveHref('', cr.attrs.uri || '').file;
        var item = byFile[f];
        if (item && /html|xml/.test(item.type)) throw new Error('this EPUB is locked (DRM): its text is encrypted and cannot be read');
      });
    }
    // Table of contents: EPUB 3 nav document, else EPUB 2 NCX.
    var toc = [], navFile = null;
    var navItem = Object.keys(manifest).map(function (k) { return manifest[k]; }).filter(function (m) { return /\bnav\b/.test(m.props); })[0];
    if (navItem && z.has(navItem.file)) {
      navFile = navItem.file;
      var nt = parseMarkup(z.text(navItem.file)), navs = findAll(nt, 'nav');
      var nav = navs.filter(function (nv) { return /\btoc\b/.test((nv.attrs['epub:type'] || '') + ' ' + (nv.attrs.role || '')); })[0] || navs[0];
      var nbase = dirOf(navItem.file);
      var navList = function (ol) {
        return childEls(ol, 'li').map(function (li) {
          var a = childEls(li).filter(function (c) { return c.name === 'a' || c.name === 'span'; })[0];
          var sub = childEls(li, 'ol')[0];
          return {
            title: a ? squash(textOf(a)) : '',
            target: a && a.attrs.href ? resolveHref(nbase, a.attrs.href) : null,
            kids: sub ? navList(sub) : []
          };
        });
      };
      var ol = nav ? first(nav, 'ol') : null;
      if (ol) toc = navList(ol);
    }
    if (!toc.length) {
      var ncxId = spineEl.attrs.toc, ncx = ncxId && manifest[ncxId];
      if (!ncx) ncx = Object.keys(manifest).map(function (k) { return manifest[k]; }).filter(function (m) { return /ncx/.test(m.type); })[0];
      if (ncx && z.has(ncx.file)) {
        var xt = parseMarkup(z.text(ncx.file)), xbase = dirOf(ncx.file);
        var points = function (node) {
          return childEls(node, 'navpoint').map(function (np) {
            var lab = first(np, 'navlabel'), c = childEls(np, 'content')[0];
            return {
              title: lab ? squash(textOf(lab)) : '',
              target: c && c.attrs.src ? resolveHref(xbase, c.attrs.src) : null,
              kids: points(np)
            };
          });
        };
        var map = first(xt, 'navmap');
        if (map) toc = points(map);
      }
    }
    var entries = tocLevel(toc);
    // Chapter marks per file: at the start (no fragment) or at an id.
    var marks = {};
    entries.forEach(function (e, k) {
      var f = e.target.file;
      marks[f] = marks[f] || { start: [], ids: {}, order: [] };
      var title = e.title || 'Chapter ' + (k + 1);
      if (!e.target.frag) marks[f].start.push(title);
      else {
        (marks[f].ids[e.target.frag] = marks[f].ids[e.target.frag] || []).push(title);
        marks[f].order.push(e.target.frag);
      }
    });
    var items = [], used = 0;
    childEls(spineEl, 'itemref').forEach(function (ir) {
      var m = manifest[ir.attrs.idref];
      if (!m || ir.attrs.linear === 'no' || m.file === navFile) return;
      if (!/html|xml/.test(m.type) || /ncx/.test(m.type)) return;
      if (!z.has(m.file)) { notes.push('missing from the EPUB: ' + m.file); return; }
      var mk = marks[m.file];
      if (mk) mk.start.forEach(function (t) { items.push({ kind: 'chapter', title: t }); used++; });
      var startAt = items.length;
      var found = htmlItems(first(parseMarkup(z.text(m.file)), 'body') || parseMarkup(z.text(m.file)), mk ? mk.ids : null, items);
      if (mk) {
        // An id that is not in the document: mark the document's start.
        var lost = mk.order.filter(function (id) { return !found[id]; });
        lost.forEach(function (id, k) {
          if (lost.indexOf(id) !== k) return;
          mk.ids[id].forEach(function (t) { items.splice(startAt++, 0, { kind: 'chapter', title: t }); });
        });
        used += mk.order.length;
      }
    });
    if (entries.length) {
      notes.push('chapters from the table of contents: ' + entries.length);
    } else {
      notes.push('no table of contents: chapters from the headings');
      headingsToChapters(items);
    }
    return { title: tEl ? squash(textOf(tEl)) : '', author: aEl ? squash(textOf(aEl)) : '', items: items, notes: notes };
  }

  // No table of contents: chapter marks at the top heading level used more
  // than once (a lone h1 is the book's title), else the top level there is;
  // without headings, the text rules.
  function headingsToChapters(items) {
    var count = [0, 0, 0, 0, 0, 0, 0];
    items.forEach(function (it) { if (it.kind === 'heading') count[it.level]++; });
    var lv = 0;
    for (var l = 1; l <= 3 && !lv; l++) if (count[l] > 1) lv = l;
    for (l = 1; l <= 3 && !lv; l++) if (count[l] > 0) lv = l;
    if (!lv) { textChapters(items); return; }
    for (var k = 0; k < items.length; k++) {
      var it = items[k];
      if (it.kind !== 'heading' || it.level !== lv) continue;
      // A sub-heading right after ("CHAPTER I" then "Loomings") joins the title.
      var title = it.text;
      while (items[k + 1] && items[k + 1].kind === 'heading' && items[k + 1].level === lv + 1) {
        title += ' ' + items[k + 1].text;
        items.splice(k + 1, 1);
      }
      items[k] = { kind: 'chapter', title: title };
    }
  }

  // ---------------------------------------------------------- text rules
  var NUMWORD = '(?:\\d+|[ivxlcdm]+|one|two|three|four|five|six|seven|eight|nine|ten|eleven|twelve|thirteen|fourteen|fifteen|sixteen|seventeen|eighteen|nineteen|twenty|thirty|forty|fifty|sixty|seventy|eighty|ninety|hundred|first|second|third|fourth|fifth|sixth|seventh|eighth|ninth|tenth|eleventh|twelfth|last|the)';
  var HEAD_RE = new RegExp('^(?:chapter|book|part|volume|letter|canto|stave|section)\\s+' + NUMWORD + '\\b', 'i');
  var HEAD_ALONE = /^(?:prologue|epilogue|preface|introduction|foreword|afterword|conclusion|appendix|postscript)\b[\s.:!-]*$/i;
  // A line that opens a chapter: short, and "Chapter 12", "CHAPTER IV.",
  // "Part One", "Prologue" and the like (or "#" as in this page's output).
  function isHeadingLine(line) {
    var t = line.trim();
    if (!t || t.length > 80) return false;
    if (/^#+\s*\S/.test(t)) return true;
    return HEAD_RE.test(t) || HEAD_ALONE.test(t);
  }
  function headingTitle(line) { return line.trim().replace(/^#+\s*/, ''); }

  // Paragraphs whose first line looks like a chapter heading start chapters.
  function textChapters(items) {
    for (var k = 0; k < items.length; k++) {
      var it = items[k];
      if (it.kind !== 'para' && it.kind !== 'heading') continue;
      var lines = it.lines || [it.text];
      if (!isHeadingLine(lines[0])) continue;
      var rest = lines.slice(1).join(' ').trim();
      items.splice(k, 1, { kind: 'chapter', title: headingTitle(lines[0]) });
      if (rest) items.splice(k + 1, 0, { kind: 'para', text: rest });
    }
  }

  var PG_START = /\*\s*\*\s*\*\s*START OF (?:THE|THIS) PROJECT GUTENBERG/i;
  var PG_END = /\*\s*\*\s*\*\s*END OF (?:THE|THIS) PROJECT GUTENBERG/i;
  function pgText(it) { return it.kind === 'chapter' ? it.title : it.text; }
  // Drop Project Gutenberg's header (up to its START line) and its licence
  // (from its END line). Returns how many items went.
  function stripGutenberg(items) {
    var s = -1, e = -1, k;
    for (k = 0; k < items.length; k++) if (PG_START.test(pgText(items[k]))) { s = k; break; }
    for (k = Math.max(0, s + 1); k < items.length; k++) if (PG_END.test(pgText(items[k]))) { e = k; break; }
    if (s < 0 && e < 0) return 0;
    var before = items.length;
    if (e >= 0) {
      items.length = e;
      // A chapter mark for the licence's own file sits just before END.
      while (items.length && items[items.length - 1].kind === 'chapter') items.pop();
    }
    if (s >= 0) items.splice(0, s + 1);
    return before - items.length;
  }

  function readText(bytes, name) {
    var s = decodeText(bytes).replace(/\r\n?/g, '\n');
    var title = '', author = '';
    var m = /^Title:\s*(.+)$/m.exec(s.slice(0, 20000));
    if (m && PG_START.test(s)) title = m[1].trim();
    m = /^Author:\s*(.+)$/m.exec(s.slice(0, 20000));
    if (m && PG_START.test(s)) author = m[1].trim();
    var items = [], lines = [];
    function end() {
      if (lines.length) items.push({ kind: 'para', text: lines.join(' '), lines: lines });
      lines = [];
    }
    s.split('\n').forEach(function (raw) {
      var line = raw.replace(/\f/g, '').trim();
      if (raw.indexOf('\f') >= 0) end();
      if (!line) { end(); return; }
      if (PG_START.test(line) || PG_END.test(line)) { end(); lines.push(line); end(); return; }
      // A heading line inside a paragraph (no blank line before it).
      if (lines.length && isHeadingLine(line) && /[.!?:'"]$|^\s*$/.test(lines[lines.length - 1]) && line.length < 40) end();
      lines.push(line);
    });
    end();
    textChapters(items);
    return { title: title || (name || '').replace(/\.[^.]*$/, ''), author: author, items: items, notes: [] };
  }

  function readHtml(bytes, name) {
    var tree = parseMarkup(decodeText(bytes));
    var t = first(tree, 'title'), items = [];
    htmlItems(first(tree, 'body') || tree, null, items);
    headingsToChapters(items);
    return { title: t ? squash(textOf(t)) : (name || '').replace(/\.[^.]*$/, ''), author: '', items: items, notes: [] };
  }

  // ---------------------------------------------------------- PDF
  function Name(n) { this.name = n; }
  function Ref(n, g) { this.num = n; this.gen = g; }
  function PStr(s) { this.s = s; }
  function Op(o) { this.op = o; }
  function PStream(dict, data) { this.dict = dict; this.data = data; }
  var EOF = { t: 'eof' };
  function isWs(c) { return c === 0 || c === 9 || c === 10 || c === 12 || c === 13 || c === 32; }
  var DELIM = '()<>[]{}/%';

  function Lexer(s, pos) { this.s = s; this.pos = pos || 0; }
  Lexer.prototype.skip = function () {
    var s = this.s;
    while (this.pos < s.length) {
      var c = s.charCodeAt(this.pos);
      if (isWs(c)) this.pos++;
      else if (c === 37) { while (this.pos < s.length && s[this.pos] !== '\n' && s[this.pos] !== '\r') this.pos++; }
      else break;
    }
  };
  Lexer.prototype.token = function () {
    this.skip();
    var s = this.s, p = this.pos;
    if (p >= s.length) return EOF;
    var c = s[p];
    if (c === '(') return this.literal();
    if (c === '<') {
      if (s[p + 1] === '<') { this.pos += 2; return { t: '<<' }; }
      var e = s.indexOf('>', p);
      if (e < 0) e = s.length;
      var hx = s.slice(p + 1, e).replace(/[^0-9A-Fa-f]/g, '');
      if (hx.length & 1) hx += '0';
      var out = '';
      for (var i = 0; i < hx.length; i += 2) out += String.fromCharCode(parseInt(hx.substr(i, 2), 16));
      this.pos = e + 1;
      return new PStr(out);
    }
    if (c === '>') { if (s[p + 1] === '>') { this.pos += 2; return { t: '>>' }; } this.pos++; return { t: '>' }; }
    if (c === '[' || c === ']' || c === '{' || c === '}') { this.pos++; return { t: c }; }
    var q = p + (c === '/' ? 1 : 0);
    while (q < s.length && !isWs(s.charCodeAt(q)) && DELIM.indexOf(s[q]) < 0) q++;
    if (c === '/') {
      this.pos = q;
      return new Name(s.slice(p + 1, q).replace(/#([0-9A-Fa-f]{2})/g, function (m, h) { return String.fromCharCode(parseInt(h, 16)); }));
    }
    if (q === p) { this.pos++; return { t: c }; }
    var w = s.slice(p, q);
    this.pos = q;
    if (/^[+-]?(\d+\.?\d*|\.\d+)$/.test(w)) return parseFloat(w);
    if (w === 'true') return true;
    if (w === 'false') return false;
    if (w === 'null') return null;
    return new Op(w);
  };
  Lexer.prototype.literal = function () {
    var s = this.s, i = this.pos + 1, depth = 1, out = [];
    while (i < s.length) {
      var c = s[i++];
      if (c === '\\') {
        var d = s[i++];
        if (d === 'n') out.push('\n');
        else if (d === 'r') out.push('\r');
        else if (d === 't') out.push('\t');
        else if (d === 'b') out.push('\b');
        else if (d === 'f') out.push('\f');
        else if (d === '\r') { if (s[i] === '\n') i++; }
        else if (d === '\n') { /* line continued */ }
        else if (d >= '0' && d <= '7') {
          var o = d;
          while (o.length < 3 && s[i] >= '0' && s[i] <= '7') o += s[i++];
          out.push(String.fromCharCode(parseInt(o, 8) & 255));
        } else if (d !== undefined) out.push(d);
      } else if (c === '(') { depth++; out.push(c); }
      else if (c === ')') { if (--depth === 0) break; out.push(c); }
      else out.push(c);
    }
    this.pos = i;
    return new PStr(out.join(''));
  };
  function pdfValue(lex, t, depth) {
    depth = depth || 0;
    if (depth > 100) throw new Error('PDF nested too deeply');
    if (t && t.t === '[') {
      var arr = [];
      for (;;) {
        var x = lex.token();
        if (x === EOF || x.t === ']') break;
        arr.push(pdfValue(lex, x, depth + 1));
      }
      return arr;
    }
    if (t && t.t === '<<') {
      var d = new Map();
      for (;;) {
        var k = lex.token();
        if (k === EOF || k.t === '>>') break;
        if (!(k instanceof Name)) continue;
        var v = lex.token();
        if (v === EOF || v.t === '>>') { d.set(k.name, null); break; }
        d.set(k.name, pdfValue(lex, v, depth + 1));
      }
      return d;
    }
    if (typeof t === 'number' && Number.isInteger(t) && t >= 0) {
      var save = lex.pos, g = lex.token();
      if (typeof g === 'number' && Number.isInteger(g)) {
        var r = lex.token();
        if (r instanceof Op && r.op === 'R') return new Ref(t, g);
      }
      lex.pos = save;
    }
    return t;
  }

  function latin1(bytes) {
    var s = '';
    for (var i = 0; i < bytes.length; i += 8192) s += String.fromCharCode.apply(null, bytes.subarray(i, i + 8192));
    return s;
  }
  function strBytes(s) {
    var b = new Uint8Array(s.length);
    for (var i = 0; i < s.length; i++) b[i] = s.charCodeAt(i) & 255;
    return b;
  }

  function ascii85(data) {
    var s = latin1(data).replace(/\s/g, ''), out = [], tup = [], i;
    if (s.startsWith('<~')) s = s.slice(2);
    var end = s.indexOf('~>');
    if (end >= 0) s = s.slice(0, end);
    function put(t, n) {
      var v = 0;
      for (var k = 0; k < 5; k++) v = v * 85 + (t[k] !== undefined ? t[k] : 84);
      for (k = 0; k < n; k++) out.push(Math.floor(v / Math.pow(256, 3 - k)) & 255);
    }
    for (i = 0; i < s.length; i++) {
      var c = s.charCodeAt(i);
      if (c === 122 && tup.length === 0) { out.push(0, 0, 0, 0); continue; }
      if (c < 33 || c > 117) continue;
      tup.push(c - 33);
      if (tup.length === 5) { put(tup, 4); tup = []; }
    }
    if (tup.length > 1) put(tup, tup.length - 1);
    return Uint8Array.from(out);
  }
  function asciiHex(data) {
    var s = latin1(data);
    var e = s.indexOf('>');
    return strBytes(new Lexer('<' + (e >= 0 ? s.slice(0, e) : s) + '>').token().s);
  }
  function unpredict(data, parms) {
    var pred = parms && parms.get('Predictor');
    if (!pred || pred < 10) return data;
    var colors = parms.get('Colors') || 1, bpc = parms.get('BitsPerComponent') || 8, cols = parms.get('Columns') || 1;
    var bpp = Math.ceil(colors * bpc / 8), row = Math.ceil(cols * colors * bpc / 8);
    var rows = Math.floor(data.length / (row + 1)), out = new Uint8Array(rows * row), prev = new Uint8Array(row);
    for (var r = 0; r < rows; r++) {
      var f = data[r * (row + 1)], src = r * (row + 1) + 1, cur = out.subarray(r * row, (r + 1) * row);
      for (var i = 0; i < row; i++) {
        var x = data[src + i], a = i >= bpp ? cur[i - bpp] : 0, b = prev[i], c = i >= bpp ? prev[i - bpp] : 0;
        if (f === 1) x += a;
        else if (f === 2) x += b;
        else if (f === 3) x += (a + b) >> 1;
        else if (f === 4) {
          var p = a + b - c, pa = Math.abs(p - a), pb = Math.abs(p - b), pc = Math.abs(p - c);
          x += pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
        }
        cur[i] = x & 255;
      }
      prev = cur;
    }
    return out;
  }

  function Pdf(bytes) {
    this.bytes = bytes;
    this.s = latin1(bytes);
    this.objs = new Map();
    this.trailers = [];
    var s = this.s, re = /(\d+)\s+(\d+)\s+obj\b/g, m;
    while ((m = re.exec(s))) {
      var num = +m[1], lex = new Lexer(s, re.lastIndex), v;
      try { v = pdfValue(lex, lex.token()); } catch (e) { continue; }
      lex.skip();
      if (v instanceof Map && s.startsWith('stream', lex.pos)) {
        var p = lex.pos + 6;
        if (s[p] === '\r') p++;
        if (s[p] === '\n') p++;
        var len = v.get('Length'), end;
        if (typeof len === 'number' && len >= 0 && p + len <= s.length && s.substr(p + len, 40).indexOf('endstream') >= 0) end = p + len;
        else {
          end = s.indexOf('endstream', p);
          if (end < 0) end = s.length;
          if (s[end - 1] === '\n') end--;
          if (s[end - 1] === '\r') end--;
        }
        this.objs.set(num, new PStream(v, bytes.subarray(p, end)));
        if (v.get('Type') instanceof Name && v.get('Type').name === 'XRef') this.trailers.push(v);
        re.lastIndex = Math.max(end, re.lastIndex);
      } else {
        this.objs.set(num, v);
      }
    }
    var tr = /trailer\s*<</g;
    while ((m = tr.exec(s))) {
      var tl = new Lexer(s, m.index + m[0].length - 2);
      try { this.trailers.push(pdfValue(tl, tl.token())); } catch (e) { /* skip */ }
    }
    // Objects inside object streams (PDF 1.5).
    var self = this;
    Array.from(this.objs.values()).forEach(function (o) {
      if (!(o instanceof PStream)) return;
      var ty = o.dict.get('Type');
      if (!(ty instanceof Name) || ty.name !== 'ObjStm') return;
      var data;
      try { data = latin1(self.decode(o)); } catch (e) { return; }
      var n = o.dict.get('N') || 0, firstOff = o.dict.get('First') || 0, hl = new Lexer(data, 0), pairs = [];
      for (var k = 0; k < n; k++) {
        var on = hl.token(), off = hl.token();
        if (typeof on !== 'number' || typeof off !== 'number') break;
        pairs.push([on, off]);
      }
      pairs.forEach(function (pr) {
        if (self.objs.has(pr[0])) return;
        var l2 = new Lexer(data, firstOff + pr[1]);
        try { self.objs.set(pr[0], pdfValue(l2, l2.token())); } catch (e) { /* skip */ }
      });
    });
  }
  Pdf.prototype.get = function (x) {
    var guard = 0;
    while (x instanceof Ref && guard++ < 32) x = this.objs.get(x.num);
    return x === undefined ? null : x;
  };
  Pdf.prototype.dictOf = function (x) {
    x = this.get(x);
    return x instanceof PStream ? x.dict : x instanceof Map ? x : null;
  };
  Pdf.prototype.trailer = function (key) {
    for (var k = this.trailers.length - 1; k >= 0; k--) if (this.trailers[k].has(key)) return this.trailers[k].get(key);
    return null;
  };
  Pdf.prototype.decode = function (st) {
    var data = st.data, f = this.get(st.dict.get('Filter')), parms = this.get(st.dict.get('DecodeParms'));
    var fl = Array.isArray(f) ? f : f ? [f] : [], pl = Array.isArray(parms) ? parms : [parms];
    for (var k = 0; k < fl.length; k++) {
      var n = this.get(fl[k]), nm = n instanceof Name ? n.name : '';
      var pm = this.get(pl[k]);
      if (nm === 'FlateDecode' || nm === 'Fl') data = unpredict(inflateZlib(data, true), pm instanceof Map ? pm : null);
      else if (nm === 'ASCIIHexDecode' || nm === 'AHx') data = asciiHex(data);
      else if (nm === 'ASCII85Decode' || nm === 'A85') data = ascii85(data);
      else throw new Error('unsupported PDF filter ' + nm);
    }
    return data;
  };

  // PDF text strings (titles, outline): UTF-16BE with its BOM, or PDFDocEncoding.
  function pdfString(x) {
    if (!(x instanceof PStr)) return '';
    var s = x.s;
    if (s.charCodeAt(0) === 0xFE && s.charCodeAt(1) === 0xFF) {
      var out = '';
      for (var i = 2; i + 1 < s.length; i += 2) out += String.fromCharCode(s.charCodeAt(i) << 8 | s.charCodeAt(i + 1));
      return out;
    }
    if (s.charCodeAt(0) === 0xEF && s.charCodeAt(1) === 0xBB && s.charCodeAt(2) === 0xBF) {
      return utf8(strBytes(s.slice(3)));
    }
    return s.replace(/[\x80-\x9F]/g, function (c) { return WIN[c.charCodeAt(0) - 0x80] || ''; });
  }
  // Windows-1252 0x80-0x9F (WinAnsiEncoding); the rest is Latin-1.
  var WIN = ['\u20AC', '', '\u201A', '\u0192', '\u201E', '\u2026', '\u2020', '\u2021', '\u02C6', '\u2030', '\u0160', '\u2039',
    '\u0152', '', '\u017D', '', '', '\u2018', '\u2019', '\u201C', '\u201D', '\u2022', '\u2013', '\u2014', '\u02DC', '\u2122',
    '\u0161', '\u203A', '\u0153', '', '\u017E', '\u0178'];
  function winAnsi(code) { return code >= 0x80 && code < 0xA0 ? WIN[code - 0x80] : String.fromCharCode(code); }

  // Glyph names (font /Differences) to text: the common ones, uniXXXX, and
  // accented letters by their base letter.
  var GLYPH = {
    space: ' ', period: '.', comma: ',', colon: ':', semicolon: ';', hyphen: '-', exclam: '!', question: '?',
    quoteright: '\u2019', quoteleft: '\u2018', quotedblleft: '\u201C', quotedblright: '\u201D', quotesingle: "'",
    quotedbl: '"', parenleft: '(', parenright: ')', bracketleft: '[', bracketright: ']', endash: '\u2013',
    emdash: '\u2014', ellipsis: '\u2026', slash: '/', ampersand: '&', at: '@', equal: '=', plus: '+', percent: '%',
    asterisk: '*', numbersign: '#', dollar: '$', underscore: '_', fi: 'fi', fl: 'fl', ff: 'ff', ffi: 'ffi', ffl: 'ffl',
    zero: '0', one: '1', two: '2', three: '3', four: '4', five: '5', six: '6', seven: '7', eight: '8', nine: '9',
    germandbls: '\u00DF', ae: '\u00E6', AE: '\u00C6', oe: '\u0153', OE: '\u0152', guillemotleft: '\u00AB',
    guillemotright: '\u00BB', quotesinglbase: '\u201A', quotedblbase: '\u201E', bullet: '\u2022', minus: '-'
  };
  function glyphText(n) {
    if (GLYPH[n] !== undefined) return GLYPH[n];
    if (/^[A-Za-z]$/.test(n)) return n;
    var m = /^uni([0-9A-Fa-f]{4})/.exec(n) || /^u([0-9A-Fa-f]{4,6})$/.exec(n);
    if (m) return String.fromCodePoint(parseInt(m[1], 16));
    m = /^([A-Za-z])(acute|grave|circumflex|dieresis|tilde|cedilla|ring|caron)$/.exec(n);
    return m ? m[1] : '';
  }

  function parseCMap(text) {
    var lex = new Lexer(text), ops = [], map = new Map(), lens = {}, t;
    function code(p) { var v = 0; for (var i = 0; i < p.s.length; i++) v = v * 256 + p.s.charCodeAt(i); return v; }
    function utf16(p) {
      var s = p.s, out = '';
      for (var i = 0; i + 1 < s.length; i += 2) out += String.fromCharCode(s.charCodeAt(i) << 8 | s.charCodeAt(i + 1));
      return out;
    }
    while ((t = lex.token()) !== EOF) {
      if (t.t === '[') { ops.push(pdfValue(lex, t)); continue; }
      if (!(t instanceof Op)) { ops.push(t); continue; }
      var i;
      if (t.op === 'endcodespacerange') {
        for (i = 0; i + 1 < ops.length; i += 2) if (ops[i] instanceof PStr) lens[ops[i].s.length] = 1;
      } else if (t.op === 'endbfchar') {
        for (i = 0; i + 1 < ops.length; i += 2) if (ops[i] instanceof PStr && ops[i + 1] instanceof PStr) map.set(code(ops[i]), utf16(ops[i + 1]));
      } else if (t.op === 'endbfrange') {
        for (i = 0; i + 2 < ops.length; i += 3) {
          var lo = ops[i], hi = ops[i + 1], dst = ops[i + 2];
          if (!(lo instanceof PStr) || !(hi instanceof PStr)) continue;
          var a = code(lo), b = Math.min(code(hi), a + 65535);
          for (var c = a; c <= b; c++) {
            if (Array.isArray(dst)) { if (dst[c - a] instanceof PStr) map.set(c, utf16(dst[c - a])); }
            else if (dst instanceof PStr) {
              var u = utf16(dst);
              if (!u) continue;
              map.set(c, u.slice(0, -1) + String.fromCharCode(u.charCodeAt(u.length - 1) + (c - a)));
            }
          }
        }
      }
      ops = [];
    }
    return { map: map, lens: Object.keys(lens).map(Number).sort() };
  }

  Pdf.prototype.font = function (fd) {
    fd = this.dictOf(fd);
    var font = { two: false, cmap: null, enc: null, widths: null, firstChar: 0, dw: 0.5, known: false, cw: null };
    if (!fd) return font;
    var sub = this.get(fd.get('Subtype'));
    font.two = sub instanceof Name && sub.name === 'Type0';
    var tu = this.get(fd.get('ToUnicode'));
    if (tu instanceof PStream) {
      try {
        var cm = parseCMap(latin1(this.decode(tu)));
        font.cmap = cm.map;
        if (cm.lens.length === 1) font.two = cm.lens[0] === 2;
      } catch (e) { /* no map */ }
    }
    if (font.two) {
      var desc = this.get(fd.get('DescendantFonts'));
      var df = this.dictOf(Array.isArray(desc) ? desc[0] : null);
      if (df) {
        if (typeof this.get(df.get('DW')) === 'number') font.dw = this.get(df.get('DW')) / 1000; else font.dw = 1;
        var w = this.get(df.get('W'));
        if (Array.isArray(w)) {
          font.cw = new Map();
          for (var i = 0; i < w.length;) {
            var c0 = this.get(w[i]), nx = this.get(w[i + 1]);
            if (Array.isArray(nx)) { nx.forEach(function (v, k) { font.cw.set(c0 + k, v / 1000); }); i += 2; }
            else { var wv = this.get(w[i + 2]); for (var c = c0; c <= nx && c - c0 < 65536; c++) font.cw.set(c, wv / 1000); i += 3; }
          }
          font.known = true;
        }
      }
      return font;
    }
    var enc = this.get(fd.get('Encoding')), table = [];
    for (var k = 0; k < 256; k++) table[k] = winAnsi(k);
    if (enc instanceof Map) {
      var diffs = this.get(enc.get('Differences')), at = 0;
      if (Array.isArray(diffs)) diffs.forEach(function (d) {
        if (typeof d === 'number') at = d;
        else if (d instanceof Name) { if (at < 256) table[at] = glyphText(d.name); at++; }
      });
    }
    font.enc = table;
    var ws = this.get(fd.get('Widths'));
    if (Array.isArray(ws)) {
      var self = this;
      font.widths = ws.map(function (v) { return (self.get(v) || 0) / 1000; });
      font.firstChar = this.get(fd.get('FirstChar')) || 0;
      font.known = true;
    }
    return font;
  };
  // Text, width (in text space, before the font size) and space count of a
  // shown string.
  function showText(font, s) {
    var out = '', width = 0, spaces = 0, i = 0, unknown = 0;
    while (i < s.length) {
      var code, n = font.two ? 2 : 1;
      code = s.charCodeAt(i);
      if (n === 2) code = code << 8 | (s.charCodeAt(i + 1) || 0);
      i += n;
      var t = font.cmap && font.cmap.has(code) ? font.cmap.get(code) : font.enc ? font.enc[code] : null;
      if (t === null || t === undefined) { unknown++; t = ''; }
      out += t;
      var w;
      if (font.two) w = font.cw && font.cw.has(code) ? font.cw.get(code) : font.dw;
      else if (font.widths) w = font.widths[code - font.firstChar] || 0;
      else w = t === ' ' ? 0.25 : 0.5;
      width += w;
      if (n === 1 && code === 32) spaces++;
    }
    return { text: out, width: width, spaces: spaces, unknown: unknown };
  }

  function mul(m, n) {
    return [m[0] * n[0] + m[1] * n[2], m[0] * n[1] + m[1] * n[3], m[2] * n[0] + m[3] * n[2], m[2] * n[1] + m[3] * n[3],
      m[4] * n[0] + m[5] * n[2] + n[4], m[4] * n[1] + m[5] * n[3] + n[5]];
  }

  // The text lines of a page's content: [{y, x, endX, size, text}].
  Pdf.prototype.pageLines = function (page, stats) {
    var self = this, lines = [], cur = null, fonts = new Map();
    function getFont(res, nm) {
      var fr = self.dictOf(res && res.get('Font'));
      var ref = fr && fr.get(nm);
      var key = ref instanceof Ref ? ref.num : nm;
      if (!fonts.has(key)) fonts.set(key, self.font(ref));
      return fonts.get(key);
    }
    function emit(text, x, y, size, endX, force, noGap) {
      if (!text) return;
      if (!cur || Math.abs(y - cur.y) > 0.5 * Math.max(size, cur.size)) {
        if (cur && cur.text.trim()) lines.push(cur);
        cur = { y: y, x: x, endX: endX, size: size, text: text };
        return;
      }
      var gap = x - cur.endX, known = st.font && st.font.known;
      var spaced = /\s$/.test(cur.text) || /^\s/.test(text);
      if (!spaced && (force || (!noGap && (gap > (known ? 0.15 : 0.45) * size || gap < -2 * size)))) cur.text += ' ';
      cur.text += text;
      cur.endX = Math.max(cur.endX, endX);
      cur.x = Math.min(cur.x, x);
    }
    var st;
    function run(data, res, ctm0, depth) {
      if (depth > 8) return;
      var lex = new Lexer(data), ops = [], t, stack = [];
      st = { ctm: ctm0, tm: [1, 0, 0, 1, 0, 0], tlm: [1, 0, 0, 1, 0, 0], font: null, size: 12, tc: 0, tw: 0, th: 1, tl: 0 };
      function show(str, force, noGap) {
        if (!st.font) st.font = self.font(null);
        var r = showText(st.font, str.s);
        stats.unknown += r.unknown;
        var trm = mul(st.tm, st.ctm);
        var size = st.size * Math.hypot(trm[2], trm[3]) || st.size;
        var tx = (r.width * st.size + st.tc * str.s.length / (st.font.two ? 2 : 1) + st.tw * r.spaces) * st.th;
        st.tm = mul([1, 0, 0, 1, tx, 0], st.tm);
        var end = mul(st.tm, st.ctm);
        emit(r.text, trm[4], trm[5], Math.abs(size), end[4], force, noGap);
      }
      function nextLine() { st.tlm = mul([1, 0, 0, 1, 0, -st.tl], st.tlm); st.tm = st.tlm.slice(); }
      while ((t = lex.token()) !== EOF) {
        if (t.t === '[' || t.t === '<<') { ops.push(pdfValue(lex, t)); continue; }
        if (!(t instanceof Op)) { ops.push(t); continue; }
        var o = t.op, a = ops;
        ops = [];
        switch (o) {
          case 'q': stack.push(Object.assign({}, st, { ctm: st.ctm.slice() })); break;
          case 'Q': if (stack.length) { var keepTm = st.tm, keepTlm = st.tlm; st = stack.pop(); st.tm = keepTm; st.tlm = keepTlm; } break;
          case 'cm': if (a.length >= 6) st.ctm = mul(a.slice(-6), st.ctm); break;
          case 'BT': st.tm = [1, 0, 0, 1, 0, 0]; st.tlm = [1, 0, 0, 1, 0, 0]; break;
          case 'Tf': if (a.length >= 2 && a[0] instanceof Name) { st.font = getFont(res, a[0].name); st.size = a[1]; } break;
          case 'Tc': st.tc = +a[0] || 0; break;
          case 'Tw': st.tw = +a[0] || 0; break;
          case 'Tz': st.th = (+a[0] || 100) / 100; break;
          case 'TL': st.tl = +a[0] || 0; break;
          case 'Td': st.tlm = mul([1, 0, 0, 1, +a[0] || 0, +a[1] || 0], st.tlm); st.tm = st.tlm.slice(); break;
          case 'TD': st.tl = -(+a[1] || 0); st.tlm = mul([1, 0, 0, 1, +a[0] || 0, +a[1] || 0], st.tlm); st.tm = st.tlm.slice(); break;
          case 'Tm': if (a.length >= 6) { st.tlm = a.slice(-6).map(Number); st.tm = st.tlm.slice(); } break;
          case 'T*': nextLine(); break;
          case 'Tj': if (a[0] instanceof PStr) show(a[0], false, false); break;
          case "'": nextLine(); if (a[0] instanceof PStr) show(a[0], false, false); break;
          case '"': st.tw = +a[0] || 0; st.tc = +a[1] || 0; nextLine(); if (a[2] instanceof PStr) show(a[2], false, false); break;
          case 'TJ':
            if (Array.isArray(a[0])) {
              var firstStr = true, force = false;
              a[0].forEach(function (el) {
                if (el instanceof PStr) { show(el, force, !firstStr); firstStr = false; force = false; }
                else if (typeof el === 'number') {
                  st.tm = mul([1, 0, 0, 1, -el / 1000 * st.size * st.th, 0], st.tm);
                  if (-el >= 200) force = true;
                }
              });
            }
            break;
          case 'Do':
            if (a[0] instanceof Name) {
              var xr = self.dictOf(res && res.get('XObject'));
              var xo = self.get(xr && xr.get(a[0].name));
              if (xo instanceof PStream && self.get(xo.dict.get('Subtype')) instanceof Name && self.get(xo.dict.get('Subtype')).name === 'Form') {
                var saved = st, mtx = self.get(xo.dict.get('Matrix'));
                var ctm = Array.isArray(mtx) && mtx.length === 6 ? mul(mtx.map(Number), st.ctm) : st.ctm;
                try { run(latin1(self.decode(xo)), self.dictOf(xo.dict.get('Resources')) || res, ctm, depth + 1); } catch (e) { stats.skipped++; }
                st = saved;
              }
            }
            break;
          case 'BI': {
            var ei = /\sEI(?=[\s]|$)/g;
            ei.lastIndex = lex.pos;
            var mm = ei.exec(data);
            lex.pos = mm ? mm.index + mm[0].length : data.length;
            break;
          }
          default: break;
        }
      }
    }
    var res = this.dictOf(page.res);
    var c = this.get(page.dict.get('Contents')), parts = Array.isArray(c) ? c : [c], data = '';
    parts.forEach(function (p) {
      var stm = self.get(p);
      if (!(stm instanceof PStream)) return;
      try { data += latin1(self.decode(stm)) + '\n'; } catch (e) { stats.skipped++; stats.why = e.message; }
    });
    run(data, res, [1, 0, 0, 1, 0, 0], 0);
    if (cur && cur.text.trim()) lines.push(cur);
    return lines;
  };

  Pdf.prototype.pages = function () {
    var self = this, out = [], seen = new Set();
    var root = this.dictOf(this.trailer('Root'));
    if (!root) {
      for (var v of this.objs.values()) {
        if (v instanceof Map && v.get('Type') instanceof Name && v.get('Type').name === 'Catalog') { root = v; break; }
      }
    }
    if (!root) throw new Error('not a readable PDF (no catalog)');
    this.root = root;
    function walk(ref, res, depth) {
      if (depth > 64) return;
      if (ref instanceof Ref) { if (seen.has(ref.num)) return; seen.add(ref.num); }
      var node = self.dictOf(ref);
      if (!node) return;
      var r = node.get('Resources') || res;
      var kids = self.get(node.get('Kids'));
      if (Array.isArray(kids)) kids.forEach(function (k) { walk(k, r, depth + 1); });
      else out.push({ dict: node, res: r, num: ref instanceof Ref ? ref.num : -1 });
    }
    walk(root.get('Pages'), null, 0);
    return out;
  };

  // Top-level outline entries with the page each starts on.
  Pdf.prototype.outline = function (pageIndex) {
    var self = this, root = this.root, seen = new Set();
    var outl = this.dictOf(root.get('Outlines'));
    if (!outl) return [];
    function named(name) {
      var dests = self.dictOf(root.get('Dests'));
      if (dests && dests.has(name)) return self.get(dests.get(name));
      var names = self.dictOf(root.get('Names'));
      var tree = names && self.dictOf(names.get('Dests')), depth = 0;
      function look(node) {
        if (!node || depth++ > 2000) return null;
        var arr = self.get(node.get('Names'));
        if (Array.isArray(arr)) for (var i = 0; i + 1 < arr.length; i += 2) if (self.get(arr[i]) instanceof PStr && self.get(arr[i]).s === name) return self.get(arr[i + 1]);
        var kids = self.get(node.get('Kids'));
        if (Array.isArray(kids)) for (var k of kids) { var r = look(self.dictOf(k)); if (r) return r; }
        return null;
      }
      return look(tree);
    }
    function pageOf(d) {
      d = self.get(d);
      if (d instanceof PStr) d = named(d.s);
      else if (d instanceof Name) d = named(d.name);
      d = self.get(d);
      if (d instanceof Map) d = self.get(d.get('D'));
      if (!Array.isArray(d) || !d.length) return -1;
      if (d[0] instanceof Ref) return pageIndex.has(d[0].num) ? pageIndex.get(d[0].num) : -1;
      return typeof d[0] === 'number' ? d[0] : -1;
    }
    function list(ref) {
      var out = [];
      while (ref && out.length < 10000) {
        if (ref instanceof Ref) { if (seen.has(ref.num)) break; seen.add(ref.num); }
        var it = self.dictOf(ref);
        if (!it) break;
        var dest = it.get('Dest'), act = self.dictOf(it.get('A'));
        if (!dest && act && self.get(act.get('S')) instanceof Name && self.get(act.get('S')).name === 'GoTo') dest = act.get('D');
        var p = dest ? pageOf(dest) : -1;
        out.push({ title: squash(pdfString(self.get(it.get('Title')))), target: p >= 0 ? { file: p } : null, kids: it.get('First') ? list(it.get('First')) : [] });
        ref = it.get('Next');
      }
      return out;
    }
    return tocLevel(list(outl.get('First'))).map(function (e) { return { title: e.title, page: e.target.file }; });
  };

  function median(a) {
    if (!a.length) return 0;
    var b = a.slice().sort(function (x, y) { return x - y; });
    return b[b.length >> 1];
  }

  function readPdf(bytes) {
    var pdf = new Pdf(bytes), notes = [];
    if (pdf.trailer('Encrypt')) throw new Error('this PDF is encrypted; it cannot be read here');
    var pages = pdf.pages();
    if (!pages.length) throw new Error('no pages found in this PDF');
    var pageIndex = new Map();
    pages.forEach(function (p, k) { if (p.num >= 0) pageIndex.set(p.num, k); });
    var stats = { unknown: 0, skipped: 0, why: '' };
    var plines = pages.map(function (p) { return pdf.pageLines(p, stats); });
    var outline = [];
    try { outline = pdf.outline(pageIndex); } catch (e) { outline = []; }
    // Line spacing: the usual step down between lines.
    var steps = [];
    plines.forEach(function (ls) {
      for (var k = 1; k < ls.length; k++) {
        var d = ls[k - 1].y - ls[k].y;
        if (d > 0 && d < 3 * ls[k].size) steps.push(d);
      }
    });
    var lead = median(steps) || 14;
    var marks = {};
    outline.forEach(function (o) { (marks[o.page] = marks[o.page] || []).push(o.title || 'Chapter'); });
    var items = [], para = null, dropped = 0;
    function end() { if (para) items.push({ kind: 'para', text: para.text, lines: para.lines }); para = null; }
    plines.forEach(function (ls, pi) {
      // Running page numbers at the top or bottom of the page go.
      ls = ls.filter(function (l, k) {
        var num = /^\s*(?:page\s+)?(?:\d{1,4}|[ivxlc]{1,7})\s*$/i.test(l.text);
        if (num && (k === 0 || k === ls.length - 1)) { dropped++; return false; }
        return true;
      });
      if (marks[pi]) {
        end();
        marks[pi].forEach(function (t) { items.push({ kind: 'chapter', title: t }); });
      }
      var long = ls.filter(function (l) { return l.text.trim().length >= 20; });
      var margin = Math.min.apply(null, (long.length ? long : ls).map(function (l) { return l.x; }).concat([Infinity]));
      var right = Math.max.apply(null, ls.map(function (l) { return l.endX; }).concat([-Infinity]));
      ls.forEach(function (l, k) {
        var text = squash(l.text);
        if (!text) return;
        var prev = k > 0 ? ls[k - 1] : null, brk = false;
        if (prev) {
          var d = prev.y - l.y;
          var indented = l.x > margin + 0.8 * l.size;
          var prevShort = prev.endX < right - 4 * prev.size;
          var prevIndented = prev.x > margin + 0.8 * prev.size;
          brk = d > 1.45 * lead || d < -0.5 * lead || indented || (prevShort && (prevIndented || /[.!?:"'\u201D\u2019)]$/.test(squash(prev.text))));
        }
        if (!para || brk) {
          end();
          para = { text: text, lines: [text] };
        } else if (/[A-Za-z]-$/.test(para.text) && /^[a-z]/.test(text)) {
          para.text = para.text.slice(0, -1) + text;
          para.lines.push(text);
        } else {
          para.text += ' ' + text;
          para.lines.push(text);
        }
      });
    });
    end();
    if (outline.length) notes.push('chapters from the PDF outline: ' + outline.length);
    else { notes.push('no PDF outline: chapters from lines such as "Chapter 1"'); textChapters(items); }
    if (dropped) notes.push('page numbers removed: ' + dropped);
    if (stats.unknown) notes.push('characters the PDF does not say how to read (no ToUnicode map), left out: ' + stats.unknown);
    if (stats.skipped) notes.push('parts of the PDF that could not be read: ' + stats.skipped + (stats.why ? ' (' + stats.why + ')' : ''));
    var info = pdf.dictOf(pdf.trailer('Info'));
    var title = info ? squash(pdfString(pdf.get(info.get('Title')))) : '';
    var author = info ? squash(pdfString(pdf.get(info.get('Author')))) : '';
    if (!items.length) notes.push('no text found: a scanned PDF (pictures of pages) has no text to read');
    return { title: title, author: author, items: items, notes: notes };
  }

  // ---------------------------------------------------------- characters
  // The Morse code the radio sends (crates/cw/src/morse.rs TABLE, characters).
  var MORSE = {
    A: '.-', B: '-...', C: '-.-.', D: '-..', E: '.', F: '..-.', G: '--.', H: '....', I: '..', J: '.---', K: '-.-', L: '.-..',
    M: '--', N: '-.', O: '---', P: '.--.', Q: '--.-', R: '.-.', S: '...', T: '-', U: '..-', V: '...-', W: '.--', X: '-..-',
    Y: '-.--', Z: '--..', 0: '-----', 1: '.----', 2: '..---', 3: '...--', 4: '....-', 5: '.....', 6: '-....', 7: '--...',
    8: '---..', 9: '----.', '.': '.-.-.-', ',': '--..--', '?': '..--..', '/': '-..-.', '=': '-...-', '+': '.-.-.',
    '-': '-....-', "'": '.----.', '"': '.-..-.', ':': '---...', '@': '.--.-.', '(': '-.--.', ')': '-.--.-', '!': '-.-.--',
    '&': '.-...'
  };
  function sendable(ch) { return Object.prototype.hasOwnProperty.call(MORSE, ch.toUpperCase()) && ch.length === 1; }

  // Characters Morse cannot send, turned into ones it can.
  var MAP = {
    ';': ',', '[': '(', ']': ')', '{': '(', '}': ')', '`': "'", '%': ' percent ',
    '\u2018': "'", '\u2019': "'", '\u201A': "'", '\u201B': "'", '\u2032': "'", '\u2039': "'", '\u203A': "'", '\u00B4': "'",
    '\u201C': '"', '\u201D': '"', '\u201E': '"', '\u201F': '"', '\u2033': '"', '\u00AB': '"', '\u00BB': '"',
    '\u2010': '-', '\u2011': '-', '\u2012': '-', '\u2013': '-', '\u2212': '-', '\u2014': ' - ', '\u2015': ' - ',
    '\u2026': '...', '\u00D7': 'x', '\u00F7': '/', '\u2044': '/', '\u00E6': 'ae', '\u00C6': 'AE', '\u0153': 'oe',
    '\u0152': 'OE', '\u00DF': 'ss', '\u00F8': 'o', '\u00D8': 'O', '\u0111': 'd', '\u0110': 'D', '\u0142': 'l',
    '\u0141': 'L', '\u00FE': 'th', '\u00DE': 'Th', '\u00F0': 'd', '\u00D0': 'D', '\u0131': 'i'
  };
  var INVISIBLE = /[\u00AD\u200B-\u200F\u2060\uFEFF]/;

  function Cleaner() { this.mapped = new Map(); this.dropped = new Map(); }
  Cleaner.prototype.note = function (tbl, ch, to) {
    var e = tbl.get(ch);
    if (!e) { e = { to: to, n: 0 }; tbl.set(ch, e); }
    e.n++;
  };
  // Text as the radio can send it: sendable characters and single spaces.
  Cleaner.prototype.clean = function (s) {
    var out = '';
    for (var ch of s) {
      if (/[A-Za-z0-9 ]/.test(ch) || sendable(ch)) { out += ch; continue; }
      if (/\s/.test(ch)) { out += ' '; continue; }
      if (INVISIBLE.test(ch)) continue;
      var to = MAP[ch];
      if (to === undefined && ch.charCodeAt(0) >= 128) {
        var d = ch.normalize('NFKD').replace(/[\u0300-\u036F]/g, '').replace(/\u2044/g, '/');
        if (d && d !== ch && Array.from(d).every(function (c) { return c === ' ' || sendable(c); })) to = d;
      }
      if (to !== undefined) { this.note(this.mapped, ch, to); out += to; } else this.note(this.dropped, ch, '');
    }
    return out.replace(/\s+/g, ' ').trim();
  };

  // ---------------------------------------------------------- timing
  // Seconds to send `text` at `wpm` (PARIS: a dit 1.2/WPM s; 1 dit between
  // elements, 3 between characters, 7 between words, one after the last
  // word), characters at `charWpm` with the gaps stretched (Farnsworth, the
  // ARRL formula, as crates/cw/src/keyer.rs). Characters not sent are skipped.
  function morseSeconds(text, wpm, charWpm) {
    var s = Math.min(60, Math.max(5, +wpm || 20));
    var c = Math.min(60, Math.max(s, +charWpm || s));
    var dit = 1.2 / c, cg = 3 * dit, wg = 7 * dit;
    if (c > s) {
      var ta = (60 * c - 37.2 * s) / (s * c);
      cg = 3 * ta / 19;
      wg = 7 * ta / 19;
    }
    var t = 0, started = false, gap = 0;
    for (var i = 0; i < text.length; i++) {
      var ch = text[i], code = MORSE[ch.toUpperCase()];
      if (code) {
        if (started) t += gap;
        var u = code.length - 1;
        for (var k = 0; k < code.length; k++) u += code[k] === '-' ? 3 : 1;
        t += u * dit;
        started = true;
        gap = cg;
      } else if (/\s/.test(ch) && started) {
        gap = wg;
      }
    }
    if (started) t += wg;
    return t;
  }
  function fmtTime(sec) {
    if (sec < 59.5) return Math.max(sec > 0 ? 1 : 0, Math.round(sec)) + ' s';
    var m = Math.round(sec / 60);
    if (m < 60) return m + ' min';
    return Math.floor(m / 60) + ' h ' + String(m % 60).padStart(2, '0') + ' min';
  }

  // ---------------------------------------------------------- writer
  var CH_RE = /^chapter/i;
  // Wrap at `width`; a word that would start a line with "CHAPTER" stays on
  // the line before. The first line of a paragraph that starts with it gets
  // a "_" the radio skips.
  function wrap(text, width) {
    var words = text.split(' '), lines = [], cur = '';
    words.forEach(function (w) {
      if (!w) return;
      if (!cur) cur = w;
      else if (cur.length + 1 + w.length <= width || CH_RE.test(w)) cur += ' ' + w;
      else { lines.push(cur); cur = w; }
    });
    if (cur) lines.push(cur);
    if (lines.length && CH_RE.test(lines[0])) lines[0] = '_' + lines[0];
    return lines;
  }
  function cutTitle(t, max) {
    if (t.length <= max) return t;
    var k = t.lastIndexOf(' ', max);
    return t.slice(0, k > max / 2 ? k : max);
  }
  // book.rs ends a sentence at '.', '?' or '!' before a space, heading or
  // not, so a title such as "Chapter 1. The Harbour" would reach the radio's
  // chapter list as "CHAPTER 1.". Inside a title: a number's full stop
  // becomes ':' ("Chapter 1: The Harbour"), other such marks go.
  function radioTitle(t) {
    return t.replace(/(\S*?)([.?!]+)(["')]*)(?= )/g, function (m, word, p, close) {
      if (p === '.' && /^(?:\d+|[IVXLCDM]+|[ivxlcdm]+)$/.test(word)) return word + ':' + close;
      return word + close;
    });
  }
  function normKey(t) { return t.toUpperCase().replace(/[^A-Z0-9]/g, ''); }

  // Headings right after a chapter mark that repeat its title go; a short
  // TOC title ("IV") gives way to a heading that holds it ("CHAPTER IV. THE RIVER").
  function dropRepeats(items) {
    for (var k = 0; k < items.length; k++) {
      if (items[k].kind !== 'chapter') continue;
      var tk = normKey(items[k].title);
      for (var j = k + 1; j < items.length && j <= k + 3;) {
        var it = items[j];
        if (it.kind === 'chapter') break;
        var short = it.kind === 'heading' || it.text.length <= 80;
        var hk = normKey(it.text);
        if (!short || !hk) break;
        if (tk.indexOf(hk) >= 0) { items.splice(j, 1); continue; }
        if (it.kind === 'heading' && hk.indexOf(tk) >= 0 && it.text.length <= 120) {
          items[k].title = it.text;
          tk = hk;
          items.splice(j, 1);
          continue;
        }
        break;
      }
    }
  }

  // Turn a read book into the radio's text. opts: width (default 72),
  // wpm, charWpm, gutenberg (drop its header and licence, default true),
  // title (write the title and author first, default true).
  function build(book, opts) {
    opts = opts || {};
    var width = Math.min(200, Math.max(20, opts.width | 0 || 72));
    var items = book.items.slice(), notes = book.notes.slice();
    if (opts.gutenberg !== false) {
      var n = stripGutenberg(items);
      if (n) notes.push('Project Gutenberg header and licence removed (' + n + ' paragraphs)');
    }
    dropRepeats(items);
    var cl = new Cleaner(), lines = [], chapters = [], ch = { n: 0, title: '(before the first chapter)', text: [] };
    chapters.push(ch);
    var title = cl.clean(book.title || ''), author = cl.clean(book.author || '');
    if (opts.title !== false) {
      if (title) { lines.push(wrap(title, width).join(' ')); ch.text.push(title); }
      if (author) { if (lines.length) lines.push(''); lines.push(wrap('by ' + author, width).join(' ')); ch.text.push('by ' + author); }
      if (lines.length) lines.push('');
    }
    items.forEach(function (it) {
      if (it.kind === 'chapter') {
        var t = radioTitle(cutTitle(cl.clean(it.title), 120)) || 'Chapter ' + (chapters.length);
        if (lines.length && lines[lines.length - 1] !== '') lines.push('');
        lines.push('# ' + t, '');
        ch = { n: chapters.length, title: t, text: [t] };
        chapters.push(ch);
        return;
      }
      var text = cl.clean(it.text);
      if (!text) return;
      Array.prototype.push.apply(lines, wrap(text, width));
      lines.push('');
      ch.text.push(text);
    });
    while (lines.length && lines[lines.length - 1] === '') lines.pop();
    var out = lines.join('\n') + '\n';
    var wpm = opts.wpm || 20, cw = opts.charWpm || wpm, total = 0;
    var list = chapters.map(function (c) {
      var all = c.text.join(' ');
      var sec = morseSeconds(all, wpm, cw);
      total += sec;
      return { n: c.n, title: c.title, words: all ? all.split(' ').length : 0, chars: all.length, seconds: sec };
    }).filter(function (c) { return c.n > 0 || c.chars > 0; });
    if (chapters.length - 1 > 128) notes.push('more than 128 chapters: the radio\'s chapter list keeps the first 128');
    function table(m) {
      return Array.from(m.entries()).map(function (e) { return { ch: e[0], to: e[1].to, n: e[1].n }; })
        .sort(function (a, b) { return b.n - a.n; });
    }
    return {
      text: out, title: title, author: author, chapters: list, seconds: total,
      mapped: table(cl.mapped), dropped: table(cl.dropped), notes: notes
    };
  }

  function kindOf(bytes, name) {
    if (bytes.length >= 4 && bytes[0] === 0x50 && bytes[1] === 0x4B && bytes[2] === 3 && bytes[3] === 4) return 'epub';
    if (latin1(bytes.subarray(0, 1024)).indexOf('%PDF-') >= 0) return 'pdf';
    if (/\.(x?html?|xht)$/i.test(name || '')) return 'html';
    return 'text';
  }
  function read(bytes, name) {
    var k = kindOf(bytes, name);
    var book = k === 'epub' ? readEpub(bytes) : k === 'pdf' ? readPdf(bytes) : k === 'html' ? readHtml(bytes, name) : readText(bytes, name);
    book.kind = k;
    return book;
  }
  // bytes (Uint8Array) and file name to the radio's book; throws an Error
  // with a message for the user when the file cannot be read.
  function convert(bytes, name, opts) {
    var book = read(bytes, name);
    var r = build(book, opts);
    r.kind = book.kind;
    return r;
  }
  // A short file name for the card: up to 8 letters and digits of the title.
  function fileName(title) {
    var s = (title || '').toUpperCase().replace(/[^A-Z0-9]/g, '').slice(0, 8);
    return (s || 'BOOK') + '.TXT';
  }

  var api = {
    inflateRaw: inflateRaw, inflateZlib: inflateZlib, unzip: unzip, parseMarkup: parseMarkup, decodeEntities: decodeEntities,
    resolveHref: resolveHref, readEpub: readEpub, readPdf: readPdf, readText: readText, readHtml: readHtml, read: read,
    build: build, convert: convert, wrap: wrap, Cleaner: Cleaner, morseSeconds: morseSeconds, fmtTime: fmtTime,
    isHeadingLine: isHeadingLine, stripGutenberg: stripGutenberg, sendable: sendable, fileName: fileName, MORSE: MORSE,
    parseCMap: parseCMap, ascii85: ascii85
  };
  if (typeof module !== 'undefined' && module.exports) module.exports = api; else root.morsebook = api;
})(typeof self !== 'undefined' ? self : this);
