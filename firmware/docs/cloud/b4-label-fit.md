# cloud/b4-label-fit: a label-fit test, and the captions it found

Branch `cloud/b4-label-fit`, from `origin/beta4`. Not tried on a radio.

## What it does

Adds a check that measures every card app's button captions and help lines
with the **real LVGL font glyph widths** and fails when one does not fit the
room it has, then fixes the captions and help lines that were found not to
fit.

### The check (src/sim/fit.c)

`fit.c` already caught three layout faults on the PC (off screen, covered,
over text). A fourth is added, **too wide**: a caption that sizes to its own
text (a key or button label, style width `LV_SIZE_CONTENT`) placed in a
styled box (a key, tile or button) that is narrower than the text, so on the
radio it spills over the box's edges. The width is `lv_text_get_width` on the
label's real font, so it is the same measure LVGL draws with. A label of a
**set** width (a list cell, a help line) is deliberately left to the covered
and over-text checks, so a cell meant to clip a long station name or message
is not called a fault (that was tried first and over-reported on ACARS/AIS/
POCSAG list rows).

`sim_fit_all()` is added next to `sim_fit()`: it walks every object of the
screen, not only the page opened last, for a card app that draws straight on
the screen (the receive-only apps on `apps/rxkit/rx_ui.c`, where every widget
is a direct child of the screen and nothing lies under anything). `sim_fit()`
is unchanged, for ShackBox's own stacked pages.

### The host test (tools/test_label_fit.py)

`python3 tools/test_label_fit.py` builds the simulator (`make -C src sim
SDL=0`) and checks label fit two ways, all on the host, no radio, no window:

- the card apps the simulator builds (NAVTEX, SSTV, WEATHER, and the rest):
  each opened in its `<APP>-sim`, its layout read by `fit`; a caption too
  wide for its key is a failure;
- the receive-only apps whose decoder is the Rust library, which the
  simulator cannot build (CWSKIM.BIN, WEFAX.BIN): a small render harness per
  app, `src/sim/label_fit.c`, built by `sim/sim.mk` as `build/sim/CWSKIM-fit`
  and `build/sim/WEFAX-fit`. It draws the app's own screen with the real LVGL
  and fonts, the Rust library stood in for, checks it with `sim_fit_all()`,
  and also measures the captions the app only shows at run time ("SLANT ON"/
  "SLANT OFF", "LPM 240", "PAUSE"/"RESUME") against the key width.

`tools/test_sim_apps.py` (the existing card-app layout test) now also treats
`too wide` as a fault on its script shots, so a caption shown only part way
through an app's script is caught too.

## The faults found and fixed

Measured with the real fonts (the key is 64 px on the moved pages' column,
88 px in an `rx_ui` button row of five):

| App | Caption / line | Was | Now |
|---|---|---|---|
| NAVTEX | AUTO SAVE key | "AUTO SAVE" 65 px > 64 | "AUTOSAVE" 61 px |
| SSTV | AUTO SAVE key | "AUTO SAVE" 65 px > 64 | "AUTOSAVE" 61 px |
| SSTV | SEND key, locked | "TX locked / (bench first)" 66 px > 64 | "TX locked / bench first" 58 px |
| WEFAX | reset key | "NEW CHART" 89 px > 88 | "NEWCHART" 84 px |
| WEFAX | slant key | "SLANT AUTO" 91 px > 88 | "SLANT ON"/"SLANT OFF" 73/80 px |
| CWSKIM | help note | "Receive only. Tune a CW band in CW or USB; NEXT shows where to tune." 526 px > 464: it wrapped onto a second line, under the key row | "Receive only. Tune a CW band in CW/USB; NEXT shows where." 449 px, one line; and "...No SKIMCALL.TXT (watch list) on the card." 397 px when the watch list is missing |
| CWSKIM | counts line | "Signals .. Spots .. Alerts .. Watch .. calls (no SKIMCALL.TXT) .. s heard" 521 px > 464: it wrapped over the first signal row | "Signals .. Spots .. Alerts .. Watch .. .. s heard" <= 449 px even with the largest counts; the "no SKIMCALL.TXT" hint moved to the note |
| CWSKIM | NEXT note | "NEXT: <call> at <f> (.. Hz), .. dB, .. wpm: tune there" 489 px > 464 | ": tune there" dropped, <= 405 px with an 11-character call |
| WEATHER | forecast day line | a long NWS forecast was cut mid-word (CLIP, within its box) | DOT with a fixed one-line height, so a long forecast ends in "..." on its one line and never wraps down over the next day |

The Japanese `SSTV_TX_LOCKED_BENCH_FIRST` lost its parentheses to match the
English (`送信ロック\n要ベンチ確認`); the Japanese "AUTOSAVE" stays `自動保存`.

## Files

- `src/sim/fit.c` — the `too wide` check and `sim_fit_all()`.
- `src/sim/sim.h` — `sim_fit_all()` declared.
- `src/sim/label_fit.c` — the render harness for CWSKIM and WEFAX (new).
- `src/sim/sim.mk` — builds `CWSKIM-fit` and `WEFAX-fit`; `-Iapps/cwskim
  -Iapps/wefax` added; `sim/label_fit.c` kept out of the common sim sources.
- `tools/test_label_fit.py` — the host test (new).
- `tools/test_sim_apps.py` — `too wide` added to the script-shot faults.
- `src/apps/wefax/wefax_app.c` — NEWCHART; SLANT ON/OFF.
- `src/apps/cwskim/cwskim_app.c` — note, counts and NEXT line shortened; the
  no-watch-list hint shown on the note.
- `src/apps/weather/wx_ui.c` — the forecast day lines DOT with a one-line
  height.
- `src/sim/fake_weather.c` — one sample forecast made long, so the WEATHER
  page's "..." is visible in the simulator.
- `src/ui/lang/en.txt`, `ui/lang/ja.txt`, `ui/str_en.c`, `ui/str_id.h` —
  AUTOSAVE and the bench-first line (en + ja); str_en.c/str_id.h regenerated
  by `tools/lang.py gen`.
- `src/tests/test_sim_warnings.sh` — its `app/wx_ui.c` path was stale (the
  file moved to `apps/weather/` when WEATHER became a card app), so the
  wx_ui.c warning guard had not been compiling at all; the path and includes
  are fixed so it runs again.

No kit call, settings byte, card file or transmit path is added or changed.
No `tx_guard`, power cap, SWR trip, band plan, watchdog or RAM/stack margin
is touched. The firmware RAM and stack are unchanged (the edits are caption
and help text and one label mode).

## Test results (host, this machine)

- `tools/test_label_fit.py` — 63 checks, 0 failed (builds the sim; every
  card app + CWSKIM-fit + WEFAX-fit).
- `tools/test_sim_apps.py` — 437 checks, 0 failed.
- `tools/test_sim_all_pages.py --settle 2500` — 1150 checks, 0 failed.
- `tools/test_tx_paths.py` — 52233 checks, 0 failed (no transmit path added).
- `tests/test_sim_warnings.sh` — 2 checks, 0 failed (now actually compiles
  wx_ui.c again; the ARM-only check was skipped, no toolchain here).
- `tools/lang.py gen --check` — 1 check, 0 failed.
- `cargo fmt --check` — clean (no Rust file changed).
- Negative check: putting "NEW CHART" back made `WEFAX-fit` report
  `fit: too wide ... "NEW CHART"`; the fix clears it.

## NOT done / NOT tested

- **Not tried on a radio.** All of the above is the PC simulator and host
  tools.
- **ARM build not run here**: `arm-none-eabi-gcc` is absent on this machine,
  so `python3 build.py`, the ARM warning half of `test_sim_warnings.sh`, and
  `tools/stack_depth.py` did not run. The edits add no code or buffers, so
  the ARM build and the stacks should be unaffected, but this was not
  checked here.
- **`cargo test`/`cargo clippy` not re-run**: no `.rs` file changed, so the
  Rust workspace is exactly `origin/beta4`; only `cargo fmt --check` was run.
- **Japanese widths not rendered**: the simulator here runs in English (no
  LANG.FNT loaded), so the Japanese captions were not measured. The Japanese
  SSTV bench line had its parentheses dropped to match the English, but
  whether every Japanese caption fits its key on the radio is unchecked.
- The `too wide` check covers captions (sizes-to-text labels in a styled
  box). Help and status lines of a **set** width that silently clip variable
  content (ACARS message rows, AIS cells, POCSAG/WEATHER forecast text) are
  by design left to the covered/over-text checks, so the test does not guard
  their truncation. The WEATHER forecast fix (DOT "...") is a tidy clip, not
  a guarantee the whole forecast shows.

## To test on the radio (beta.4)

1. Open SSTV and NAVTEX: the AUTOSAVE key reads cleanly inside its key, not
   spilling over its neighbours; the SSTV SEND key shows "TX locked / bench
   first" inside the key.
2. Open WEFAX (APPS): the keys read "LPM nnn", "NEWCHART", "LATEST"/"TOP",
   "SLANT OFF"/"SLANT ON", "EXIT", each inside its button.
3. Open CWSKIM (APPS): the help line is one line above the keys (never under
   them); with no SKIMCALL.TXT it says so; the counts line is one line; press
   NEXT and check its line is one line.
4. Open WEATHER with Wi-Fi and a long forecast: the day line ends in "..."
   and stays on one line, not wrapping onto the next day.
5. In Japanese (LANG.TXT on the card): check the same keys fit.
