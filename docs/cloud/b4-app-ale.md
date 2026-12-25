# cloud/b4-app-ale: ALE.BIN, a 2G ALE receive card app

Built by a cloud session with no radio, on branch `cloud/b4-app-ale` from
`origin/beta4`. It wraps the 2G ALE receive library from
`origin/cloud/ale-rx` (merged into this branch) in a receive-only card
app, in the shape of the other receive-only card apps (CWSKIM, WEFAX,
JT9). **Receive only: nothing in it keys, tunes or asks for a
transmission; there is no transmit path at all.** PC-tested only; never
heard a real ALE station.

## What it does

`ALE.BIN` (`\IC-705\APPS\ALE.BIN`), started from MENU 2 > DIGITAL > APPS
or its tile in DIGITAL page 5 ("More decoders"), listens for 2G ALE
(Automatic Link Establishment, MIL-STD-188-141 Appendix A /
FED-STD-1045A: 8-FSK, eight tones 750..2500 Hz, 125 symbols/s, 24-bit
words extended-Golay coded and sent three times). It shows the stations
heard calling, answering and sounding, freshest first.

## Screen (one page, rx_ui style)

- Title "2G ALE" and a state word (RX / ... / ERROR).
- The dial frequency and mode (USB / LSB / not SSB).
- A counts line: words decoded, soundings, call groups, seconds of audio.
- A heard-stations list (up to 8 lines on screen, 10 kept): the call, the
  word type that carried it (TO, TIS, TWAS, FROM, DATA, THRU, CMD, REP), a
  copy-quality figure Q 0..31, the times heard, and how long ago. A
  sounding (identified with no call to anyone) is marked "snd" and drawn
  in cyan.
- Keys: **CLEAR** (forget the list) and **EXIT** (back to ShackBox).
- Console command `ale` (`ale clear`): the state, the heard list, the
  audio samples lost and the task's unused stack.

## Files added

- `firmware/src/apps/ale/ale_app.c` — the card app: the task (waits for
  the radio, taps the kit's 16 kHz receive audio through `rx_feed` to
  12 kHz, feeds `ale_run_audio`, builds the screen copy), the rx_ui
  screen, the `ale` console command. `app_def` name "ALE", `keep_tune`,
  receive only (no `gen_tx`, no `--app-tx`).
- `firmware/src/apps/ale/ale_run.h` / `ale_run.c` — a pure wrapper over
  the FFI (`sbx_ale_*`): lends the ~1.7 KB work area, `ale_run_start`
  (12 kHz), `_audio`, `_reset`, `_view` (the heard list sorted freshest
  first), `_type`, `_stop`. The host test and the app both call it.
- `firmware/src/include/shackbox_ale.h` — a copy of the FFI header
  (`crates/shackbox-ffi/include/shackbox_ale.h`), as the firmware keeps a
  copy of every `shackbox_*.h` it uses.
- `firmware/src/tests/test_ale_app.c` — the host test (below).
- Registration (one "Register ALE" commit): `firmware/build.py` APPS,
  `firmware/src/Makefile` (ALE_SRC, APPS, include dir, image rule, the
  `ale_app` host test), `firmware/src/fs/sd_paths.h` (`SDP_APP_ALE`),
  `app/app_tiles.c`, `app/menu_nav.c` / `.h` (P_ALE, the DIGITAL
  "More decoders" tile, the name, MENU_DIGI_N 44->45), `app/menu_ui.c`
  (the `I_ALE` icon: two masts hailing with a two-way link arrow),
  `ui/lang/en.txt` + `ja.txt` (and the regenerated `str_id.h`,
  `str_en.c`, `str_en_base.c`), `tests/test_menu_nav.c` and
  `tools/test_build_apps.py` (the app-set counts).
- `docs/PROVENANCE.md` (the firmware test's independent C encoder),
  `docs/MANUAL.md` (an ALE section), this file.

## Icon, section, language

- Its own distinct icon `I_ALE` (two stations hailing: two masts, a
  calling arc over each, a two-way arrow for the link). Not shared.
- Its tile sits in MENU 2 > DIGITAL page 5, "More decoders", with JS8,
  JT9, CW SKIM and WEFAX (ALE is a receive decoder). A missing
  `ALE.BIN` shows the tile as "not installed", never a dead key; EXIT
  goes back to the DIGITAL tile page.
- The tile name ("ALE") and description ("2G ALE stations heard calling
  (card app)") are in both English (`en.txt`) and Japanese (`ja.txt`,
  "2G ALE の呼び出し局を受信 (カードのアプリ)"); `lang.py check ja.txt`
  reports 2704/2704 translated, 0 skipped. The app's own on-screen words
  are concise English, matching the sibling rxkit card apps (CWSKIM,
  WEFAX, JT9), which do not link the language table.

## Memory and stack (measured on the ARM build)

- Work area (the whole receiver state, lent, no static): ~1695 bytes
  (`sbx_ale_work_size()`), held only while the app runs; the app lends it
  a 4096-byte static buffer in its own `.bss`.
- `app_room`: program 1,850,368 bytes (code, data, .bss), 0 needed — fits
  with megabytes of lent RAM spare.
- `stage_mem`: ALE lends nothing in the staging area.
- `stack_depth`: `ale_task` at most 6056 bytes of 32768 (26,712 left);
  `gui_task` 10,224 of 16,384.
- `ALE.BIN` is 574,976 bytes.

## Tests that ran (this session)

- `cargo test -p ale --release`: 15 + 6 tests, 0 failed (the library).
- `test_ale_app` (host, `apps/ale/ale_run.c` + shackbox-modes' PC build):
  **23 checks, 0 failed.** A call (TO W1A, THIS IS K0B, THIS WAS K0B)
  encoded in the test (independent C: Golay, interleave + stuff, three
  copies, Gray-mapped 8-FSK at 12 kHz) is decoded — W1A heard as a TO,
  K0B heard; the list is freshest first; CLEAR forgets it; a too-small or
  null work area is refused; 10 s of pure noise decodes nothing; the word
  type names are right; `tx_guard` (linked) sees no request, key-up or
  refusal.
- Host tests touched by the shared-list edits, each 0 failed:
  `test_app_tiles` (542), `test_menu_nav` (6710), `test_apps` (273),
  `test_build_apps` (67), `test_apps_page` (6), `test_menu_tiles` (461),
  `test_ui_open` (15), `test_tx_paths` (52379), `test_sim_fit` (27).
- `python3 tools/lang.py gen --check`: 0 failed; `lang.py check ja.txt`:
  2704/2704 translated.
- The screen simulator built clean (`python3 build.py --sim`).
- The ARM build of `ALE.BIN` (arm-none-eabi-gcc 9-2020-q2, the ARM
  shackbox-modes library with `ale` linked): links and passes `app_room`,
  `stage_mem` and `stack_depth` (numbers above).
- Full `make -C firmware/src test`: started in this session; see the
  session report for whether it finished here.

## Not done / honest limits

- **Never heard a real ALE station.** The library and this app are tested
  only on synthetic audio from the crate's own encoder; the exact bit
  interleave, stuff-bit position and copy ordering are a defined choice
  not yet checked against a real signal (see `docs/cloud/ale-rx.md`).
- AL-0 only: no link protection (encryption) parsing, no AMD/DTM/DBM
  message parsing beyond raw characters, no LQA exchange beyond a per-word
  quality figure, no 3G/4G ALE.
- No settings of its own and no card file; it tunes nothing and keys
  nothing. The operator tunes USB on an ALE calling channel.
- The app's own screen text is English only (matching CWSKIM/WEFAX/JT9);
  only the menu tile name and description are translated.

## How to test it on the radio (for the bench session)

1. Build a card with this branch (`python3 firmware/build.py` with the
   ARM shackbox-modes library), so `ALE.BIN` is in `\IC-705\APPS`.
2. MENU 2 > DIGITAL page 5: the ALE tile shows (icon: two masts). Touch
   it; the page opens after a few seconds.
3. Tune USB on a known 2G ALE calling channel (HF; e.g. a MARS or
   amateur ALE net frequency). Open the squelch (the receive audio is the
   speaker's, before the volume knob).
4. Watch the heard list fill as stations call and sound; check the call,
   word type, Q and "ago" look sensible, and that soundings are marked.
   `ale` on the USB console shows the same and the task's spare stack.
5. CLEAR empties the list; EXIT returns to ShackBox on the same
   frequency and mode. Confirm nothing ever keys (Transmit stays OFF;
   `ale` and `info` show no transmit request).
