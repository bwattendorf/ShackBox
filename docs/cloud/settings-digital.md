# cloud/settings-digital: settings pass for the data modes

Branch `cloud/settings-digital` (cloud session, 2026-12-18), Bruce's
"Settings pass for every mode", data-mode half (the voice half is
`cloud/settings-voice`). Firmware edits were allowed for this task only.
site/ and CLAUDE.md not touched. Not merged into master. **Nothing ran on
a radio. Nothing transmits.**

## What was built

- `docs/SETTINGS_DIGITAL.md`: the table of every data mode and page (RTTY,
  CW, PSK, Hell, SSTV, Olivia/WEFAX, APRS, BBS/packet, FT8/FT4/WSPR,
  ARDOP/Winlink, scanner, ACARS, POCSAG, AIS, NAVTEX, POTA/SOTA, contest,
  emergency, Start-up Morse): where each setting is, its default, saved or
  not, read or not, what is missing, and the bugs found.
- `firmware/src/app/dig_cfg.c/.h` (new): the data pages' choices in the
  settings file, bytes 600..687, validated on read (out of range = the old
  default), writing only those bytes.
- Pages that now keep their choices across a restart (they were "kept
  while the radio is on (not saved)"): RTTY (mark, shift, baud, REV,
  USOS), CW decoder (pitch, AUTO/LOCK; starts on SET's CW pitch, which
  nothing read before), PSK (mode, carrier, AFC, squelch), Hell (mode,
  tone, AUTO, contrast), NAVTEX (filter, AUTO SAVE), SSTV (AUTO SAVE),
  ACARS (channel, SAVE), AIS (channel, SAVE), POCSAG (baud, RIC filter,
  SAVE), POTA (POTA/SOTA, side, our park and summit), RPT DIR (range,
  band, AHEAD), SCOUT (bands ticked, slots a band), KEYER (cut numbers).
- The audit of every other non-voice page and system screen Bruce added
  at 16:00 (CLOCK, SAT, FOX, replay, CHIRP, GPS logger, voice memories,
  hotspot/MMDVM, CI-V/USB audio, Wi-Fi, themes, SD, FPGA, transmit,
  sweep, DR, awards, Winlink): a table in the doc, with what is left for
  the laptop (above all the full MMDVM/hotspot settings, which need the
  MMDVM code first).
- `firmware/src/rtos/settings.c`: the file buffer 512 -> 1024 bytes (a
  struct over 492 bytes could not be saved at all), with a static check.
- `firmware/src/rtos/settings.h`: `pad400[200]` (bytes 400..599 kept for
  the voice branch) and the new fields 600..687; struct 688 bytes.
- `firmware/tools/mk_dig_settings.py` and `sim/scripts/dig_settings.txt`:
  a simulator card with saved choices and a script that opens each page.

No new menu pages: the data pages' settings are their own keys (the
firmware's existing style for these pages), now saved. See the doc for
why, and for what is still missing.

## Settings bytes taken

600..687 (table in `docs/SETTINGS_DIGITAL.md`), plus named padding
400..599 so the voice branch's 450..599 fit. Renumber on merge if needed;
the offsets are checked in `tests/test_dig_cfg.c` and
`tests/test_settings.c`.

## Tests that ran (this container, host gcc)

- `make -C firmware/src test` (all host tests and the tools' tests):
  **1595928 checks, 0 failed** (master before the branch: 686761 checks,
  0 failed, after installing dosfstools and mtools, which the container
  lacked; without them test_fat and others fail on master too).
  - `test_dig_cfg` (new): 908740 checks, 0 failed.
  - `test_settings`: 1817 checks, 0 failed, including `test_dig_bytes`,
    which fails with the old 512-byte buffer (checked by putting it back).
  - `test_fpga_choice`: 359 checks, 0 failed (size 688).
- `make -C firmware/src sim SDL=0`: builds, no new warnings in our files
  (every app/*.c, so all ten changed pages compiled with LVGL).
- Simulator: `dig_settings.txt` with the made-up SETTINGS.BIN: each page
  opened with the saved values (RTTY 425 Hz / 75 Bd / REV ON / USOS OFF,
  mark 1275; CW LOCK 750 Hz; PSK63 1500 Hz AFC OFF SQL 70; Hell FSK AUTO
  OFF contrast 4; NAVTEX filter -2 AUTO SAVE OFF; POTA SOTA W1/AA-001;
  ACARS 129.125; POCSAG RIC 1234567 SAVE OFF; AIS B 162.025 SAVE OFF;
  SCOUT 3 slots with 160 and 80 m unticked; RPT DIR 250 km, 2 m, AHEAD
  ON; KEYER CUT all).
  With the plain card: the old defaults. EXIT went back to the DIGITAL
  list each time. Screenshots looked at, not committed (sim/out is
  ignored).

## Not done / could not be done here

- **No ARM build**: no arm-none-eabi toolchain in this container, so
  `python3 build.py` / `make app` did not run; the RAM/size change on the
  radio is not measured (the struct grew 288 bytes; every stack copy of
  it too).
- Not on a radio: that the settings survive a real power cycle, the card
  writes it causes, and no start-up delay.
- Not built (listed in the doc): FT8/FT4 choice not saved; the full
  MMDVM/hotspot settings (no MMDVM code in the firmware to read them);
  SAT minimum elevation; Wi-Fi network choice on the radio; Winlink and
  awards/log-sync pages;
  FT8 TX offset/slot, APRS SSID/path/beacon/symbol/SmartBeaconing,
  digipeater, packet terminal settings, Olivia/WEFAX/ARDOP/Winlink pages
  (no firmware pages yet), Start-up Morse setting (nothing plays it yet),
  CW keyer type/weight, RTTY TPF and the SHARC's CW pitch (saved, not
  read).
- Older builds refuse the longer settings file (see the merge notes in the
  doc).
- The Rust workspace was not touched, so `cargo test` was not run.
