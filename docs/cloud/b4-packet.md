# b4-packet — PACKET monitor (beta.4 item 12)

Branch `cloud/b4-packet`, from `origin/beta4`. Last commit at writing:
`430488c5` (plus this doc). Item 12 of docs/cloud/BETA4_APPS.md: a PACKET
app for `il2p, fx25, g3ruh, axsw` — 1200 and 9600 receive, a monitor, and a
terminal with several links.

## What it is

A receive-only **packet monitor** card app, `PACKET.BIN`, on the app kit
(docs/APP_PLATFORM.md), modelled on the NAVTEX/POCSAG/AIS page apps. It
listens on the flat FM discriminator and decodes:

- **1200 baud** — one AFSK demodulator feeding plain **AX.25**, **FX.25**
  and **IL2P** at once (the new `shackbox_pktmon.h`, built on crates
  `aprs`, `fx25`, `il2p`);
- **9600 baud** — **G3RUH** FSK (`shackbox_g3ruh.h`).

Two views:

- **MON**: every frame, newest first, `SRC>DST,path:text`, with a
  frame-type tag (`[SABM]`, `[UA]`, `[I]`, `[RR]`, `[DISC]` …); FX.25 and
  IL2P frames are green and carry the repaired-byte count.
- **LINKS**: the connected-mode links seen on the channel, each as
  `A <-> B  state  frames` (linking / up / closing / down), from the
  SABM/UA/DISC/DM/I/RR frames it hears. This **monitors** other stations'
  links; see "What is not done" for the transmitting terminal.

Keys: MON, LINKS, BAUD (1200/9600), FLT (filter by call), CLR; MULTI
scrolls. Every text is in English and Japanese. Frames are kept in RAM and
gone at EXIT.

## Files

- `crates/shackbox-ffi/src/pktmon_if.rs`, `include/shackbox_pktmon.h` — the
  new combined 1200 monitor FFI (reuses the aprs demod and the fx25/il2p
  crates; nothing duplicated).
- `firmware/src/apps/packet/`
  - `packet_mon.c/.h` — the monitor ring and the link-session tracker
    (pure logic, host-tested).
  - `packet_rx.c/.h` — the `dv_listen` feeding both decoders on the kit
    discriminator task, draining frames into the model.
  - `packet_ui.c/.h` — the LVGL page (MON/LINKS, BAUD, FLT, CLR, EXIT).
  - `packet_app.c` — the `app_def` and the `packet` console command.
- `firmware/src/include/shackbox_pktmon.h`, `shackbox_g3ruh.h` — the
  firmware's own copies of the FFI headers (as it keeps for every library
  it links).
- `firmware/src/sim/fake_modes.c` — canned frames so the simulator shows
  the views; `firmware/sim/scripts/app_packet.txt` its screens.
- Registration (one commit, "Register PACKET"): `menu_nav.h/.c` (P_PACKET,
  the tile in the card-apps row, the name), `menu_ui.c` (the I_PACKET icon
  and drawing), `app_tiles.c`, `sd_paths.h` (SDP_APP_PACKET), `pages.mk`,
  `build.py` (APPS), the language files.

## Transmit safety — every keying path and its guard

This app has **no transmit path**. It never asks the transmit gate, defines
no `gen_tx` mode, and names no transmit symbol. It is a discriminator
listener (`kit_disc.h`), so while its page is open **every keying is
refused** by `tx_guard` (TXG_RX_PAGE), in every mode, whoever asks —
exactly as POCSAG, AIS and dPMR already do.

| Path that could key | In PACKET? | Guard |
|---|---|---|
| A `gen_tx` mode of the app's own | none | the app defines none; nothing to key |
| `radio_tx_ask` / the transmit gate asked | never | the app never calls it |
| The mic / PTT while the page is open | refused | `voc_link_listen(&listener)` sets TXG_RX_PAGE: tx_guard refuses all keying until the page closes |
| Any decoder or UI action | receive only | `packet_rx.c` only reads samples and reads frames out; `packet_ui.c` only draws |

Tests for the safety rules:

- `tools/test_tx_paths.py` — walks every transmit path with `tx_guard`
  linked in and checks none of them key for a receive page. **52574 checks,
  0 failed** after this app was added (it adds no transmit path, so the
  count and the result are unchanged).
- `tools/test_app_port.py` — the app names no driver, register, FPGA word,
  RAM address, transmit switch or limit (the portability rule). **48
  checks, 0 failed**; `app_port_known.txt` gained no line for PACKET.
- The `dv_listen` discipline is the same mechanism POCSAG/AIS rely on
  (`kit_disc.c` → `voc_link_listen` → `tx_guard_set_rx_page(1)`), which is
  covered by the existing tx_guard tests; this app adds no new transmit
  code to test.

Nothing in `tx_guard`, the SWR trip, PA protection, the power cap, the band
plan, the watchdog, Transmit-OFF-at-power-on, `RAM_MARGIN` or any stack
margin was changed.

## Test results (exact)

Ran in this cloud session (no ARM toolchain, no radio):

- `cargo test -p shackbox-ffi pktmon_if` — **1 passed, 0 failed** (the
  monitor round-trips UI/SABM/UA frames through the AFSK modulator and
  demodulator, drops the oldest when the queue is full, and is safe before
  init / with NULL). `cargo test -p shackbox-ffi axsw_if` — 3 passed, 0
  failed.
- `cargo fmt -p shackbox-ffi -- --check` — clean. `cargo clippy -p
  shackbox-ffi --all-targets -- -D warnings` — clean.
- `make -C firmware/src sim SDL=0` — builds, **PACKET.BIN compiles for the
  host** with the rest of the apps.
- `tools/test_sim_apps.py --only PACKET` — **24 checks, 0 failed** (the
  page opens, the shots are not blank, nothing is off the screen, EXIT
  hands back, and the script's MON/LINKS/BAUD/scroll screens are all
  understood and non-blank). Screens read: MON lists the five canned
  frames with tags, LINKS shows `K1ABC <-> N0XYZ  up  3`, BAUD toggles to
  9600 with the wide-discriminator note.
- Host C test `test_packet_mon` — **41 checks, 0 failed** (the TNC2 end
  parser, the MON ring and filter, the link-session states, their order by
  when last heard, aging, and session overflow).
- `tools/test_menu_tiles.py` 461/0, `tools/test_stack_depth.py` 108/0,
  `tools/test_sd_paths.py` 192/0, `tools/test_lang.py` 3404/0,
  `tools/test_build_apps.py` 67/0, `tools/test_format_subset.py` 2659/0,
  `tools/test_tr_choice.py` 236/0, `tools/test_apps_page.py` 6/0,
  `tools/test_ui_open.py` 15/0, `test_menu_nav` 6710/0 (its MENU_DIGI_N
  count was updated 44→45 for the added menu entry, and a back-navigation
  check for P_PACKET added).

### Checks that did NOT run here

- **The ARM build (`python3 firmware/build.py`)** — this environment has no
  `arm-none-eabi-gcc` and cannot build the shackbox-modes ARM library, so
  `PACKET.BIN` was **not built for ARM** and its RAM/flash/stack were not
  measured on the target. The simulator build (host gcc, against
  `fake_modes.c`) is the only compile check that ran for the app C.
- **The full `make -C firmware/src test`** did not pass clean here, but all
  its failures are this container's, not this branch's: `test_fat`,
  `test_transfer`, `test_replay`, `test_eebackup` fail because `mkfs.vfat`
  is not installed; `test_meter_draw`, `test_layout_mem` fail because the
  AddressSanitizer runtime is not preloadable here (status 86);
  `test_card_check`, `test_bug_report` do not build (unrelated apps). None
  touch packet code. The packet-relevant tests (`packet_mon`, `menu_nav`,
  `menu_tiles`, `tx_paths`, `lang`, `app_port`, `stack_depth`, `sd_paths`,
  `build_apps`) all pass.
- **No radio.** Nothing here was tried on the IC-705.

## What is not done

- **9600 decodes nothing yet.** G3RUH needs a wider discriminator (~±7 kHz)
  than Open705's FM path delivers; `shackbox_g3ruh.h` says so. The 9600 path
  is wired (BAUD switches to it, samples go to the G3RUH receiver) but it
  will stay silent until the DSP gives a wide discriminator. Documented on
  the page (a note) and in the manual.
- **The transmitting terminal over several links is not built.** The
  multi-link connected-mode library it needs is ready and tested — the
  `shackbox_axsw.h` / `sbx_axsw_*` FFI (`crates/shackbox-ffi/src/axsw_if.rs`,
  4 links, SABM/UA/I/RR/DISC/FRMR, host tests passing). What is missing is a
  **kit half-duplex path**: a card app that both listens on the
  discriminator and keys would need the kit to release its listener
  (`kit_disc` sets TXG_RX_PAGE, which refuses keying) around a
  `gen_tx` packet FREQ mode, and `kit_disc` and `kit_tx` both claim the
  single `scope_rx_sample` hook today, so one app cannot use both. That is a
  new, transmit-bearing kit feature that cannot be verified without a radio,
  so it was not built in this receive-only, safety-first pass rather than
  shipped unverified. The LINKS view already lets you **watch** several
  links on the air. When the kit gains a half-duplex feed, the terminal is:
  feed the discriminator to `sbx_aprs_rx_samples` (which drives
  `sbx_axsw`), drive `sbx_axsw_tick`/`_connect`/`_send`/`_read`, and key its
  frames through a `gen_tx` FREQ mode on `TXG_SRC_BBS` (the existing packet
  source, bench-locked by `GEN_TX_BENCH_BBS`) with `pkt_csma` for channel
  access — the same shape as `app/pkt_link.c` does for the BBS in APP.BIN.
- No card log of the monitored frames (RAM only, gone at EXIT), like
  NAVTEX's in-RAM list. A `\SHACKBOX\PACKET\` save could be added later.

## Radio test steps (for Bruce, when built for ARM)

1. Build `PACKET.BIN` with `python3 firmware/build.py`, copy it to
   `\IC-705\APPS`, open MENU > DIGITAL > PACKET. Confirm the page opens, the
   top shows "1200 baud", and the radio moves to the flat discriminator;
   confirm transmit is refused while it is open (press PTT: "transmit is
   refused" / nothing keys).
2. On 2 m APRS (144.390 MHz FM), confirm beacons appear in MON as
   `CALL>APRS,path:...`. Compare the count against the APRS page over the
   same period.
3. With a second TNC sending FX.25 and IL2P frames (e.g. a NinoTNC), confirm
   they decode and show `FX`/`IL` with a repaired-byte count; confirm the
   counts in the `packet` console command.
4. Have two other stations run a connected-mode QSO (SABM/UA/I/RR/DISC) and
   confirm the LINKS view shows the link going linking → up → closing →
   down, with a rising frame count.
5. BAUD 9600: expect nothing until the wide-discriminator DSP work lands;
   confirm it does not crash or key.
6. EXIT: confirm the radio returns to where it was and the frames are gone.
7. Measure RAM, stack (`tools/stack_depth.py` on the ARM link) and the
   `packet` console readout (samples, lost, DCD).
