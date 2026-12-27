# One-tap activity presets: the file format

Status (2026-12-26): the library and C interface (`crates/presets`,
`include/shackbox_presets.h`) and the firmware page and editor
(`app/preset.c`, `app/preset_ui.c`: list, tune, NEW/EDIT/DELETE, the
nearest repeaters) are built and simulator-tested; nothing has run on a
radio yet. An offline browser editor for this file is at
`web/presets.html` + `web/presets.js` (parse,
validate with the same reasons, canonical rewrite; `cloud/presets-web`,
PC-tested, not yet moved to `site/`). The C
calls keep the list in memory the caller lends (`sbx_preset_work_size`,
`sbx_preset_work_init`, the `*_in` calls, `sbx_preset_work_done`), not in
a static.

A preset such as "POTA 20m CW", "FT8 40m" or "2m APRS" sets the
frequency, mode, filter and a few of that mode's settings at once and
opens that mode's page, so it is ready to use.

**A preset only tunes and opens a page.** It never turns transmit on,
never keys, and never changes the power or the power cap: the data type
has no such field, the file has no such key (`tx=`, `ptt=`, `power=` and
the like are refused as unknown settings), and the code that applies a
preset has no way to reach transmit state. Everything that keys still goes
through the transmit switch (OFF until the operator turns it on), the Max
TX Power ceiling (100 % by default; the user may lower it), the SWR trip
and the watchdog.

## The file

`\SHACKBOX\CONFIG\PRESETS.TXT`, plain ASCII text, one preset a line, at
most 200 bytes a line (CR LF or LF). Up to 32 presets in the firmware's
list (`SBX_PRESET_MAX`).

```
# ShackBox presets v1: name;frequency;mode;filter;page[;key=value]... (docs/PRESETS.md)
POTA 20m CW;14062000;CW;2;POTA;wpm=20;pitch=600
FT8 40m;7074000;USB;1;FT8;ft8off=1500
FT8 20m;14074000;USB;1;FT8;ft8off=1500
2m APRS;144390000;FM;1;APRS;path=WIDE1-1,WIDE2-1
Winlink 2m packet;145010000;FM;1;WINLINK
Club repeater;146.94;FM;1;MAIN;duplex=-600000;tone=100.0
```

- Blank lines and lines starting with `#` are skipped.
- Fields are separated by `;`; spaces around a field are ignored.
- The first five fields are required, in this order:

| Field | What | Allowed |
|---|---|---|
| name | shown on the button | 1 to 24 printable ASCII characters, no `;`, not starting with `#`; unique in the file (any case) |
| frequency | where to tune | whole hertz (`14074000`) or MHz with a decimal point and at most 6 decimals (`14.074`); 1 Hz to 999.999999 MHz |
| mode | radio mode | `LSB USB CW CW-R RTTY AM FM WFM DV DMR YSF P25 M17 NXDN48 NXDN96` (any case; `CWR` too). `DV` is D-STAR |
| filter | filter slot | `1`, `2`, `3` (or `FIL1`..`FIL3`) |
| page | the page opened | `MAIN FT8 FT4 WSPR KEYER RTTY PSK APRS WINLINK POTA SSTV RPTDIR SAT SCANNER CLOCK DV` |

- Then any of these settings, each at most once, as `key=value`:

| Key | What | Range |
|---|---|---|
| `ft8off` | FT8/FT4 audio offset, Hz | 100..3000 |
| `wpm` | CW keyer speed | 5..60 |
| `pitch` | CW pitch, Hz | 300..1000 |
| `path` | APRS digipeater path, hops separated by commas, no spaces | 1..8 hops, each a call of 1..6 letters or digits with an optional `-SSID` 0..15; at most 40 characters |
| `duplex` | repeater offset, Hz (input minus output), signed | non-zero, at most 20 MHz either way |
| `tone` | CTCSS tone, Hz with at most one decimal | 60.0..260.0 |
| `dcs` | DCS code, three octal digits | `001`..`777`, digits 0..7 |

A key not in this table, a value out of range, a key given twice or a
malformed field refuses **that line only**: the rest of the file still
loads, and the screen shows each refused line's number and reason (the
first eight are kept, all are counted). Nothing is clamped or guessed.

Reasons (`enum sbx_preset_err` / `presets::LineError`): line too long,
missing fields, bad name, bad frequency, bad mode, bad filter, bad page,
setting not `key=value`, unknown setting, value out of range, setting
repeated, duplicate name, list full.

## Band limits

Before a preset is applied, the firmware passes its limits (the amateur
bands the radio may tune for its region, or the radio's tuning range) and
the preset is checked: its frequency must lie inside one limit and, with a
`duplex` offset, the repeater input too. A preset outside them is
**refused, not clamped**, and nothing on the radio changes.

## Shipped defaults

The defaults above are common published calling frequencies for North
America (IARU Region 2). **APRS and FT8 frequencies differ by region**:
APRS is 144.390 MHz in North America, 144.800 MHz in most of Europe and
145.175 MHz in Australia; check the FT8 band plan for 60 m and the
satellite segment. The Winlink entry is a common 2 m packet channel in
North America, not a promise there is a gateway on it: set it to your
local gateway's frequency (the Winlink gateway list on the radio will
help). The POTA CW frequency is only a usual starting point; activators
spread out across the CW segment.

## Nearest repeaters

With a GPS position, the repeater directory (`crates/repeaters`, the
user's own list, see docs/REPEATERS.md) keeps the nearest repeaters;
`presets::rpt::add_nearest` (C: `sbx_preset_add_nearest_in`) turns the
nearest N into presets named like `N0CALL 146.940`: tuned to the output,
with the offset as `duplex`, the CTCSS tone, and the DCS code when it is a
valid octal one. FM and narrow FM open the main screen; D-STAR, DMR, YSF,
P25, NXDN (as NXDN48) and M17 open the DV screen. A repeater whose mode is
unknown, or which has no call, is skipped; a name already in the list is
skipped (no duplicates).

## Editing on the radio

MENU > DIGITAL > PRESETS edits the list as well as tunes it. Picking a
preset with the MULTI dial highlights it without tuning; then **NEW** or
**EDIT** opens an editor for its name, frequency, mode, filter, the page
it opens, and the mode settings that bear on it (FT8 offset, keyer WPM and
pitch, APRS path, repeater shift, CTCSS tone, DCS). Names and numbers are
typed on a keypad; the mode, filter, page, shift, tone and path are
stepped. **SAVE** commits the preset through the library's own rules
(`sbx_preset_set_in`: a bad name, frequency, filter, duplicate name or
setting is refused, never corrected) and writes the whole file back;
**DELETE** drops the picked preset; **ADD RPT** adds the nearest
repeaters. Each of these writes `\SHACKBOX\CONFIG\PRESETS.TXT` whole,
header line first (`preset_file_text`, from `sbx_preset_header` and
`sbx_preset_write_in`). The editor only shapes a preset: it never tunes,
keys, or touches Transmit, the power cap, the PTT or RF POWER
(`firmware/tools/test_tx_paths.py`).

## Writing

The writer (`Preset::write`, `sbx_preset_write_in`) writes the canonical
form: frequency in whole hertz, upper-case mode and page, settings in the
order of the table, `duplex` with its sign, `tone` with one decimal, `dcs`
with three digits. Reading what was written gives the same preset back
(tested on 20 000 random presets). The editor on the radio or the web page
writes the header line and then one line a preset.
