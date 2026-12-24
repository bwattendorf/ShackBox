# cloud/morse-book-tool: a PC command-line Morse-book maker

Branch `cloud/morse-book-tool`, from `bench-1223` (cloud session,
2026-12-24). A Python command-line tool that turns an EPUB, PDF, HTML or
plain-text file into the plain-text book the radio's Morse audiobook reads
(`crates/morse_trainer/src/book.rs`). It is the PC-side companion to the
browser page `web/morsebook.html`, for people who would rather run a script
than open a page. Nothing in `firmware/`, `site/`, `web/` or `CLAUDE.md` was
touched. **Nothing ran on a radio. Nothing transmits.**

The Ideas list ("Morse trainer and games", Morse audiobook) says a PDF or
EPUB is turned into the radio's text "on the PC side (the Wi-Fi page in the
browser, or a small tool)". The browser way exists (`web/morsebook.js`);
this is the small tool.

## Built

- `tools/morsebook.py`: Python 3, **standard library only** (`zlib`,
  `zipfile`, `re`, `unicodedata`, `argparse`); no third-party package. A
  faithful re-derivation in Python of `web/morsebook.js` (ShackBox's own MIT
  code), written from the same public specifications it cites in
  `docs/PROVENANCE.md` (RFC 1951 inflate, the PKWARE zip layout, the EPUB
  2/3 container and package rules, the PDF 1.7 reference). It provides:
  - inflate / FlateDecode via Python's `zlib` (with a "partial" mode for PDF
    streams that end early), and the zip archive via Python's `zipfile`
    (stored and deflated entries; encrypted entries refused);
  - a forgiving XML/XHTML/HTML tree reader (void elements, CDATA, comments,
    DOCTYPE with an internal subset, `script`/`style` skipped, named and
    numeric entities including accented ones);
  - EPUB: `container.xml`, the OPF manifest and spine (skips `linear="no"`,
    the nav document and non-text items), chapters from the EPUB 3 nav or
    the EPUB 2 NCX (a lone wrapper entry gives way to its children; a
    `#fragment` link puts the chapter mark at that element), DRM refused
    when the content documents are encrypted (obfuscated fonts are fine);
  - PDF: objects, streams and object streams (PDF 1.5), FlateDecode /
    ASCIIHex / ASCII85 and PNG predictors, the page tree with inherited
    resources, the text operators with the text and graphics matrices, Form
    XObjects, inline images skipped; fonts via ToUnicode CMaps, WinAnsi with
    `/Differences`, `/Widths` and CID `/W` for spacing; lines rebuilt from
    positions, paragraphs from gaps and indents, hyphenated line ends
    joined, running page numbers removed, chapters from the PDF outline else
    from lines such as "CHAPTER IV"; encrypted PDFs refused, a scanned
    (text-less) PDF reported;
  - text / HTML: UTF-8 (UTF-16 with a BOM; otherwise Windows-1252),
    paragraphs at blank lines, chapter lines, Project Gutenberg's Title and
    Author;
  - Project Gutenberg's header (up to its "*** START OF ... ***" line) and
    licence (from its "*** END OF ... ***" line) dropped by default;
  - the character cleaner: everything the `crates/cw` Morse set can send
    kept; curly quotes, dashes, the ellipsis, `;`, brackets, `%`
    ("percent"), ligatures and accented letters mapped and counted,
    anything else dropped and counted, invisible characters removed;
  - the writer in the form `book.rs` reads: ASCII only, title and author as
    their own sentences, `# Title` chapter lines, paragraphs wrapped at the
    width with one blank line between, the two "CHAPTER" guards (a wrapped
    "chapter" stays on the line before; a paragraph that opens with it gets
    a leading `_`, which the radio skips without a sound), titles trimmed so
    a numeral's full stop becomes `:` and other sentence-ending marks go,
    titles cut at 120 characters, a note when a book has more than 128
    chapters;
  - the sending time (PARIS timing with ARRL Farnsworth gaps) per chapter
    and in total, and a short card file name (up to 8 letters of the title +
    `.TXT`, for `\SHACKBOX\MORSE`).
  - A command-line interface:
    `python3 tools/morsebook.py INPUT [-o OUT.TXT] [--wpm N] [--char-wpm N]
    [--width N] [--keep-gutenberg] [--no-title] [-q]`. It prints the title,
    chapter list, words, sending time, the characters changed or left out,
    and the reader's notes, and writes the ASCII `.TXT` (default name from
    the title). Files it cannot read give a one-line message, never a
    traceback.
- `tools/test_morsebook.py`: standard-library `unittest`. It builds made-up
  fixtures in Python (a Gutenberg-style text, an HTML file, an EPUB 3 with a
  nav TOC and a fragment mark, a FlateDecode PDF with a WinAnsi font, an
  outline, page numbers and a hyphenated line end) and checks that the
  output obeys every rule `book.rs` relies on (ASCII only, `# ` chapter
  lines, no unguarded body line starting with "CHAPTER", wrapping at the
  width, at most one blank line in a row, a trailing newline and no trailing
  blank line), that chapters round-trip, that the Gutenberg header and
  licence go, that characters are mapped and dropped as the radio can send,
  that the PARIS and Farnsworth timing matches the known values, and that
  encrypted PDFs, DRM EPUBs, non-EPUB zips and scanned PDFs are refused or
  reported. All fixtures are original, made-up text; nothing copyrighted or
  outside the repo is shipped.

## Tested (all ran in this session)

- `python3 tools/test_morsebook.py`: **23 tests, 0 failed** (Python 3.13).
- Byte-for-byte equivalence with `web/morsebook.js`: the `NodeCrossCheck`
  tests feed the same text, HTML, EPUB and PDF fixtures (and several option
  sets: width, WPM, Farnsworth, title off, keep-Gutenberg) through both
  `tools/morsebook.py` and `web/morsebook.js` in node and assert the output
  text, title, author, chapter list, mapped/dropped tables and sending time
  are identical. **All matched** (node 22.24). These tests skip
  automatically when node or `web/morsebook.js` is absent, so the suite
  needs only Python's standard library.
- `python3 -m py_compile` on both files: clean.

## Not done

- Not every PDF corner `web/morsebook.js` handles has its own Python
  fixture here (object streams, Type0/CID fonts with a ToUnicode CMap,
  ASCII85/ASCIIHex content): the parser ports those paths and they were
  smoke-checked, and the node cross-check covers the WinAnsi + FlateDecode +
  outline + hyphenation PDF path in full, but a dedicated fixture for each
  of the others is not in the test file. `web/test/morsebook.test.js`
  already exercises them in depth for the shared logic.
- No real book is tested (as with the browser tool): all fixtures are
  made-up. A real EPUB/PDF on a radio is still the browser/page path's
  job; nothing here ran on a radio.
- The tool is not wired into any CI job (it is a standalone PC helper, like
  the other `tools/*.py`).
