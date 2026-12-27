# JS8 in ShackBox

`crates/js8` is a `no_std`, allocation-free JS8 receiver and message
layer, ported from [JS8Core](https://github.com/JS8Call-improved/JS8Core)
(MIT, commit 3d9fc41150a8b0225aa2abeca8fe5957cc0def2a; licence and
credits in `crates/js8/LICENSE-js8core`, sources per table in
`docs/PROVENANCE.md`). Nothing in it keys a radio: the transmit side makes
frames, tones and audio samples only. On the radio it runs in the card
app JS8.BIN (below), its transmit locked.

## What is there

- Frame code: LDPC(174,87) encode and belief-propagation decode, CRC-12,
  ordered statistics decoding (order 2) as the last try, the 79-symbol
  layout and Costas arrays of each submode, CPFSK modulator.
- Submodes: Normal (15 s), Fast (10 s), Slow (30 s) as JS8Core's library;
  Turbo (6 s) and Ultra (4 s) from JS8Core's test tool only (its library
  dropped them): they decode our own frames but are **not checked against
  any other station**.
- Message layer: heartbeat and CQ, compound calls, directed commands with
  SNR and numbers, groups, Huffman text, JSC text, fast data, checksums;
  `build_frames` (JS8Core's `build_message_frames`) and the unpackers;
  `assemble` joins a message's frames by frequency.
- Receiver (`rx`): spectrogram, Costas search, soft bits, BP, then (audio
  kept) re-measure at a refined start and frequency, OSD, and subtraction
  with up to three passes. Buffers lent by the caller.
- Inbox and relay (`inbox`, ShackBox's own; JS8Core leaves this to its
  host application): store-and-forward notes and a one-hop relay. See the
  next section.
- C interface: `crates/shackbox-ffi/include/shackbox_js8.h`
  (`sbx_js8_*`), integers and pointers only, the receiver in caller
  memory; host tests `crates/shackbox-ffi/c/test_js8.c` and
  `test_js8_inbox.c`.

## Inbox and relay (store-and-forward)

`crates/js8/src/inbox.rs` reads a completed message (the joined text
[`assemble`]/`render` produce, e.g. `Q1AAA: Q2BBB MSG TO: Q3CCC HI`) and
keeps the station's mailbox. JS8's command set (`varicode::COMMANDS`) has
the pieces:

- ` MSG` (9): a note left for the operator. Stored for us.
- ` MSG TO:` (10): a note to pass on to a third station (the first word of
  the text). Stored for that station.
- ` QUERY MSGS` / ` QUERY MSGS?` (12): a station asks whether we hold
  anything for it; the app lists its notes and may send them.
- `>` (5): a relay. `TO1>TO2 text` directed at us (TO1) asks us to send
  `TO2 text` on, one hop.

The trailing 16-bit message checksum JS8Core appends to a buffered
command's text (` MSG`, ` MSG TO:`, `QUERY`, `>`) is verified and stripped.
The notes keep in a fixed store (`Inbox<N>`) that serialises to one card
file, `\SHACKBOX\CONFIG\JS8INBOX.BIN` (magic, version, count, CRC-32; a damaged file
loads as empty). No settings byte is used.

**Nothing in the inbox keys a radio.** A relay we accept, or a note we
deliver on a query, is handed back as the text the operator's own send
would take; the firmware passes it through the JS8 transmit path that
already exists (`js8_tx`, `gen_tx`, `tx_guard`), which the operator starts.
**Relaying is off by default** (a RAM switch, off at every start) and even
when on it never keys by itself — it only queues the text for the operator.

On the radio the card app JS8.BIN wires this (`app/js8_inbox.c`): the
remote task reads and writes the card file and feeds completed messages
(our call from SET > My Station), and the console `inbox` command lists the
notes, turns relaying on or off, and shows what is queued to send. The
on-screen inbox view and a SEND key are added with the radio at the merge.
C interface `sbx_js8_inbox_*`; host tests `test_js8_inbox.c` (the C
interface) and `firmware/src/tests/test_js8_inbox.c` (the app glue).

## The JSC dictionary card file

JSC text (most Normal text, all fast-submode text) needs JS8Core's
262,144-word dictionary. On the radio it is one optional card file,
`\IC-705\JS8JSC.BIN` (3,748,919 bytes, SHA-256
`174fe64bbdbcad5303ff48b644c06b9e9c1ff42acbbf1d09a1cb2d485535a667`).
It is not in this repository, not in APP.BIN and not in JS8.BIN: a
release carries it only when it is packed with `--js8-dict` (below).
Without it JS8 works as it did before there was one: JSC frames show as
"[JSC text: dictionary not loaded]" and only Normal can send text (as
Huffman).

To make the file from a JS8Core checkout at the commit above:

    cargo run --release -p js8jsc -- JS8Core/src/protocol/jsc_map.cpp.inc JS8JSC.BIN

It checks JS8Core's digest of the words (0x2c2236ac) and writes the
offsets, a sorted index for the encoder, and the words. `make
test` in `firmware/src` with `JS8_JSC=` the file (test_js8_dict) checks it
against the size and CRC-32 the app takes.

### Its rights

- **MIT by JS8Core's own statement.** `docs/protocol-data-provenance.md`:
  "The historical dictionary compilation's source was JS8Call/Jordan
  Sherer's JSC material. It is relicensed MIT for this library." Its NOTICE
  lists "JS8Call-derived dictionary and varicode sources, License: MIT".
- **JS8Core also asks for a review.** The same NOTICE says the
  classification of protocol data does not "establish that a dictionary
  compilation lacks protected selection or arrangement. Review third-party
  rights before release", and that it "does not certify the licensing of
  copied protocol compilations".
- **The JS8Call team has been asked and has not answered** (2026-12-24,
  github.com/orgs/JS8Call-improved/discussions/408: no maintainer's answer
  yet). ShackBox includes the file for now (Bruce, 2026-12-26), and takes
  it out if they object.

The licence and the copyright lines are in the release's
THIRD_PARTY_NOTICES.txt (section 13, JS8).

### Taking it out

- **From a card:** delete `\IC-705\JS8JSC.BIN`. Nothing else changes.
- **From the releases:** pack the next one without `--js8-dict`
  (`firmware/tools/make_release.py`, `release.py`). No code changes: the
  setup and update tools, and the app, all work without it. Replace the
  zip of a release already published, as its asset holds the file.
- **From the repository:** nothing to take out; the file was never
  committed (`*.BIN` is ignored in `firmware/`).

The web card maker and the online update do not carry it: their files
(`site/card`) are committed to git, and `tools/site_card.py` leaves it
out. Such a card gets it by copying the file from the release's zip, or
with `python3 tools/ic705_update.py JS8JSC.BIN` over the cable.

### How the app reads it

Reads of the file through `js8::jsc::Dict`, counted on the PC with the
real dictionary (`reads_per_line_and_per_message` in `tools/js8jsc`):

| What | Reads | 512-byte sectors |
|---|---|---|
| One JSC frame decoded | 4 to 16 | 3 to 9 |
| "HELLO FROM THE BENCH" sent | 572 | 293 |
| A 40-character text sent | 971 | 485 |
| 12 letters that are no words | 4,733 | 283 |

Frames are built again at each key-up, and only the remote task may touch
the card, so a card read per lookup would sit between the PTT and the
first tone. So the whole file goes to RAM once
(`firmware/src/app/js8_dict.c`): the remote task copies it 16 kB a turn
into the app's free RAM beside the receiver, and nothing uses it before
its size and CRC-32 are right. Nothing is read while a JS8 message waits
or anything transmits. After that the card is not read again: a card
pulled out or gone bad changes nothing. A missing, damaged or unreadable
file, or no room, means no dictionary until the app is started again.

The line under the messages says which: "dictionary loading 40%",
"dictionary loaded", "no dictionary file", "dictionary file damaged",
"dictionary: card error" or "dictionary: no memory".

Sending: whether the dictionary is used is settled once for a message, at
its OK, so all its frames are packed the same way. If a read fails while
the frames are built (from RAM it should not), `sbx_js8_frames` returns -1
and the message is refused: never a wrong or shortened text.
A message is made once in JS8's own task before anything is keyed for it
(`js8_tx_check`), so one that cannot be sent, such as text in Fast without the
dictionary, is refused on the screen and never keys the radio.

## Memory (100..3100 Hz)

Bytes lent to `rx::Rx` (the `memory_per_submode` test prints them; the
C interface adds about 10 kB of state for the decodes and messages):

| Submode | Audio kept (3 passes) | Not kept (1 pass) |
|---|---|---|
| Normal | 809,280 | 453,120 |
| Fast | 535,800 | 298,200 |
| Turbo | 315,900 | 173,100 |
| Slow | 1,618,560 | 906,240 |
| Ultra | 210,353 | 115,121 |

With the audio kept: the slot's 16-bit audio, the spectrogram (one byte a
half-tone bin a quarter symbol) and the transform's floats; without, one
symbol of audio. `sbx_js8_size(0, 100, 3100, 1)` gave 819,642 bytes in the
C test. A narrower band shrinks the spectrogram in proportion.

Decode time on the development PC (one core, release build, a slot of
noise alone so every stage runs, audio kept, three passes; the
`time_per_slot` test): Normal 784 ms, Fast 577, Turbo 371, Slow 1549,
Ultra 318. **Not measured on the radio's ARM.**

## Sensitivity (synthetic audio, white noise, SNR in 2500 Hz)

Decodes out of 20 single frames at random frequencies (900..2100 Hz)
and starts (within 0.4 s), white Gaussian noise (`snr_sweep`, 2026-12-24):

| Submode | -26 | -24 | -22 | -20 | -18 | -16 | -14 | -12 | -10 |
|---|---|---|---|---|---|---|---|---|---|
| Normal, audio kept | 0 | 0 | 0 | 11 | 20 | 20 | 20 | 20 | 20 |
| Normal, not kept | 0 | 0 | 0 | 4 | 18 | 20 | 20 | 20 | 20 |
| Fast, kept | 0 | 0 | 0 | 0 | 11 | 20 | 20 | 20 | 20 |
| Fast, not kept | 0 | 0 | 0 | 0 | 7 | 17 | 20 | 20 | 20 |
| Turbo, kept | 0 | 0 | 0 | 0 | 0 | 3 | 20 | 20 | 20 |
| Turbo, not kept | 0 | 0 | 0 | 0 | 0 | 3 | 14 | 20 | 20 |
| Slow, kept | 0 | 0 | 20 | 20 | 20 | 20 | 20 | 20 | 20 |
| Slow, not kept | 0 | 0 | 13 | 18 | 20 | 20 | 20 | 20 | 20 |
| Ultra, kept | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 20 | 20 |
| Ultra, not kept | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 13 | 19 |

The same kind of slots (other seeds) through JS8Core's decoder and ours
(`against_js8core`, 2026-12-24; JS8Core has no Turbo or Ultra):

| Submode | SNR | ours, not kept | ours, kept | JS8Core |
|---|---|---|---|---|
| Normal | -22 | 0 | 0 | 0 |
| Normal | -20 | 2 | 6 | 19 |
| Normal | -18 | 15 | 20 | 20 |
| Fast | -20 | 0 | 0 | 0 |
| Fast | -18 | 5 | 8 | 19 |
| Fast | -16 | 18 | 20 | 20 |
| Slow | -24 | 2 | 2 | 7 |
| Slow | -22 | 10 | 17 | 20 |
| Slow | -20 | 20 | 20 | 20 |

So ours is about 1.5 to 2 dB less sensitive than JS8Core on this audio.
JS8Core's decoder does more (coherent Costas sync, symbol tracking,
aided re-demodulation, adaptive subtraction, OSD with filtered order 3 and 4
searches); porting more of it is the way to close the gap. No false
decode in the sweep (it fails on one) or in noise alone.

## Checks against JS8Core

- Frames, types and tones for 24 messages and the unpackers' readings of 25
  frames, generated by JS8Core through `tools/js8ref`
  (`crates/js8/tests/common/js8core.rs`): all equal, including the JSC
  ones with the dictionary file (`#[ignore]`d tests, `JS8_JSC`).
- CRC-12 known answers from JS8Core's own test.
- Decoding: the same synthetic slots through JS8Core's decoder
  (`against_js8core`, needs `tools/js8ref` built: `make -C tools/js8ref
  JS8CORE=...`). No recording of a real JS8 signal has been tried: the
  receiver is unverified on off-air audio.

## On the radio: the card app JS8.BIN

JS8 does not fit in APP.BIN: built inside it (receiver in the shared
receiver area, page, sender) the link failed, its `.bss` ending 50,112
bytes past the MMU table that ends APP.BIN's RAM (measured, ARM link of
this branch; the floor is 32,768 bytes free, so about 83 kB short). So it
is a card app, `\IC-705\APPS\JS8.BIN` (firmware/src/apps/js8/js8_app.c,
on the app kit, docs/APPS.md), started from MENU 2 > DIGITAL > JS8 (page
5, More decoders, its own icon: a chat bubble with three stepping tones; the page
is app/app_go.c). APP.BIN keeps 33,056 bytes free with the launcher page
(measured).

- Receive (app/js8_rx.c): the app's js8 task (VFP) takes the 16 kHz
  receive audio, converts it to 12 kHz (`sbx_audio_add`), feeds each slot
  on the GPS's UTC and decodes it at the slot's end (`sbx_js8_finish`).
  The receiver lives in the app's free RAM (`app_kit_spans`, 5.4 MB in
  the biggest span), so every speed runs with the slot's audio kept
  (three passes). The dictionary, when the card has it, takes 3.7 MB more:
  the other spans, then the end of the biggest, always leaving the
  receiver what Slow needs (1.63 MB). JS8.BIN's link fails unless both fit
  (`app_room.py`, 5,393,015 bytes, not counting the 720,896 after BOOT.BIN
  that an app may not get). The decode time on the ARM is not measured yet.
- Screen (app/js8_ui.c): SPEED, OFFSET (MULTI 10 Hz a step), CLEAR, TX,
  STOP, EXIT; the frames heard, newest at the bottom. English only in the
  app; the launcher page has English and Japanese.
- Transmit (app/js8_tx.c): frames from `sbx_js8_frames`, tones from
  `sbx_js8_tones`, sent as the FREQ carrier (Q15 of 4000 Hz at 24 kHz),
  one frame a slot from its start (plus the radio's keying time, not
  measured), on gen_tx with its own source `TXG_SRC_JS8` (27 s, 5
  key-ups a touch, 60 an hour, 3 s gap) and its own lock
  `GEN_TX_BENCH_JS8 0`. Never keyed: nothing in this branch unlocks it.
  `tests/test_js8_tx.c` checks the refusals, the slot timing, that each
  frame's values are the library's tones, and that our receiver reads
  every frame back from those values (host build of the library).
- The JSC dictionary (above): with it JSC text is read, and every speed
  sends plain text; without it as before. **Not tried on a radio yet**:
  neither the time it takes to load nor the lookups' time on the ARM is
  measured.
