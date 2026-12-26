# CHIRP CSV: MENU > MEMORY > CHIRP

ShackBox reads and writes CHIRP's generic CSV file on the SD card, so a
channel list made in CHIRP (or any spreadsheet that writes CHIRP's columns)
is copied to the card and imported, and the radio's channels can be taken
back to CHIRP. The file is `\SHACKBOX\CONFIG\CHIRP.CSV`
(on a card from before, `\IC-705\CHIRP.CSV`: the radio moves it there once, at the first start, and leaves the old one as `CHIRP.OLD`; `docs/SD_LAYOUT.md`).

CHIRP itself does not support the IC-705 (its new-model request #8431 is
blocked), so this goes through CHIRP's generic CSV file: in CHIRP, File >
Export to CSV from any radio's image, and File > Import of our file.

Not tested yet: files exported by a real CHIRP (our fixtures are written by
hand from CHIRP's documentation), CHIRP opening our export, and the radio
itself (the simulator and the host tests only).

## On the radio

MENU > MEMORY has a CHIRP key. It opens a panel over the page:

- **IMPORT** reads `\SHACKBOX\CONFIG\CHIRP.CSV` through shackbox-modes'
  CHIRP reader (`crates/chirp`, `sbx_chirp_*`, docs/cloud/chirp-import.md)
  and changes nothing yet. The panel says how many rows there were, how
  many channels would be written and which (`1-12, 100`), how many of those
  hold a channel now (they are replaced), the rows refused by the file's
  line and why (`line 15: mode`), the channels marked **receive-only** by
  line and channel (`line 6 (ch 5) duplex off`: Duplex off, WFM, or the
  receive or transmit frequency outside the amateur bands of the plan in
  force), and what was changed or not kept (`power 2`, `D-STAR calls 1`).
  IMPORT again writes them; CANCEL leaves every channel and file as it was.
  The write is a job on the card's task: first `MEMORY.CSV` is copied to
  `MEMORY.OLD` and `MEMEXT.CSV` to `MEMEXT.OLD` (each if there; if a copy
  cannot be made nothing is changed: "MEMORY.OLD or MEMEXT.OLD could not be
  made"), then the channels go in, `MEMORY.CSV` is written at once and
  `MEMEXT.CSV` after it. Only the channels the file names are written: the
  others stay, and their `MEMEXT.CSV` lines too.
- **EXPORT** writes every channel to `\SHACKBOX\CONFIG\CHIRP.CSV`. If the file is
  there already, it asks first (REPLACE or CANCEL).
- BACK, or EXIT, closes the panel; a staged import is let go.

Importing never touches transmit: not SET > Function > Transmit, not the
power cap, not the band limits, and it never tunes the radio. The
receive-only mark is only a mark in `MEMEXT.CSV` (`TX` column
`RXONLY:off`, `RXONLY:mode`, `RXONLY:rx-band`, `RXONLY:tx-band`); whether a
frequency may transmit is decided by tx_guard when the PTT is pressed, as
for every frequency (`tools/test_tx_paths.py` checks this in the code).

`MEMORY.CSV` keeps exactly `CH,FREQUENCY,MODE,NAME`, so every build reads
it. `MEMEXT.CSV` beside it (`\SHACKBOX\CONFIG`) holds what a channel has
besides frequency, mode and name, one line a channel, a line counting only
while its CH and FREQUENCY match `MEMORY.CSV` (format in
docs/cloud/chirp-import.md): duplex and offset, TX and RX tone or DCS,
skip, narrow, the receive-only mark and the comment. A memory recall now
applies the repeater shift (duplex and offset), the CTCSS/DCS tone and
squelch and the FM-N width (on FM and the digital voice modes, as the
operator would set them by hand -- it keys nothing); the skip, the
receive-only mark and the comment are kept in the file but the radio does
not act on them. A WRITE on the radio captures the shift, tone and width
and rewrites that channel's line (its comment dropped); channels not
re-stored keep their line verbatim (memory.c, `memory_ext_*`).

## The format

From CHIRP's public user documentation only (the CSV HowTo and
"Understanding CHIRP's columns" pages on chirpmyradio.com); CHIRP's source
code is GPL and was not read.

- The first line is the header. **Location must be its first column**;
  the other columns are found by name, in any order (case and blanks
  around the names are let by). Unknown columns are ignored. A file whose
  first line is not such a header (no Location first, or no Frequency
  column) is refused as a whole: "not a CHIRP CSV".
- Values with commas, quotes or line ends may be in double quotes; `""` in
  quotes is a quote. Line ends CRLF, LF or CR; a UTF-8 byte order mark at
  the start is skipped. Blank lines are skipped. A field keeps its first
  24 bytes (longer: a name is cut, anything else is a bad value).
- The file is read a sector at a time, never whole; up to 256 KB.

### Columns read

The reader is the library's: its column table, tone and DCS rules and the
receive-only rule are in docs/cloud/chirp-import.md. In short: Location
(1..100; again: refused "location again"), Frequency (MHz, receivable, else
refused), Mode (FM, NFM as FM + narrow, AM, USB, LSB, CW, RTTY, WFM, DV, DN
as YSF, the radio's own names; else refused), Duplex and Offset, Tone /
rToneFreq / cToneFreq / DtcsCode / DtcsPolarity / RxDtcsCode / CrossMode,
Skip, Name (16 printable characters), Comment (32) are kept; Power is never
imported; D-STAR calls are not kept (said); TStep is ignored. (The
firmware's own reader in `chirp_csv.c` and its tests stay, for reference;
the firmware's IMPORT no longer calls it, so the link leaves it out.)

## Not done

- The stock IC-705's own memory CSV (what CS-705 and the stock radio's SD
  card import/export write): its columns are not published; they will be
  taken from a file exported on the bench radio, never guessed.
- Split duplex and the receive-only mark on recall (the shift, tone and
  FM-N are used; split/off channels are kept but add no shift), refusing
  PTT on a receive-only channel with its reason (tx_guard refuses
  out-of-band anyway); EXPORT writing the extras back to CHIRP's own
  columns (`CHIRP.CSV` still gets blank Duplex/Tone; the extras are in
  `MEMEXT.CSV`).
- The scanner's channel lists, and a live CI-V port for CHIRP, RT Systems
  and the like (CLAUDE.md, "Programming software").
- A file exported by a real CHIRP (fixtures are hand-written).

## Code and tests

- `src/app/chirp_file.c`: the card jobs in the remote task: IMPORT a
  sector at a time into `sbx_chirp_feed_in` (work area and staged channels
  in one heap block while the panel shows them), APPLY (the .OLD copies,
  `memory_put`, `memory_flush`, `MEMEXT.CSV`), EXPORT; the one place for
  the file's folder and name (`chirp_file_dir`, `chirp_file_path`).
- `src/app/chirp_csv.c`: EXPORT's rows (and the older reader, unused).
- `src/app/memory_ui.c`: the CHIRP key and panel.
- `src/tests/test_chirp_file.c`: the card jobs on a FAT16 image with the
  library's PC build when there (else `sim/fake_chirp.c`): counts, refused
  and receive-only rows by line, nothing before the confirm, the .OLD
  copies and nothing changed when one fails, MEMEXT.CSV's lines (old lines
  of other channels kept), Japan's plan, cancel, export, no card, no heap,
  a big and a too-big file.
- `src/tests/test_chirp_csv.c`: the C reader and writer (every documented
  spelling, quoting, line ends, chunked reads, fuzzing, round trip).
- `sim/scripts/chirp.txt`: the panel in the simulator, with
  `sim/card/SHACKBOX/CONFIG/CHIRP.CSV` (sim/fake_chirp.c stands in for the
  library).
