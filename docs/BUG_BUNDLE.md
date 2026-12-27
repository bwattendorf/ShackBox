# The bug-report bundle

Status: **the PC validator/scrubber is built and PC-tested** (`tools/bug_scrub.py`,
`tools/test_bug_scrub.py`); the on-radio "send a bug report" button is **not built**.
This file defines the bundle both ends agree on, so the firmware button and the PC
tool stay in step.

A ShackBox beta tester who hits a bug fills in the *Beta bug report* form on GitHub
(`.github/ISSUE_TEMPLATE/beta-bug.yml`). The hard part for a tester is getting the
log, the version and a screenshot off the radio without pasting a password or a home
position into a public issue. The one-click **bug bundle** does that: the radio
gathers everything useful into one place on the SD card, and the PC tool below checks
it and strips the private data before the tester attaches it.

## Where the radio writes it

A new kind under the modular SD layout (`firmware/docs/SD_LAYOUT.md`):

```
\SHACKBOX\BUGS\
    BUG0001\            one folder per report (BUG0002, BUG0003, ...)
    BUG0002\
```

The radio may also offer to write the folder out as `\SHACKBOX\BUGS\BUG0001.ZIP`
(the `put`/`get` and web-page paths can hand a tester one file). The PC tool reads a
folder or a `.zip` alike. `BUGS` joins `sd_paths` so the start code makes it like the
other folders (`firmware/docs/SD_LAYOUT.md`, *When the folders are made*).

## What the folder holds

One folder, these files. Names are 8.3 upper-case (FAT here has no long names).

| File | Required | What it is |
|------|----------|------------|
| `REPORT.TXT` | yes | The beta-bug form fields the tester (or the radio) filled in: the fields below, one per line. |
| `VERSION.TXT` | yes | The version/build lines: the first line is the build (as the console `info` prints it, e.g. `ShackBox 0.5.0-beta.1 (APP 2026-12-22)`), then the radio's Icom firmware, region, DSP, FPGA, GPS, SD card. |
| `INFO.TXT` | optional | The full console `info` output (USB counters, the card line). |
| `LOG.TXT` | optional | A copy of the run's log (the card `LOG.TXT`, or the in-RAM ring). Passwords are already masked by the firmware log (`sd-log`), but the scrubber sweeps it again. |
| `SETTINGS.BIN` | optional | A copy of `\IC-705\SETTINGS.BIN`, for reproducing the state. The firmware must write it with any secret field (console/Wi-Fi/DMR/Winlink password, API key) zeroed; the scrubber is a backstop, not the first line of defence, because it cannot read arbitrary binary fields. |
| `SCREEN.BMP` or `SCREEN.PNG` | optional | A screenshot of the page the bug happened on (the `shot` command / the one-press screenshot button). |
| `CARDLIST.TXT` | optional | A listing of the card's files: path and size, one per line. No file contents. |

### `REPORT.TXT` fields (one `Key: value` per line)

These mirror the GitHub *Beta bug report* form, so a tester can paste them straight in:

```
ShackBox build: 0.5.0-beta.1
Radio model: E (export)            (E / J / Not sure)
Icom firmware version: 1.40
Mode/band/frequency: USB 40 m 7.074 MHz
Page/screen: MENU > DIGITAL > NAVTEX     (where the bug happened)
Steps to reproduce:
  1. open NAVTEX
  2. ...
What you expected: ...
What happened: ...
Does stock do the same: Not tried    (optional)
SD card size and format: 32 GB FAT32 (optional)
```

The radio pre-fills build, model, Icom version, mode/band/frequency and the current
page; the tester types the steps, the expected and what happened (on the radio's
keyboard or by editing the file on a PC).

## Files the bundle must NEVER carry

The firmware never puts these in the bundle, and the PC tool drops any that slip in
(see the scrubber below). They are either all-secret or useless in a bug report:

- `WIFI.TXT` (the Wi-Fi name, the Wi-Fi password, `CONSOLE_PASSWORD`),
- `HOTSPOT.TXT` (`DMR_PASSWORD=`), `WINLINK.TXT` (the Winlink API key),
- `LOOKUP.TXT` (the QRZ and HamQTH logins),
- `LOCS.TXT` (LOG SEND's places the operator transmits from: a home's grid and county),
- the EEPROM backups `EEPR705.BIN`, `EEPR706.BIN` and the dated `A/B<YYMMDD>.BIN`,
- any Icom `.DAT` package.

## The privacy promise

Callsigns are public and are kept (the tester's `W1BAW` stays). Everything in the
"private" list in `CLAUDE.md` is removed or trimmed before sharing: passwords and
tokens, the Wi-Fi network name, IP and MAC addresses, Bluetooth addresses, USB IDs,
serial numbers, GPS positions, and any Maidenhead grid beyond its first four
characters (`FN42` is kept; `FN42ab`/`FN42ab12` is cut back to `FN42`). The scrubbing
is done by the PC tool, so the tester runs one command and gets a clean file.

See `tools/bug_scrub.py` for the validator/scrubber and `docs/cloud/bug-bundle.md` for
what is built, what was tested, and what the firmware button still has to do.
