# cloud/pocsag: POCSAG paging receive

**Superseded by `cloud/pocsag-clean`; do not merge this branch.** Its
history carries C test binaries (about 13 MB each) committed by
mistake; the clean branch has the same work as one commit on the
current master, tested there.

Built by a cloud session on 2026-12-17 with no radio. The branch was
claimed this morning and was still empty after more than two hours, so
this session took it over (as CLAUDE.md allows). PC-tested only, on
synthetic discriminator samples; nothing here has run on a radio or
heard a real pager transmitter. Receive only. Not merged into master;
Bruce's local session reviews and merges.

Unlike 9600 baud packet and AIS, POCSAG (512/1200/2400 bit/s, +-4.5 kHz)
fits the radio's ordinary FM discriminator at 24 kHz, so it needs only
the firmware wiring (the FM discriminator fan-out and a page to show
pages), no DSP work. DAPNET's amateur paging is on 439.9875 MHz.
Listening to commercial paging is not allowed everywhere; the docs must
say so.

## What was built

- `crates/pocsag` (no_std, no allocation, no floating point, no
  dependencies):
  - `bch`: BCH(31,21) + parity encode, syndrome, correction of up to two
    wrong bits (the parity bit counts as one).
  - `demod::Demod`: a one-bit moving average (matched filter for square
    FSK), a decision level half-way between the averages of the samples
    above and below it (follows a frequency error, not dragged by runs,
    independent of the clock), and a bit clock in 1/65536 of a bit pulled
    a quarter of the way to each level change; 8 to 100 samples a bit.
  - `proto::Decoder`: sync hunt in either polarity (at most 1 wrong bit
    while hunting, 2 between batches), 16 codewords a batch, address
    codewords (RIC from 18 bits and the frame), function bits, message
    codewords, idle; a missing sync ends the transmission; `flush()` for
    the squelch closing; numeric (function 0) or alphanumeric text, tone
    pages; a 4-page queue; counts.
  - `Receiver`: both for one bit rate. 1904 bytes.
- `crates/shackbox-ffi`: `src/pocsag_if.rs`, `include/shackbox_pocsag.h`
  (`sbx_pocsag_init(rate, baud)` with baud 0 = all three side by side,
  `push/flush/read/counts`; integers and pointers only; both files in the
  `abi_guard` test), `c/test_pocsag.c` in the C Makefile.

## Tests that ran (all pass)

- `cargo test --workspace --release` (on master as of 14:03 ET plus this
  branch): 128 test binaries, 769 passed, 0 failed, 21 ignored.
- `cargo clippy --workspace --all-targets`: no warnings.
- `cargo build --release -p shackbox-ffi --target armv7a-none-eabihf`:
  builds (`sbx_pocsag_*` in the library).
- `make -C crates/shackbox-ffi/c test` (with a clone of Open705): all C
  host tests pass; `test_pocsag` makes a page in C (inverted FSK, 700 Hz
  frequency error, 1200 bit/s, 24 kHz) with all three rates listening and
  reads back RIC 1234565, function 3, the exact text, at 1200 bit/s.

`crates/pocsag/tests/rx.rs` (signals from a test-only transmitter model
in `tests/common`, written separately from the decoder):

- The sync and idle words are codewords of the code; 300 random
  codewords: one and two wrong bits put right, three never handed back as
  the original.
- Four pages (alphanumeric over several codewords, numeric with every
  special character, tone only, a one-character text; RICs from 8 to
  2^21 - 1) at 512, 1200 and 2400 bit/s, 24 and 48 kHz, both
  polarities: all exact, nothing corrected.
- Frequency error +-1500 Hz, bit clock +-1000 ppm, and both together, at
  512 and 2400: all exact.
- A 165-character page over four batches after only 64 preamble bits.
- Two wrong bits in every codeword: all pages exact, corrections counted.
- 20 s of noise alone at each rate: no pages.
- Refusals; queue full (4 kept, 2 dropped).
- Noise sweep: 10 alphanumeric pages x 3 seeds, 400 Hz frequency error,
  white noise at the discriminator, SNR in a bandwidth of the bit rate:

  | SNR | 4 dB | 6 dB | 8 dB | 10 dB | 12 dB |
  |---|---|---|---|---|---|
  | 512 | 0/30 | 2/30 | 11/30 | 30/30 | 30/30 |
  | 1200 | 0/30 | 7/30 | 23/30 | 30/30 | 30/30 |
  | 2400 | 0/30 | 20/30 | 30/30 | 30/30 | 30/30 |

  Real FM noise is not white; these compare versions only.

Tried and dropped while tuning: a decision level from the averages of
the bits as decided (with a 1500 Hz frequency error it settled with the
bit clock half a bit out and decoded nothing); peak and trough followers
(clearly worse in noise).

## What was NOT tested or done

- No real POCSAG recording or transmitter, no radio. The numeric
  character set and the custom that function 0 means numeric are from
  memory of M.584 and common practice; some networks use other
  functions for numeric; a setting to force numeric/alpha is not built.
- No ERMES/FLEX, no message continuation across transmissions, no
  duplicate suppression of repeated pages, no RIC filter list, no screen,
  no firmware wiring.
