# The one-file bug report

Status: **PC-tested, radio check pending**. On the radio since rc.3 (#84):
**Bug report** on SET > System Check and on SET > SD Card
(`app/bug_report.c`, `app/bug_card.c`). It writes the version, the last page
that was open, System Check's lines, the frequency and mode, the power source,
how long the radio has run, the name of the last screen capture, and the last
8 KB of the log.

This is the single-file form of the one-click bug report. Where the folder
bundle (`docs/BUG_BUNDLE.md`) is gathered raw and cleaned on a PC afterwards
by `tools/bug_scrub.py`, this one is **redacted on the radio as it is
written**, so the file that lands on the SD card is already safe to attach to
a public GitHub issue. The never-share list and the grid rule are the same.

## Where the radio writes it

Under the modular SD layout (`firmware/docs/SD_LAYOUT.md`):

```
\SHACKBOX\BUGS\
    BUGRPT.TXT          the single text file (this document)
    BUG0001\SCREEN.BMP  the screenshot it references (optional)
```

The file is small (a few hundred bytes to a few kilobytes) and all ASCII, so
the `put`/`get` and web-page paths can hand a tester one file.

## The format

A line-oriented text file. The first line is the magic and version; the rest
is sections, each introduced by `[NAME]` on its own line.

```
SHACKBOX-BUGREPORT 1
[VERSION]
ShackBox 0.6.0-beta.1 (APP 2026-12-22)
Icom firmware: 1.40
region: us
[WHERE]
page: MENU > DIGITAL > NAVTEX
mode: USB 40 m 7.074 MHz
grid: FN41
[SETTINGS]
Transmit: OFF
Max TX Power: 100
KEYER macro 1: CQ CQ DE W1BAW
[STARTLOG]
rails on, flash id 9d 60 15
Wi-Fi joined ***
[LOG]
opened NAVTEX
APP.BIN stopped: stack overflow in task dig
[SCREENSHOT]
file: \SHACKBOX\BUGS\BUG0001\SCREEN.BMP
```

| Section | What it holds |
|---|---|
| `[VERSION]` | The build/version lines as the console `info` prints them (ShackBox build, Icom firmware, region, DSP, FPGA, GPS, SD card). Free text, one line each. |
| `[WHERE]` | Where the bug happened: `page:`, `mode:` and the `grid:` (trimmed to four characters), one `key: value` per line. |
| `[SETTINGS]` | State worth reproducing, `key: value` per line, with every secret removed (see below). |
| `[STARTLOG]` | The start log (the previous run's ring, or this run's first lines). |
| `[LOG]` | The last N lines of the run log. |
| `[SCREENSHOT]` | `file:` and the card path of the screenshot the report refers to. The image itself is a separate file. |

Lines inside a section are UTF-8/ASCII, one per line, no continuation. A
reader should keep unknown sections and show them after the known ones.

## Redaction, done on the radio

The builder (`crates/bugreport`) redacts with two nets, both in the engine,
never relying on the UI:

1. **By value.** The radio knows its own secret values, so it passes them to
   the builder (the Wi-Fi name and password, the console password, the
   Winlink key, the serial number, the EEPROM tag). Every occurrence of any
   of them, in any line of any section, is replaced by `***`. This catches a
   secret in any shape — even a bare serial with no label — which the
   key/pattern PC scrubber would miss.
2. **By key.** A `key: value` (or `key=value`) line whose key names a secret
   is dropped whole, even if the firmware forgot to list the value. The
   secret keys are the ones in `CLAUDE.md`'s private list: `passw*`, `pwd`,
   `psk`, `ssid`, `wifi`, `wlan`, `wpa`, `secret`, `token`, the API-key
   spellings, `auth`, `serial`, `s/n`, `eeprom`, the MAC/Bluetooth/USB-id and
   latitude/longitude keys, and a Winlink key/password. A key that only looks
   similar is kept (`passband`, `keyer macro`, `key speed`, `winlink
   gateway`).

The **grid** is cut to its first four characters wherever it appears, so
`FN42` is kept and `FN42ab`/`FN42ab12` becomes `FN42`. **Callsigns are
public** and are kept (`W1BAW` stays).

## Files the report must NEVER carry

As for the folder bundle: never `WIFI.TXT`, `HOTSPOT.TXT` (`DMR_PASSWORD=`),
`WINLINK.TXT` (the API key), the EEPROM backups (`EEPR705.BIN`,
`EEPR706.BIN`, the dated `A/B<YYMMDD>.BIN`) or any Icom `.DAT`. The builder is
never given their contents, and the by-key net drops any stray line from them.

## The PC side

`tools/bugreport_render.py` turns the file into a readable report (version and
where first, then settings, then the start log and the tail of the run log,
then the screenshot reference). It also runs a light sanity check for anything
that still looks private (a 6/8-character grid, an IP, a MAC/Bluetooth
address, a USB id, a secret-looking key); a current build strips these at the
source, so a hit means an old build or a hand edit, and the tool says so
without printing any value. Run it isolated:

```
python3 -I tools/bugreport_render.py path/to/BUGRPT.TXT
python3 -I tools/bugreport_render.py --check path/to/BUGRPT.TXT
```

Exit 0 = read and clean, 1 = tool/file error, 2 = the sanity check found
something that looks private.

## The C interface

`include/shackbox_bugreport.h` (and `crates/shackbox-ffi/src/bugreport_if.rs`):
the firmware fills a `struct sbx_bug_secrets` with its own secret values and
grid, then `sbx_bug_begin`, `sbx_bug_section`, `sbx_bug_info`,
`sbx_bug_setting`, `sbx_bug_log` and `sbx_bug_finish` build the file a line at
a time into a caller buffer. Integers and pointers only; nothing here keys the
radio or changes a setting. See the header for the shapes and `c/test_bugreport.c`
for a worked call sequence.
