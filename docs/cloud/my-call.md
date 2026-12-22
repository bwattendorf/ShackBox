# cloud/my-call: one call for everything (DV follows My Station)

Built by a cloud session on 2026-12-22 with no radio. Host-tested on a PC
only; nothing ran on a radio and nothing transmits. Not merged into
master; Bruce's local session reviews and merges. firmware/ only (allowed
for this task).

## What was asked (CLAUDE.md, "two 'my call' fields")

Bruce's decision: ONE call for everything, DV included. SET > My Station's
call (`ft8_call`) is used by DV too while DV My Station's call (`my_call`,
byte 280, read by every DV mode) is empty or was never edited by hand — it
follows. Once the operator edits DV My Station, that call is DV's own until
cleared, then it follows again. The DV page shows which. An older file
whose DV call equals My Station's counts as following. Store the "own" flag
in a new settings byte. Nothing goes on the air from this change; DV
transmit stays behind tx_guard as before.

## What was built

One place decides it (`src/rtos/settings.c`); the DV mode files are
unchanged (they read `s.my_call`, which is now kept in step):

- `settings.h` byte **862 `dv_call_own`** (taken from the first of the two
  padding bytes at 862..863; `pad863` is the remaining one). 0 (every file
  before it, and a reset) = following; non-zero = the operator's own DV
  call. The struct size is unchanged (864), so no existing offset moved and
  no version bump was needed.
- `settings_dv_call_follow(s)`: while following, sets `my_call` to
  `ft8_call` when that is a DV call (1 to 8 characters; a DV call is at most
  8), else "". `settings_set` runs it, so `my_call` mirrors `ft8_call` after
  any change to either (console `ft8 call`, SET > My Station, the editor).
  A My Station call over 8 characters cannot be a DV call, so the DV call is
  then empty (DV transmit is refused as before).
- `settings_dv_call_migrate(s)`: at load (and when a saved copy is
  restored), classifies an older file (no byte 862, read 0): a `my_call`
  that looks like a real call (`dv_call_textlike`: 1 to 8 of A-Z 0-9 '/')
  and differs from the followed `ft8_call` was the operator's own DV call
  (`dv_call_own` := 1, kept); one equal to it, empty, or binary noise
  follows. The text-like guard keeps a 0xFF-filled or damaged field from
  being read as an own call.
- `menu_ui.c` MY_CALL (the DV My Station page): the row shows the call plus
  `(from My Station)` while following or `(own)` when the operator set one
  (new strings `MENU_MY_CALL_FROM_STATION`, `MENU_MY_CALL_OWN` in
  `ui/lang/en.txt`, regenerated into `str_id.h`/`str_en.c` with
  `tools/lang.py gen`). The editor starts empty while following, so a typed
  call becomes the operator's own and an empty entry keeps following; it
  sets `dv_call_own` from what is entered.

The flag is stored (not derived from the two calls matching) on purpose: an
operator may set a DV call of their own that happens to equal My Station's,
and it must stay fixed if My Station's call later changes.

## What was tested (host, `make -C src test` style, gcc)

- `src/tests/test_settings.c` `test_dv_call` (new, +55 checks; the whole
  file now **8108 checks, 0 failed**, was 8053): fresh card/empty My Station
  (following, both empty); follow (set My Station -> DV call matches; change
  My Station -> DV call follows); a My Station call over 8 characters ->
  no DV call; edit (own call kept, does not follow a later My Station
  change); an own call equal to My Station's stays own when My Station
  changes; save and reload keeps own (the stored flag, not re-derived);
  clear -> follows again; an own DV call with no My Station call kept; older
  files (no byte 862) with a distinct DV call -> own and kept, with an equal
  one -> following, with none -> following, and a full older file with byte
  862 as padding 0 and a distinct call -> own.
- The existing offset/version assertions were updated for the new field
  (`dv_call_own` at 862, `pad863` at 863, size still 864); the two tests
  that checked the old `pad862` padding now check `dv_call_own | pad863 == 0`
  for older files (they follow). All still pass.
- `tools/test_lang.py`: **64 checks, 0 failed** (the regenerated
  `str_id.h`/`str_en.c` are what `tools/lang.py gen` makes).
- `src/tests/test_startup_cw.c`: **255 checks, 0 failed** (it reads
  `my_call`/`ft8_call`; unaffected, confirmed).
- `app/menu_ui.c` compiled clean (no warnings) with the simulator's flags
  (`-fsyntax-only`), and every C source of the app (menu_ui.c, settings.c
  and the DV modes) compiled in the full simulator build.

## What was NOT tested

- No radio (no toolchain and no radio here): not run on the IC-705, and the
  DV My Station page's new row and editor were not seen on the screen or in
  the on-radio UI self-test. A cloud session cannot do this.
- The final ARM build was not run (no `arm-none-eabi-gcc` in this
  container), so RAM/stack were not re-measured; the change adds no RAM (one
  byte reused from padding) and no stack of note.
- The full simulator binary did not link here: it needs the Rust host
  library's `sbx_upd_*` (online-update) symbols, which were not built in
  this container. Every C object compiled, including the changed files; only
  the final link (an unrelated, pre-existing dependency) did not complete.
- The screenshot/UI-walk of the DV My Station page (nightly UI test) is for
  the laptop/radio.

## For the laptop at merge

- Byte 862 was free padding here; renumber `dv_call_own` if another branch
  took 862 since. Keep `test_settings` green (it checks every offset and the
  size).
- `menu_ui_tx_missing` still points a missing DV call to "SET > DV My
  Station"; with the follow rule the call can also come from My Station, so
  the wording could be revisited (left as-is to keep the change to one
  concern).
- Walk the DV My Station page on the radio: following shows My Station's
  call marked `(from My Station)`; entering a call marks it `(own)` and it
  stays through a My Station change; clearing it returns to following.
