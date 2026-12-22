# cloud/bug-bundle: the bug-report bundle and its PC scrubber

Built by a cloud session on 2026-12-22 with no radio. PC-tested only; nothing ran on
a radio. Not merged into master; Bruce's local session reviews and merges. Only
`tools/` and `docs/` were touched; `firmware/`, `site/` and `CLAUDE.md` were not.

This is the PC half of the "one-click bug report button" idea on the Ideas list. It
defines the bundle the radio will write and gives the tool that makes a bundle safe to
attach to a public GitHub issue.

## What was built

- `docs/BUG_BUNDLE.md`: the bundle contract. A folder `\SHACKBOX\BUGS\BUGnnnn\` (or a
  `.zip` of it) holding `REPORT.TXT` (the beta-bug form fields), `VERSION.TXT` (the
  build/version lines), and optionally `INFO.TXT`, `LOG.TXT`, `SETTINGS.BIN`, a
  `SCREEN.BMP`/`SCREEN.PNG` and `CARDLIST.TXT`. The exact file names, the `REPORT.TXT`
  fields and the never-share list are in that file.
- `tools/bug_scrub.py` (standard library only): validates a bundle and scrubs it.
  - **Validate**: the required files (`REPORT.TXT`, `VERSION.TXT`) are present, and the
    version/build line is parseable to a version token (e.g. `0.5.0-beta.1`). It also
    flags any never-share file it finds.
  - **Scrub** (`--in-place`, or `--out clean.zip` to leave the original untouched):
    - drops the never-share files whole (`WIFI.TXT`, `HOTSPOT.TXT`, `WINLINK.TXT`, the
      EEPROM backups `EEPR*.BIN` and `A/B<YYMMDD>.BIN`, any `.DAT`), but **learns** the
      secret values they held first, so the same value is also removed from the files
      that are kept;
    - redacts, across the text files, by `KEY=VALUE`/`KEY: VALUE` keys that look secret
      (password/passwd/pwd/secret/api-key/token/auth), the Wi-Fi `SSID=`, serial-number
      keys and latitude/longitude keys; and by token pattern: IPv4 and full-form IPv6,
      MAC/Bluetooth addresses (`xx:xx:xx:xx:xx:xx`), USB IDs (`vvvv:pppp`), decimal
      lat/lon pairs, and Maidenhead grids of 6 or 8 characters trimmed to their first 4;
    - a **backstop sweep**: every concrete value it redacted is then removed from every
      remaining file, text *and* binary, so a secret that leaked into `SETTINGS.BIN`
      goes too;
    - **keeps callsigns** (a callsign is public) and keeps the 4-character grid prefix;
    - reports what it redacted by category and count, **never the values**.
  - It reads a bundle off someone's SD card, so it is meant to be run isolated:
    `python3 -I tools/bug_scrub.py ...`. It never crashes on a malformed bundle (a
    missing path, a file that is not a `.zip`, an empty folder, an unparseable version,
    a path-traversal member in a `.zip`): it reports the problem and carries on, exit 1
    for a tool/bundle error, 2 for a validation failure, 0 for a clean valid bundle.

## What was tested (`python3 tools/test_bug_scrub.py`, all pass)

A fixture bundle is built in a throwaway temp dir (never beside the tool) with FAKE
private data: a fake Wi-Fi password, console password, DMR password and API key; the
SSID `HOMENET`; `10.x` and `192.168.x` IPs; a `12:34:56:...` Bluetooth address; a USB
id; a serial; a GPS lat/lon; a 6-character grid `FN41bp`; and the public callsign
`W1BAW`. The tests assert:

- after scrubbing, NONE of the fake secrets remain anywhere in the output (including a
  secret planted in the binary `SETTINGS.BIN` and in dropped files, reached by the
  learn-then-sweep path);
- the callsign `W1BAW` and the 4-character grid `FN41` survive;
- the never-share files are dropped and the useful files kept;
- the redaction report counts are right (4 files dropped; IPs, MAC, USB, serial, GPS,
  grid, SSID and passwords each counted) and the report text leaks no value;
- `--out` writes a clean `.zip` and leaves the original bundle untouched;
- a `.zip` bundle in gives a clean `.zip` out;
- malformed bundles are handled without a crash: a missing path, a non-`.zip` file, an
  empty folder (all required files missing), a version line with no number, and a
  zip-slip member (refused, nothing written outside the bundle);
- the grid rule trims 6- and 8-char grids to 4 and does not touch the callsign;
- the version parser reads `0.5.0-beta.1` and `0.7`, and returns none for a line with
  no number.

Linters that ran clean: `flake8 --max-line-length=100` on both files. (`ruff check`
with its defaults flags `%`-formatting and the non-executable shebang; both match the
existing `tools/` style, e.g. `tools/civ_guard.py`, `tools/site_card.py`, so they were
left as they are. The repo has no ruff/flake8 config checked in.)

## What was NOT done (for the laptop / firmware)

- **The on-radio button is not built.** The firmware still needs: a `BUGS` folder in
  `sd_paths`; a "send a bug report" action (a FUNCTION key or a per-page key) that
  writes `BUG<nnnn>\` with the files above, pre-filling build/model/Icom-version/
  mode-band-frequency and the current page; the one-press screenshot into `SCREEN.BMP`
  (ties to the screenshot-button idea); and the choice to zip it for `put`/`get` or the
  web page.
- **`SETTINGS.BIN` must be written secret-free by the firmware.** The scrubber cannot
  read arbitrary binary settings fields; it only sweeps out secret *values it already
  found in text*. So the firmware must zero the console/Wi-Fi/DMR/Winlink password and
  API-key bytes in the copy it puts in the bundle. Document which bytes those are when
  the button is built.
- **Not tested against a real bundle off a radio** (none exists yet): the field names
  in `REPORT.TXT` and the `VERSION.TXT` line shape are from the beta-bug template and
  the console `info` format in the firmware, not from a file a radio wrote.
- Serial-number redaction is keyed on a `serial` label on the line; a bare serial with
  no label elsewhere would not be caught. GPS redaction catches `lat`/`lon`/`position`
  keys and decimal-degree pairs; a position in another shape (e.g. degrees-minutes)
  would need another pattern. Both are noted here so the firmware writes positions and
  serials in the shapes the scrubber knows, or the patterns are extended.
- The CRM one-click bug report (a separate idea, on Bruce's work laptop) is out of
  scope for this repo and untouched.
