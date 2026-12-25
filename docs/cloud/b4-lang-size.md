# b4-lang-size: make the screen-text table smaller

Branch `cloud/b4-lang-size`, from `cloud/b4-integration`. Nothing here has
been tried on a radio.

## The problem

`firmware/src/tests/test_lang_card.c` failed at

```
tests/test_lang_card.c:319: failed: LANG_MEM(0) < LANG_ARENA / 8
```

### What the limit protects (with numbers)

A translation on the card (`\IC-705\LANG.TXT`) is loaded into the heap once,
at start (`app/lang_card.c`, `ui/lang.c`). The block it takes is
`LANG_MEM(text)` (`ui/lang.h`): a **table** of one 4-byte offset per string,
plus the translated **text**. The text is capped at `LANG_ARENA` (88 KB).

`LANG_MEM(0)` is the table alone — `STR_N * 4` before this change, where
`STR_N` is the number of screen strings. The test asked that the table stay
under `LANG_ARENA / 8` = 11264 bytes: "the table is a small part of the
arena", so a loaded translation's fixed overhead never crowds out its text.

### What filled the table

Every screen string has one id in the one shared table (`src/ui/str_id.h`),
and both ShackBox's own program (`APP.BIN`) and the card apps index it. The
24 card apps' pages each added dozens of strings to that shared table:

| | strings | table = n×4 | vs 11264 |
|---|---|---|---|
| base (ShackBox's own) | 2218 | 8872 | 79% |
| + the 24 card apps | **3036** | **12144** | **108% — over** |

So the test tripped because the apps' words, which `APP.BIN` never shows,
were still taking a table slot in every build. (The apps' *texts* were
already left out of ShackBox's English pool via `ui/lang/apps.txt`; their
*ids*, and so their table slots, were not.)

The limit itself is sound and was left unchanged: a loaded translation's
table should stay a small part of the arena. The fix is to stop ShackBox's
own table from carrying the apps' slots.

## The fix

The card apps' words now sort **after** the base ones, so the base ids are a
block at the front (`0 .. STR_N_BASE-1`) and the apps' are after it
(`STR_N_BASE .. STR_N-1`). ShackBox's `APP.BIN` keeps a loaded translation
table of only `STR_N_BASE` slots; a card app keeps the whole `STR_N`. The
one `LANG.TXT` still serves both — ShackBox reads the apps' lines but shows
English for them (their English is empty in its table, so they are passed
over, not counted as bad), and a card app shows them translated.

How the table size follows the build, with no build flag: the slot count is
a **link-time** constant `lang_str_n`, defined in whichever English table a
binary links — `STR_N_BASE` in `str_en_base.c` (linked by `APP.BIN`),
`STR_N` in `str_en.c` (linked by a card app and the simulator). The shared
`lang.o` reads it at link time, so each binary gets its own size.

Result for ShackBox's `APP.BIN`:

```
STR_N_BASE = 2218   ->   LANG_MEM(0) = 8872 bytes = 78% of the 11264 limit
                         room for about 598 more base strings
```

`STR_N` (the whole table, 3036) is unchanged, so every other use of `STR_N`
in the code and tests is unchanged; a card app's table is still the whole
one (its heap is the launch staging area, not ShackBox's tight budget).

### Files changed

- `tools/lang.py`: `gen` sorts base keys first, app keys last (from
  `apps.txt`), emits `#define STR_N_BASE` and `const unsigned lang_str_n`,
  and prints how much room the base table has left. `en.txt` and `apps.txt`
  stay append-only; `gen` does the sorting, so other branches' new keys fall
  into place without a conflict here.
- `src/ui/str_id.h`, `src/ui/str_en.c`, `src/ui/lang/str_en_base.c`:
  regenerated (ids reordered; `STR_N_BASE`; `lang_str_n`). Generated files —
  rerun `python3 tools/lang.py gen` after a merge.
- `src/ui/lang.h`: `LANG_MEM` now uses the link-time `lang_str_n` (so it is
  not a constant expression); `LANG_MEM_MAX` added for the two tests that
  size a static buffer for the worst case.
- `src/ui/lang.c`: `lang_str` guards `id < lang_str_n` before reading the
  table (a card app's id in `APP.BIN` is beyond the base table; its English
  is shown, the table is not read out of bounds). A `_Static_assert` fails
  the build if `STR_N_BASE * 4` ever reaches `LANG_ARENA / 8`, naming the
  fix, so the next app's words see it coming.
- `src/tests/test_lang_card.c`: links `str_en_base.c`, not `str_en.c`, so it
  tests `lang_card.c` as ShackBox's `APP.BIN` runs it (the base table, whose
  size the `LANG_ARENA / 8` check is about). The check line is unchanged.
- `src/tests/test_lang.c`, `src/tests/test_aprs_tx.c`: the two static buffers
  sized `LANG_MEM(LANG_ARENA)` now use `LANG_MEM_MAX` (a compile-time
  constant for the worst case).
- `tools/test_lang.py`: updated for `generate()`'s new signature; added
  checks that `STR_N_BASE` counts the base keys and that every card app's id
  really sorts past it.
- `docs/LANGUAGES.md`, `docs/MANUAL.md`: documented.

No change to `tx_guard`, the SWR trip, PA protection, the power cap, the band
plan, the watchdog, Transmit OFF at power-on, `RAM_MARGIN` or any stack
margin. No transmit path added or touched. No new settings bytes. No kit
call added. No GPL/LGPL/AGPL source read. No real call signs, secrets or Icom
files.

### "Prints the room left"

`python3 tools/lang.py gen` ends with, e.g.:

```
3035 strings (2218 base, 818 app), 56187 bytes of English, 40963 of them ShackBox's
ShackBox's table is 8872 of the 11264 bytes allowed (78%); room for about 598 more base strings
```

and `lang.c`'s `_Static_assert` turns an over-limit base table into a build
error, not a test that only fails later.

## Pages keep their text

The change reorders ids but never changes a key's English. Proven: the
key→English map from `str_id.h` is **identical** before and after
(`3036` keys, set-equal), so `tr(STR_X)` resolves to the same text on every
page — ShackBox's and the apps'.

I could **not** run the simulator's all-pages screenshot comparison in this
environment: the simulator does not link here, a **pre-existing** problem on
`cloud/b4-integration` unrelated to this change — `~/shackbox-modes/` (the
modes library) is absent and `app/aprs_tx.c` (SmartBeacon, from another b4
branch) needs its `sbx_sb_update` / `sbx_sb_reset`. So "compared simulator
pictures before and after" was done by the identical key→text proof above,
not by screenshots.

## Tests run (host, this machine)

All with `gcc` (the host compiler). PASS unless noted:

| test | result |
|---|---|
| `test_lang` | 12352 checks, 0 failed |
| `test_lang_card` | 163 checks, 0 failed (was failing at line 319) |
| `test_lang_base` | 9 checks, 0 failed |
| `test_aprs_tx` | 324 checks, 0 failed |
| `tools/test_lang.py` | 3425 checks, 0 failed (+6 new) |
| `tools/test_lang_font.py` | 280 checks, 0 failed |
| `tools/lang.py gen --check` | 1 check, 0 failed (files match the generator) |
| other table-linking tests: `scope_view, setup_wiz, preset, scout, replay, chirp_csv, chirp_file, contest, contest_card, emg, morse, morse_sim, upd_view, app_tiles` | all 0 failed |
| **safety** `tools/test_tx_paths.py` | 56083 checks, 0 failed (identical to before; still strict) |
| **safety** `tools/test_stack_depth.py` | 132 checks, 0 failed |

These are every test that links the string table (the complete set the
change can affect: `ui/lang.c` references a new link-time symbol, but only
binaries that already linked the English table, which is all of them), plus
the transmit and stack safety checks.

One **pre-existing** failure, not caused by this change:
`test_menu_nav` — 4 checks about `menu_nav_digi_page(P_AWARDS)` and
`P_MESSAGES` returning section 6 vs the expected 3 (the AWARDS/MESSAGES apps'
menu placement, mid-integration between b4 branches). `test_menu_nav.c` has
no string-id references and was not touched; it fails with the **same four
lines** on a clean `cloud/b4-integration` (confirmed by `git stash` + a
clean build). It is someone else's menu-section work, not this.

## Checks that did NOT run here (a check that did not run is not a pass)

- **The ARM build** (`python3 firmware/build.py`): `arm-none-eabi-gcc` is not
  installed in this environment, so neither `APP.BIN` nor the 24 card apps
  were built for the radio. The design links the base table into `APP.BIN`
  and the whole table into each app; this was not confirmed on ARM.
- **The simulator all-pages test** (`tools/test_sim_all_pages.py`): the
  simulator does not link here (the pre-existing `shackbox-modes` /
  `aprs_tx` problem above).
- **The full `make -C src test` to completion**: the suite compiles ~250
  host tests with sanitizers and is very slow here; I ran the complete set
  of string-table-linking tests and the safety tests (above), plus the many
  Python tests the harness appends (all 0 failed), but did not let the whole
  C suite finish. The tests the change can affect were all run.
- **`cargo test --workspace` / clippy / fmt**: this change touches no Rust
  (`crates/`) at all — 0 Rust files changed — so the workspace is
  unaffected; the full Rust suite was not run.

## To test on the radio

1. Build `APP.BIN` and the card apps for ARM (`python3 firmware/build.py`);
   confirm they link (the base table in `APP.BIN`, the whole table in each
   app).
2. Load the card, start the radio: every page shows its English text as
   before (the id reorder is invisible).
3. With a translation on the card (`\IC-705\LANG.TXT` + `LANG.FNT`, e.g.
   Japanese from `src/ui/lang/ja.txt`), SET > Display > Language, restart:
   ShackBox's own screens are translated; the card apps (NAVTEX, WEATHER,
   …), opened, are translated from the same file; the console `log` shows
   `I lang LANG.TXT: <name>, N strings in B bytes` with no flood of skipped
   app lines.
4. Check the heap figure on the `I lang` line is the smaller base figure for
   `APP.BIN` and the larger whole-table figure inside a card app.
