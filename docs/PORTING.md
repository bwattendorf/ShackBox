# Porting ShackBox to another radio

Status: written 2026-12-21 on branch `cloud/porting-layer` by a cloud session,
from reading the code at master `2e501b60`. Nothing here ran on a radio. One
piece (the transmit band tables) has moved behind the per-radio layer on this
branch; everything else below is a map and a proposal.

Section 5 (Two receivers) added 2026-12-24 on branch `cloud/porting-receivers`
by a cloud session, from reading the code at `b3-int` and the public IC-7110
facts in `docs/RADIO_RESEARCH.md`. Docs only; no code changed, nothing ran on a
radio.

Why: Bruce, Nick and John want ShackBox on mobile rigs next (IC-7100, later the
IC-7110; see CLAUDE.md "Portability to other radios"). What is publicly known
about those radios (and the IC-9700) is in **`docs/RADIO_RESEARCH.md`** on branch
`cloud/radio-research` (short answer there: the IC-9700 is the nearest
relative, same RZ/A1 family and `.dat` container; the IC-7110's container is
different; the IC-7100 is a different design with a USB updater). This file is
the other half: what in our code is IC-705-specific and what a new radio would
have to supply.

All paths below are under `firmware/src/` unless they start with `crates/`,
`tools/` (meaning `firmware/tools/`), `firmware/` or `docs/`. Line numbers are
from this branch.

## 1. What is already radio-independent

- **The mode library, `crates/`** (all of it): every mode crate is `no_std`,
  allocation-free, host-tested and knows nothing of the IC-705. It sees audio
  samples, discriminator samples or frequency samples at stated rates and
  hands back the same. `crates/shackbox-ffi` is the C interface; it builds for
  `armv7a-none-eabihf`. Two radio facts leak in only as rates and units in the
  `dv_mode` contract (discriminator 5 units/Hz at 24 kHz, transmit frequency
  Q15 of 4000 Hz, `modes/modes.h`): another radio's DSP path must produce or
  accept the same, or a small adapter converts.
- **Most of `app/`'s logic**: the host tests (`tests/test_*.c`, about 225 of
  them) build those files on the PC against `tests/host/`, so they are already
  free of the hardware: logbook, POTA, scanner, CHIRP CSV, contest, BBS
  command handling, hotspot framing, FT8/WSPR slot timing, the tx_guard
  decisions and so on. Their screens are not (see Display).
- **An existing board layer** (`board/`), small but real:
  - `board/api.h:12-30`: `enum board_feature` (display, input, SD, SHARC, FPGA,
    C5517, sub-CPU, Wi-Fi, BT, GPS, battery, audio, RF, modes) and
    `struct board_config` (name, card folder, present/implemented features, LCD
    width and height, RAM range, BOOT/APP load addresses).
  - `board/config.c:5-11` fills it from `board/NAME/board.h`;
    `board/ic705/board.h:8-60` is the IC-705's (memory map, `LCD_W 480`,
    `LCD_H 272` at lines 45-46, `BOARD_CARD_FOLDER "IC-705"`).
  - `Makefile:14-20,104`: `make BOARD=NAME` takes `board/NAME/build.mk` (link
    scripts, load addresses, may replace the source lists).
  - `include/board.h:1-4` forwards to `board/ic705/board.h` unless another
    board's folder is first on the include path. That forwarder pattern is
    what this branch reuses for the band tables.
  - `tests/test_board.c` checks the IC-705's table.

## 2. Where the IC-705 is built in

Each row: what it is, where, and what a new radio would supply.

### CPU, memory and build

| What | Where | Per radio |
|---|---|---|
| RZ/A1H registers | `board/rza1.h`, `include/regs.h` | the new CPU's register file |
| Memory map (10 MB on-chip RAM, frame buffer, staging, log, stack) | `board/ic705/board.h:8-38` | its own map |
| Link addresses | `rtos/app.ld:29-32`, `boot/link.ld`, `board/ic705/build.mk` | its own `build.mk` and link scripts |
| MMU table, cache set-up | `lib/mmu.c`, `rtos/app.ld:52` | as its CPU needs |
| FreeRTOS port `GCC/ARM_CA9`, `-mcpu=cortex-a9 -marm` | `Makefile:51-55,30-32` | its port and flags (in `build.mk`) |
| Upload staging size (`STAGE_MAX`) | `board/ic705/board.h:37`, `remote/transfer.c:4`, `tools/ic705_update.py:93` | its RAM |

### Boot, hook and update

| What | Where | Per radio |
|---|---|---|
| The SD-boot hook inside Icom's bootstrap (POWER wake = DSFR bit 10) | `firmware/hook/hook.c:26,39-40,462` | a whole new boot method; this is the biggest per-radio part (RADIO_RESEARCH.md "Boot" for each radio) |
| `BOOT.BIN` header (magic `IC705SDB`) | `firmware/hook/hook.c:75,396`, `tools/mkboot.py:5` | its loader's header, or the same header with another magic |
| Making the hook package from the user's own `705E140.dat` | `firmware/hook/make_dat.py`, `tools/shackbox_setup.py`, `site/install/js/ic705.js` | the radio's own container (the IC-7110's differs: CLAUDE.md "First look") |
| Console `put` and the streamed, checked card write | `remote/transfer.c` | reusable as is if the radio has USB serial and a card |
| Start-up order: rails, flash ID, FPGA, SHARC, sub-CPU reset | `app/main.c`, `drivers/power.c` (`power.h:7-21`), `drivers/flash_wait.c`, `tools/test_start_order.py` | its own order |

### Display and layouts

| What | Where | Per radio |
|---|---|---|
| LCD controller (VDC5) timing, 480x272 RGB565 plane | `drivers/lcd.c:154,214-219` | its display driver |
| LVGL display of `LCD_W` x `LCD_H` | `gui/lv_port.c:87` | nothing more once `LCD_W/H` change |
| Boot screen, draw helpers | `boot/screen.c` (5 uses of `LCD_W/H`), `lib/draw.c` | nothing more |
| Pages that hard-code 480 or 272 instead of `LCD_W/H` | e.g. `ui/scope.c:22` (`W 480`), `ui/multi_popup.c:11` (`H 272`), `ui/scope3d.h:17`, `app/splash.h:3` (480x272 BMP); 26 files have a bare 480 or 272 (some are not sizes: fonts, tables) | change each to `LCD_W/H`, or give the page its own layout |
| The main screen layout | `ui/layout/main.jsonc` (pixel positions for 480x272) | a layout per screen size (themes must allow other sizes) |
| Touch calibration (four crosses at 480x272 corners, kept in the EEPROM at 0x3FF30) | `drivers/touch.c:16-19` | its touch panel, or none (the IC-7100's head) |

The screen size was the other candidate for this branch's one move. It was not
picked: `LCD_W`/`LCD_H` are already in the board layer, and what remains is
some 26 files of hard-coded layout, which is a UI rework, not a small move.

### Keys, dials and power key

| What | Where | Per radio |
|---|---|---|
| The IC-705's own keys (MENU, FUNCTION, M.SCOPE, QUICK, ... the knobs pressed) | `drivers/keys.h:5-20`, `drivers/keys.c` | a key map onto the same logical keys; radios without a key say so |
| Encoders (MAIN, MULTI, AF/RF ...) | `drivers/dials.h:13-16`, `drivers/dials.c` | its dials |
| Mic keys and PTT routing | `drivers/keys.h:17`, `drivers/ptt_route.h` | its PTT input |
| POWER key, wake sources | `drivers/power.h:7-21` | its power control |

### Radio hardware: sub-CPU, RF, FPGA, SHARC

| What | Where | Per radio |
|---|---|---|
| Sub-CPU (STM32L051) link: LMX2571 table, keys, backlight | `drivers/sublink.h:9-15`, `drivers/sublink.c:266`, `src/sub/`, `firmware/docs/ic705/SUBCPU*.md` | whatever controls its synthesiser and front panel |
| RF board serial chain (port 6: preamp, ATT, TX/RX path, DACs) | `drivers/rf.h:10-17`, `drivers/rf.c:4-7` | its band switching |
| FPGA link: every ARM-to-FPGA word | `drivers/fpga_link.h:31-63`, `drivers/fpga_link.c` (one module by rule; `tools/test_fpga_link.py`) | already one module: a new radio replaces it |
| FPGA choice (stock vs `FPGATEST.BIN`) | `app/fpga_choice.c` | only if the radio has a loadable FPGA |
| SHARC load and word link | `drivers/dsp.h:37-53`, `src/dsp/` (our SHARC program), `src/dsp/armlink.h` | its DSP; the IC-7100 has a different one (RADIO_RESEARCH.md) |
| EEPROM: two chips, IC705/IC706, calibration, backup | `drivers/eeprom.h:11-15`, `drivers/eeprom.c:5-10`, `app/eebackup.c` | its calibration store; the backup rule (read only, never write) stays |
| Region E/J from the sub-CPU block and the EEPROM tag | `app/radio_region.c:18-30,85,103`, `app/radio_region.h:18-19,55-67` | how that radio records its version and plan |

### Audio and transmit paths

| What | Where | Per radio |
|---|---|---|
| Receive audio tap: one sample callback, 16 kHz from the SHARC's `1A` words | `drivers/scope_rx.h:48-50`, `app/main.c:451-469,896` | one callback at a stated rate; the crates take it from there (`crates/audio`) |
| Codecs (AK4951) found at start | `drivers/codec_info.h:1-3` | its codecs |
| Stereo pair to mono for decoders | `drivers/audio_pair.c` | as is |
| Keying: `radio_tx_ask`, the transmit poll, `tx_guard_freq` before any key-up | `drivers/radio.c:2656,2685,2934` | its key line and drive; tx_guard stays in front |
| tx_guard decisions (switch, power cap, SWR trip, watchdog, limits) | `drivers/tx_guard.c`, `drivers/tx_guard.h` | **none**: radio-independent, keep it shared |
| **Transmit band tables** | `board/ic705/board_tx_bands_us.h` and `_jp.h` (moved here on this branch), included by `drivers/tx_guard.c:42-51`, used by `tx_guard_band_of` (`drivers/tx_guard.c:230`) and `app/sweep_tx.c:54` | **its own `board_tx_bands_us.h` / `_jp.h`** (see section 3) |
| Build switches for the plan: J radio, 70 cm from 420 | `drivers/tx_guard.h:115-116,148-149` | as is |
| Stock band plans by destination (five plans; E radios with a EU/UK plan get the US table today: CLAUDE.md Fix item) | `crates/civ/src/bandplan.rs` on `cloud/civ-safety` | its stock plans, if the radio has them |

### Other peripherals

| What | Where | Per radio |
|---|---|---|
| Wi-Fi module (TI CC3120-class, SimpleLink over RSPI1) | `wifi/nwp.c:2-7`, `wifi/` | its network chip (the IC-7110 has Wi-Fi; the IC-7100 none) |
| Bluetooth (Hosiden HRM1016 over SCIF4, Icom frames) | `drivers/bt.c:1-8`, `drivers/bt_frames.c` | its module, or none |
| GPS (SCIF2) | `drivers/gps.c:7-8` | its GPS, or none |
| Battery charger and battery level | `drivers/charger.c:1-4`, `app/batt_low.c` | none on a mobile rig (feature off) |
| USB device (console, CI-V, USB audio) | `drivers/usb.c`, `drivers/usb_desc.c:119` | its USB controller |
| SD card driver | `drivers/sd.c` | its card slot |

### Card layout

| What | Where | Per radio |
|---|---|---|
| `\IC-705` (programs, settings, stock firmware), `\SHACKBOX\...` (user files) | `fs/sd_paths.h:12` (`SDP_OLD_HOME "IC-705"`), `fs/sd_paths.c`, `board/ic705/board.h` `BOARD_CARD_FOLDER` | its folder name; `\SHACKBOX` stays shared. `sd_paths.h` should take `SDP_OLD_HOME` from `BOARD_CARD_FOLDER` (not done here) |
| Tools that write the card | `tools/ic705_update.py`, `tools/release.py`, `tools/shackbox_setup.py` | a `--board` choice |

### Simulator

`sim/` (`sim/fake_hw.c`, `sim/fake_radio.c`, `sim/sdl_window.c`, `sim/sim.mk`)
stands in for the hardware on the PC at 480x272. A new board's simulator needs
its screen size and key map; the fakes already sit at about the right layer.

## 3. The proposed per-radio interface

The rule: everything a new radio must supply lives in `board/NAME/`, reached
through a forwarder in `include/` (as `include/board.h` does), or through a
driver with a fixed header that each board implements. Nothing above it names
the radio. What a board supplies, in order of need:

1. **`board/NAME/board.h` and `build.mk`** (exist today): memory map, load
   addresses, LCD size, feature bits, card folder, CPU flags, link scripts.
2. **`board/NAME/board_tx_bands_us.h` and `board_tx_bands_jp.h`** (done on
   this branch): entry lines only, `{ lo_hz, hi_hz, "name" },` in rising
   order, both edges inside (plain `#if` lines allowed, as the IC-705's US
   file has for 70 cm from 420 MHz): the legal amateur segments this radio's
   transmitter covers. `drivers/tx_guard.c:42-51` includes each file inside
   its table's initializer, through the forwarders
   `include/board_tx_bands_us.h` and `_jp.h` (as `include/board.h` does), and
   owns the arrays (`tx_guard_bands`, `tx_guard_bands_jp`), their counts and
   every decision; the board gives only values. A radio that covers less (no
   70 cm) leaves bands out; one that covers more (the IC-9700's 23 cm) adds
   them only after the rule is read for it. `tests/test_tx_bands.c` checks
   the IC-705's values against a frozen copy of the old tables, and
   `crates/civ/tests/bandplan.rs` reads the board files for its stock-plan
   cross-check. Later, when regions beyond US/JP come (the EU/UK Fix item),
   the legal plan should become region-owned and the board should give only
   its coverage, the two intersected; that is a tx_guard change and was not
   made here.
3. **Display** (next): `lcd_init()`, the frame buffer and its size, and a
   layout per size; pages use `LCD_W/H` only.
4. **Input**: a table mapping the radio's keys and dials to the logical
   `enum key` / `enum dial`, plus which logical keys it lacks.
5. **Radio control**: the lower half of `drivers/radio.c` (tune, mode, filter,
   RX path, key/unkey, drive level, meters) behind one header, with the FPGA
   and synthesiser specifics inside (`fpga_link.c` already is). A radio with
   two receivers needs more than this: see section 4.
6. **Audio**: one receive-audio callback at a stated rate, one transmit
   path (frequency samples or audio) at a stated rate.
7. **Identity and region**: how the radio says which model and plan it is
   (feeds `tx_guard_set_radio_jp` and the stock plan).
8. **Boot and update**: loader header, how the card program is started, how
   the user's own firmware package becomes the hook (never shipped by us).
9. **Optional parts** by `board_feature` bit: Wi-Fi, BT, GPS, battery, card.

What stays shared and must not fork per radio: `crates/`, tx_guard's
decisions (switch OFF by default, power cap, SWR trip, watchdog, limits),
the app pages' logic, `\SHACKBOX` on the card, the web page.

## 4. Two receivers

The IC-705 has one receiver, and ShackBox is built that way throughout: a new
radio with two receivers (the IC-7110's headline feature, and a thing the
IC-9700 also has) does not "fall out" of the per-radio layer in section 3. It
is its own body of work, listed here so a port estimate is honest and so the
single-receiver assumptions are not quietly broken.

**Two senses of "two receivers" (do not confuse them).** `docs/INTEGRATION.md`
("The two receivers are by far the biggest") and `shackbox_rxmode.h` use
"receiver" for the two heavy *mode* receivers (the WSPR and FT8 software
decoders) that share one RAM work area, claimed by one at a time. That is a
RAM-budget matter inside one radio and has nothing to do with hardware. This
section is about a second *physical* RF receiver: a separate front end, LO and
demodulator that can be tuned to another band at the same time (the IC-7110:
"Two independent receivers (HF/50/70 MHz plus 2 m or 70 cm at once), each with
its own SO-239", from Icom's published material via RADIO_RESEARCH.md). When a
port is written, the rename of one or the other would save confusion.

### What assumes a single receiver today

The firmware does not model a receiver as an object; it has exactly one,
reached through one global and one hardware chain. Nothing takes a "which
receiver" argument.

- **One global `struct radio_state radio`** (`drivers/radio.h:40-66`, the
  `extern` at line 67): the tuned `hz`, `mode`, `band`, `filter`, `volume`,
  `rf_gain`, `agc`, `preamp`, `nb/nr/notch`, `sql`, the S-meter `smeter`,
  `stereo`, `quiet`, `carrier`, `ovf`, `squelch_open`, the whole band scope
  (`scope_khz`, `scope_centre`, `scope_lo/hi`, `scope_fix`) and `rit`. About
  120 `.c`/`.h` files read or write `radio.<field>` directly (measured by
  grep on `b3-int`), from pages to modes to tx_guard. There is no second
  instance and no "current receiver" selector; every one of those reads would
  have to say which receiver it means.
- **One RSPI3 "radio task" owns the receiver** (`drivers/radio.h:74-75,
  105,117`): `radio_set`, `radio_tune`, `radio_restart`, `radio_rit`, the
  `radio_want_*` requests and the status poll all drive the one chain. A
  second receiver needs either a second owner or a receiver argument through
  all of them, and the request queue (`radio_request`) would have to carry
  the target.
- **One SHARC demodulator chain.** Our DSP program (`src/dsp/`) demodulates
  one signal; the ARM-SHARC word link (`src/dsp/armlink.h`) and
  `drivers/dsp.h` carry one receiver's words. The receive-audio tap is a set
  of single function pointers, one sample stream each
  (`drivers/scope_rx.h:48-60`: `scope_audio_sample`, `scope_audio_right`,
  `scope_probe_sample`, the RDS and f-cal taps), and `app/main.c`'s
  `audio_sample` fan-out (the `RADIO_AUDIO_*` users mask) routes that one
  stream to the web page and the decoders. A second receiver would need a
  second demod chain on whatever does the demodulation (FPGA or DSP; on the
  7110 that is not public yet, RADIO_RESEARCH.md) and a second tagged audio
  stream, and the fan-out and every decoder would have to say which receiver
  they are listening to.
- **One FPGA scope/IQ stream** (`drivers/fpga_link.h`): one band scope, one
  tuned window. A second receiver implies a second scope source.
- **One synthesiser path** through the sub-CPU (`drivers/sublink.h`,
  `sublink_radio_init`: the LMX2571 reset and table): one LO. Two receivers
  need two LOs set independently.
- **One transmit frequency, no VFO B.** `radio_tx_freq`
  (`drivers/radio.h:81-91`) works out the one place a key-up goes from the one
  shown frequency plus duplex/split/dTX; tx_guard checks that one frequency.
  `app/civ.c:250` notes plainly "VFO B, A=B, exchange: not here": the CI-V
  layer has no second VFO. Split today is one receiver retuned at PTT
  (`txfreq.h`), not two receivers.
- **The UI shows one receiver.** The main screen, the scope, the S-meter and
  the mode/filter row all read the one `radio` struct; there is no second-VFO
  display, no "which receiver has focus", and no dual-watch audio mix.

### A proposed shape (for whenever a two-receiver radio is real)

Nothing here should be built until a two-receiver radio ships and its demod
path is understood; it is a sketch so the work is not under-counted.

1. **Make a receiver an object.** Turn `struct radio_state radio` into an
   array (say `radio[RX_MAIN]`, `radio[RX_SUB]`) or a `radio_rx(i)` accessor,
   with `RX_COUNT` from the board layer (1 for the IC-705, 2 for a
   two-receiver radio). A compatibility shim `#define radio radio_rx(RX_MAIN)`
   could keep the ~120 single-receiver sites working unchanged at first, so
   the split lands without a 120-file churn; only code that genuinely needs
   the second receiver takes an index. The board declares `RX_COUNT`, and a
   one-receiver board keeps exactly today's behaviour (the shim resolves to
   the only receiver).
2. **A receiver index through the control path.** `radio_set`, `radio_tune`,
   `radio_rit`, the `radio_want_*` requests, `radio_request` and the poll take
   a receiver index; the RSPI3 task keeps per-receiver state. A one-receiver
   board ignores the index.
3. **A tagged, per-receiver audio tap.** `scope_rx` tags carry which receiver
   (today's single tags = main); the `audio_sample` fan-out and each decoder
   subscribe to a named receiver. Which receiver feeds the speaker, which the
   decoders, and how dual-watch mixes the two to the one speaker, is a product
   decision for that radio.
4. **Two scopes, or one scope with a receiver choice**, from two FPGA/DSP
   scope sources.
5. **The UI.** A second-VFO line, focus between receivers, and dual-watch
   audio: a screen-layout job on top of the display work in section 3, and
   larger than it.
6. **tx_guard still guards the transmit frequency only.** Transmit stays one
   path; `radio_tx_freq` resolves from whichever receiver is the transmit VFO.
   The switch, power cap, SWR trip and watchdog are unchanged and still
   shared. A second receiver must never become a second transmit path by
   accident.
7. **CI-V.** Real VFO A/B, A=B and exchange (the gap `app/civ.c:250` marks)
   come with this, so CHIRP/wfview and contest split work as on a stock radio.

What stays shared and must not fork per receiver: the mode library
(`crates/`, which only ever sees one stream at a time and does not care which
receiver it came from), tx_guard's decisions, the logbook, maps and the rest
of the app logic. The split is in the *radio control and audio plumbing*, not
in the modes.

### Cost note for a port estimate

On a two-receiver radio this is a large, separate chunk on top of the section 3
layer: the `radio` global touches ~120 files, the demod path is doubled on
hardware ShackBox does not yet understand for the 7110, and the UI gains a
whole second-VFO story. RADIO_RESEARCH.md already carries it as an explicit
extra ("a port would be in the 9700's range plus the dual-receiver and
head-link work"). A first port to a two-receiver radio can reasonably ship
*single-receiver* (use only the main receiver, `RX_COUNT` 1 behaviour) and add
the second receiver later, since every ShackBox feature works on one receiver.

## 5. Order for a real port (suggestion)

Do 3 (display) and 4 (input) next on the IC-705 itself, with no behaviour
change and a test each, like this branch: then a second board can be brought
up in the simulator before any hardware work. 5 and 8 are the large parts and
need the radio's own facts (RADIO_RESEARCH.md: IC-9700 first). A second
*physical* receiver (section 4) is a later, separate chunk again; a port can
ship on the main receiver alone first.
