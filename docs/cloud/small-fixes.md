# cloud/small-fixes

Task (cloud session): five small radio-found fixes (a)-(e), one commit
each with a failing-first test.

## Finding: all five were already fixed in the int21 merge (current master)

This session's prompt was written against an earlier CLAUDE.md snapshot.
By the time the branch was cut, every one of the five bugs had already
been fixed on `master` in the "Firmware merge int21 ... crash fixes" commit
(`1d9a747`, an ancestor of the current master `d91ff2e`), and each fix
already carries a dedicated regression test that
fails without it. There was therefore no code to change: making a change
would mean reverting correct code or weakening an existing test, which the
repo rules forbid. No firmware source was modified on this branch.

Each item below gives: where the fix lives now, and the test that guards
it, with the result of running that test on current master and the result
after temporarily reverting the fix (to prove the test is failing-first).
The reverts were local only; the working tree was restored and `git diff`
is empty.

Host tests were built and run with the host `gcc` (Ubuntu 13.3.0) using the
Makefile's `TEST_CFLAGS`. `test_dsp_files` needs `mkfs.vfat` (dosfstools),
which was installed for this run.

### (a) KEY SPEED range: radio_ui / console `keyer` vs cw_key

Was: KEY SPEED went 6..48 WPM but `cw_key` accepted only 5..40, so SEND
was refused at 41..48 WPM.

Now one range, 6..48, everywhere:
- `firmware/src/drivers/cw_key.h:41-42` — `CW_KEY_WPM_MIN 6`, `CW_KEY_WPM_MAX 48`
  (comment: "stock's 6..48 WPM; the library keys 5..60"). `cw_key_send`
  (`drivers/cw_key.c:37,58`) and `cw_key_wpm_clamp` (`cw_key.h:74`) use these.
- `firmware/src/app/radio_ui.c:666` clamps KEY SPEED with `cw_key_wpm_clamp`;
  the level bar at `:629` uses 6..48.
- `firmware/src/app/ui_cmd.c:513` — console `keyer wpm N` accepts
  `v >= CW_KEY_WPM_MIN && v <= CW_KEY_WPM_MAX`.

Test: `tests/test_cw_key.c:422` `every_key_speed()` sends at every WPM
6..48 (each must give `TXG_OK`), and 5 and 49 must give `TXG_LOCKED`; it
also checks `cw_key_wpm_clamp` stays in 6..48.
- master: `test_cw_key  9050 checks, 0 failed`.
- with `CW_KEY_WPM_MAX` reverted to 40: "SEND refused at 41..48 WPM",
  `test_cw_key  8458 checks, 42 failed`.

### (b) SET > Function > FPGA: "FPGATEST.BIN is not on the card" after a USB put

Was: FPGATEST.BIN put over USB after start was reported missing until a
restart, because the card was listed only once at start.

Now the card is looked at again when the FPGA item is picked:
- `firmware/src/app/dsp_files.c:97` `dsp_files_look()` (any task asks for a
  re-look) and `:102` `dsp_files_poll()` (the remote task re-reads the card
  with `fat_find_in`), feeding `dsp_files_ours_present()`.
- `firmware/src/app/menu_ui.c:1941` picking `F_FPGA` calls `fpga_look_for(F_FPGA)`;
  `fpga_say` (`:2696`) then builds its prompt from `dsp_files_ours_present()`
  (the freshly-looked value). The look path carries the exact 2026-12-19
  bug comment.
- `firmware/src/app/fpga_choice.c` is pure logic taking the present-flag as
  a parameter.

Tests: `tests/test_dsp_files.c` (the look-again scenario, lines ~100-113:
present only after `dsp_files_look` + `dsp_files_poll`) and
`tests/test_fpga_choice.c` (the decision table).
- master: `test_dsp_files  37 checks, 0 failed`; `test_fpga_choice  372 checks, 0 failed`.
- with `dsp_files_poll` made a no-op: `test_dsp_files  37 checks, 3 failed`.

### (c) console `tx on 31` answered "transmitting, 31 s" (keyed 30)

Was: the seconds echoed to the user were the asked value, not radio.c's
30 s cap.

Now the answer prints the clamped value:
- `firmware/src/remote/dsp_cmd.c:766-767` prints `tx_guard_ask_s(TXG_SRC_ASKED, sec)`
  and appends " (the most)" when it was clamped.
- `firmware/src/drivers/tx_guard.c:879` `tx_guard_ask_s` returns
  `min(sec, tx_guard_ask_max(src))`.

Test: `tests/test_tx_guard.c:3147` `ask_seconds()` — `tx_guard_ask_s(ASKED,31)==30`,
and a full sweep of every source and 1..400 s against `tx_guard_ask_max`.
- master: `test_tx_guard  19955 checks, 0 failed`.
- with `tx_guard_ask_s` reverted to `return sec`: `19955 checks, 11170 failed`.

### (d) `bt found` printed the device name as "1"

Was: `bt_found_text` used `%-8s`, which lib.c's `format()` does not
support; it dropped the pad, shifting every later argument one position, so
the search-mode number ("0+1"/"1"/"0") landed where the name should be.

Now:
- `firmware/src/drivers/bt_frames.c:209` `bt_found_text` uses `%8s` (right-
  padded, which `format()` does support); a comment records why `%-8s`
  cannot be used.
- `firmware/src/app/bt_cmd.c:138` formats each `bt found` row through it.

Test: `tests/test_bt_frames.c:305-312` checks the name, class, kind and
search field land in the right places.
- master: `test_bt_frames  385 checks, 0 failed`.
- with `%-8s` reintroduced: `test_bt_frames  385 checks, 3 failed`.

### (e) KEYER page showed "TX refused" while the message was going out

Was: a SEND that was already going out (or a second tap, press+click) left
the TX line reading "a message still going out, or KEY SPEED outside...".

Now handled at the engine level, so the line keeps the first send's
"sending":
- `firmware/src/app/kmem.c:85` `remember()` — a `TXG_LOCKED` answer while
  `cw_key_busy()` and the last answer was `TXG_OK` does not overwrite the
  remembered answer; `kmem_tx_why()` (`:126`) reports `TXG_OK` while the
  keyer is busy.
- `firmware/src/app/kmem_ui.c:69,361` the SEND/RETURN keys register
  `LV_EVENT_CLICKED` only (one event per tap, not press+click); `:267`
  leaves the first tap's state on a second tap.

Test: `tests/test_kmem.c` (lines ~296-377): `kmem_tx_why()` stays `TXG_OK`
while a send is going out, and a second SEND while the first is pending is
refused (`TXG_LOCKED`, lines ~200-203) without changing the line.
- master: `test_kmem  211 checks, 0 failed`.
- with the `remember()` guard forced to always overwrite:
  `test_kmem.c:345: kmem_tx_why() is 3 (0x3), not 0 (0)`,
  `test_kmem  211 checks, 1 failed`.

## What was built
Nothing. No firmware change was needed; all five fixes are already on
master with failing-first tests.

## What was tested
Ran on current master (`origin/master`, d91ff2e; fixes from int21 1d9a747), host gcc:
- `test_cw_key  9050 checks, 0 failed`
- `test_dsp_files  37 checks, 0 failed`
- `test_fpga_choice  372 checks, 0 failed`
- `test_tx_guard  19955 checks, 0 failed`
- `test_bt_frames  385 checks, 0 failed`
- `test_kmem  211 checks, 0 failed`
- `test_console  50 checks, 0 failed`

Failing-first proof (temporary local reverts, restored; tree clean after):
each fix's test failed when its fix was reverted, as listed per item above.

## What was not done / not verified
- No code commit was made (no bug remained); the parent can discard this
  branch after reading this report, or keep it for the record.
- The console `keyer wpm` command (a) and the KEYER page's transient
  `menu_ui_note` (e) have no *direct* unit test of their own; their
  behaviour is governed by the shared `CW_KEY_WPM_MIN/MAX` constants and by
  the engine-level `kmem.c` logic, both of which are tested. No new test was
  added for these because any such test would pass on current master (not
  failing-first) and the repo rules forbid tests that merely assert chosen
  constants.
- Nothing was run on a radio (cloud session, no hardware). All results are
  host-test results only.
- Nothing transmits; `tx_guard` was not changed or bypassed.
