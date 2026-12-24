#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Morse audiobook maker: turn an EPUB, PDF, HTML or plain-text file into the
plain-text book the radio's Morse audiobook reads
(crates/morse_trainer/src/book.rs), with a chapter list, a report of the
characters mapped or dropped, and the sending time at a chosen speed.

A PC-side companion to the browser page web/morsebook.html: a command-line
tool for people who would rather run a script. It is a faithful re-derivation
in Python (standard library only) of that page's pure logic (web/morsebook.js,
ShackBox's own MIT code); the output is the same form book.rs expects.

The output (what book.rs expects): ASCII only; "# Title" lines start chapters;
paragraphs wrapped at a set width, a blank line between them; no other line
starts with "CHAPTER" (book.rs would take it for a chapter mark: such a word
moves up to the line before, and a paragraph that opens with it gets a leading
"_", a character the radio skips without a sound).

Written from the public specifications, as web/morsebook.js: RFC 1951 inflate
(here via Python's zlib), the PKWARE zip layout (here via Python's zipfile),
the EPUB 2/3 container and package rules, the PDF 1.7 reference (ISO 32000-1).
No other project's code. Standard library only (zlib, zipfile, re,
unicodedata, argparse). Nothing is sent anywhere; nothing keys a radio.
"""

import argparse
import io
import math
import re
import sys
import unicodedata
import zipfile
import zlib

MAX_SENTENCE = 200  # book.rs: longest sentence the radio plays


class BookError(Exception):
    """A file that cannot be read, with a message for the user."""


# ----------------------------------------------------------------- inflate
def inflate_zlib(data, partial=False):
    """FlateDecode: zlib- or raw-deflate bytes. With ``partial``, a stream cut
    short gives what was decoded so far (some PDF streams end early)."""
    data = bytes(data)
    last_err = None
    for wbits in (15, -15):
        d = zlib.decompressobj(wbits)
        try:
            out = d.decompress(data)
        except zlib.error as e:
            last_err = e
            continue
        try:
            out += d.flush()
        except zlib.error as e:
            if not partial:
                raise BookError("bad deflate data: %s" % e)
        return out
    raise BookError("bad deflate data: %s" % last_err)


# ----------------------------------------------------------------- text
_WIN = ['\u20AC', '', '\u201A', '\u0192', '\u201E', '\u2026', '\u2020',
        '\u2021', '\u02C6', '\u2030', '\u0160', '\u2039', '\u0152', '',
        '\u017D', '', '', '\u2018', '\u2019', '\u201C', '\u201D', '\u2022',
        '\u2013', '\u2014', '\u02DC', '\u2122', '\u0161', '\u203A', '\u0153',
        '', '\u017E', '\u0178']


def win_ansi(code):
    """Windows-1252 0x80-0x9F (WinAnsiEncoding); the rest is Latin-1."""
    if 0x80 <= code < 0xA0:
        return _WIN[code - 0x80]
    return chr(code)


def _strip_bom(s):
    return s[1:] if s[:1] == '\ufeff' else s


def utf8(data):
    return _strip_bom(bytes(data).decode('utf-8'))


def decode_text(data):
    """Text of a file: UTF-8 (or UTF-16 with its BOM); bytes that are not
    valid UTF-8 are read as Windows-1252."""
    b = bytes(data)
    if b[:2] == b'\xff\xfe':
        return b[2:].decode('utf-16le', 'replace')
    if b[:2] == b'\xfe\xff':
        return b[2:].decode('utf-16be', 'replace')
    try:
        return _strip_bom(b.decode('utf-8'))
    except UnicodeDecodeError:
        return ''.join(win_ansi(c) for c in b)


# ----------------------------------------------------------------- zip
class _Zip:
    """A read-only view of a zip archive (EPUB), case-insensitive by name."""

    def __init__(self, data):
        try:
            self._zf = zipfile.ZipFile(io.BytesIO(bytes(data)))
        except zipfile.BadZipFile as e:
            raise BookError("not a zip file: %s" % e)
        self._infos = self._zf.infolist()

    def _find(self, name):
        for i in self._infos:
            if i.filename == name:
                return i
        low = name.lower()
        for i in self._infos:
            if i.filename.lower() == low:
                return i
        return None

    def has(self, name):
        return self._find(name) is not None

    def read(self, name):
        info = self._find(name)
        if info is None:
            raise BookError("missing in the zip: " + name)
        if info.flag_bits & 0x1:
            raise BookError("encrypted zip entry: " + name)
        try:
            return self._zf.read(info)
        except (RuntimeError, NotImplementedError, zipfile.BadZipFile) as e:
            raise BookError("cannot read zip entry %s: %s" % (name, e))

    def text(self, name):
        return decode_text(self.read(name))


# ----------------------------------------------------------------- markup
_VOID = {'br', 'hr', 'img', 'meta', 'link', 'input', 'area', 'base', 'col',
         'embed', 'source', 'wbr', 'param', 'track'}
_NAMED = {
    'amp': '&', 'lt': '<', 'gt': '>', 'quot': '"', 'apos': "'",
    'nbsp': '\u00A0', 'shy': '\u00AD', 'mdash': '\u2014', 'ndash': '\u2013',
    'hellip': '\u2026', 'lsquo': '\u2018', 'rsquo': '\u2019',
    'sbquo': '\u201A', 'ldquo': '\u201C', 'rdquo': '\u201D',
    'bdquo': '\u201E', 'laquo': '\u00AB', 'raquo': '\u00BB',
    'lsaquo': '\u2039', 'rsaquo': '\u203A', 'copy': '\u00A9',
    'reg': '\u00AE', 'trade': '\u2122', 'deg': '\u00B0', 'times': '\u00D7',
    'divide': '\u00F7', 'frac12': '\u00BD', 'frac14': '\u00BC',
    'frac34': '\u00BE', 'szlig': '\u00DF', 'aelig': '\u00E6',
    'AElig': '\u00C6', 'oelig': '\u0153', 'OElig': '\u0152',
    'oslash': '\u00F8', 'Oslash': '\u00D8', 'eth': '\u00F0',
    'thorn': '\u00FE', 'iexcl': '\u00A1', 'iquest': '\u00BF',
    'sect': '\u00A7', 'para': '\u00B6', 'middot': '\u00B7', 'bull': '\u2022',
    'pound': '\u00A3', 'euro': '\u20AC', 'cent': '\u00A2',
    'dagger': '\u2020', 'Dagger': '\u2021', 'prime': '\u2032',
    'Prime': '\u2033', 'ensp': '\u2002', 'emsp': '\u2003',
    'thinsp': '\u2009', 'zwj': '\u200D', 'zwnj': '\u200C',
}
_ACCENTS = {'acute': '\u0301', 'grave': '\u0300', 'circ': '\u0302',
            'uml': '\u0308', 'tilde': '\u0303', 'cedil': '\u0327',
            'ring': '\u030A'}
_ENT_RE = re.compile(r'&(#[xX][0-9a-fA-F]+|#[0-9]+|[A-Za-z][A-Za-z0-9]*);')
_ACC_RE = re.compile(r'^([A-Za-z])(acute|grave|circ|uml|tilde|cedil|ring)$')


def _entity(name):
    if name[0] == '#':
        try:
            cp = int(name[2:], 16) if name[1] in 'xX' else int(name[1:], 10)
        except (ValueError, IndexError):
            return ''
        if 0 < cp <= 0x10FFFF and not (0xD800 <= cp <= 0xDFFF):
            return chr(cp)
        return ''
    if name in _NAMED:
        return _NAMED[name]
    m = _ACC_RE.match(name)
    if m:
        return unicodedata.normalize('NFC', m.group(1) + _ACCENTS[m.group(2)])
    return ''


def decode_entities(s):
    if '&' not in s:
        return s
    return _ENT_RE.sub(lambda m: _entity(m.group(1)), s)


def _local_name(n):
    c = n.rfind(':')
    return (n[c + 1:] if c >= 0 else n).lower()


_TAG_RE = re.compile(r'^([A-Za-z_][^\s/>]*)')
_ATTR_RE = re.compile(
    r'([^\s=/>]+)(?:\s*=\s*(?:"([^"]*)"|\'([^\']*)\'|([^\s>]+)))?')


def parse_markup(s):
    """A forgiving XML/XHTML/HTML reader into a small tree: dicts
    {'name','attrs','children'} for elements, {'text'} for text."""
    top = {'name': '#root', 'attrs': {}, 'children': []}
    stack = [top]
    i, n = 0, len(s)

    def cur():
        return stack[-1]

    def add_text(t):
        if not t:
            return
        ch = cur()['children']
        if ch and 'text' in ch[-1]:
            ch[-1]['text'] += t
        else:
            ch.append({'text': t})

    while i < n:
        lt = s.find('<', i)
        if lt < 0:
            lt = n
        if lt > i:
            add_text(decode_entities(s[i:lt]))
        if lt >= n:
            break
        if s.startswith('<!--', lt):
            e = s.find('-->', lt + 4)
            i = n if e < 0 else e + 3
            continue
        if s.startswith('<![CDATA[', lt):
            e = s.find(']]>', lt)
            add_text(s[lt + 9:(n if e < 0 else e)])
            i = n if e < 0 else e + 3
            continue
        if lt + 1 < n and s[lt + 1] == '?':
            e = s.find('?>', lt)
            i = n if e < 0 else e + 2
            continue
        if lt + 1 < n and s[lt + 1] == '!':
            depth, j0 = 0, lt + 2
            while j0 < n:
                c = s[j0]
                if c == '[':
                    depth += 1
                elif c == ']':
                    depth -= 1
                elif c == '>' and depth <= 0:
                    break
                j0 += 1
            i = j0 + 1
            continue
        if lt + 1 < n and s[lt + 1] == '/':
            e = s.find('>', lt)
            cn = _local_name(s[lt + 2:(n if e < 0 else e)].strip())
            for k in range(len(stack) - 1, 0, -1):
                if stack[k]['name'] == cn:
                    del stack[k:]
                    break
            i = n if e < 0 else e + 1
            continue
        j, q = lt + 1, None
        while j < n:
            c = s[j]
            if q:
                if c == q:
                    q = None
            elif c == '"' or c == "'":
                q = c
            elif c == '>':
                break
            j += 1
        body = s[lt + 1:j]
        m = _TAG_RE.match(body)
        if not m:
            add_text('<')
            i = lt + 1
            continue
        i = j + 1
        self_close = bool(re.search(r'/\s*$', body))
        name = _local_name(m.group(1))
        attrs = {}
        for a in _ATTR_RE.finditer(body, m.end(1)):
            v = (a.group(2) if a.group(2) is not None else
                 a.group(3) if a.group(3) is not None else
                 a.group(4) if a.group(4) is not None else '')
            attrs[a.group(1).lower()] = decode_entities(v)
        node = {'name': name, 'attrs': attrs, 'children': []}
        cur()['children'].append(node)
        if self_close or name in _VOID:
            continue
        if name == 'script' or name == 'style':
            end_re = re.compile(r'</\s*(?:[A-Za-z0-9_-]+:)?' + name + r'\s*>',
                                re.I)
            em = end_re.search(s, i)
            i = (em.end() if em else n)
            continue
        stack.append(node)
    return top


def text_of(node):
    if 'text' in node:
        return node['text']
    return ''.join(text_of(c) for c in node.get('children', []))


def find_all(node, name, out=None):
    if out is None:
        out = []
    for c in node.get('children', []):
        if c.get('name') == name:
            out.append(c)
        find_all(c, name, out)
    return out


def first(node, name):
    a = find_all(node, name)
    return a[0] if a else None


def child_els(node, name=None):
    return [c for c in node.get('children', [])
            if c.get('name') and (not name or c['name'] == name)]


def squash(t):
    return re.sub(r'\s+', ' ', t).strip()


# ----------------------------------------------------------------- paths
def dir_of(p):
    k = p.rfind('/')
    return '' if k < 0 else p[:k + 1]


def _unquote(h):
    try:
        import urllib.parse
        return urllib.parse.unquote(h)
    except Exception:
        return h


def resolve_href(base, href):
    """A link relative to ``base`` (a directory ending in '/'): dict with
    'file' and 'frag'."""
    frag, h = None, href
    hash_ = h.find('#')
    if hash_ >= 0:
        frag, h = h[hash_ + 1:], h[:hash_]
    qm = h.find('?')
    if qm >= 0:
        h = h[:qm]
    h = _unquote(h)
    if frag:
        frag = _unquote(frag)
    full = None if h == '' else (h[1:] if h[:1] == '/' else base + h)
    file = None
    if full is not None:
        parts = []
        for seg in full.split('/'):
            if seg == '..':
                if parts:
                    parts.pop()
            elif seg != '.' and seg != '':
                parts.append(seg)
        file = '/'.join(parts)
    return {'file': file, 'frag': frag}


# ----------------------------------------------------------------- items
# A book is read into {title, author, items, notes}: items are
# {'kind':'chapter','title'} | {'kind':'para','text'[,'lines']} |
# {'kind':'heading','text','level'}.

def toc_level(entries):
    lst = entries
    while len(lst) == 1 and lst[0]['kids']:
        lst = lst[0]['kids']
    out = []
    for e in lst:
        t = e.get('target')
        if t and t.get('file') is not None:
            out.append(e)
        else:
            out.extend(toc_level(e['kids']))
    return out


_SKIP_EL = {'head', 'script', 'style', 'nav', 'svg', 'math', 'object',
            'audio', 'video', 'button', 'noscript', 'template', 'title',
            'rt', 'rp'}
_BLOCK_EL = {'p', 'div', 'section', 'article', 'header', 'footer', 'main',
             'aside', 'blockquote', 'pre', 'li', 'ul', 'ol', 'dl', 'dt', 'dd',
             'table', 'tr', 'td', 'th', 'caption', 'figure', 'figcaption',
             'hr', 'address', 'body', 'h1', 'h2', 'h3', 'h4', 'h5', 'h6'}
_SKIP_TYPE = re.compile(
    r'\b(noteref|footnote|endnote|rearnote|pagebreak|doc-noteref|'
    r'doc-footnote|doc-endnote|doc-pagebreak|doc-backlink)\b')
_H_RE = re.compile(r'^h([1-6])$')


def html_items(tree, targets, items):
    """Paragraphs and headings of an (X)HTML document. ``targets`` maps
    element ids to chapter titles: a chapter mark goes in where the id is."""
    buf = ['']
    heading = [0]
    found = {}

    def flush():
        t = squash(buf[0])
        buf[0] = ''
        if not t:
            return
        if heading[0]:
            items.append({'kind': 'heading', 'text': t, 'level': heading[0]})
        else:
            items.append({'kind': 'para', 'text': t})

    def walk(node):
        if 'text' in node:
            buf[0] += node['text']
            return
        nm = node['name']
        at = node.get('attrs', {})
        if nm in _SKIP_EL:
            return
        ty = at.get('epub:type', '') + ' ' + at.get('role', '')
        if (_SKIP_TYPE.search(ty) or 'hidden' in at
                or at.get('aria-hidden') == 'true'):
            return
        idv = at.get('id')
        if idv and targets and targets.get(idv) and idv not in found:
            found[idv] = True
            flush()
            for t in targets[idv]:
                items.append({'kind': 'chapter', 'title': t})
        if nm == 'br':
            buf[0] += ' '
            return
        h = _H_RE.match(nm)
        block = nm in _BLOCK_EL
        if block:
            flush()
        was = heading[0]
        if h:
            heading[0] = int(h.group(1))
        for c in node.get('children', []):
            walk(c)
        if block:
            flush()
        heading[0] = was

    walk(tree)
    flush()
    return found


def read_epub(data):
    z = _Zip(data)
    notes = []
    if not z.has('META-INF/container.xml'):
        raise BookError('not an EPUB: no META-INF/container.xml')
    cont = parse_markup(z.text('META-INF/container.xml'))
    rf = first(cont, 'rootfile')
    if not rf or not rf['attrs'].get('full-path'):
        raise BookError('not an EPUB: no package file named in container.xml')
    opf_path = rf['attrs']['full-path']
    base = dir_of(opf_path)
    opf = parse_markup(z.text(opf_path))
    meta = first(opf, 'metadata') or opf
    t_el = first(meta, 'title')
    a_el = first(meta, 'creator')
    manifest, by_file = {}, {}
    man_root = first(opf, 'manifest') or opf
    for it in find_all(man_root, 'item'):
        at = it['attrs']
        if not at.get('id') or not at.get('href'):
            continue
        f = resolve_href(base, at['href'])['file']
        m = {'file': f, 'type': at.get('media-type', ''),
             'props': at.get('properties', '')}
        manifest[at['id']] = m
        by_file[f] = m
    spine_el = first(opf, 'spine')
    if not spine_el:
        raise BookError('EPUB package has no spine (reading order)')
    # DRM: encrypted content documents cannot be read (fonts are fine).
    if z.has('META-INF/encryption.xml'):
        enc = parse_markup(z.text('META-INF/encryption.xml'))
        for cr in find_all(enc, 'cipherreference'):
            f = resolve_href('', cr['attrs'].get('uri', ''))['file']
            item = by_file.get(f)
            if item and re.search(r'html|xml', item['type']):
                raise BookError('this EPUB is locked (DRM): its text is '
                                'encrypted and cannot be read')
    # Table of contents: EPUB 3 nav document, else EPUB 2 NCX.
    toc, nav_file = [], None
    nav_item = next((m for m in manifest.values()
                     if re.search(r'\bnav\b', m['props'])), None)
    if nav_item and z.has(nav_item['file']):
        nav_file = nav_item['file']
        nt = parse_markup(z.text(nav_item['file']))
        navs = find_all(nt, 'nav')
        nav = next((nv for nv in navs if re.search(
            r'\btoc\b', nv['attrs'].get('epub:type', '') + ' '
            + nv['attrs'].get('role', ''))), navs[0] if navs else None)
        nbase = dir_of(nav_item['file'])

        def nav_list(ol):
            out = []
            for li in child_els(ol, 'li'):
                a = next((c for c in child_els(li)
                          if c['name'] in ('a', 'span')), None)
                sub = next(iter(child_els(li, 'ol')), None)
                out.append({
                    'title': squash(text_of(a)) if a else '',
                    'target': (resolve_href(nbase, a['attrs']['href'])
                               if a and a['attrs'].get('href') else None),
                    'kids': nav_list(sub) if sub else [],
                })
            return out

        ol = first(nav, 'ol') if nav else None
        if ol:
            toc = nav_list(ol)
    if not toc:
        ncx_id = spine_el['attrs'].get('toc')
        ncx = manifest.get(ncx_id) if ncx_id else None
        if not ncx:
            ncx = next((m for m in manifest.values()
                        if re.search(r'ncx', m['type'])), None)
        if ncx and z.has(ncx['file']):
            xt = parse_markup(z.text(ncx['file']))
            xbase = dir_of(ncx['file'])

            def points(node):
                out = []
                for np in child_els(node, 'navpoint'):
                    lab = first(np, 'navlabel')
                    c = next(iter(child_els(np, 'content')), None)
                    out.append({
                        'title': squash(text_of(lab)) if lab else '',
                        'target': (resolve_href(xbase, c['attrs']['src'])
                                   if c and c['attrs'].get('src') else None),
                        'kids': points(np),
                    })
                return out

            nmap = first(xt, 'navmap')
            if nmap:
                toc = points(nmap)
    entries = toc_level(toc)
    # Chapter marks per file: at the start (no fragment) or at an id.
    marks = {}
    for k, e in enumerate(entries):
        f = e['target']['file']
        mk = marks.setdefault(f, {'start': [], 'ids': {}, 'order': []})
        title = e['title'] or ('Chapter ' + str(k + 1))
        if not e['target']['frag']:
            mk['start'].append(title)
        else:
            frag = e['target']['frag']
            mk['ids'].setdefault(frag, []).append(title)
            mk['order'].append(frag)
    items, used = [], 0
    for ir in child_els(spine_el, 'itemref'):
        at = ir['attrs']
        m = manifest.get(at.get('idref'))
        if not m or at.get('linear') == 'no' or m['file'] == nav_file:
            continue
        if not re.search(r'html|xml', m['type']) or re.search(r'ncx',
                                                              m['type']):
            continue
        if not z.has(m['file']):
            notes.append('missing from the EPUB: ' + m['file'])
            continue
        mk = marks.get(m['file'])
        if mk:
            for t in mk['start']:
                items.append({'kind': 'chapter', 'title': t})
                used += 1
        start_at = len(items)
        doc = parse_markup(z.text(m['file']))
        body = first(doc, 'body') or doc
        found = html_items(body, mk['ids'] if mk else None, items)
        if mk:
            lost = [idv for idv in mk['order'] if idv not in found]
            seen = set()
            insert_at = [start_at]
            for idv in lost:
                if idv in seen:
                    continue
                seen.add(idv)
                for t in mk['ids'][idv]:
                    items.insert(insert_at[0], {'kind': 'chapter',
                                                'title': t})
                    insert_at[0] += 1
            used += len(mk['order'])
    if entries:
        notes.append('chapters from the table of contents: ' + str(
            len(entries)))
    else:
        notes.append('no table of contents: chapters from the headings')
        headings_to_chapters(items)
    return {
        'title': squash(text_of(t_el)) if t_el else '',
        'author': squash(text_of(a_el)) if a_el else '',
        'items': items, 'notes': notes,
    }


def headings_to_chapters(items):
    """No table of contents: chapter marks at the top heading level used more
    than once (a lone h1 is the book's title), else the top level there is;
    without headings, the text rules."""
    count = [0] * 7
    for it in items:
        if it['kind'] == 'heading':
            count[it['level']] += 1
    lv = 0
    for l in range(1, 4):
        if not lv and count[l] > 1:
            lv = l
    for l in range(1, 4):
        if not lv and count[l] > 0:
            lv = l
    if not lv:
        text_chapters(items)
        return
    k = 0
    while k < len(items):
        it = items[k]
        if it['kind'] != 'heading' or it['level'] != lv:
            k += 1
            continue
        title = it['text']
        while (k + 1 < len(items) and items[k + 1]['kind'] == 'heading'
               and items[k + 1]['level'] == lv + 1):
            title += ' ' + items[k + 1]['text']
            del items[k + 1]
        items[k] = {'kind': 'chapter', 'title': title}
        k += 1


# ----------------------------------------------------------------- text rules
_NUMWORD = (r'(?:\d+|[ivxlcdm]+|one|two|three|four|five|six|seven|eight|nine|'
            r'ten|eleven|twelve|thirteen|fourteen|fifteen|sixteen|seventeen|'
            r'eighteen|nineteen|twenty|thirty|forty|fifty|sixty|seventy|'
            r'eighty|ninety|hundred|first|second|third|fourth|fifth|sixth|'
            r'seventh|eighth|ninth|tenth|eleventh|twelfth|last|the)')
_HEAD_RE = re.compile(
    r'^(?:chapter|book|part|volume|letter|canto|stave|section)\s+'
    + _NUMWORD + r'\b', re.I)
_HEAD_ALONE = re.compile(
    r'^(?:prologue|epilogue|preface|introduction|foreword|afterword|'
    r'conclusion|appendix|postscript)\b[\s.:!-]*$', re.I)


def is_heading_line(line):
    t = line.strip()
    if not t or len(t) > 80:
        return False
    if re.match(r'^#+\s*\S', t):
        return True
    return bool(_HEAD_RE.match(t) or _HEAD_ALONE.match(t))


def heading_title(line):
    return re.sub(r'^#+\s*', '', line.strip())


def text_chapters(items):
    k = 0
    while k < len(items):
        it = items[k]
        if it['kind'] not in ('para', 'heading'):
            k += 1
            continue
        lines = it.get('lines', [it['text']])
        if not is_heading_line(lines[0]):
            k += 1
            continue
        rest = ' '.join(lines[1:]).strip()
        items[k:k + 1] = [{'kind': 'chapter', 'title': heading_title(lines[0])}]
        if rest:
            items.insert(k + 1, {'kind': 'para', 'text': rest})
        k += 1


_PG_START = re.compile(r'\*\s*\*\s*\*\s*START OF (?:THE|THIS) PROJECT GUTENBERG',
                       re.I)
_PG_END = re.compile(r'\*\s*\*\s*\*\s*END OF (?:THE|THIS) PROJECT GUTENBERG',
                     re.I)


def _pg_text(it):
    return it['title'] if it['kind'] == 'chapter' else it['text']


def strip_gutenberg(items):
    """Drop Project Gutenberg's header (up to its START line) and its licence
    (from its END line). Returns how many items went."""
    s = e = -1
    for k in range(len(items)):
        if _PG_START.search(_pg_text(items[k])):
            s = k
            break
    for k in range(max(0, s + 1), len(items)):
        if _PG_END.search(_pg_text(items[k])):
            e = k
            break
    if s < 0 and e < 0:
        return 0
    before = len(items)
    if e >= 0:
        del items[e:]
        while items and items[-1]['kind'] == 'chapter':
            items.pop()
    if s >= 0:
        del items[:s + 1]
    return before - len(items)


def read_text(data, name):
    s = re.sub(r'\r\n?', '\n', decode_text(data))
    title = author = ''
    head = s[:20000]
    m = re.search(r'^Title:\s*(.+)$', head, re.M)
    if m and _PG_START.search(s):
        title = m.group(1).strip()
    m = re.search(r'^Author:\s*(.+)$', head, re.M)
    if m and _PG_START.search(s):
        author = m.group(1).strip()
    items, lines = [], []

    def end():
        if lines:
            items.append({'kind': 'para', 'text': ' '.join(lines),
                          'lines': list(lines)})
        lines.clear()

    for raw in s.split('\n'):
        line = raw.replace('\f', '').strip()
        if '\f' in raw:
            end()
        if not line:
            end()
            continue
        if _PG_START.search(line) or _PG_END.search(line):
            end()
            lines.append(line)
            end()
            continue
        if (lines and is_heading_line(line)
                and re.search(r'[.!?:\'"]$|^\s*$', lines[-1])
                and len(line) < 40):
            end()
        lines.append(line)
    end()
    text_chapters(items)
    return {'title': title or re.sub(r'\.[^.]*$', '', name or ''),
            'author': author, 'items': items, 'notes': []}


def read_html(data, name):
    tree = parse_markup(decode_text(data))
    t = first(tree, 'title')
    items = []
    html_items(first(tree, 'body') or tree, None, items)
    headings_to_chapters(items)
    return {'title': squash(text_of(t)) if t else re.sub(r'\.[^.]*$', '',
                                                         name or ''),
            'author': '', 'items': items, 'notes': []}


# ----------------------------------------------------------------- PDF
class _Name:
    __slots__ = ('name',)

    def __init__(self, name):
        self.name = name


class _Ref:
    __slots__ = ('num', 'gen')

    def __init__(self, num, gen):
        self.num, self.gen = num, gen


class _PStr:
    __slots__ = ('s',)

    def __init__(self, s):
        self.s = s


class _Op:
    __slots__ = ('op',)

    def __init__(self, op):
        self.op = op


class _PStream:
    __slots__ = ('dict', 'data')

    def __init__(self, d, data):
        self.dict, self.data = d, data


_EOF = ('eof',)
_DELIM = '()<>[]{}/%'
_NUM_RE = re.compile(r'^[+-]?(\d+\.?\d*|\.\d+)$')


def _is_ws(c):
    return c in (0, 9, 10, 12, 13, 32)


class _Lexer:
    def __init__(self, s, pos=0):
        self.s, self.pos = s, pos

    def skip(self):
        s = self.s
        n = len(s)
        while self.pos < n:
            c = ord(s[self.pos])
            if _is_ws(c):
                self.pos += 1
            elif c == 37:  # %
                while self.pos < n and s[self.pos] not in '\n\r':
                    self.pos += 1
            else:
                break

    def literal(self):
        s = self.s
        i = self.pos + 1
        depth = 1
        out = []
        n = len(s)
        while i < n:
            c = s[i]
            i += 1
            if c == '\\':
                if i >= n:
                    break
                d = s[i]
                i += 1
                if d == 'n':
                    out.append('\n')
                elif d == 'r':
                    out.append('\r')
                elif d == 't':
                    out.append('\t')
                elif d == 'b':
                    out.append('\b')
                elif d == 'f':
                    out.append('\f')
                elif d == '\r':
                    if i < n and s[i] == '\n':
                        i += 1
                elif d == '\n':
                    pass
                elif '0' <= d <= '7':
                    o = d
                    while len(o) < 3 and i < n and '0' <= s[i] <= '7':
                        o += s[i]
                        i += 1
                    out.append(chr(int(o, 8) & 255))
                else:
                    out.append(d)
            elif c == '(':
                depth += 1
                out.append(c)
            elif c == ')':
                depth -= 1
                if depth == 0:
                    break
                out.append(c)
            else:
                out.append(c)
        self.pos = i
        return _PStr(''.join(out))

    def token(self):
        self.skip()
        s = self.s
        p = self.pos
        n = len(s)
        if p >= n:
            return _EOF
        c = s[p]
        if c == '(':
            return self.literal()
        if c == '<':
            if p + 1 < n and s[p + 1] == '<':
                self.pos += 2
                return ('<<',)
            e = s.find('>', p)
            if e < 0:
                e = n
            hx = re.sub(r'[^0-9A-Fa-f]', '', s[p + 1:e])
            if len(hx) & 1:
                hx += '0'
            out = ''.join(chr(int(hx[i:i + 2], 16)) for i in range(0, len(hx),
                                                                    2))
            self.pos = e + 1
            return _PStr(out)
        if c == '>':
            if p + 1 < n and s[p + 1] == '>':
                self.pos += 2
                return ('>>',)
            self.pos += 1
            return ('>',)
        if c in '[]{}':
            self.pos += 1
            return (c,)
        q = p + (1 if c == '/' else 0)
        while q < n and not _is_ws(ord(s[q])) and s[q] not in _DELIM:
            q += 1
        if c == '/':
            self.pos = q
            nm = re.sub(r'#([0-9A-Fa-f]{2})',
                        lambda m: chr(int(m.group(1), 16)), s[p + 1:q])
            return _Name(nm)
        if q == p:
            self.pos += 1
            return (c,)
        w = s[p:q]
        self.pos = q
        if _NUM_RE.match(w):
            if '.' in w:
                return float(w)
            return int(w)
        if w == 'true':
            return True
        if w == 'false':
            return False
        if w == 'null':
            return None
        return _Op(w)


def _tt(x):
    return isinstance(x, tuple) and len(x) >= 1 and isinstance(x[0], str)


def pdf_value(lex, t, depth=0):
    if depth > 100:
        raise BookError('PDF nested too deeply')
    if _tt(t) and t[0] == '[':
        arr = []
        while True:
            x = lex.token()
            if x is _EOF or (_tt(x) and x[0] == ']'):
                break
            arr.append(pdf_value(lex, x, depth + 1))
        return arr
    if _tt(t) and t[0] == '<<':
        d = {}
        while True:
            k = lex.token()
            if k is _EOF or (_tt(k) and k[0] == '>>'):
                break
            if not isinstance(k, _Name):
                continue
            v = lex.token()
            if v is _EOF or (_tt(v) and v[0] == '>>'):
                d[k.name] = None
                break
            d[k.name] = pdf_value(lex, v, depth + 1)
        return d
    if isinstance(t, int) and not isinstance(t, bool) and t >= 0:
        save = lex.pos
        g = lex.token()
        if isinstance(g, int) and not isinstance(g, bool):
            r = lex.token()
            if isinstance(r, _Op) and r.op == 'R':
                return _Ref(t, g)
        lex.pos = save
    return t


def _latin1(data):
    return bytes(data).decode('latin-1')


def _str_bytes(s):
    return s.encode('latin-1', 'replace')


def ascii85(data):
    s = re.sub(r'\s', '', _latin1(data))
    if s.startswith('<~'):
        s = s[2:]
    end = s.find('~>')
    if end >= 0:
        s = s[:end]
    out = bytearray()
    tup = []

    def put(t, cnt):
        v = 0
        for k in range(5):
            v = v * 85 + (t[k] if k < len(t) else 84)
        for k in range(cnt):
            out.append((v // (256 ** (3 - k))) & 255)

    for ch in s:
        c = ord(ch)
        if c == 122 and not tup:  # 'z'
            out.extend((0, 0, 0, 0))
            continue
        if c < 33 or c > 117:
            continue
        tup.append(c - 33)
        if len(tup) == 5:
            put(tup, 4)
            tup = []
    if len(tup) > 1:
        put(tup, len(tup) - 1)
    return bytes(out)


def ascii_hex(data):
    s = _latin1(data)
    e = s.find('>')
    return _str_bytes(_Lexer('<' + (s[:e] if e >= 0 else s) + '>').token().s)


def unpredict(data, parms):
    pred = parms.get('Predictor') if parms else None
    if not pred or pred < 10:
        return data
    colors = parms.get('Colors') or 1
    bpc = parms.get('BitsPerComponent') or 8
    cols = parms.get('Columns') or 1
    bpp = -(-(colors * bpc) // 8)
    row = -(-(cols * colors * bpc) // 8)
    rows = len(data) // (row + 1)
    out = bytearray(rows * row)
    prev = bytearray(row)
    for r in range(rows):
        f = data[r * (row + 1)]
        src = r * (row + 1) + 1
        cur = bytearray(row)
        for i in range(row):
            x = data[src + i]
            a = cur[i - bpp] if i >= bpp else 0
            b = prev[i]
            c = prev[i - bpp] if i >= bpp else 0
            if f == 1:
                x += a
            elif f == 2:
                x += b
            elif f == 3:
                x += (a + b) >> 1
            elif f == 4:
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                x += a if pa <= pb and pa <= pc else b if pb <= pc else c
            cur[i] = x & 255
        out[r * row:(r + 1) * row] = cur
        prev = cur
    return bytes(out)


_OBJ_RE = re.compile(r'(\d+)\s+(\d+)\s+obj\b')
_TRAILER_RE = re.compile(r'trailer\s*<<')


class _Pdf:
    def __init__(self, data):
        self.bytes = bytes(data)
        self.s = _latin1(data)
        self.objs = {}
        self.trailers = []
        self.root = None
        s = self.s
        pos = 0
        while True:
            m = _OBJ_RE.search(s, pos)
            if not m:
                break
            num = int(m.group(1))
            lex = _Lexer(s, m.end())
            try:
                v = pdf_value(lex, lex.token())
            except BookError:
                pos = m.end()
                continue
            lex.skip()
            if isinstance(v, dict) and s.startswith('stream', lex.pos):
                p = lex.pos + 6
                if p < len(s) and s[p] == '\r':
                    p += 1
                if p < len(s) and s[p] == '\n':
                    p += 1
                length = v.get('Length')
                end = None
                if (isinstance(length, int) and length >= 0
                        and p + length <= len(s)
                        and s[p + length:p + length + 40].find('endstream')
                        >= 0):
                    end = p + length
                else:
                    end = s.find('endstream', p)
                    if end < 0:
                        end = len(s)
                    if end > 0 and s[end - 1] == '\n':
                        end -= 1
                    if end > 0 and s[end - 1] == '\r':
                        end -= 1
                self.objs[num] = _PStream(v, self.bytes[p:end])
                ty = v.get('Type')
                if isinstance(ty, _Name) and ty.name == 'XRef':
                    self.trailers.append(v)
                pos = max(end, m.end())
            else:
                self.objs[num] = v
                pos = m.end()
        for m in _TRAILER_RE.finditer(s):
            tl = _Lexer(s, m.end() - 2)
            try:
                self.trailers.append(pdf_value(tl, tl.token()))
            except BookError:
                pass
        # Objects inside object streams (PDF 1.5).
        for o in list(self.objs.values()):
            if not isinstance(o, _PStream):
                continue
            ty = o.dict.get('Type')
            if not (isinstance(ty, _Name) and ty.name == 'ObjStm'):
                continue
            try:
                data2 = _latin1(self.decode(o))
            except BookError:
                continue
            n = o.dict.get('N') or 0
            first_off = o.dict.get('First') or 0
            hl = _Lexer(data2, 0)
            pairs = []
            for _ in range(int(n)):
                on = hl.token()
                off = hl.token()
                if not (isinstance(on, int) and isinstance(off, int)):
                    break
                pairs.append((on, off))
            for on, off in pairs:
                if on in self.objs:
                    continue
                l2 = _Lexer(data2, first_off + off)
                try:
                    self.objs[on] = pdf_value(l2, l2.token())
                except BookError:
                    pass

    def get(self, x):
        guard = 0
        while isinstance(x, _Ref) and guard < 32:
            x = self.objs.get(x.num)
            guard += 1
        return None if x is None else x

    def dict_of(self, x):
        x = self.get(x)
        if isinstance(x, _PStream):
            return x.dict
        if isinstance(x, dict):
            return x
        return None

    def trailer(self, key):
        for t in reversed(self.trailers):
            if key in t:
                return t[key]
        return None

    def decode(self, st):
        data = st.data
        f = self.get(st.dict.get('Filter'))
        parms = self.get(st.dict.get('DecodeParms'))
        fl = f if isinstance(f, list) else ([f] if f else [])
        pl = parms if isinstance(parms, list) else [parms]
        for k in range(len(fl)):
            nn = self.get(fl[k])
            nm = nn.name if isinstance(nn, _Name) else ''
            pm = self.get(pl[k]) if k < len(pl) else None
            if nm in ('FlateDecode', 'Fl'):
                data = unpredict(inflate_zlib(data, True),
                                 pm if isinstance(pm, dict) else None)
            elif nm in ('ASCIIHexDecode', 'AHx'):
                data = ascii_hex(data)
            elif nm in ('ASCII85Decode', 'A85'):
                data = ascii85(data)
            else:
                raise BookError('unsupported PDF filter ' + nm)
        return data

    def font(self, fd):
        fd = self.dict_of(fd)
        font = {'two': False, 'cmap': None, 'enc': None, 'widths': None,
                'firstChar': 0, 'dw': 0.5, 'known': False, 'cw': None}
        if not fd:
            return font
        sub = self.get(fd.get('Subtype'))
        font['two'] = isinstance(sub, _Name) and sub.name == 'Type0'
        tu = self.get(fd.get('ToUnicode'))
        if isinstance(tu, _PStream):
            try:
                cm = parse_cmap(_latin1(self.decode(tu)))
                font['cmap'] = cm['map']
                if len(cm['lens']) == 1:
                    font['two'] = cm['lens'][0] == 2
            except BookError:
                pass
        if font['two']:
            desc = self.get(fd.get('DescendantFonts'))
            df = self.dict_of(desc[0] if isinstance(desc, list) and desc
                              else None)
            if df:
                dw = self.get(df.get('DW'))
                font['dw'] = (dw / 1000) if isinstance(dw, (int, float)) else 1
                w = self.get(df.get('W'))
                if isinstance(w, list):
                    font['cw'] = {}
                    i = 0
                    while i < len(w):
                        c0 = self.get(w[i])
                        nx = self.get(w[i + 1]) if i + 1 < len(w) else None
                        if isinstance(nx, list):
                            for kk, v in enumerate(nx):
                                if isinstance(v, (int, float)):
                                    font['cw'][c0 + kk] = v / 1000
                            i += 2
                        else:
                            wv = self.get(w[i + 2]) if i + 2 < len(w) else 0
                            c = c0
                            while c <= nx and c - c0 < 65536:
                                font['cw'][c] = (wv or 0) / 1000
                                c += 1
                            i += 3
                    font['known'] = True
            return font
        enc = self.get(fd.get('Encoding'))
        table = [win_ansi(k) for k in range(256)]
        if isinstance(enc, dict):
            diffs = self.get(enc.get('Differences'))
            at = 0
            if isinstance(diffs, list):
                for d in diffs:
                    if isinstance(d, (int, float)) and not isinstance(d, bool):
                        at = int(d)
                    elif isinstance(d, _Name):
                        if at < 256:
                            table[at] = glyph_text(d.name)
                        at += 1
        font['enc'] = table
        ws = self.get(fd.get('Widths'))
        if isinstance(ws, list):
            font['widths'] = [((self.get(v) or 0) / 1000) for v in ws]
            font['firstChar'] = self.get(fd.get('FirstChar')) or 0
            font['known'] = True
        return font

    def page_lines(self, page, stats):
        self_pdf = self
        lines = []
        cur = [None]
        fonts = {}

        def get_font(res, nm):
            fr = self_pdf.dict_of(res.get('Font') if res else None)
            ref = fr.get(nm) if fr else None
            key = ref.num if isinstance(ref, _Ref) else nm
            if key not in fonts:
                fonts[key] = self_pdf.font(ref)
            return fonts[key]

        st_box = [None]

        def emit(text, x, y, size, end_x, force, no_gap):
            if not text:
                return
            c = cur[0]
            if (c is None
                    or abs(y - c['y']) > 0.5 * max(size, c['size'])):
                if c and c['text'].strip():
                    lines.append(c)
                cur[0] = {'y': y, 'x': x, 'endX': end_x, 'size': size,
                          'text': text}
                return
            gap = x - c['endX']
            st = st_box[0]
            known = bool(st and st['font'] and st['font']['known'])
            spaced = bool(re.search(r'\s$', c['text'])
                          or re.match(r'^\s', text))
            if (not spaced and (force or (not no_gap and (
                    gap > (0.15 if known else 0.45) * size
                    or gap < -2 * size)))):
                c['text'] += ' '
            c['text'] += text
            c['endX'] = max(c['endX'], end_x)
            c['x'] = min(c['x'], x)

        def run(data, res, ctm0, depth):
            if depth > 8:
                return
            lex = _Lexer(data)
            ops = []
            stack = []
            st = {'ctm': ctm0, 'tm': [1, 0, 0, 1, 0, 0],
                  'tlm': [1, 0, 0, 1, 0, 0], 'font': None, 'size': 12,
                  'tc': 0.0, 'tw': 0.0, 'th': 1.0, 'tl': 0.0}
            st_box[0] = st

            def show(pstr, force, no_gap):
                if not st['font']:
                    st['font'] = self_pdf.font(None)
                r = show_text(st['font'], pstr.s)
                stats['unknown'] += r['unknown']
                trm = mul(st['tm'], st['ctm'])
                size = st['size'] * math.hypot(trm[2], trm[3]) or st['size']
                n_per = 2 if st['font']['two'] else 1
                tx = ((r['width'] * st['size']
                       + st['tc'] * len(pstr.s) / n_per
                       + st['tw'] * r['spaces']) * st['th'])
                st['tm'] = mul([1, 0, 0, 1, tx, 0], st['tm'])
                end = mul(st['tm'], st['ctm'])
                emit(r['text'], trm[4], trm[5], abs(size), end[4], force,
                     no_gap)

            def next_line():
                st['tlm'] = mul([1, 0, 0, 1, 0, -st['tl']], st['tlm'])
                st['tm'] = list(st['tlm'])

            def nf(a, i):
                if i < len(a) and isinstance(a[i], (int, float)) \
                        and not isinstance(a[i], bool):
                    return float(a[i])
                return 0.0

            while True:
                t = lex.token()
                if t is _EOF:
                    break
                if _tt(t) and t[0] in ('[', '<<'):
                    ops.append(pdf_value(lex, t))
                    continue
                if not isinstance(t, _Op):
                    ops.append(t)
                    continue
                o = t.op
                a = ops
                ops = []
                if o == 'q':
                    save = dict(st)
                    save['ctm'] = list(st['ctm'])
                    stack.append(save)
                elif o == 'Q':
                    if stack:
                        keep_tm, keep_tlm = st['tm'], st['tlm']
                        st = stack.pop()
                        st['tm'] = keep_tm
                        st['tlm'] = keep_tlm
                        st_box[0] = st
                elif o == 'cm':
                    if len(a) >= 6:
                        st['ctm'] = mul([float(x) for x in a[-6:]], st['ctm'])
                elif o == 'BT':
                    st['tm'] = [1, 0, 0, 1, 0, 0]
                    st['tlm'] = [1, 0, 0, 1, 0, 0]
                elif o == 'Tf':
                    if len(a) >= 2 and isinstance(a[0], _Name):
                        st['font'] = get_font(res, a[0].name)
                        st['size'] = a[1]
                elif o == 'Tc':
                    st['tc'] = nf(a, 0)
                elif o == 'Tw':
                    st['tw'] = nf(a, 0)
                elif o == 'Tz':
                    st['th'] = (nf(a, 0) or 100) / 100
                elif o == 'TL':
                    st['tl'] = nf(a, 0)
                elif o == 'Td':
                    st['tlm'] = mul([1, 0, 0, 1, nf(a, 0), nf(a, 1)],
                                    st['tlm'])
                    st['tm'] = list(st['tlm'])
                elif o == 'TD':
                    st['tl'] = -nf(a, 1)
                    st['tlm'] = mul([1, 0, 0, 1, nf(a, 0), nf(a, 1)],
                                    st['tlm'])
                    st['tm'] = list(st['tlm'])
                elif o == 'Tm':
                    if len(a) >= 6:
                        st['tlm'] = [float(x) for x in a[-6:]]
                        st['tm'] = list(st['tlm'])
                elif o == 'T*':
                    next_line()
                elif o == 'Tj':
                    if a and isinstance(a[0], _PStr):
                        show(a[0], False, False)
                elif o == "'":
                    next_line()
                    if a and isinstance(a[0], _PStr):
                        show(a[0], False, False)
                elif o == '"':
                    st['tw'] = nf(a, 0)
                    st['tc'] = nf(a, 1)
                    next_line()
                    if len(a) >= 3 and isinstance(a[2], _PStr):
                        show(a[2], False, False)
                elif o == 'TJ':
                    if a and isinstance(a[0], list):
                        first_str = [True]
                        force = [False]
                        for el in a[0]:
                            if isinstance(el, _PStr):
                                show(el, force[0], not first_str[0])
                                first_str[0] = False
                                force[0] = False
                            elif isinstance(el, (int, float)) and not \
                                    isinstance(el, bool):
                                st['tm'] = mul(
                                    [1, 0, 0, 1,
                                     -el / 1000 * st['size'] * st['th'], 0],
                                    st['tm'])
                                if -el >= 200:
                                    force[0] = True
                elif o == 'Do':
                    if a and isinstance(a[0], _Name):
                        xr = self_pdf.dict_of(res.get('XObject')
                                              if res else None)
                        xo = self_pdf.get(xr.get(a[0].name) if xr else None)
                        if (isinstance(xo, _PStream)
                                and isinstance(self_pdf.get(
                                    xo.dict.get('Subtype')), _Name)
                                and self_pdf.get(
                                    xo.dict.get('Subtype')).name == 'Form'):
                            saved = st
                            mtx = self_pdf.get(xo.dict.get('Matrix'))
                            ctm = (mul([float(x) for x in mtx], st['ctm'])
                                   if isinstance(mtx, list) and len(mtx) == 6
                                   else st['ctm'])
                            try:
                                run(_latin1(self_pdf.decode(xo)),
                                    self_pdf.dict_of(
                                        xo.dict.get('Resources')) or res,
                                    ctm, depth + 1)
                            except BookError:
                                stats['skipped'] += 1
                            st = saved
                            st_box[0] = st
                elif o == 'BI':
                    ei = re.compile(r'\sEI(?=\s|$)')
                    mm = ei.search(data, lex.pos)
                    lex.pos = mm.end() if mm else len(data)
                # other operators ignored

        res = self.dict_of(page['res'])
        c = self.get(page['dict'].get('Contents'))
        parts = c if isinstance(c, list) else [c]
        data = ''
        for p in parts:
            stm = self.get(p)
            if not isinstance(stm, _PStream):
                continue
            try:
                data += _latin1(self.decode(stm)) + '\n'
            except BookError as e:
                stats['skipped'] += 1
                stats['why'] = str(e)
        run(data, res, [1, 0, 0, 1, 0, 0], 0)
        if cur[0] and cur[0]['text'].strip():
            lines.append(cur[0])
        return lines

    def pages(self):
        out = []
        seen = set()
        root = self.dict_of(self.trailer('Root'))
        if not root:
            for v in self.objs.values():
                if (isinstance(v, dict) and isinstance(v.get('Type'), _Name)
                        and v['Type'].name == 'Catalog'):
                    root = v
                    break
        if not root:
            raise BookError('not a readable PDF (no catalog)')
        self.root = root

        def walk(ref, res, depth):
            if depth > 64:
                return
            if isinstance(ref, _Ref):
                if ref.num in seen:
                    return
                seen.add(ref.num)
            node = self.dict_of(ref)
            if not node:
                return
            r = node.get('Resources') or res
            kids = self.get(node.get('Kids'))
            if isinstance(kids, list):
                for k in kids:
                    walk(k, r, depth + 1)
            else:
                out.append({'dict': node, 'res': r,
                            'num': ref.num if isinstance(ref, _Ref) else -1})

        walk(root.get('Pages'), None, 0)
        return out

    def outline(self, page_index):
        root = self.root
        seen = set()
        outl = self.dict_of(root.get('Outlines'))
        if not outl:
            return []

        def named(name):
            dests = self.dict_of(root.get('Dests'))
            if dests and name in dests:
                return self.get(dests.get(name))
            names = self.dict_of(root.get('Names'))
            tree = self.dict_of(names.get('Dests')) if names else None
            depth = [0]

            def look(node):
                if not node or depth[0] > 2000:
                    return None
                depth[0] += 1
                arr = self.get(node.get('Names'))
                if isinstance(arr, list):
                    i = 0
                    while i + 1 < len(arr):
                        a0 = self.get(arr[i])
                        if isinstance(a0, _PStr) and a0.s == name:
                            return self.get(arr[i + 1])
                        i += 2
                kids = self.get(node.get('Kids'))
                if isinstance(kids, list):
                    for k in kids:
                        r = look(self.dict_of(k))
                        if r:
                            return r
                return None

            return look(tree)

        def page_of(d):
            d = self.get(d)
            if isinstance(d, _PStr):
                d = named(d.s)
            elif isinstance(d, _Name):
                d = named(d.name)
            d = self.get(d)
            if isinstance(d, dict):
                d = self.get(d.get('D'))
            if not isinstance(d, list) or not d:
                return -1
            if isinstance(d[0], _Ref):
                return page_index.get(d[0].num, -1)
            return d[0] if isinstance(d[0], (int, float)) else -1

        def lst(ref):
            out = []
            while ref and len(out) < 10000:
                if isinstance(ref, _Ref):
                    if ref.num in seen:
                        break
                    seen.add(ref.num)
                it = self.dict_of(ref)
                if not it:
                    break
                dest = it.get('Dest')
                act = self.dict_of(it.get('A'))
                if (not dest and act
                        and isinstance(self.get(act.get('S')), _Name)
                        and self.get(act.get('S')).name == 'GoTo'):
                    dest = act.get('D')
                p = page_of(dest) if dest else -1
                out.append({
                    'title': squash(pdf_string(self.get(it.get('Title')))),
                    'target': {'file': p} if p >= 0 else None,
                    'kids': lst(it.get('First')) if it.get('First') else [],
                })
                ref = it.get('Next')
            return out

        return [{'title': e['title'], 'page': e['target']['file']}
                for e in toc_level(lst(outl.get('First')))]


def pdf_string(x):
    if not isinstance(x, _PStr):
        return ''
    s = x.s
    if len(s) >= 2 and ord(s[0]) == 0xFE and ord(s[1]) == 0xFF:
        out = []
        i = 2
        while i + 1 < len(s):
            out.append(chr((ord(s[i]) << 8) | ord(s[i + 1])))
            i += 2
        return ''.join(out)
    if len(s) >= 3 and ord(s[0]) == 0xEF and ord(s[1]) == 0xBB \
            and ord(s[2]) == 0xBF:
        return utf8(_str_bytes(s[3:]))
    return re.sub(r'[\x80-\x9F]', lambda m: win_ansi(ord(m.group(0))) or '', s)


_GLYPH = {
    'space': ' ', 'period': '.', 'comma': ',', 'colon': ':',
    'semicolon': ';', 'hyphen': '-', 'exclam': '!', 'question': '?',
    'quoteright': '\u2019', 'quoteleft': '\u2018',
    'quotedblleft': '\u201C', 'quotedblright': '\u201D',
    'quotesingle': "'", 'quotedbl': '"', 'parenleft': '(',
    'parenright': ')', 'bracketleft': '[', 'bracketright': ']',
    'endash': '\u2013', 'emdash': '\u2014', 'ellipsis': '\u2026',
    'slash': '/', 'ampersand': '&', 'at': '@', 'equal': '=', 'plus': '+',
    'percent': '%', 'asterisk': '*', 'numbersign': '#', 'dollar': '$',
    'underscore': '_', 'fi': 'fi', 'fl': 'fl', 'ff': 'ff', 'ffi': 'ffi',
    'ffl': 'ffl', 'zero': '0', 'one': '1', 'two': '2', 'three': '3',
    'four': '4', 'five': '5', 'six': '6', 'seven': '7', 'eight': '8',
    'nine': '9', 'germandbls': '\u00DF', 'ae': '\u00E6', 'AE': '\u00C6',
    'oe': '\u0153', 'OE': '\u0152', 'guillemotleft': '\u00AB',
    'guillemotright': '\u00BB', 'quotesinglbase': '\u201A',
    'quotedblbase': '\u201E', 'bullet': '\u2022', 'minus': '-',
}
_UNI_RE = re.compile(r'^uni([0-9A-Fa-f]{4})')
_U_RE = re.compile(r'^u([0-9A-Fa-f]{4,6})$')
_ACCGLYPH_RE = re.compile(
    r'^([A-Za-z])(acute|grave|circumflex|dieresis|tilde|cedilla|ring|caron)$')


def glyph_text(n):
    if n in _GLYPH:
        return _GLYPH[n]
    if re.match(r'^[A-Za-z]$', n):
        return n
    m = _UNI_RE.match(n) or _U_RE.match(n)
    if m:
        return chr(int(m.group(1), 16))
    m = _ACCGLYPH_RE.match(n)
    return m.group(1) if m else ''


def parse_cmap(text):
    lex = _Lexer(text)
    ops = []
    m = {}
    lens = {}

    def code(p):
        v = 0
        for ch in p.s:
            v = v * 256 + ord(ch)
        return v

    def utf16(p):
        s = p.s
        out = []
        i = 0
        while i + 1 < len(s):
            out.append(chr((ord(s[i]) << 8) | ord(s[i + 1])))
            i += 2
        return ''.join(out)

    while True:
        t = lex.token()
        if t is _EOF:
            break
        if _tt(t) and t[0] == '[':
            ops.append(pdf_value(lex, t))
            continue
        if not isinstance(t, _Op):
            ops.append(t)
            continue
        if t.op == 'endcodespacerange':
            i = 0
            while i + 1 < len(ops):
                if isinstance(ops[i], _PStr):
                    lens[len(ops[i].s)] = 1
                i += 2
        elif t.op == 'endbfchar':
            i = 0
            while i + 1 < len(ops):
                if isinstance(ops[i], _PStr) and isinstance(ops[i + 1],
                                                            _PStr):
                    m[code(ops[i])] = utf16(ops[i + 1])
                i += 2
        elif t.op == 'endbfrange':
            i = 0
            while i + 2 < len(ops):
                lo, hi, dst = ops[i], ops[i + 1], ops[i + 2]
                i += 3
                if not (isinstance(lo, _PStr) and isinstance(hi, _PStr)):
                    continue
                a = code(lo)
                b = min(code(hi), a + 65535)
                for c in range(a, b + 1):
                    if isinstance(dst, list):
                        idx = c - a
                        if idx < len(dst) and isinstance(dst[idx], _PStr):
                            m[c] = utf16(dst[idx])
                    elif isinstance(dst, _PStr):
                        u = utf16(dst)
                        if not u:
                            continue
                        m[c] = u[:-1] + chr(ord(u[-1]) + (c - a))
        ops = []
    return {'map': m, 'lens': sorted(int(k) for k in lens)}


def show_text(font, s):
    out = []
    width = 0.0
    spaces = 0
    unknown = 0
    i = 0
    n = 2 if font['two'] else 1
    L = len(s)
    while i < L:
        if n == 2:
            code = (ord(s[i]) << 8) | (ord(s[i + 1]) if i + 1 < L else 0)
        else:
            code = ord(s[i])
        i += n
        t = None
        if font['cmap'] is not None and code in font['cmap']:
            t = font['cmap'][code]
        elif font['enc'] is not None and 0 <= code < len(font['enc']):
            t = font['enc'][code]
        if t is None:
            unknown += 1
            t = ''
        out.append(t)
        if font['two']:
            w = font['cw'][code] if (font['cw'] and code in font['cw']) \
                else font['dw']
        elif font['widths'] is not None:
            idx = code - font['firstChar']
            w = font['widths'][idx] if 0 <= idx < len(font['widths']) else 0
        else:
            w = 0.25 if t == ' ' else 0.5
        width += w
        if n == 1 and code == 32:
            spaces += 1
    return {'text': ''.join(out), 'width': width, 'spaces': spaces,
            'unknown': unknown}


def mul(m, n):
    return [
        m[0] * n[0] + m[1] * n[2], m[0] * n[1] + m[1] * n[3],
        m[2] * n[0] + m[3] * n[2], m[2] * n[1] + m[3] * n[3],
        m[4] * n[0] + m[5] * n[2] + n[4], m[4] * n[1] + m[5] * n[3] + n[5],
    ]


def _median(a):
    if not a:
        return 0
    b = sorted(a)
    return b[len(b) >> 1]


_PAGENUM_RE = re.compile(r'^\s*(?:page\s+)?(?:\d{1,4}|[ivxlc]{1,7})\s*$', re.I)
_BRK_END_RE = re.compile(r'[.!?:"\'\u201D\u2019)]$')
_HYPHEN_END_RE = re.compile(r'[A-Za-z]-$')
_LOWER_START_RE = re.compile(r'^[a-z]')


def read_pdf(data):
    pdf = _Pdf(data)
    notes = []
    if pdf.trailer('Encrypt'):
        raise BookError('this PDF is encrypted; it cannot be read here')
    pages = pdf.pages()
    if not pages:
        raise BookError('no pages found in this PDF')
    page_index = {}
    for k, p in enumerate(pages):
        if p['num'] >= 0:
            page_index[p['num']] = k
    stats = {'unknown': 0, 'skipped': 0, 'why': ''}
    plines = [pdf.page_lines(p, stats) for p in pages]
    try:
        outline = pdf.outline(page_index)
    except BookError:
        outline = []
    steps = []
    for ls in plines:
        for k in range(1, len(ls)):
            d = ls[k - 1]['y'] - ls[k]['y']
            if 0 < d < 3 * ls[k]['size']:
                steps.append(d)
    lead = _median(steps) or 14
    marks = {}
    for o in outline:
        marks.setdefault(o['page'], []).append(o['title'] or 'Chapter')
    items = []
    para = [None]
    dropped = [0]

    def end():
        if para[0]:
            items.append({'kind': 'para', 'text': para[0]['text'],
                          'lines': para[0]['lines']})
        para[0] = None

    for pi, ls in enumerate(plines):
        filtered = []
        for k, l in enumerate(ls):
            num = bool(_PAGENUM_RE.match(l['text']))
            if num and (k == 0 or k == len(ls) - 1):
                dropped[0] += 1
                continue
            filtered.append(l)
        ls = filtered
        if pi in marks:
            end()
            for t in marks[pi]:
                items.append({'kind': 'chapter', 'title': t})
        long = [l for l in ls if len(l['text'].strip()) >= 20]
        src = long if long else ls
        margin = min([l['x'] for l in src], default=math.inf)
        right = max([l['endX'] for l in ls], default=-math.inf)
        for k, l in enumerate(ls):
            text = squash(l['text'])
            if not text:
                continue
            prev = ls[k - 1] if k > 0 else None
            brk = False
            if prev:
                d = prev['y'] - l['y']
                indented = l['x'] > margin + 0.8 * l['size']
                prev_short = prev['endX'] < right - 4 * prev['size']
                prev_indented = prev['x'] > margin + 0.8 * prev['size']
                brk = (d > 1.45 * lead or d < -0.5 * lead or indented
                       or (prev_short and (prev_indented
                           or _BRK_END_RE.search(squash(prev['text'])))))
            if not para[0] or brk:
                end()
                para[0] = {'text': text, 'lines': [text]}
            elif (_HYPHEN_END_RE.search(para[0]['text'])
                  and _LOWER_START_RE.match(text)):
                para[0]['text'] = para[0]['text'][:-1] + text
                para[0]['lines'].append(text)
            else:
                para[0]['text'] += ' ' + text
                para[0]['lines'].append(text)
    end()
    if outline:
        notes.append('chapters from the PDF outline: ' + str(len(outline)))
    else:
        notes.append('no PDF outline: chapters from lines such as "Chapter 1"')
        text_chapters(items)
    if dropped[0]:
        notes.append('page numbers removed: ' + str(dropped[0]))
    if stats['unknown']:
        notes.append('characters the PDF does not say how to read (no '
                     'ToUnicode map), left out: ' + str(stats['unknown']))
    if stats['skipped']:
        notes.append('parts of the PDF that could not be read: '
                     + str(stats['skipped'])
                     + ((' (' + stats['why'] + ')') if stats['why'] else ''))
    info = pdf.dict_of(pdf.trailer('Info'))
    title = squash(pdf_string(pdf.get(info.get('Title')))) if info else ''
    author = squash(pdf_string(pdf.get(info.get('Author')))) if info else ''
    if not items:
        notes.append('no text found: a scanned PDF (pictures of pages) has '
                     'no text to read')
    return {'title': title, 'author': author, 'items': items, 'notes': notes}


# ----------------------------------------------------------------- characters
# The Morse code the radio sends (crates/cw/src/morse.rs TABLE, characters).
MORSE = {
    'A': '.-', 'B': '-...', 'C': '-.-.', 'D': '-..', 'E': '.', 'F': '..-.',
    'G': '--.', 'H': '....', 'I': '..', 'J': '.---', 'K': '-.-', 'L': '.-..',
    'M': '--', 'N': '-.', 'O': '---', 'P': '.--.', 'Q': '--.-', 'R': '.-.',
    'S': '...', 'T': '-', 'U': '..-', 'V': '...-', 'W': '.--', 'X': '-..-',
    'Y': '-.--', 'Z': '--..', '0': '-----', '1': '.----', '2': '..---',
    '3': '...--', '4': '....-', '5': '.....', '6': '-....', '7': '--...',
    '8': '---..', '9': '----.', '.': '.-.-.-', ',': '--..--', '?': '..--..',
    '/': '-..-.', '=': '-...-', '+': '.-.-.', '-': '-....-', "'": '.----.',
    '"': '.-..-.', ':': '---...', '@': '.--.-.', '(': '-.--.', ')': '-.--.-',
    '!': '-.-.--', '&': '.-...',
}


def sendable(ch):
    return len(ch) == 1 and ch.upper() in MORSE


_MAP = {
    ';': ',', '[': '(', ']': ')', '{': '(', '}': ')', '`': "'",
    '%': ' percent ', '\u2018': "'", '\u2019': "'", '\u201A': "'",
    '\u201B': "'", '\u2032': "'", '\u2039': "'", '\u203A': "'",
    '\u00B4': "'", '\u201C': '"', '\u201D': '"', '\u201E': '"',
    '\u201F': '"', '\u2033': '"', '\u00AB': '"', '\u00BB': '"',
    '\u2010': '-', '\u2011': '-', '\u2012': '-', '\u2013': '-',
    '\u2212': '-', '\u2014': ' - ', '\u2015': ' - ', '\u2026': '...',
    '\u00D7': 'x', '\u00F7': '/', '\u2044': '/', '\u00E6': 'ae',
    '\u00C6': 'AE', '\u0153': 'oe', '\u0152': 'OE', '\u00DF': 'ss',
    '\u00F8': 'o', '\u00D8': 'O', '\u0111': 'd', '\u0110': 'D',
    '\u0142': 'l', '\u0141': 'L', '\u00FE': 'th', '\u00DE': 'Th',
    '\u00F0': 'd', '\u00D0': 'D', '\u0131': 'i',
}
_INVISIBLE = re.compile('[\u00AD\u200B-\u200F\u2060\uFEFF]')
_ASCII_KEEP = re.compile(r'[A-Za-z0-9 ]')
_WS = re.compile(r'\s')
_COMBINING = re.compile('[\u0300-\u036F]')


class Cleaner:
    def __init__(self):
        self.mapped = {}
        self.dropped = {}

    def _note(self, tbl, ch, to):
        e = tbl.get(ch)
        if not e:
            e = {'to': to, 'n': 0}
            tbl[ch] = e
        e['n'] += 1

    def clean(self, s):
        out = []
        for ch in s:
            if _ASCII_KEEP.match(ch) or sendable(ch):
                out.append(ch)
                continue
            if _WS.match(ch):
                out.append(' ')
                continue
            if _INVISIBLE.match(ch):
                continue
            to = _MAP.get(ch)
            if to is None and ord(ch) >= 128:
                d = _COMBINING.sub('', unicodedata.normalize('NFKD', ch))
                d = d.replace('\u2044', '/')
                if d and d != ch and all(c == ' ' or sendable(c) for c in d):
                    to = d
            if to is not None:
                self._note(self.mapped, ch, to)
                out.append(to)
            else:
                self._note(self.dropped, ch, '')
        return re.sub(r'\s+', ' ', ''.join(out)).strip()


# ----------------------------------------------------------------- timing
def morse_seconds(text, wpm, char_wpm):
    s = min(60.0, max(5.0, float(wpm) if wpm else 20.0))
    c = min(60.0, max(s, float(char_wpm) if char_wpm else s))
    dit = 1.2 / c
    cg = 3 * dit
    wg = 7 * dit
    if c > s:
        ta = (60 * c - 37.2 * s) / (s * c)
        cg = 3 * ta / 19
        wg = 7 * ta / 19
    t = 0.0
    started = False
    gap = 0.0
    for ch in text:
        code = MORSE.get(ch.upper())
        if code:
            if started:
                t += gap
            u = len(code) - 1
            for k in code:
                u += 3 if k == '-' else 1
            t += u * dit
            started = True
            gap = cg
        elif _WS.match(ch) and started:
            gap = wg
    if started:
        t += wg
    return t


def fmt_time(sec):
    if sec < 59.5:
        return str(max(1 if sec > 0 else 0, round(sec))) + ' s'
    m = round(sec / 60)
    if m < 60:
        return str(m) + ' min'
    return str(m // 60) + ' h ' + str(m % 60).zfill(2) + ' min'


# ----------------------------------------------------------------- writer
_CH_RE = re.compile(r'^chapter', re.I)


def wrap(text, width):
    words = text.split(' ')
    lines = []
    cur = ''
    for w in words:
        if not w:
            continue
        if not cur:
            cur = w
        elif len(cur) + 1 + len(w) <= width or _CH_RE.match(w):
            cur += ' ' + w
        else:
            lines.append(cur)
            cur = w
    if cur:
        lines.append(cur)
    if lines and _CH_RE.match(lines[0]):
        lines[0] = '_' + lines[0]
    return lines


def cut_title(t, mx):
    if len(t) <= mx:
        return t
    k = t.rfind(' ', 0, mx)
    return t[:k] if k > mx / 2 else t[:mx]


_ROMAN_NUM_RE = re.compile(r'^(?:\d+|[IVXLCDM]+|[ivxlcdm]+)$')
_TITLE_RE = re.compile(r'(\S*?)([.?!]+)(["\')]*)(?= )')


def radio_title(t):
    def repl(m):
        word, p, close = m.group(1), m.group(2), m.group(3)
        if p == '.' and _ROMAN_NUM_RE.match(word):
            return word + ':' + close
        return word + close
    return _TITLE_RE.sub(repl, t)


def _norm_key(t):
    return re.sub(r'[^A-Z0-9]', '', t.upper())


def drop_repeats(items):
    k = 0
    while k < len(items):
        if items[k]['kind'] != 'chapter':
            k += 1
            continue
        tk = _norm_key(items[k]['title'])
        j = k + 1
        while j < len(items) and j <= k + 3:
            it = items[j]
            if it['kind'] == 'chapter':
                break
            short = (it['kind'] == 'heading' or len(it['text']) <= 80)
            hk = _norm_key(it['text'])
            if not short or not hk:
                break
            if hk in tk:
                del items[j]
                continue
            if (it['kind'] == 'heading' and tk in hk
                    and len(it['text']) <= 120):
                items[k]['title'] = it['text']
                tk = hk
                del items[j]
                continue
            break
        k += 1


def build(book, opts=None):
    """Turn a read book into the radio's text. opts keys: width (default 72),
    wpm, char_wpm, gutenberg (drop its header and licence, default True),
    title (write the title and author first, default True)."""
    opts = opts or {}
    width = min(200, max(20, int(opts.get('width') or 0) or 72))
    items = list(book['items'])
    notes = list(book['notes'])
    if opts.get('gutenberg', True) is not False:
        n = strip_gutenberg(items)
        if n:
            notes.append('Project Gutenberg header and licence removed ('
                         + str(n) + ' paragraphs)')
    drop_repeats(items)
    cl = Cleaner()
    lines = []
    chapters = []
    ch = {'n': 0, 'title': '(before the first chapter)', 'text': []}
    chapters.append(ch)
    title = cl.clean(book.get('title') or '')
    author = cl.clean(book.get('author') or '')
    if opts.get('title', True) is not False:
        if title:
            lines.append(' '.join(wrap(title, width)))
            ch['text'].append(title)
        if author:
            if lines:
                lines.append('')
            lines.append(' '.join(wrap('by ' + author, width)))
            ch['text'].append('by ' + author)
        if lines:
            lines.append('')
    for it in items:
        if it['kind'] == 'chapter':
            t = (radio_title(cut_title(cl.clean(it['title']), 120))
                 or ('Chapter ' + str(len(chapters))))
            if lines and lines[-1] != '':
                lines.append('')
            lines.append('# ' + t)
            lines.append('')
            ch = {'n': len(chapters), 'title': t, 'text': [t]}
            chapters.append(ch)
            continue
        text = cl.clean(it['text'])
        if not text:
            continue
        lines.extend(wrap(text, width))
        lines.append('')
        ch['text'].append(text)
    while lines and lines[-1] == '':
        lines.pop()
    out = '\n'.join(lines) + '\n'
    wpm = opts.get('wpm') or 20
    cw = opts.get('char_wpm') or wpm
    total = 0.0
    lst = []
    for c in chapters:
        allt = ' '.join(c['text'])
        sec = morse_seconds(allt, wpm, cw)
        total += sec
        lst.append({'n': c['n'], 'title': c['title'],
                    'words': len(allt.split(' ')) if allt else 0,
                    'chars': len(allt), 'seconds': sec})
    lst = [c for c in lst if c['n'] > 0 or c['chars'] > 0]
    if len(chapters) - 1 > 128:
        notes.append("more than 128 chapters: the radio's chapter list keeps "
                     "the first 128")

    def table(m):
        rows = [{'ch': k, 'to': v['to'], 'n': v['n']} for k, v in m.items()]
        rows.sort(key=lambda r: -r['n'])
        return rows

    return {'text': out, 'title': title, 'author': author, 'chapters': lst,
            'seconds': total, 'mapped': table(cl.mapped),
            'dropped': table(cl.dropped), 'notes': notes}


# ----------------------------------------------------------------- dispatch
def kind_of(data, name):
    b = bytes(data)
    if len(b) >= 4 and b[0] == 0x50 and b[1] == 0x4B and b[2] == 3 \
            and b[3] == 4:
        return 'epub'
    if b'%PDF-' in b[:1024]:
        return 'pdf'
    if re.search(r'\.(x?html?|xht)$', name or '', re.I):
        return 'html'
    return 'text'


def read(data, name):
    k = kind_of(data, name)
    if k == 'epub':
        book = read_epub(data)
    elif k == 'pdf':
        book = read_pdf(data)
    elif k == 'html':
        book = read_html(data, name)
    else:
        book = read_text(data, name)
    book['kind'] = k
    return book


def convert(data, name='', opts=None):
    """``data`` (bytes) and a file name to the radio's book; raises BookError
    with a message for the user when the file cannot be read."""
    book = read(data, name)
    r = build(book, opts)
    r['kind'] = book['kind']
    return r


def file_name(title):
    s = re.sub(r'[^A-Z0-9]', '', (title or '').upper())[:8]
    return (s or 'BOOK') + '.TXT'


# ----------------------------------------------------------------- CLI
def _report(r, out_path):
    lines = []
    lines.append('Title: %s' % (r['title'] or '(none)'))
    if r['author']:
        lines.append('Author: %s' % r['author'])
    lines.append('Kind: %s' % r['kind'])
    chap = [c for c in r['chapters'] if c['n'] > 0]
    words = sum(c['words'] for c in r['chapters'])
    lines.append('Chapters: %d   Words: %d   Sending time: %s'
                 % (len(chap), words, fmt_time(r['seconds'])))
    lines.append('Wrote: %s' % out_path)
    if chap:
        lines.append('')
        lines.append('Chapter list:')
        for c in chap[:40]:
            lines.append('  %3d. %-50s %5d words  %s'
                         % (c['n'], c['title'][:50], c['words'],
                            fmt_time(c['seconds'])))
        if len(chap) > 40:
            lines.append('  ... and %d more' % (len(chap) - 40))
    if r['mapped']:
        lines.append('')
        lines.append('Characters changed:')
        for m in r['mapped'][:20]:
            lines.append('  %r -> %r  (%d times)' % (m['ch'], m['to'],
                                                     m['n']))
    if r['dropped']:
        lines.append('')
        lines.append('Characters left out:')
        for m in r['dropped'][:20]:
            lines.append('  %r  (%d times)' % (m['ch'], m['n']))
    if r['notes']:
        lines.append('')
        lines.append('Notes:')
        for n in r['notes']:
            lines.append('  - ' + n)
    return '\n'.join(lines)


def main(argv=None):
    ap = argparse.ArgumentParser(
        description='Turn an EPUB, PDF, HTML or text file into the ShackBox '
                    'Morse audiobook .TXT the radio reads.')
    ap.add_argument('input', help='EPUB, PDF, HTML or text file')
    ap.add_argument('-o', '--output',
                    help='output .TXT path (default: from the title, for '
                         '\\SHACKBOX\\MORSE)')
    ap.add_argument('--wpm', type=int, default=20,
                    help='sending speed in words per minute (for the time '
                         'estimate), default 20')
    ap.add_argument('--char-wpm', type=int, default=0,
                    help='Farnsworth character speed WPM (0: same as --wpm)')
    ap.add_argument('--width', type=int, default=72,
                    help='line width, 20-200, default 72')
    ap.add_argument('--keep-gutenberg', action='store_true',
                    help='keep a Project Gutenberg header and licence')
    ap.add_argument('--no-title', action='store_true',
                    help='do not write the title and author first')
    ap.add_argument('-q', '--quiet', action='store_true',
                    help='write the file, print nothing else')
    args = ap.parse_args(argv)

    try:
        with open(args.input, 'rb') as fh:
            data = fh.read()
    except OSError as e:
        sys.stderr.write('cannot open %s: %s\n' % (args.input, e))
        return 2

    import os
    opts = {
        'wpm': args.wpm,
        'char_wpm': args.char_wpm or args.wpm,
        'width': args.width,
        'gutenberg': not args.keep_gutenberg,
        'title': not args.no_title,
    }
    try:
        r = convert(data, os.path.basename(args.input), opts)
    except BookError as e:
        sys.stderr.write('cannot read %s: %s\n' % (args.input, e))
        return 1

    out_path = args.output or file_name(r['title'])
    try:
        with open(out_path, 'w', encoding='ascii', newline='\n') as fh:
            fh.write(r['text'])
    except OSError as e:
        sys.stderr.write('cannot write %s: %s\n' % (out_path, e))
        return 2

    if not args.quiet:
        print(_report(r, out_path))
    return 0


if __name__ == '__main__':
    sys.exit(main())
