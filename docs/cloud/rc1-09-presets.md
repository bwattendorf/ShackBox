# cloud/rc1-09-presets: job 09, Presets (editor and nearest repeaters)

Branch `cloud/rc1-09-presets` from `cloud/b4-rc-next`. A cloud session, no
radio: host tests, the screen simulator and `cargo test` only. Job 09 of
`docs/cloud/RC1_JOBS.md`: *"Mode settings in a preset (offset, tone,
keyer), an editor on the radio, 'nearest repeaters'."*

## What was already there (not changed)

- `crates/presets` + `crates/shackbox-ffi` (`sbx_preset_*`): the file
  format, the shipped defaults, the band-limit check, the editor calls
  (`set`, `remove`, `write`, `header`), `add_nearest`, and the mode
  settings a preset carries (FT8 offset, keyer WPM and pitch, APRS path,
  repeater shift, CTCSS tone, DCS). The preset struct has no transmit,
  PTT or power field.
- `app/preset.c` / `app/preset_ui.c`: the firmware page that reads the
  file (or the shipped defaults), lists the presets, and tunes one and
  opens its page.

So the first part of the job — a preset holding its mode settings — was
done in the library; the display already showed them. What was missing
was the on-radio **editor** and the **nearest repeaters** key, and the
simulator stand-in and tests for them.

## What was built

### Editor logic, host-tested (`app/preset.c`, `app/preset.h`)

- `preset_file_text(work, out, cap)`: the whole `PRESETS.TXT` text — the
  header line, then one line a preset (from `sbx_preset_header` and
  `sbx_preset_write_in`) — for the page to hand to `cfg_file_write`.
- field stepping: `preset_mode_step`, `preset_page_step`,
  `preset_filter_step` (wrap and clamp).
- the enumerated-value tables the editor steps through: the repeater
  shift list (`preset_shift_*`), the 50 standard CTCSS tones
  (`preset_tone_*`) and the common APRS paths (`preset_path_*`), each with
  a count, the value at an index, its text and the index a value is at.
- `preset_page_name()` for the page column.

None of this drives the radio or writes a setting.

### The editor and nearest repeaters (`app/preset_ui.c`, `app/preset_ui.h`)

MENU > DIGITAL > PRESETS gains, on the list: **NEW**, **EDIT**, **DELETE**
and **ADD RPT** (picking a preset to edit/delete is the MULTI dial, so a
touch still only tunes). The editor view edits a `struct sbx_preset`:

- Name (the call keypad), Frequency (the digit keypad), and Mode, Filter
  and the page stepped; the MULTI dial steps the last field touched, both
  ways.
- the mode settings shown only when they bear on the preset: FT8 offset on
  an FT8/FT4 preset; keyer WPM and pitch on CW/CW-R or the KEYER page;
  APRS path on an APRS preset; repeater shift, CTCSS tone and DCS on FM.
- **SAVE** commits through `sbx_preset_set_in` (a bad name, frequency,
  filter, duplicate name or setting is refused and said) and writes the
  whole file; **DELETE** and **ADD RPT** write it the same way;
  **CANCEL**/return go back to the list without saving.
- **ADD RPT** calls `sbx_preset_add_nearest_in(work, 8)` using the last
  `RPT DIR` search (the Rust `rptdir_if::kept()` static persists across the
  page close); with no search it says so.

The card write is through `cfg_file_write` (the one allowed file write,
as the weather cache), reusing the page's 8 KB buffer; a write in flight
blocks a second one and the result ("Saved N presets" / "Could not save")
is shown when it finishes.

### Simulator stand-in (`sim/fake_presets.c`) and settings

- `fake_presets.c` gained `set`, `remove`, `write`, `header` and
  `add_nearest` (reading `sbx_rptdir_*`, like the library's `rpt` module),
  and its line reader now also reads `duplex`, `tone` and `dcs`, so the
  editor and ADD RPT work in the simulator.
- No settings byte is used: job 09's `pad_j09` (1004..1007) stays 0;
  presets and their mode settings live in `\SHACKBOX\CONFIG\PRESETS.TXT`.
  `firmware/docs/SETTINGS_MAP.md` updated to say so.
- English and Japanese strings for the editor (`ui/lang/en.txt`,
  `ui/lang/ja.txt`, regenerated with `tools/lang.py gen`).

## A deliberate non-goal (for the transmit-safety review)

Applying a preset's mode settings to the live radio when you *tune* it was
left out on purpose. `tools/test_tx_paths.py` requires the preset page to
write no setting and never drive the radio, because the settings include
transmit-side ones (duplex and CTCSS tone retune/key the transmitter). A
preset therefore still *carries* and *edits* offset/tone/keyer (the job's
"mode settings in a preset"), shown not set on tune. Wiring those into the
live radio when tuning is a transmit-path change and belongs to the
laptop's separate safety review, not a cloud session.

## Tests (all pass)

- `cargo test -p presets --release`: 15 passed, 0 failed (library
  unchanged).
- `test_preset` host test, extended with the editor (file text
  round-trip including all the mode settings, field stepping, the shift/
  tone/path tables, set/remove with the refusals and the 32 limit, and
  "nearest repeaters" from a fed search):
  - against the real library (`libshackbox_modes.a`): **441 checks, 0
    failed**.
  - against `sim/fake_presets.c` (`-DPRESET_FAKE_LIB`, now also linking
    `sim/fake_rptdir.c`): **438 checks, 0 failed**.
- `tools/test_tx_paths.py`: **81,025 checks, 0 failed** — the page and the
  editor key, tune a transmit frequency, or touch Transmit, the power cap,
  the PTT or RF POWER nowhere.
- `tools/test_settings_bytes.py`: 300 checks, 0 failed (SETTINGS_MAP edit).
- `tools/lang.py gen --check` and `check ja.txt`: 0 skipped, Japanese
  fully translated.
- The headless screen simulator (`make -f sim/sim.mk sim SDL=0`) builds
  with the new `preset_ui.c` and was driven through: the list (shipped
  defaults and from a card `PRESETS.TXT`); NEW → editor → SAVE (the new
  preset appears, the file is written, "Saved N presets"); EDIT with the
  relevant rows reflowing as the mode/page change (CW shows keyer WPM/
  pitch, FM shows shift/tone/DCS); the digit and call keypads; stepping;
  DELETE after a dial pick; and ADD RPT after an `RPT DIR` search adding
  three made-up repeaters (`Q1ABC`, `Q2DEF`, `Q3GHI`) as presets.

Made-up Q-prefix calls and small numbers only in tests and fixtures.

## Not done / what the merge and the radio need

- **Not built for ARM here** (the cloud cannot): the laptop does the ARM
  build at the merge. The code keeps stacks small (the editor works in a
  `struct sbx_preset` and the page's existing 8 KB file buffer; no large
  buffers on a stack). RAM: no new static state of note (the tone/shift/
  path tables are small `const`).
- **Radio test** (for `docs/BETA4_RADIO_TESTS.md`): open MENU > DIGITAL >
  PRESETS; check the list and TUNE; NEW a preset, type a name and
  frequency, step the mode/filter/page, SAVE, and confirm
  `\SHACKBOX\CONFIG\PRESETS.TXT` holds it (read it back over USB); EDIT and
  DELETE; on `RPT DIR`, do a search against a `REPEATER.CSV`, then ADD RPT
  on the PRESETS page and confirm the nearest repeaters were added and
  written. Confirm nothing keys or changes Transmit/power through all of
  it.
- **Region review** (pre-existing item 7 of the IDEAS status): the shipped
  default frequencies against the band plan per region.
- The web-page editor (`web/presets.html`) already exists; moving the
  browser tools into `site/` is job 10, not this one.
