# cloud/morse-book: the Morse book page (EPUB/PDF to the radio's .TXT)

Branch `cloud/morse-book` (cloud session, 2026-12-20). A browser page and
its tests, plus one Rust test of the library; nothing in firmware/, site/
or CLAUDE.md was touched. Not merged into master. **Nothing ran on a
radio. Nothing transmits.**

The aim (Ideas list, "Morse trainer and games", Morse audiobook): the radio
plays a plain-text book (`crates/morse_trainer/src/book.rs`); a PDF or EPUB
is turned into that text on the PC side, in the browser, not on the radio.

## What was built

- `web/morsebook.html`: the page. Pick or drop an EPUB, PDF, HTML or text
  file; choose the speed (WPM), the character speed (Farnsworth), the line
  width, whether Project Gutenberg's header and licence are left out, and
  whether the title and author come first. It shows the title, chapter
  count, words, size and the estimated sending time; a chapter list with
  each chapter's words and time; the characters changed (was, now, times)
  and left out (times); a preview (first 6000 characters, or all); and
  downloads the file (default name: up to 8 letters of the title +
  `.TXT`, for `\SHACKBOX\MORSE`). The file is read with FileReader and saved
  with a Blob link: no request leaves the page, no library, works offline.
- `web/morsebook.js`: the pure parts, also used by node (all our own code,
  written from the public specifications; see docs/PROVENANCE.md):
  - inflate (RFC 1951) and a zip reader (stored and deflated entries;
    encrypted entries and zip64 refused with a message);
  - an XML/XHTML/HTML reader (forgiving: void elements, stray `<`, CDATA,
    DOCTYPE with an internal subset, entities including accented ones);
  - EPUB: container.xml, the OPF package, spine order (skips `linear="no"`,
    images and the nav document), chapters from the EPUB 3 nav or the EPUB 2
    NCX (a lone wrapper entry gives way to its children; a label without a
    link to its children; links with a `#fragment` put the chapter mark at
    that element); without a TOC, the top heading level used more than once
    (a lone `h1` is the book title). Footnotes and endnotes (`epub:type`
    or `role`), note references, page breaks, hidden elements, scripts and
    styles left out. DRM: an EPUB whose content
    documents are encrypted is refused ("locked (DRM)"); font obfuscation
    alone is fine;
  - PDF: objects, streams and object streams (PDF 1.5), FlateDecode,
    ASCIIHex, ASCII85 and PNG predictors, the page tree with inherited
    resources, the text operators with the text and graphics matrices,
    Form XObjects, inline images skipped; fonts: ToUnicode CMaps (bfchar,
    bfrange, 1- or 2-byte codes), WinAnsi with /Differences glyph names,
    /Widths and CID /W for spacing; lines rebuilt from positions; paragraphs
    from line gaps, first-line indents and short lines; hyphenated line ends
    joined; running page numbers at the top or bottom of a page removed;
    chapters from the PDF outline (destinations direct, by name, or via a
    GoTo action), else from lines such as "CHAPTER IV". Encrypted PDFs are
    refused; a PDF with no text (scanned) says so;
  - text and HTML files: UTF-8 (UTF-16 with a BOM; otherwise read as
    Windows-1252), paragraphs at blank lines, chapter lines ("Chapter 12",
    "CHAPTER IV.", "Part One", "Letter 3", "Prologue", "# Title");
    Gutenberg's Title/Author lines used as title and author;
  - Project Gutenberg: the text before its "*** START OF ..." line and from
    its "*** END OF ..." line on is left out (on by default; off keeps it);
  - the characters: everything Morse can send kept (the same table as
    `crates/cw`); curly quotes, dashes, ellipsis, `;` (to `,`), brackets
    (to round), `%` (to " percent"), ligatures, fractions and accented
    letters mapped and counted; anything else left out and counted;
    invisible characters (soft hyphen, zero-width) dropped silently;
  - the writer, in the form book.rs reads: ASCII only, title and author as
    their own sentences, `# Title` lines for chapters, paragraphs wrapped at
    the width with a blank line between, at most one blank line. Two rules
    found by reading book.rs, each tested:
    1. a line starting with "CHAPTER" (any case) starts a chapter on the
       radio, so a body line never does: a wrapped "chapter" stays on the
       line before, and a paragraph that opens with it gets a leading `_`,
       which the radio skips without a sound;
    2. book.rs ends a sentence at `.` `?` `!` before a space even inside a
       heading, so "Chapter 1. The Harbour" would reach the radio's chapter
       list as "CHAPTER 1."; inside a title a numeral's full stop becomes `:`
       ("Chapter 1: The Harbour") and other such marks go. (Found when the
       Rust test below failed on the first golden file.)
    Titles are cut at 120 characters; an empty one becomes "Chapter n".
    A note warns when a book has more than 128 chapters (the radio's
    chapter list keeps 128);
  - the sending time: PARIS timing (a dit 1.2/WPM s; 1, 3 and 7 dits) with
    Farnsworth gaps by the ARRL formula, as `crates/cw/src/keyer.rs`; one
    word gap after the last word; per chapter and in total. It counts the
    text only: any pause the radio adds between sentences is not in it.
- `crates/morse_trainer/tests/web_book.rs`: the radio's own `Book` and
  `Chapters` read the page's output for the made-up EPUB
  (`web/test/morsebook_sample.txt`, kept LF by .gitattributes).

## Tests (all ran in this session)

- `node web/test/morsebook.test.js`: **49872 checks, 0 failed** (node
  24.13). Inflate against node's zlib (stored, fixed, dynamic, Huffman-only;
  0 to 70000 bytes), cut and random deflate data; the zip reader; the markup
  reader; the character cleaner (every code point below U+3000 gives only
  sendable characters); wrapping; timing (PARIS 3.0 s at 20 WPM, 12.0 s for
  two at 10, Farnsworth 20/10 = 6.0 s as in crates/cw's sidetone test);
  a made-up EPUB 3 (nav with a fragment link, label-only entry, cover
  `linear="no"`, Gutenberg header and licence files, footnote, entities)
  compared byte for byte with the golden file; an EPUB 2 with an NCX, the
  OPF in a subfolder, `%20` names and a missing anchor; EPUBs without a TOC;
  DRM refused, font obfuscation accepted; every 97th cut and 400 flipped
  bytes of the EPUB, every 53rd cut and 400 three-byte corruptions of the
  PDFs: a book that keeps the radio's rules, or an Error, never anything
  else; two made-up PDFs (WinAnsi with widths, outline with a direct and a
  named destination, UTF-16 Info, page numbers, hyphenation, TJ kerning,
  indents, T*/TL, cm; and an object stream, a Type0 font with a ToUnicode
  CMap with bfchar/bfrange/array ranges, a Form XObject, ASCIIHex+Flate
  content); ASCII85 against an encoder in the test; encrypted, page-less and
  scanned PDFs; a Gutenberg-style text file, Windows-1252 text, an HTML
  file; 200 random texts; and that neither the page nor its script contains
  a network call (fetch, XMLHttpRequest, WebSocket, sendBeacon, remote
  src/href). Every output is checked against the rules book.rs relies on.
- Mutants: 8 hand-made mutants of morsebook.js (the two "CHAPTER" guards,
  the title rewrite, the licence chapter strip, a chapter on page 0, the
  final word gap, hyphen joining, footnote skipping), **8 killed**.
- `cargo test -p morse_trainer --test web_book`: **2 passed** (chapters 1-3
  with the page's titles and nothing else, the `_` paragraph a plain
  sentence of chapter 2, "go to chapter" finds each, every sentence
  sendable and at most 200 characters, chunk sizes 1-64 give the same
  sentences). It failed first on the old titles (rule 2 above).
  `cargo clippy -p morse_trainer --tests`: no warnings. The test file is
  rustfmt-formatted (the crate's existing files are not, and were left).
- Headless Chrome (Windows): morsebook.js converted a text with curly
  quotes, em dash, accents and an ellipsis, and Windows-1252 bytes, with
  the same results as in node; the page loaded and was screenshotted with
  no error. The results part of the page (after picking a file) was not
  clicked through in a browser.
- Not mine, seen while running all web tests: `node web/test/webptt.test.js`
  fails on this Windows checkout (its vectors compare equal-looking hex,
  probably CRLF line ends from core.autocrlf); hamclock and o7map pass.

## Moving the page into site/ later (laptop)

1. Copy `web/morsebook.html` and `web/morsebook.js` into the site, e.g.
   `site/morse/index.html` and `site/morse/morsebook.js` (the page loads its
   script by a relative `src`, so they stay side by side), and add the
   site's header/footer and `assets/home.css`/`theme.js` if wanted; keep it
   free of outside requests (the test's network check can point there).
2. Link it from the Morse trainer item and the manual ("make a Morse book
   from an EPUB or PDF"), and later from the radio's Wi-Fi page if it serves
   it (the page needs no server code: it only reads a local file).
3. Keep `web/test/morsebook.test.js` running against the moved copy (change
   the `require` path), and the Rust test against the golden file.
4. The workbench item stays Planned/In progress until the audiobook plays a
   book made by this page on a radio.

## Not done

- Nothing on a radio: the audiobook screen, file picking from
  `\SHACKBOX\MORSE` and playback are firmware work.
- No real book tested: only made-up EPUBs and PDFs. Real EPUBs from
  Project Gutenberg, Standard Ebooks and commercial (DRM-free) publishers,
  and real PDFs (LaTeX, Word, InDesign, scanned) should be tried on the
  laptop. No public-domain sample book is shipped.
- PDF limits: no LZW, RunLength or image filters (only for text streams;
  such a stream is skipped and counted), Type0/CID fonts without a
  ToUnicode map give no text (their characters are counted as unreadable),
  Type3 fonts without one are read as WinAnsi, MacRoman and
  StandardEncoding read as WinAnsi (only quotes differ), multi-column pages
  and text drawn out of reading order come out in drawing order, outline
  chapters start at the top of their page (not at the destination's
  position), headers other than page numbers are kept. Without the standard
  fonts' metrics, spacing in PDFs that lack /Widths is estimated. If real
  PDFs fail often, pdf.js (Apache-2.0) could replace the PDF part (with its
  licence notice).
- EPUB: no EPUB 3 media overlays, no fixed-layout handling, no `epub:switch`;
  ruby text is dropped; tables read cell by cell.
- The estimated time leaves out any pause the radio adds between sentences
  or chapters, the weight setting (it does not change the total) and the
  trainer's extra character/word spacing settings.
- The output wraps at a chosen width with `\n` line ends; very long words
  (URLs) stay on one line.
