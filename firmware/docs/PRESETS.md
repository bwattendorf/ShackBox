# MENU > RADIO > PRESETS: one-tap presets

A preset such as "POTA 20m CW" or "FT8 40m" tunes the radio to its
frequency, mode and filter at a touch and opens that mode's page, ready to
use. **A preset never turns Transmit on and never keys**: it has no field,
file key or code path that could (below).

Status (int17-pages): the page, its file and its host tests; tried in the
simulator only, not yet on a radio.

## The page

MENU > RADIO > **PRESETS** (`ui open PRESETS`).

- The top line says where the list came from: `9 presets from
  \SHACKBOX\CONFIG\PRESETS.TXT`, or `No \SHACKBOX\CONFIG\PRESETS.TXT: the
  5 shipped presets` (also with no card, or a file over 8 KB, in amber).
- A row a preset: its name, frequency, mode, filter and the page it opens.
  Eight show at once; MULTI picks a row (the list scrolls).
- **A touch on a row** (or MULTI, then **TUNE**) checks the preset against
  the receiver's range (30 kHz .. 200 MHz, 400 .. 470 MHz) and the radio's
  own tuning rule, then tunes: frequency and mode by `radio_request`, then
  FIL1..3 if the mode has that filter (FIL1 is the widest). A note says
  what was tuned and what the preset carries that is **shown, not set**
  (FT8 offset, keyer speed and pitch, APRS path, repeater shift, CTCSS
  tone, DCS): those settings are not applied yet. Then its page opens, as
  a touch on its tile would (FT4 opens FT8's page; SCANNER opens SCAN;
  MAIN and DV go back to the radio's screen). Refused (outside the
  receiver, or a mode the radio cannot take there): a note in amber, and
  nothing on the radio changes.
- Lines of the file that were refused: the first, with its number and
  reason, and how many more (`Line 8 refused: unknown setting (never tx,
  power or ptt); 1 more refused`).
- **RELOAD** reads the file again. The return key and EXIT go back to
  where PRESETS was opened from (the RADIO folder). The page a preset
  opened goes back to PRESETS.

## The file

`\SHACKBOX\CONFIG\PRESETS.TXT` (`PRESETS_FILE`, `SDF_PRESETS` in
src/fs/sd_paths.h), yours, read only: the radio never writes it. Its
format is shackbox-modes' (docs/PRESETS.md there):

```
# name;frequency;mode;filter;page[;key=value]...
POTA 20m CW;14062000;CW;2;POTA;wpm=20;pitch=600
FT8 40m;7074000;USB;1;FT8;ft8off=1500
Club 2m;146.52;FM;1;MAIN
```

Up to 32 presets, 200 characters a line, 8 KB a file. A bad line is
refused alone; the rest load. `tx=`, `ptt=`, `power=` and the like are
never keys: a line with one is refused. Without the file the library's
shipped defaults stand (North American calling frequencies: check yours).

## Memory

The 8 KB file buffer comes from the heap when the page opens (or RELOAD)
and goes back as soon as the file is read and handed to the library
(`app/cfg_file.c`, the remote task reads the card). The list itself (32
presets, about 3.3 KB: `sbx_preset_work_size()`) lives in memory the page
lends the library from the heap (`preset_open`) while it is open and gives
back when it closes (`preset_close`), so it costs nothing in `.bss` or
`.data` the rest of the time; the list is read again from the card each
time the page opens. A heap without the room shows "no room" and nothing
else; RELOAD asks again.

## Never transmits

- `struct sbx_preset` has no transmit, PTT or power field; the file has
  no such key (shackbox-modes' tests).
- `struct preset_radio` (app/preset.h), the only way a preset reaches the
  radio, has tuning calls only.
- tools/test_tx_paths.py: app/preset*, app/cfg_file.* name nothing that
  transmits; preset_ui.c tunes by `radio_request` and the filter only and
  writes no setting, power or transmit switch.
- tests/test_preset.c: every shipped preset tuned on a stand-in radio that
  also holds Transmit, the power cap, the PTT and RF POWER, which never
  change; `tx=`, `ptt=`, `power=`, `maxpower=`, `txenable=` lines refused.

## Not done

- Applying a preset's mode settings (FT8 offset, keyer speed and pitch,
  APRS path; duplex, CTCSS and DCS also need repeater transmit, which this
  firmware has not).
- An editor on the radio and the web page's; "nearest repeaters as
  presets" (`sbx_preset_add_nearest`) from RPT DIR.
- The K9EID / Ragchew / Flat / user **EQ presets** (shackbox-modes'
  `sbx_eq_*`): there is no transmit EQ path in this firmware (ARM transmit
  audio is off, `TX_AUDIO_ARM_ENABLED` 0; SET > Voice Modes lists TX EQ as
  not yet). Not built.
- Radio check: the page, a preset tuning in each mode, the page it opens.
