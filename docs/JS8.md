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
- C interface: `crates/shackbox-ffi/include/shackbox_js8.h`
  (`sbx_js8_*`), integers and pointers only, the receiver in caller
  memory; host test `crates/shackbox-ffi/c/test_js8.c`.

## The JSC dictionary card file

JSC text (most Normal text, all fast-submode text) needs JS8Core's
262,144-word dictionary (about 1.6 MB of text). It is not in this
repository nor in APP.BIN: JS8Core's NOTICE asks that third-party rights
in that compilation be reviewed before release, and that review has not
been done. To make the card file from a JS8Core checkout:

    cargo run --release -p js8jsc -- JS8Core/src/protocol/jsc_map.cpp.inc JS8JSC.BIN

It checks JS8Core's digest (0x2c2236ac) and writes 3,748,919 bytes: the
offsets, a sorted index for the encoder, and the words. The receiver reads
it a block at a time through `sbx_js8_set_dict`'s callback. Without it
JSC frames show as "[JSC text: dictionary not loaded]" and only Normal can
send text (as Huffman).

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
  (three passes). The decode time on the ARM is not measured yet.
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
- Not on the radio yet: the JSC dictionary (rights review pending), so
  JSC frames show as not readable and only Normal sends plain text.
