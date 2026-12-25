# cloud/b4-reverse-modes: RTTY-R and CW-R receive

Built by a cloud session on 2026-12-25 with no radio. Branch
`cloud/b4-reverse-modes` from `beta4`. **Not tried on a radio.** No
transmit path was added; `tx_guard`, the power cap, the SWR trip, the PA
protection, the band plan and the watchdog are unchanged.

Scope asked: "work out how RTTY and CW pick their sideband, then add
RTTY-R, and CW-R if the repo holds enough to do it." Cover the MODE popup,
CI-V, memories and the band stack. Refuse transmit in both new modes.

## How RTTY and CW pick their sideband (from this repo only)

The sideband is decided entirely in **our own DSP program** (the SHARC),
from the 22-word mode code and the 11-word BFO. The ARM only sends those
words; it never spells a sideband.

- `firmware/src/dsp/rx.h` names the 22-word mode codes. The six SSB-family
  codes are `RX_USB 0x00`, `RX_LSB 0x01`, `RX_CW 0x02`, `RX_CWR 0x03`,
  `RX_RTTY 0x04`, `RX_RTTYR 0x05`.
- `firmware/src/dsp/main.c` routes all six to the SSB receive machine
  (`rx_ssb`).
- `firmware/src/dsp/ssb.c` is where the sideband is chosen, in one line:
  `upper = s->mode == RX_USB || s->mode == RX_CW || s->mode == RX_RTTYR;`
  So USB, CW and **RTTY-R** hear the **upper** sideband; LSB, CW-R and
  RTTY hear the **lower** one. The BFO (11 word) is the same within a pair:
  the CW pitch (600 Hz) for CW/CW-R, the RTTY mark (2125 Hz) for
  RTTY/RTTY-R. Icom puts RTTY on the lower sideband and RTTY-R on the
  upper; CW on the upper, CW-R on the lower.
- On the ARM, `firmware/src/drivers/radio.c` `modes[]` holds the register
  words per mode and `radio_rx_side()` reports carrier/lower/BFO for the
  scope. RTTY-R reuses RTTY's words with the mode byte changed from `04`
  to `05`; it is "upper" by being absent from the lower-sideband list, and
  its BFO (mark 2125) comes from the `modes[]` entry.

### Are the mode codes known or guessed?

- **CW-R `0x03`**: known, not guessed. `docs/ic705/DSP.md` (the "G+0x33D"
  paragraph) shows the stock DSP program itself branching on "the 22 mode
  code is 2 or 3 (CW, CW-R)", and `firmware/src/dsp/rx.h`/`ssb.c` already
  implement `0x03`. The CI-V bus code for CW-R is Icom's standard `0x07`,
  already in `civ.c`.
- **RTTY-R `0x05`**: for ShackBox this is **our own DSP program's code**,
  implemented in `rx.h`/`main.c`/`ssb.c`, so it is not a guess for the
  radios ShackBox builds (they always run DSPPROG.BIN from the card).
  Stock's own 22-word code for RTTY-R was never captured on the wire in
  `DSP.md` (the trace never switched into it); the display-nibble table in
  `DSP.md` lists RTTY-R as nibble 5, and the CW/CW-R precedent (adjacent
  2/3) makes `05` the strongly-indicated stock value, but it is only
  confirmed for ShackBox's own program. The CI-V bus code is Icom's
  standard `0x08`. **Bench step to confirm the stock 22-word code** (only
  needed if ShackBox is ever run on stock's DSP program): on the bench,
  receive a mark-high RTTY (or FSK) signal, switch stock firmware to
  RTTY-R, and capture the 22 word the ARM sends to the SHARC on the RSPI3
  link; it should read `22 05 05 13`.

## What was built (RTTY-R, receive only)

`RADIO_RTTYR` added to the mode enum (`firmware/src/drivers/radio.h`),
**appended before `RADIO_FDV`**, not next to RTTY, so beta.3's saved mode
bytes (SETTINGS.BIN current mode and per-band stack, memory channels) and
the app kit's numbers (`apps/kit/kit_radio.c`, which statically asserts
its KIT_* equal the radio's up to WFM) keep their values. The MODE popup
is ordered for display, so the enum order is no longer the screen order.

Touched (receive and display only):

- `drivers/radio.c` `modes[]`: `[RADIO_RTTYR]` sends RTTY's words with the
  mode byte `05` (`0x22050513`); `radio_pbt_ok` allows PBT in RTTY-R.
  `radio_mode_ok` already returns 1 for any ordinary receive mode, so
  RTTY-R is selectable wherever the radio tunes.
- MODE popup (`app/radio_ui.c`): a `mode_tiles[]` display order places
  RTTY-R right after RTTY on page 1 (CW, CW-R, RTTY, RTTY-R together);
  WFM and the digital voice modes move to page 2. `mode_chosen` maps the
  touched tile back to the mode, `mode_tile_of` marks the current one.
  `mode_names`, the MULTI column and the filter widths get RTTY-R
  (RTTY's: 2.4k / 500 / 250).
- `ui/mode_popup.c`/`.h`: `UI_MODE_MAX` 16 -> 24 and the page-tab code made
  to hold three pages, so a FreeDV build (which would have 17 tiles:
  RTTY-R and FreeDV) still shows every mode. The normal APP.BIN build has
  16 tiles (two pages) and is unaffected by the limit.
- CI-V (`app/civ.c`): Icom mode `08` <-> `RADIO_RTTYR`, both ways
  (`civ_mode_code`, `civ_mode_of`). The CI-V set-mode path runs
  `radio_mode_ok` first, as before, so `08` tunes RTTY-R (a receive tune;
  CI-V never keys).
- Memories (`app/memory.c`): the name `RTTY-R` is saved and parsed, so a
  memory or CHIRP channel can hold RTTY-R.
- Band stack: works with no extra code; the mode is saved as the mode
  byte + 1 and restored through `radio_mode_ok`.
- Display/classification: `contest`, `pota` call it "RTTY"; `fd_net`
  classes it digital. The console/BOOT mode-name lists, the HamClock feed
  names, the simulator's names and `apps/kit/kit_radio.c` list it. The
  simulator's radio (`sim/fake_radio.c`) models RTTY-R: upper sideband,
  mark 2125, the RTTY/CW passband case.

### Transmit refused in both new modes

- **RTTY-R**: as a new enum value it has **no case in
  `tx_guard_emission`**, so `tx_guard_freq` returns `TXG_NO_MODE` for it,
  the same way as WFM. Every transmit source is refused with "no transmit
  in this mode"; `tx_guard` was not changed. RTTY transmit itself only
  ever runs in LSB/USB (AFSK over SSB), so it already excluded RTTY-R.
- **CW-R**: see below. It stays selectable=off, so it cannot transmit.

## CW-R: not enabled this session (why)

The repo holds the DSP support for CW-R receive (`RX_CWR 0x03`,
`ssb.c`/`main.c`, CI-V `0x07`), and `RADIO_CWR` is already in the enum and
wired through the popup, `mode_names`, `civ`, `contest`, `pota`,
`radio_pbt_ok` and `radio_shape_of`. Two things are missing to turn it on:

1. a `modes[]` register entry for `RADIO_CWR` in `drivers/radio.c` (code
   `0x03`, CW's words, mark = CW pitch);
2. removing the gate `if (mode == RADIO_CWR) return 0;` in
   `radio_mode_ok`.

But `RADIO_CWR` is **in `tx_guard_emission`'s CW case** (it was added
there as a CW-family transmit mode, which a stock rig's CW-R is). Enabling
CW-R receive would therefore also open a transmit path (mic PTT in CW-R),
which this item must not do, and making CW-R receive-only needs a one-line
change to `tx_guard` (move `RADIO_CWR` out of the CW emission case to
return `-1`/`TXG_NO_MODE`, like WFM) plus the matching test update. This
session must not change `tx_guard`, so CW-R is left gated (its popup tile
shows greyed out, as before). The session that may touch `tx_guard` can
finish CW-R with steps 1 and 2 above, the one-line `tx_guard` change, a
test that `tx_guard_freq(hz, RADIO_CWR, 0) == TXG_NO_MODE`, and the same
bench receive check as RTTY-R (a CW signal heard on the lower sideband).

The DSP-level CW-R receive (lower sideband, 80 dB other-sideband
rejection) is already proven by the host test below, so the remaining work
is only the ARM-side enable and the transmit refusal.

## Tests

Tests-first during development (each assertion was watched to fail before
the wiring, then pass).

- `tests/test_rx_filt.c`: added RTTY-R and CW-R cases to the `rx_ssb`
  measurement. RTTY-R is demodulated on the upper sideband and CW-R on the
  lower, each rejecting the **other** sideband about 80 dB down (the mode
  code alone flips it). This is the direct test of "how the reverse modes
  pick their sideband".
- `tests/test_tx_guard.c`: the band-edge loop now treats RTTY-R as receive
  only (like WFM) and asserts `tx_guard_freq(mid, RADIO_RTTYR, 0) ==
  TXG_NO_MODE` on every band.
- `tests/test_rtty_tx.c`: `rtty_tx_mode_ok(RADIO_RTTYR) == 0` and
  `rtty_tx_send(..., RADIO_RTTYR) == TXG_NO_MODE`, nothing armed.
- `tests/test_civ.c`: CI-V set `08` tunes `RADIO_RTTYR`;
  `civ_mode_code`/`civ_mode_of` round-trip `08`; CW-R (`07`) still NG.
- `tests/test_memory.c`: `memory_parse_mode("rtty-r") == RADIO_RTTYR`,
  `memory_mode_name(RADIO_RTTYR) == "RTTY-R"`.

## Exact test results

Host gcc build (the `make test` harness, this container):

- `test_rx_filt` 116 checks, 0 failed (with the two new reverse-mode
  cases; RTTY-R other-sideband -79.8/-80.0 dB).
- `test_tx_guard` 96032, 0 failed; `test_tx_guard_jp` 74, 0 failed.
- `test_rtty_tx` 88172, 0 failed.
- `test_civ` 2065, 0 failed.
- `test_memory`: the RTTY-R assertions pass; the test then **could not
  finish** because `mkfs.vfat`/`mkfs.fat` is absent in this container (it
  needs a FAT card image). Not a code failure.
- `test_kit_radio` 114, 0 failed (after adding "RTTY-R" to its name list).
- `test_rtty_tx`, `test_fd_net`, `test_tx_enable`, `test_autoid` and the
  rest of the suite: 0 failed.

Full `make test`: all failures are **environmental**, not from this
change: `mkfs.vfat`/`mkfs.fat` missing (test_fat, test_transfer,
test_memory, test_replay — all FAT-card tests), the prebuilt Rust library
`libshackbox_modes.a` missing (test_card_check, test_bug_report, and the
final APP.BIN link), and AddressSanitizer aborting in this container
(test_meter_draw, test_layout_mem). None reference the mode enum.

Simulator (`tools/test_sim_all_pages.py`): **1150 checks, 0 failed** — no
page regression. The MODE popup was driven by script and screenshotted:
page 1 shows LSB, USB, CW, CW-R (greyed), RTTY, **RTTY-R**, AM, FM; page 2
shows WFM and the DV modes. Touching the RTTY-R tile tunes to RTTY-R (the
mode chip reads "RTTY-R", a RTTY filter applies). CW-R shows greyed, as
intended.

ARM build (`firmware/build.py`): all C compiled cleanly for ARM (the build
reached the APP.BIN link). It then **did not link** because the prebuilt
cross-compiled Rust library `libshackbox_modes.a` is not in this container
and building it needs the repo's own invocation (a bare-metal `getrandom`
config); no Rust was changed by this item, so the library and its RAM
footprint are unaffected.

### Checks that did not run here

- The ARM APP.BIN link and its RAM / stack-margin report (no prebuilt Rust
  ARM library; no Rust changed). `test_stack_depth.py` (source-level) and
  `test_settings_bytes.py` passed; no new settings byte was added.
- `cargo test --workspace`, clippy, `cargo fmt --check`: not run. **No
  Rust crate was touched by this item**, so the workspace is unchanged.
- The FAT-card tests (`mkfs.vfat` absent).
- Everything on a real radio.

## Memory / stack

No new SETTINGS.BIN byte (RTTY-R reuses the existing per-mode arrays). The
MODE popup gained one static `struct ui_mode_item mode_shown[17]`
(~270 bytes of `.bss`) and the enum grew by one, so each `[RADIO_MODES]`
array has one more slot. No change to `RAM_MARGIN` or any stack margin.

## Files changed

Code: `drivers/radio.h`, `drivers/radio.c`, `app/radio_ui.c`, `app/civ.c`,
`app/contest.c`, `app/fd_net.c`, `app/pota_ui.c`, `app/hc_feed.c`,
`app/memory.c`, `apps/kit/kit_radio.c`, `remote/dsp_cmd.c`,
`ui/mode_popup.c`, `ui/mode_popup.h`, `sim/fake_radio.c`,
`sim/sim_common.c`. Tests: `test_rx_filt.c`, `test_tx_guard.c`,
`test_rtty_tx.c`, `test_civ.c`, `test_memory.c`. Docs: `docs/MANUAL.md`.

### Changes to files CLAUDE.md asks to keep small (reported)

- `drivers/radio.h`: one enum member added.
- `drivers/radio.c`: one `modes[]` entry for RADIO_RTTYR, and RADIO_RTTYR
  added to `radio_pbt_ok`.
- `tx_guard` was **not** changed.

## Steps to test it on the radio

1. Load an APP.BIN built with this branch. Open the MODE popup (touch the
   mode chip). Page 1 should show CW-R greyed and RTTY-R next to RTTY,
   both fully on the screen; WFM on page 2. Every text in English and
   Japanese.
2. On a band with RTTY activity, pick RTTY and note a decode; pick RTTY-R
   and confirm the radio now hears the mark on the upper sideband (a
   station that read as garbage in RTTY reads correctly in RTTY-R, and
   vice versa). Check the S-meter and scope follow a real signal.
3. Try to transmit in RTTY-R (mic PTT, with Transmit ON): the screen must
   say "no transmit in this mode"; nothing keys.
4. Over USB CI-V, set mode `08` and read it back; the radio should tune
   RTTY-R and report `08`.
5. Save a memory channel in RTTY-R, restart, recall it: the mode is
   RTTY-R. Leave the radio on an RTTY-R band, change bands and back: the
   band stack brings RTTY-R back.
6. (CW-R, deferred) once a tx_guard-permitted session enables CW-R, repeat
   2-5 for CW-R: a CW signal heard on the lower sideband, transmit refused.
