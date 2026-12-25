# MESSAGES app (cloud/b4-messages)

Branch `cloud/b4-messages` (off `origin/beta4`). Content commits:
`f72fccfa` "Add the MESSAGES app" and `f3aa9695` "Register MESSAGES"; this
status note is a commit on top of them, the branch head.

Beta.4 item 4 (docs/NEW_APPS_PLAN.md): a card app for the ARRL radiogram
(NTS) and the FEMA ICS-213 General Message. Branch `cloud/b4-messages`, off
`origin/beta4`. Receive/compose only: it writes forms to the card and
**never transmits**; nothing here can enable transmit.

## What it does

`MESSAGES.BIN` (MENU 2 > DIGITAL > MESSAGES, the operator's tools section):

- A **list** of saved messages (`\SHACKBOX\MESSAGES\MSGnnnnn.TXT`) and any
  drafts, with **New radiogram** and **New ICS-213** keys.
- A **form editor**: a scrollable list of the form's fields (the MULTI dial
  scrolls), each tapped to type its value on the on-screen keyboard.
- **CHECK**: whether the form is complete; for a radiogram the group count
  and the check (`SET CK` sets the check from the text); it names the first
  field missing or invalid.
- **VIEW**: the form wrapped for reading on the air (the library's view).
- **SAVE**: writes the form as plain text to the card — this is also the
  "export as text" (a `.TXT` a Winlink message, BBS or card reader can use).
- **Read-aloud view** of a saved message, with **EDIT** and **DELETE**
  (a second touch confirms the delete).
- **Drafts survive a power cut**: while editing, the form is kept on the
  card as `RGDRAFT.TXT` / `ICSDRAFT.TXT`; tap the draft to resume it.

The message forms themselves are the library's (`shackbox_traffic.h`,
`sbx_ics213_*` / `sbx_rgram_*`); the app only edits fields, builds/views the
text, lists, saves, loads and deletes the card files, and keeps the draft.
The gui task is the only caller of the library; the remote task owns the
card. Every text is in English and Japanese.

## Files

New, all under `firmware/src/apps/messages/`:

- `msg_form.c/.h` — pure helpers (no screen, radio or library call): which
  kind a saved file is, its one-line list label, the draft file's
  build/parse (FIELD=value, newlines escaped), and the `MSGnnnnn.TXT` names.
- `msg_store.c/.h` — the SD card side on the remote task, with a small
  hand-off so the gui task asks for list/save/load/delete without touching
  the card. Makes `\SHACKBOX\MESSAGES` if missing (like XARA's folder).
- `messages_ui.c/.h` — the kit page (list, editor, reader, keyboard); the
  only caller of `shackbox_traffic.h`.
- `messages_app.c` — the `app_def`, the `kit_page` and the `msg` console
  word.

Supporting:

- `firmware/src/include/shackbox_traffic.h` — copied from the ffi crate, as
  the other FFI headers are (the firmware keeps a copy of each it uses).
- `firmware/src/tests/test_messages.c` — the PC test (below).
- `firmware/sim/scripts/app_messages.txt` — the simulator script.
- `firmware/src/sim/fake_modes.c` — a compact stand-in for the traffic FFI
  so the app runs in the simulator (the real forms are the library's).
- Registration (one commit, "Register MESSAGES"): `sd_paths.h`,
  `menu_nav.h/.c`, `menu_ui.c` (the `I_MESSAGES` icon: a form page with
  ruled lines), `app_tiles.c`, `apps/pages.mk`, `build.py`,
  `ui/lang/{apps.txt,en.txt,ja.txt}` (+ regenerated `str_id.h`, `str_en.c`,
  `str_en_base.c`), and `docs/MANUAL.md`.

## Kit calls, settings, memory

- **Kit calls added: none.** The app uses `kit_page` (build/update/closed/
  multi/back), `kit_note` and `app_kit_exit` (via the page's exit); it
  needs no tune/audio call (it never tunes). No new kit API.
- **Settings bytes added: none.** No `SETTINGS_MAP.md` bytes are used; the
  draft and the saved forms are the app's own card files.
- **Static memory (counted from the source, not measured on ARM):** about
  16.5 kB in `messages_ui.c` (`doc` 6144, `vbuf` 6144, `vpool` 4096, the
  field pairs and state) and about 9.4 kB in `msg_store.c` (`doc` 6144, the
  48-entry snapshot ~2.6 kB, the walk names ~0.6 kB). No new task, so no new
  stack; the card work is on the existing remote task, the screen on the
  gui task. The ARM RAM floor / stack depth were **not** measured here (no
  ARM toolchain; see below).

## Tests run (in this environment)

- `test_messages` (host): **124 checks, 0 failed** with shackbox-modes' PC
  build linked (the real library); it exercises the pure helpers and a
  round trip through `shackbox_traffic.h` (ICS-213 and radiogram built,
  their kind read back, a draft that holds a form faithfully), and asserts
  the transmit gate was never asked. Without the library it runs the pure
  helpers only (91 checks, 0 failed) and says the round trip did not run.
- `test_sim_apps --only MESSAGES`: **33 checks, 0 failed** (the app starts,
  `ui page` names it, nothing off screen, EXIT hands back, the script's
  screens are not blank). Full `test_sim_apps`: **468, 0 failed**.
- `test_menu_tiles`: **461, 0 failed** (its tile, section and own icon).
- `test_tx_paths`: **52574, 0 failed** (no transmit path added).
- `app_port.py`: pass (no driver/register use in the app).
- `test_sd_paths`: **195, 0 failed**. `test_build_apps`: **67, 0 failed**.
- `test_menu_nav`: **6711, 0 failed** (updated for the new mode: `MENU_DIGI_N`
  44 -> 45 and the MESSAGES back/section checks added — a legitimate bump
  for an added mode, no test weakened).
- `lang.py gen --check`: pass. Rust: `cargo fmt --check` and
  `cargo clippy --workspace --release -D warnings` pass; `cargo test -p
  emergency` (the ics213/radiogram logic) **83 passed, 0 failed**.
- Simulator screens looked at (480x272, 0 fit faults each): the list, the
  radiogram editor, the on-screen keyboard, the scrolled field list, the
  CHECK note, a new ICS-213.

## Checks that did NOT run here (and why)

- **The ARM build** (`python3 firmware/build.py`): `arm-none-eabi-gcc` is
  not available in this environment, so the ARM build, `MESSAGES.BIN`'s real
  size, `test_stack_depth`/`app_room`/`stage_mem` and the RAM floor were
  **not** measured. The app has no new task and modest static buffers, but
  this must be built on a machine with the ARM toolchain before release.
- **The simulator's card paths** (list of real files, LOAD, SAVE, DELETE on
  the card): the simulator builds its card image with `mkfs.fat` + mtools,
  which are not installable here, so the simulator ran **card-less** (the
  list shows "No card"). The editor, keyboard, CHECK and VIEW were seen;
  the card read/write/list/delete were exercised only by the host test's
  `msg_store`-independent logic and by code review, not on a simulated card.
- `cargo test --workspace --release` did not finish in the time budget (a
  large workspace; no Rust was changed by this item).
- Other host-test failures seen in the full `make test` run
  (`test_fat`, `test_transfer`, `test_replay`, `test_update`,
  `test_meter_draw`, `test_layout_mem`) are pre-existing and environmental:
  they need `mkfs.vfat`/mtools (absent) or run under AddressSanitizer; none
  link any file this item changed.

## Not done

- No radio test at all (no radio, no ARM build): nothing was run on an
  IC-705.
- The reader showing a real saved message, and SAVE/LOAD/DELETE against a
  real card, were not seen on the simulator (no mtools card image). The
  logic is tested on the host and by review.
- Station lookup (issue #130) is deliberately left out: a callsign in a form
  is plain text; no lookup of our own.

## Steps to test it on the radio (Transmit OFF throughout)

1. Build with the ARM toolchain (`cd firmware && python3 build.py --test`);
   confirm `MESSAGES.BIN` builds and `test_stack_depth` / the RAM floor
   pass. Copy `build/card/IC-705/APPS/MESSAGES.BIN` to the card, or
   `python3 tools/ic705_update.py "MESSAGES.BIN=APPS\MESSAGES.BIN"`.
2. MENU 2 > DIGITAL > MESSAGES. The tile has its own icon and is in the
   operator's-tools section; EXIT returns to DIGITAL.
3. New radiogram: type a number, precedence (e.g. R), station, place, time,
   date, the text, a signature; SET CK; CHECK (groups match the check);
   VIEW (reads correctly); SAVE. Confirm `\SHACKBOX\MESSAGES\MSG00001.TXT`
   is plain text you could read on the air.
4. New ICS-213: fill To, From, Subject, Date, Time, Message; CHECK; VIEW;
   SAVE.
5. From the list, open a saved message: the read-aloud view shows; EDIT
   opens the form; DELETE (a second touch) removes the file.
6. Start a form, change a field, then power the radio off and on; the draft
   is in the list and resumes where you left it.
7. Bad/edge cases: a huge or non-message `.TXT` in the folder (a plain
   label, no crash); a full or write-protected card (SAVE says so); no card
   (the editor still works, SAVE says "No card").
8. The USB console `msg` prints the saved count and card state; it never
   keys anything.
