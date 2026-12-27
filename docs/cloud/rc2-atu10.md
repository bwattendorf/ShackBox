# cloud/rc2-atu10: the ATU-10 antenna tuner, the receive-safe part

For v1.0.0-rc.2, from origin/cloud/b4-rc-next (58972668). 2026-12-27.
**PC-tested, radio check pending. Not built for ARM here (no ARM compiler).
Nothing in it can key the radio.**

## Built

- docs/TUNER_ATU10.md: what the tuner needs, its control jack, cable or no
  cable, what the radio's protections do to a tune, the change to tx_guard
  proposed for the safety review (written down, NOT made), the bench plan.
- `app/tuner.c`: the tune's sequence, pure. `app/tuner_ui.c`: MENU > DIGITAL >
  TUNER (page 4, Tools), English and Japanese, its own icon.
- `TUNER_BENCH_OPEN` 0: TUNE refuses. Not one of gen_tx's locks, so no
  console command opens it, and nothing takes "carrier wanted" to the
  transmitter.
- Settings bytes 930 (tuner type, 0 OFF) and 931 (tune power, 0 is 2 W).
- The simulator linked again (its own commit): it did not on b4-rc-next.

tx_guard, radio.c, power, ALC, SWR trip and relay code: not touched.

## Tested on the PC

- `test_tuner`: every state, refusal and stop, the time limits, both bytes,
  3,000 random runs.
- `test_settings` `test_tuner_bytes`, `test_settings_bytes` (no overlap).
- `test_tx_paths`: the tuner's files name no way to transmit, and the lock is 0
  (checked: it fails with the lock open or with a keying call added).
- `test_sim_fit`: the page in 22 states, both languages, no text cut off; the
  pictures looked at.
- The full host test suite; results below.

| Run | Result |
|---|---|
| The host C tests, 421 result lines (baseline 420: `test_tuner` is the new one) | all pass. Run in three parallel parts in deeper folders, 12 tests that open files by a relative path failed or stopped there, in the unchanged tree too; each run again in the normal folder: 0 failed, in both trees |
| The rest of `make test` (Python, Node) | 98,934 checks, 0 failed (baseline 97,853) |
| Simulator: all pages 1,425, apps 812, fit 221, label fit 115, station 146, QSO 28, call alert 27, theme 23, filters 15, link 1, hotspot keys 309, LOG SEND 187, HamClock 31, card faults 3,646, every page in each theme (`test_sim_ui_deep --part fit`) 9 | 0 failed. No baseline: the simulator did not link |
| `tools/test_manual_render.py`, `test_ideas`, `test_services` | 0 failed |

Not run: the Rust tests (no Rust file changed), the ARM build, the
other parts of `test_sim_ui_deep` (inputs, states, walk).

## Not done, not known

- Which cable fits the IC-705's [TUNER] jack: not known, none recommended.
  VK3PE's build document could not be reached.
- The way to the transmitter (`app/tuner_run.c`): after the safety review.
- The ARM build, its RAM and the size of the word table (92 % used).
- Issue #131 and the site's workbench item (In progress) are made; CLAUDE.md's
  Ideas list has no line for it yet.

## To be seen on the radio (receive only, Transmit OFF)

1. MENU > DIGITAL > page 4 > TUNER opens; EXIT and the return key go back.
2. TUNER goes OFF, ATU-10, OFF; POWER 1, 2, 3, 1 W; both kept over a restart.
3. TUNE says "TX locked" and nothing is sent (FORL 0, no TX tag).

## The merge needs

- Bytes 930 and 931 still free on the other rc.2 branches.
- `MENU_DIGI_N` 65 and `test_menu_nav`'s row numbers if another branch adds a
  DIGITAL page.
- `python3 tools/lang.py gen` again after merging en.txt and ja.txt, and
  `python3 tools/manual_render.py` after MANUAL.md.
