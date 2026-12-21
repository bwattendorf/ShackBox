# cloud/txt-macros: shared text macros, Slow Hell, Olivia thresholds

Branch `cloud/txt-macros` (from master ebf8f901), 2026-12-20. A cloud
session with no radio. Nothing here touches `firmware/`, `site/` or
CLAUDE.md, and nothing was keyed. Everything is PC-tested only.

Task: the Ideas list's "Settings pass for every mode", the part "Also from
the audit": RTTY/PSK TX macros and a CQ text, PSK125, Hell FSK shift and
Slow Hell, Olivia squelch / sync threshold. The library side of those.

## Built

### `crates/macros` (new, `no_std`, no allocation, no dependencies)

Shared text macros for RTTY, PSK31/63/125 (one set), CW keyer memories,
Feld/FM Hell and Olivia.

- Tokens, any case: `<MYCALL>` `<MYNAME>` `<QTH>` `<GRID>` (yours),
  `<CALL>` `<NAME>` (theirs), `<RST>` (the report you give), `<SERIAL>`
  (at least three digits; 0 = none), `<UTC>` (HHMM) `<DATE>` (YYYY-MM-DD),
  `<NL>`. Calls are sent in upper case. `<<` and `>>` are a literal `<`
  `>`. In CW the prosigns `<AR> <SK> <BT> <KN> <BK> <AS> <SOS>` pass
  through to the keyer; elsewhere they are unknown tokens.
- Per-mode character sets (`Mode::sendable`): RTTY exactly what the
  Baudot table encodes less CR and BEL; PSK and Olivia printable 7-bit
  ASCII and LF; CW exactly the single characters of the Morse table plus
  space; Hell exactly what the font draws. Each is held to the real
  encoder by a dev-only test.
- Per-mode length limits (`Mode::max_len`, in transmit-queue places; RTTY
  and Olivia count LF as CR LF): 250 for RTTY, PSK, CW, Olivia, 120 for
  Hell. A full-length worst-case text was checked to fit each idle
  transmitter's queue whole.
- `check(mode, template)` (editor) and `expand(mode, template, ctx, out)`.
  Errors give the byte offset in the template: unknown token, bracket,
  empty value, unsendable character (in the text or in a token's value),
  too long. Never half a message.
- `Store`: 8 macros a mode (label up to 8, text up to 160 bytes), default
  CQ / REPLY / 73 in slots 1..3 of each mode, and a file format
  `MODE;SLOT;LABEL;TEXT` (slot 1..8, `#` comments, CR LF and a UTF-8 BOM
  accepted, `;` allowed in TEXT, empty TEXT clears a slot). The parser
  skips bad lines and reports each by line number (fields, mode, slot,
  label, too long, the template error, duplicate); the good lines load.
  `write` gives every slot, so write-then-load over the defaults is the
  same store (tested).
- No transmit call path: `[dependencies]` is empty and
  `tests/no_transmit.rs` fails if a dependency is added, if any source
  names a transmit or C call (`radio_tx`, `sbx_`, `ptt`, `keyer`,
  `modulator`, `extern`, `unsafe`, ...), or if a new source file is not on
  its list. The modulators are dev-dependencies for the encoder tests only.

### C interface (`shackbox_macro.h`, `sbx_macro_*`)

The macros live in memory the caller lends (branch lib-lent, 2026-12-20;
before it a 6 800-byte static): `sbx_macro_work_size`, `_work_init` (the
shipped macros), `_work_done`; on that work `sbx_macro_defaults_in`,
`_load_in` (over the defaults; refused lines with line number, code and
offset; total count), `_save_in`, `_get_in`, `_set_in`, `_expand_in` (a
slot); and with no state `_file_max`, `_check`, `_expand_text` (typed
text with tokens), `_max_len`. A work not made, or done, is refused with
`SBX_MACRO_E_WORK` (-12). Integers and pointers only (in the `abi_guard`
list). `macro_if.rs` has a test that its code calls no other `sbx_`
function and names no keyer, modulator or transmit call. Host C test
`c/test_macro.c` (in the Makefile's `test`).

### Slow Hell (`crates/hell`)

`hell::Speed` (Feld, the default, or Slow at `SLOW_PIXEL_RATE` = 14
pixels a second) on `Modulator::set_speed`, `FmModulator::set_speed`
(refused while sending, kept through an abort) and
`FmDecoder::with_speed`; `Decoder::with_pixel_rate` already existed. C:
`sbx_hell_rx_init_speed`, `sbx_hell_tx_speed`, `sbx_fmhell_rx_speed`
(restarts, keeps shift and polarity), `sbx_fmhell_tx_speed`. Defaults
unchanged (Feld).

### Hell FSK shift

Already settable in the library and C interface before this branch
(`FmModulator::configure`, `sbx_fmhell_tx_config(shift, centre)`,
`sbx_fmhell_rx_init(shift, reverse)`, 20..1000 Hz). The audit's "fixed 245
Hz" is the firmware: `firmware/src/app/hell_tx.c` passes the constant
`HELL_FSK_SHIFT`. Nothing to add here; see "For the firmware".

### Olivia sync threshold and squelch (`crates/olivia`)

`Receiver::set_thresholds(sync_tenths, squelch_tenths)`, in tenths of a
standard deviation of a block's score over noise: sync (starts a lock)
50..=150, default 90; squelch (keeps printing once locked) 30..=sync,
default 54. These are the old fixed `acquire`/`track` values, which still
return them. Kept through `configure`; `thresholds_ok` checks without a
receiver. C: `sbx_olivia_rx_thresholds(sync, squelch)`, kept in the C
layer and applied at every `sbx_olivia_rx_init` (each work-area claim makes
a new receiver) and at once to a running one.

## Tests (only what ran)

Run on Windows (x86_64-pc-windows-gnu, Rust 1.97.0), 2026-12-20:

- `cargo test -p macros --release`: 25 passed, 0 failed (17 unit, 5
  encoder cross-checks, 3 no-transmit structure tests).
- `cargo test -p hell --release`: 31 passed, 0 failed, 1 ignored (the
  existing real-recording test); 5 of them new in `tests/slow.rs`.
- `cargo test -p olivia --release`: 37 passed, 0 failed; 4 new in
  `tests/thresholds.rs`. Measured there (O8_500, one noise seed, the
  90-character test text): at -13 dB in 3 kHz, sync 5.0/squelch 3.0
  printed 29 blocks (CER 0.06), the defaults 24 (CER 0.21), sync 15.0
  none; at -12 dB squelch 9.0 printed 26 blocks against 30; 60 s of noise
  in 4/250 gave 10 blocks at sync 5.0 and none at the default 9.0.
- `cargo test -p shackbox-ffi --release --lib` filtered: `macro_if` 4
  passed; `hell` (hell_if, hellt_if, fmhell_if) 10 passed; `olivia` 7
  passed. All 0 failed. (The two new Slow Hell ffi tests failed on their
  first run with a single-letter "E" whose 7-pixel first column was lost
  while the receiver opened; changed to "HI" with the same tolerance as the
  library test, then passed.)
- `cargo clippy --workspace --all-targets`: no warnings or errors.
- `cargo build --release -p shackbox-ffi --target armv7a-none-eabihf`: OK.

NOT run (say so plainly):

- The host C tests (`c/test_macro.c` and the new lines in `test_hell.c`,
  `test_fmhell.c`, `test_olivia.c`). They need Linux gcc (WSL); two WSL
  runs were stopped before reaching them (a laptop restart, then the
  laptop ran out of memory and the coordinator asked for single-crate
  runs only). The C files are written but have never been compiled.
- The full `cargo test --workspace --release` (stopped for the same
  reason; the merge step runs it).
- `rustfmt --check`: the repository is not rustfmt-clean at default
  settings, so it was not used.

## For the firmware (laptop session)

1. Copy `shackbox_macro.h` (and the changed `shackbox_hell.h`,
   `shackbox_fmhell.h`, `shackbox_olivia.h`) into `firmware/src/include`
   and add fakes for the new calls in `src/sim/fake_modes.c`.
2. At start: read `\SHACKBOX\CONFIG\MACROS.TXT` (add it to `sd_paths`) and
   call `sbx_macro_load_in` on a lent work (`sbx_macro_work_init`, while
   a page with macro keys is open); show refused lines with their numbers;
   no file: the work's defaults. Save with `sbx_macro_save_in` after an edit.
3. A macro row (8 keys, the labels) on the RTTY, PSK, CW KEYER, Hell and
   Olivia pages; a key fills `struct sbx_macro_ctx` (my call from the one
   "my call" Bruce picks, see the Fix item on two call fields; name, QTH,
   grid from SET > My Station; their call/name/RST from the page's entry
   fields; serial from the contest page; UTC from the radio clock, year 0
   when it is not set) and calls `sbx_macro_expand_in`, then the page's own
   send (`sbx_rtty_tx_send`, `sbx_psk_tx_send`, `sbx_cw_send` via
   `cw_key_send`, `sbx_hell_tx_send`/`sbx_fmhell_tx_send`,
   `sbx_olivia_tx_send`). Keying stays the page's own SEND through
   tx_guard. An error shows its message and the place in the text; the
   macro is not sent. Firmware test: a macro key with Transmit OFF never
   reaches `radio_tx_ask`.
4. On-radio editor: label and text per slot with `sbx_macro_check` on each
   change. The web page could edit the same file.
5. KEYER memories (`kmem`, `{CALL}` syntax) and these CW macros overlap:
   decide whether the KEYER page moves to `sbx_macro_*` (mode CW) or keeps
   kmem for contests (cut numbers are only in kmem).
6. Settings bytes (renumber at the merge): Hell speed (Feld/Slow) and FSK
   shift (20..1000, default 245) and polarity for `hell_tx.c` and the
   receiver; Olivia sync (50..150, default 90) and squelch (30..sync,
   default 54) with `sbx_olivia_rx_thresholds` before `rx_init`. Old files
   must load with the defaults.
7. Nightly UI test: walk the macro row and editor on each page.

## Not done

- PSK125 on the PSK page: the library already has PSK125
  (`psk::Mode::Psk125`); the page is firmware work.
- Nothing on a radio; no Slow Hell program or recording was available, so
  compatibility with other Slow Hell software is unknown (the 14 pixels a
  second is from a published table; another description implies 15.3).
- Slow Hell through noise was not measured; only clean round trips.
- The macro tokens are our own set; no import of other programs' macro
  files.
- `crates/olivia/tests/common/mod.rs` (older, not touched here) uses a real
  call sign in its test text; left for whoever owns that crate.
