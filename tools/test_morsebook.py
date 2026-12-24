#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Tests for tools/morsebook.py (standard library only).

Fixtures are built here in Python; every book is made-up, original text
(calls and names are examples), so nothing copyrighted or outside is
shipped. The checks assert the output obeys the rules the radio's reader
(crates/morse_trainer/src/book.rs) relies on, round-trips, strips a Project
Gutenberg header and licence, maps and drops characters as the radio can
send, and refuses files it cannot read.

An optional cross-check runs the same fixtures through web/morsebook.js in
node and asserts the two agree byte for byte; it is skipped when node or
that file is absent, so the suite needs only Python's standard library.

Run: python3 tools/test_morsebook.py
"""

import io
import json
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
import zipfile
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import morsebook as mb  # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))
JS = os.path.join(HERE, '..', 'web', 'morsebook.js')


# ---------------------------------------------------------- fixture builders
TEXT_BOOK = (
    'The Project Gutenberg eBook of A Harbour Tale\n\n'
    'Title: A Harbour Tale\n\n'
    'Author: Nemo Nobody\n\n'
    'This header boilerplate must be dropped.\n\n'
    '*** START OF THE PROJECT GUTENBERG EBOOK A HARBOUR TALE ***\n\n'
    'Chapter 1. The Harbour\n\n'
    'The keeper\u2019s lamp swung \u2014 caf\u00e9, 50% done, and then it '
    'was 100% ready for the long cold night ahead on the point.\n\n'
    'A second paragraph follows with enough words in it to make the '
    'wrapper split the text across more than one line at the chosen '
    'width here.\n\n'
    'CHAPTER II\n\n'
    'Prologue-like text here with a \u201cquoted\u201d phrase.\n\n'
    '*** END OF THE PROJECT GUTENBERG EBOOK A HARBOUR TALE ***\n\n'
    'Licence boilerplate that must also be dropped.\n'
).encode('utf-8')

HTML_BOOK = (
    '<!DOCTYPE html><html><head><title>Island Notes</title>'
    '<style>p{color:red}</style></head><body>'
    '<h1>Island Notes</h1>'
    '<h2>Chapter One &mdash; Arrival</h2>'
    '<p>The ship&rsquo;s bell rang&hellip; caf&eacute;, na&iuml;ve, '
    '50&percnt; of the way there.</p>'
    '<p epub:type="footnote">This note should be skipped.</p>'
    '<h2>Chapter Two</h2>'
    '<p>A &ldquo;quoted&rdquo; line with a dash &ndash; and &times; and '
    'a longer run of plain words to force the wrapper to break it.</p>'
    '<script>var x = "&lt;h2&gt;not a heading&lt;/h2&gt;";</script>'
    '</body></html>'
).encode('utf-8')


def build_epub():
    buf = io.BytesIO()
    z = zipfile.ZipFile(buf, 'w', zipfile.ZIP_DEFLATED)
    z.writestr(zipfile.ZipInfo('mimetype'), 'application/epub+zip',
               compress_type=zipfile.ZIP_STORED)
    z.writestr('META-INF/container.xml',
               '<?xml version="1.0"?><container version="1.0" '
               'xmlns="urn:oasis:names:tc:opendocument:xmlns:container">'
               '<rootfiles><rootfile full-path="OEBPS/content.opf" '
               'media-type="application/oebps-package+xml"/></rootfiles>'
               '</container>')
    z.writestr('OEBPS/content.opf',
               '<?xml version="1.0"?><package '
               'xmlns="http://www.idpf.org/2007/opf" version="3.0">'
               '<metadata xmlns:dc="http://purl.org/dc/elements/1.1/">'
               '<dc:title>The Lantern Keeper</dc:title>'
               '<dc:creator>Nemo Nobody</dc:creator></metadata><manifest>'
               '<item id="nav" href="nav.xhtml" '
               'media-type="application/xhtml+xml" properties="nav"/>'
               '<item id="c1" href="c1.xhtml" '
               'media-type="application/xhtml+xml"/>'
               '<item id="c2" href="c2.xhtml" '
               'media-type="application/xhtml+xml"/></manifest>'
               '<spine><itemref idref="nav" linear="no"/>'
               '<itemref idref="c1"/><itemref idref="c2"/></spine></package>')
    z.writestr('OEBPS/nav.xhtml',
               '<?xml version="1.0"?><html '
               'xmlns="http://www.w3.org/1999/xhtml" '
               'xmlns:epub="http://www.idpf.org/2007/ops"><body>'
               '<nav epub:type="toc"><ol>'
               '<li><a href="c1.xhtml">Chapter One. The Harbour</a></li>'
               '<li><a href="c2.xhtml#mid">Chapter Two</a></li>'
               '</ol></nav></body></html>')
    z.writestr('OEBPS/c1.xhtml',
               '<?xml version="1.0"?><html '
               'xmlns="http://www.w3.org/1999/xhtml"><body>'
               '<p>The keeper\u2019s lamp swung \u2014 caf\u00e9, 50%.</p>'
               '<p>A longer paragraph here with plenty of words so the '
               'wrapper has to split it across the width.</p>'
               '<aside epub:type="footnote"><p>Footnote skipped.</p>'
               '</aside></body></html>')
    z.writestr('OEBPS/c2.xhtml',
               '<?xml version="1.0"?><html '
               'xmlns="http://www.w3.org/1999/xhtml"><body>'
               '<p>Before the mark.</p>'
               '<p id="mid">\u201cQuoted\u201d and a dash \u2013 here.</p>'
               '</body></html>')
    z.close()
    return buf.getvalue()


def build_pdf():
    def esc(s):
        return s.replace('\\', '\\\\').replace('(', '\\(').replace(')', '\\)')

    def content(lines):
        out = ['BT /F1 12 Tf']
        for x, y, t in lines:
            out.append('1 0 0 1 %d %d Tm' % (x, y))
            out.append('(%s) Tj' % esc(t))
        out.append('ET')
        return '\n'.join(out).encode('latin-1')

    p1 = [(72, 720, 'The Lantern Keeper'), (72, 700, 'by Nemo Nobody'),
          (72, 660, 'Chapter 1. The Harbour'),
          (90, 640, 'The keeper lit the lamp and the beam swept across the'),
          (72, 624, 'dark water toward the far-'),
          (72, 608, 'away rocks beyond the point.'),
          (90, 580, 'A second paragraph begins here with its own indent and'),
          (72, 564, 'runs on for a little while to test the wrapping code.'),
          (300, 40, '1')]
    p2 = [(72, 720, 'Chapter 2. The Storm'),
          (90, 700, 'Wind rose in the night and the shutters banged until'),
          (72, 684, 'the dawn came grey and still over the bay.'),
          (300, 40, '2')]
    c1, c2 = zlib.compress(content(p1)), zlib.compress(content(p2))
    w = '[ ' + ' '.join('500' for _ in range(32, 127)) + ' ]'
    objs = {
        1: b'<< /Type /Catalog /Pages 2 0 R /Outlines 8 0 R >>',
        2: b'<< /Type /Pages /Kids [3 0 R 4 0 R] /Count 2 >>',
        3: b'<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] '
           b'/Resources << /Font << /F1 5 0 R >> >> /Contents 6 0 R >>',
        4: b'<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] '
           b'/Resources << /Font << /F1 5 0 R >> >> /Contents 7 0 R >>',
        5: ('<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica '
            '/Encoding /WinAnsiEncoding /FirstChar 32 /LastChar 126 '
            '/Widths ' + w + ' >>').encode('latin-1'),
        6: b'<< /Length %d /Filter /FlateDecode >>\nstream\n' % len(c1)
           + c1 + b'\nendstream',
        7: b'<< /Length %d /Filter /FlateDecode >>\nstream\n' % len(c2)
           + c2 + b'\nendstream',
        8: b'<< /Type /Outlines /First 9 0 R /Last 10 0 R /Count 2 >>',
        9: b'<< /Title (Chapter One) /Parent 8 0 R /Next 10 0 R '
           b'/Dest [3 0 R /XYZ 0 792 0] >>',
        10: b'<< /Title (Chapter Two) /Parent 8 0 R /Prev 9 0 R '
            b'/Dest [4 0 R /XYZ 0 792 0] >>',
        11: b'<< /Title (The Lantern Keeper) /Author (Nemo Nobody) >>',
    }
    buf = bytearray(b'%PDF-1.5\n%\xe2\xe3\xcf\xd3\n')
    offs = {}
    for n in range(1, 12):
        offs[n] = len(buf)
        buf += ('%d 0 obj\n' % n).encode() + objs[n] + b'\nendobj\n'
    xref = len(buf)
    buf += b'xref\n0 12\n0000000000 65535 f \n'
    for n in range(1, 12):
        buf += ('%010d 00000 n \n' % offs[n]).encode()
    buf += ('trailer\n<< /Size 12 /Root 1 0 R /Info 11 0 R >>\nstartxref\n%d'
            '\n%%%%EOF\n' % xref).encode()
    return bytes(buf)


# ---------------------------------------------------------- shared checks
def assert_radio_rules(tc, text, width):
    """Every rule book.rs relies on for a .TXT it reads."""
    tc.assertTrue(text.endswith('\n'), 'ends with a newline')
    tc.assertFalse(text.endswith('\n\n'), 'no trailing blank line')
    text.encode('ascii')  # ASCII only (raises if not)
    lines = text.split('\n')
    blank_run = 0
    for ln in lines:
        if ln == '':
            blank_run += 1
            tc.assertLessEqual(blank_run, 1, 'at most one blank line in a row')
            continue
        blank_run = 0
        # Every character the radio must be able to send (plus the markers).
        for c in ln:
            tc.assertTrue(c in ' #_' or mb.sendable(c),
                          'unsendable char %r in line %r' % (c, ln))
        if ln.startswith('# '):
            continue  # chapter heading line
        # No body line may begin with CHAPTER unless guarded with '_'.
        tc.assertFalse(ln[:7].lower() == 'chapter',
                       'body line starts with CHAPTER unguarded: %r' % ln)
        body = ln[1:] if ln.startswith('_') else ln
        # Wrapping: a line over the width must be one long word, or a kept
        # CHAPTER word run (wrap appends those past the width on purpose).
        if len(body) > width and ' ' in body.strip():
            tc.assertTrue('chapter' in body.lower(),
                          'line over width without a reason: %r' % ln)


# ---------------------------------------------------------- tests
class TextBook(unittest.TestCase):
    def test_gutenberg_and_rules(self):
        r = mb.convert(TEXT_BOOK, 'tale.txt', {'width': 72})
        assert_radio_rules(self, r['text'], 72)
        self.assertEqual(r['title'], 'A Harbour Tale')
        self.assertEqual(r['author'], 'Nemo Nobody')
        self.assertIn('# Chapter 1', r['text'])
        # Gutenberg header and licence gone.
        self.assertNotIn('boilerplate', r['text'].lower())
        self.assertNotIn('project gutenberg', r['text'].lower())
        self.assertTrue(any('Gutenberg' in n for n in r['notes']))

    def test_characters_mapped_and_dropped(self):
        r = mb.convert(TEXT_BOOK, 'tale.txt', {})
        mapped = {m['ch']: m['to'] for m in r['mapped']}
        self.assertEqual(mapped.get('\u2019'), "'")   # curly apostrophe
        self.assertEqual(mapped.get('\u201c'), '"')   # curly quote
        self.assertEqual(mapped.get('\u2014'), ' - ')  # em dash
        self.assertEqual(mapped.get('%'), ' percent ')
        self.assertEqual(mapped.get('\u00e9'), 'e')   # cafe
        self.assertIn('percent', r['text'])
        self.assertNotIn('%', r['text'])

    def test_keep_gutenberg_option(self):
        r = mb.convert(TEXT_BOOK, 'tale.txt', {'gutenberg': False})
        self.assertIn('boilerplate', r['text'].lower())

    def test_no_title_option(self):
        r = mb.convert(TEXT_BOOK, 'tale.txt', {'title': False})
        self.assertFalse(r['text'].startswith('A Harbour Tale'))

    def test_chapter_roundtrip(self):
        r = mb.convert(TEXT_BOOK, 'tale.txt', {})
        for c in r['chapters']:
            if c['n'] > 0:
                self.assertIn('# ' + c['title'], r['text'])

    def test_width_bounds(self):
        for w in (10, 20, 72, 500):
            r = mb.convert(TEXT_BOOK, 'tale.txt', {'width': w})
            applied = min(200, max(20, w))
            assert_radio_rules(self, r['text'], applied)


class HtmlBook(unittest.TestCase):
    def test_html(self):
        r = mb.convert(HTML_BOOK, 'notes.html', {'width': 60})
        assert_radio_rules(self, r['text'], 60)
        self.assertEqual(r['title'], 'Island Notes')
        self.assertIn('# Chapter One', r['text'])
        self.assertIn('# Chapter Two', r['text'])
        self.assertNotIn('skipped', r['text'])        # footnote dropped
        self.assertNotIn('not a heading', r['text'])  # script dropped
        self.assertIn('cafe', r['text'])              # entity mapped


class EpubBook(unittest.TestCase):
    def setUp(self):
        self.data = build_epub()

    def test_epub(self):
        r = mb.convert(self.data, 'book.epub', {'width': 50})
        self.assertEqual(r['kind'], 'epub')
        assert_radio_rules(self, r['text'], 50)
        self.assertEqual(r['title'], 'The Lantern Keeper')
        self.assertEqual(r['author'], 'Nemo Nobody')
        # book.rs ends a sentence at '.' before a space even in a heading,
        # so "Chapter One. The Harbour" has its full stop removed (One is
        # not a numeral); it reaches the chapter list as "Chapter One The
        # Harbour".
        self.assertIn('# Chapter One The Harbour', r['text'])
        self.assertIn('# Chapter Two', r['text'])
        self.assertNotIn('Footnote', r['text'])       # footnote skipped
        # Fragment mark: c2's chapter mark lands at the #mid paragraph,
        # so "Before the mark." stays under Chapter One.
        pos_one = r['text'].index('# Chapter One')
        pos_two = r['text'].index('# Chapter Two')
        self.assertIn('Before the mark', r['text'][pos_one:pos_two])

    def test_drm_refused(self):
        buf = io.BytesIO(self.data)
        z = zipfile.ZipFile(buf, 'a')
        z.writestr('META-INF/encryption.xml',
                   '<?xml version="1.0"?><encryption '
                   'xmlns="urn:oasis:names:tc:opendocument:xmlns:container">'
                   '<EncryptedData xmlns="http://www.w3.org/2001/04/xmlenc#">'
                   '<CipherData><CipherReference URI="OEBPS/c1.xhtml"/>'
                   '</CipherData></EncryptedData></encryption>')
        z.close()
        with self.assertRaises(mb.BookError) as cm:
            mb.convert(buf.getvalue(), 'drm.epub', {})
        self.assertIn('DRM', str(cm.exception))

    def test_not_an_epub(self):
        buf = io.BytesIO()
        z = zipfile.ZipFile(buf, 'w')
        z.writestr('hello.txt', 'not an epub')
        z.close()
        with self.assertRaises(mb.BookError):
            mb.convert(buf.getvalue(), 'x.epub', {})


class PdfBook(unittest.TestCase):
    def setUp(self):
        self.data = build_pdf()

    def test_pdf(self):
        r = mb.convert(self.data, 'book.pdf', {'width': 72})
        self.assertEqual(r['kind'], 'pdf')
        assert_radio_rules(self, r['text'], 72)
        self.assertEqual(r['title'], 'The Lantern Keeper')
        self.assertEqual(r['author'], 'Nemo Nobody')
        self.assertIn('# Chapter One', r['text'])
        self.assertIn('# Chapter Two', r['text'])
        self.assertIn('faraway', r['text'])  # hyphenated line end joined
        self.assertTrue(any('page numbers removed' in n for n in r['notes']))
        self.assertNotIn('\n1\n', r['text'])  # the page number is gone

    def test_encrypted_refused(self):
        enc = self.data.replace(b'/Root 1 0 R', b'/Root 1 0 R /Encrypt 1 0 R')
        with self.assertRaises(mb.BookError) as cm:
            mb.convert(enc, 'enc.pdf', {})
        self.assertIn('encrypted', str(cm.exception))

    def test_scanned_note(self):
        empty = (b'%PDF-1.5\n1 0 obj<< /Type/Catalog /Pages 2 0 R>>endobj\n'
                 b'2 0 obj<< /Type/Pages /Kids[3 0 R] /Count 1>>endobj\n'
                 b'3 0 obj<< /Type/Page /Parent 2 0 R>>endobj\n'
                 b'trailer<< /Root 1 0 R >>')
        r = mb.convert(empty, 'scan.pdf', {})
        self.assertEqual(r['text'].strip(), '')
        self.assertTrue(any('scanned' in n for n in r['notes']))


class Timing(unittest.TestCase):
    def test_paris(self):
        # PARIS is 50 units; at 20 WPM a dit is 0.06 s, so 3.0 s with the
        # trailing word gap (as crates/cw's sidetone test).
        self.assertAlmostEqual(mb.morse_seconds('PARIS', 20, 20), 3.0, 3)
        self.assertAlmostEqual(mb.morse_seconds('PARIS PARIS', 10, 10),
                               12.0, 3)

    def test_farnsworth(self):
        # 10 WPM overall, 20 WPM characters: the ARRL Farnsworth timing.
        self.assertAlmostEqual(mb.morse_seconds('PARIS', 10, 20), 6.0, 2)

    def test_fmt_time(self):
        self.assertEqual(mb.fmt_time(0), '0 s')
        self.assertEqual(mb.fmt_time(3), '3 s')
        self.assertEqual(mb.fmt_time(120), '2 min')
        self.assertEqual(mb.fmt_time(3900), '1 h 05 min')


class Misc(unittest.TestCase):
    def test_file_name(self):
        self.assertEqual(mb.file_name('The Lantern Keeper!'), 'THELANTE.TXT')
        self.assertEqual(mb.file_name(''), 'BOOK.TXT')
        self.assertEqual(mb.file_name('???'), 'BOOK.TXT')

    def test_more_than_128_chapters(self):
        items = []
        for i in range(130):
            items.append({'kind': 'chapter', 'title': 'Chapter %d' % (i + 1)})
            items.append({'kind': 'para', 'text': 'Body of chapter %d.' % i})
        r = mb.build({'title': 'Big', 'author': '', 'items': items,
                      'notes': []})
        self.assertTrue(any('128' in n for n in r['notes']))

    def test_cli_writes_ascii_file(self):
        d = tempfile.mkdtemp()
        try:
            src = os.path.join(d, 'tale.txt')
            out = os.path.join(d, 'out.txt')
            with open(src, 'wb') as fh:
                fh.write(TEXT_BOOK)
            rc = mb.main([src, '-o', out, '-q'])
            self.assertEqual(rc, 0)
            with open(out, 'rb') as fh:
                data = fh.read()
            data.decode('ascii')  # raises if not ASCII
            self.assertTrue(data.endswith(b'\n'))
        finally:
            shutil.rmtree(d)


class NodeCrossCheck(unittest.TestCase):
    """Optional: the Python output must match web/morsebook.js byte for
    byte on the same fixtures. Skipped without node or that file."""

    def setUp(self):
        if not shutil.which('node') or not os.path.exists(JS):
            self.skipTest('node or web/morsebook.js not available')
        self.d = tempfile.mkdtemp()
        self.js = os.path.join(self.d, 'conv.js')
        with open(self.js, 'w') as fh:
            fh.write(
                'const mb=require(%r);const fs=require("fs");'
                'const b=new Uint8Array(fs.readFileSync(process.argv[2]));'
                'const r=mb.convert(b,process.argv[2],'
                'JSON.parse(process.argv[3]||"{}"));'
                'process.stdout.write(JSON.stringify({text:r.text,'
                'title:r.title,author:r.author,'
                'seconds:Math.round(r.seconds*1000)/1000,'
                'chapters:r.chapters,mapped:r.mapped,dropped:r.dropped}));'
                % os.path.abspath(JS))

    def tearDown(self):
        if hasattr(self, 'd'):
            shutil.rmtree(self.d, ignore_errors=True)

    def _cmp(self, data, name, opts):
        p = os.path.join(self.d, name)
        with open(p, 'wb') as fh:
            fh.write(data)
        js = json.loads(subprocess.check_output(
            ['node', self.js, p, json.dumps(opts)]))
        py = mb.convert(data, name, opts)
        self.assertEqual(js['text'], py['text'], name)
        self.assertEqual(js['title'], py['title'], name)
        self.assertEqual(js['author'], py['author'], name)
        self.assertAlmostEqual(js['seconds'], round(py['seconds'], 3), 2)
        self.assertEqual(js['chapters'],
                         [dict(c) for c in py['chapters']], name)
        self.assertEqual(js['mapped'], py['mapped'], name)
        self.assertEqual(js['dropped'], py['dropped'], name)

    def test_text(self):
        self._cmp(TEXT_BOOK, 'tale.txt', {})
        self._cmp(TEXT_BOOK, 'tale.txt', {'width': 20, 'wpm': 25,
                                          'char_wpm': 15})

    def test_html(self):
        self._cmp(HTML_BOOK, 'notes.html', {'width': 40})

    def test_epub(self):
        self._cmp(build_epub(), 'book.epub', {})
        self._cmp(build_epub(), 'book.epub', {'width': 30})

    def test_pdf(self):
        self._cmp(build_pdf(), 'book.pdf', {})


if __name__ == '__main__':
    unittest.main(verbosity=2)
