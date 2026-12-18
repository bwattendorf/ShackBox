# cloud/settings-voice

Cloud session, 2026-12-18, no radio. The voice half of the Ideas item
"Settings pass for every mode" (the data modes: `cloud/settings-digital`).
Firmware edits were allowed for this task only (Bruce, 2026-12-18 15:44 ET).
Not merged into master.

## Built

* `docs/SETTINGS_VOICE.md`: every voice setting (SSB, AM, FM, WFM, D-STAR,
  DMR, YSF, P25, NXDN, M17, dPMR): where it is, its default, saved or not,
  read or not, what is missing; the bytes this branch takes (450..471, plus
  named padding 400..449) for renumbering on merge.
* Settings bytes 450..468 (`rtos/settings.h`): each mode's AGC
  (`vs_agc`), each mode's filter (`vs_filter`), NB/NR/notch as left
  (`vs_funcs`), "NB/NR/Notch at start" (`vs_funcs_start`), dPMR voice,
  polarity and channel. Struct 400 -> 472 bytes. Older files read 0 =
  the old behaviour.
* `app/voice_set.c/.h` (no LVGL, host-tested): the bytes' reading,
  tracking, the page's requests, the steps.
* `app/voice_radio.c/.h`: the radio task's side, called from `main.c` (and
  the simulator): put back before the first `radio_set`, NB/NR/notch after
  it, the page's request applied, the radio's state kept from wherever it
  was changed (screen, FILTER popup, CI-V, the page).
* `drivers/radio.c` `radio_mode_keep()` (and the simulator's): a mode's
  filter and AGC set in its table without a DSP word.
* `app/voice_ui.c/.h`: SET > Voice Modes (new last SET group, `P_VOICE`),
  English and Japanese strings (`ui/lang/en.txt`, `ja.txt`, regenerated
  `str_id.h` / `str_en.c`).
* `app/dpmr_ui.c`: dPMR voice / polarity / channel saved and read back.
* `sim/scripts/voice.txt` and two simulator shots in
  `firmware/docs/images/sim_voice_modes*.png`.

## Found (not fixed here)

* MULTI popup MONITOR is saved (`monitor`) but nothing reads it: no monitor
  path to the DSP.
* Three different "my call" values for D-STAR: CS's `dv_my` (shown only),
  DV My Station's `my_call` (what D-STAR sends), and DV Set's CSQL "MY
  call" from `ft8_call`.
* `settings.c` reads the file into `buf[512]`: with the 20-byte header the
  struct can be at most 492 bytes. The data-mode session's bytes from 600
  up need that buffer grown (and `make_file`'s copy checked).
* No CTCSS/DCS, FM repeater offset, VOX, TX EQ, WFM de-emphasis or
  vocoder setting exists to save; each needs DSP or transmit work (table).

## Tests that ran (this container, Linux x86-64, gcc)

* `make -C firmware/src test` (everything): **1397273 checks, 0 failed**
  (master before this branch: 686762 checks, 0 failed; the difference is
  the new test_voice_set's 710178 and the added checks below).
* `test_voice_set`: 710178 checks, 0 failed: defaults; damaged bytes; kept
  across a power cycle for USB, AM, FM, WFM; NB/NR/notch AS LEFT and OFF at
  start; page requests (mode in use at once, another kept for later, a
  filter the DSP cannot take refused); a pending change not tracked over;
  steps; dPMR; 20000 random settings blocks and requests change no byte
  outside 450..468 (Transmit, Max TX Power, Web PTT untouched); the
  stand-in radio has no transmit function, so the file would not link if
  this code called one. Two mutants checked (no put-back at start; no
  pending-change guard): both fail the test.
* `test_settings` 1556 (+131): offsets of the new bytes, struct 472, the
  file fits `buf`, files of 0/116/344/400/450 bytes read the new bytes as
  0 with Transmit not ON, values saved and read back.
* `test_menu_nav` 697 (+15): SET > Voice Modes opens P_VOICE, EXIT and its
  return go back to SET on its row, its names.
* `test_fpga_choice`: its struct-size check moved 400 -> 472 (layout grew;
  same check).
* `tools/test_lang_font.py` 280, 0 failed (ja.txt has every key).
* Simulator (`make sim SDL=0`, no warnings): `sim/scripts/voice.txt` walks
  MENU > SET > Voice Modes, steps USB's AGC, AM's filter, the start
  setting, and EXITs back; screenshots looked at. `sim/scripts/dpmr.txt`
  still runs.
* ARM: each changed file compiled with Debian's arm-none-eabi-gcc 13.2
  (not the pinned 9-2020-q2) with the Makefile's flags: no warnings. A full
  `make app` linked APP.BIN against a library built here from master
  (`cargo build --release --target armv7a-none-eabihf -p shackbox-ffi`):
  115156 B RAM free vs 119292 B for master built the same way (about
  4.0 KB more: code, strings and the larger settings struct).

## Not done / not checked

* Nothing on a radio. To check there: SET > Voice Modes opens and returns;
  a filter / AGC chosen on the main screen survives a power cycle; NB/NR
  come back on (with NR's level word) and OFF when set so; dPMR keeps its
  channel; start-up is not slower.
* Not built with `python3 build.py` and the pinned toolchains, and not
  against the pinned library (`/root/sbx-pin`); no DSPPROG change (none
  needed).
* The nightly UI test on the radio does not walk the new page yet (the
  simulator script is a starting point).
* No per-mode squelch, NB/NR levels, CTCSS/DCS, offset/duplex, VOX, TX EQ,
  monitor path, DMR TX talk group, YSF room, M17 destination: listed as
  missing in docs/SETTINGS_VOICE.md, need DSP or transmit work.
* Site workbench status not touched (site/ is off limits for this session).
