# rc1-03: greyed keys and stale words

Job 03 of `docs/cloud/RC1_JOBS.md`, branch `cloud/rc1-03-greyed-keys` from
`cloud/b4-rc-next`. No ARM build, no radio and no `mkfs.vfat` in the cloud,
so the checks below are the host tests, the guard scripts and the PC
simulator's full compile+link; the card writes, the beep sound and the
on-radio feel are radio checks.

## What is built

### Greyed keys now wired

- **SET > Function > Screen Capture** (was greyed, "the console's
  screenshots only"). Saves the current 480x272 screen to
  `\SHACKBOX\PICTURE\SCRNnnnn.BMP`, a 24-bit top-down Windows bitmap
  (`nnnn` the next after the highest there).
  - `app/capture_bmp.c` / `.h` (pure): the BMP header, the RGB565 -> B,G,R
    row, and the `SCRNnnnn.BMP` name/number.
  - `app/capture.c` / `.h` (card glue, mirrors `rec.c`): the remote task
    reads the frame buffer and streams the file 64 KB at a time, so the
    whole screen is never held in the heap. Never keys or touches transmit.
  - `menu_ui.c`: the row is no longer greyed; a touch asks the capture and
    shows the saved name (or the error). `main.c` and `sim/sim_main.c` poll
    it.

- **SET > Others > Clone** (was greyed). Saves this radio's settings to the
  card with `settings_copy_save` (the same file SET > SD Card > Save copy
  writes), so another radio can Load copy them. Never keys, never changes
  the running radio.

- **SET > Others > Reset** (was greyed). `settings_reset` (new in
  `rtos/settings.c`) puts every setting back to its fresh-install default.
  It is **asked twice** (the first touch says what it erases; a second
  within 5 s confirms), **never turns Transmit on** (`tx_enable` forced
  OFF, and it is 0 in the defaults too), keeps the start count, and leaves
  the memories, logs and card files alone.

- **Microphone V/M key** (was "not yet"). Toggles the radio between the
  operator's own VFO and a stored memory channel, receive side only (it
  tunes through `radio_request`, never keys).
  - `app/vm_core.c` / `.h` (pure): the toggle state machine.
  - `radio_ui.c` `key_mic_vm`: picks the memory (the one last recalled if
    it still holds a channel, else the lowest non-empty one), checks it can
    be tuned, and shows "Memory N" / "VFO" (or "no memory channels"). It
    uses only `memory_get` and `radio_request`, so it does not touch the
    memory storage (job 01 owns that) or the VFO model. The MEMORY page
    stays the way to pick a particular channel.

Two of the six greyed items are **deferred** (see "Not done").

### Stale words fixed (docs only, no code)

- `docs/MANUAL.md`: MONITOR and RTTY's TPF are live on this branch
  (`dsp/mon.c`, `dsp/tpf.c`), not "no audio path yet"; MONITOR is the
  transmit monitor level, heard while transmitting.
- `docs/RELEASE_CHECKLIST.md`: the pinned `FPGATEST.BIN` is the fixed2
  build `32ef3025...a13a` (`release.FPGATEST_SHA256` = the firmware's
  `TXG_RELEASE_FPGA_SHA256`), not VA3BPF's original `64aeef0a...` (that
  ships only as the spare `FPGA/VA3BPF.BIN`); the release-notes line now
  says Max TX Power defaults to 100 % and the pinned FPGA transmits
  without the TEST FPGA question.
- `docs/PRESETS.md`: a preset page and editor now exist in the firmware
  (`app/preset.c`, `app/preset_ui.c`; job 09 finishes them); the power
  ceiling defaults to 100 %.
- `firmware/docs/WINLINK.md`: `GEN_TX_BENCH_ARDOP` is 1 for the release
  candidate (keys behind Transmit ON and the ARDOP locks, bench check on
  the air still to do), not 0/"refused".
- `docs/TX_READINESS.md`: a dated update note; the build power cap and Max
  TX Power default are 100 % (B2, B3); `TX_AUDIO_ARM_ENABLED` is 1 (B5),
  `GEN_TX_BENCH_*` and `DV_TX_BENCH_*` are all 1 (B6, B7); the app dead
  path, Auto TX minutes and the CW macro buffer (A1-A3) are fixed on this
  branch.
- `docs/IDEAS.md` (Stock parity), `firmware/docs/SETTINGS_MAP.md`
  (`pad_j03`: job 03 uses no settings bytes), `app/others_ui.h` header.

### Settings bytes

Job 03 uses **none** of its four bytes (`pad_j03`, 980..983): screen
capture, Clone, Reset and V/M need no saved setting. The bytes stay
reserved and 0 (`test_settings` `test_job_block` still passes).

## Test results (counts)

Run in the cloud (host gcc + python/node guards):

- `test_capture` — 112 checks, 0 failed (the BMP header, the RGB565 row
  with padding, the name/number round-trip).
- `test_vm` — 22 checks, 0 failed (VFO -> memory -> VFO, the channel
  remembered, nothing done with no memory).
- Guards, 0 failed each: `test_tx_paths` (81351 — capture, vm_core and the
  wired keys name no transmit entry point), `test_sd_paths` (254),
  `test_relink` (23), `test_menu_tiles` (639), `test_ui_open` (15),
  `test_lang` (3533), `test_tr_choice` (282), `test_stack_depth` (190),
  `test_format_subset` (3129), `test_start_order` (24), `test_gui_task`
  (19), `test_settings_bytes` (300), `lang gen --check` (1).
- The **PC simulator** (`make sim`) builds and links the whole APP with
  the new files (`capture.c`, `capture_bmp.c`, `vm_core.c`, the `menu_ui.c`,
  `others_ui.c`, `settings.c`, `radio_ui.c`, `main.c`, `sim_main.c`
  changes), 0 errors.

Could not run in the cloud (no `mkfs.vfat` for a FAT card image): the full
`make test` suite's card-image tests, including `test_settings`. The new
`test_settings` `test_reset` (defaults restored, Transmit OFF, start count
kept, defaults persist over a restart) **compiles** here but runs on the
laptop.

## Not done (deferred, still greyed)

- **CALL key** (`radio_ui.c` `key_call`, still "not yet"). A stock CALL key
  recalls a per-band *call channel* the operator has set. That needs a
  persistent store (a small card file, e.g. `\SHACKBOX\CONFIG\CALLCH.BIN`,
  freq + mode per band) and a "write the current VFO as the call channel"
  gesture (hold CALL). Both the card file and the recall are radio glue
  that the cloud cannot verify (no `mkfs.vfat`, no radio), and a built-in
  table of calling frequencies would be region-dependent and arbitrary, so
  CALL was left greyed. Plan for the laptop: a `callch` pure record
  encode/decode (host-tested), a card file like the others, and the recall
  through `radio_request`; receive only.

- **SET > Function > Beep Level** (`F_BEEP`, still greyed "no beep sound is
  made"). A key beep would play a short tone on the speaker through the
  receive-audio DSP play line (`play_tx` / `morse_play`), which the Morse
  trainer and instant replay already share, and it would hook the key/touch
  input so a press beeps. That line is the radio task's, the sound cannot
  be heard in the cloud, and the input hook changes behaviour across the
  whole UI; none of it is verifiable here, so Beep was left greyed rather
  than shipped half-built. Plan for the laptop: a pure beep-PCM generator
  (sine with short rise/fall, amplitude from a 0..10 level; host-tested), a
  request flag the radio task plays when the line is free, the level in
  `pad_j03` (default 0 = off), and `on_key` beeping; bench-check the sound.

## What must be seen on the radio

- Screen Capture: touch it, then read `\SHACKBOX\PICTURE\SCRNnnnn.BMP` on a
  PC (it opens as a normal 480x272 bitmap, colours right, next number each
  time); check it while a heavy page is open (the 64 KB streaming, heap).
- Clone: it writes the settings copy; Load copy on a second radio makes it
  a twin; Transmit stays OFF after Load copy.
- Reset: the first touch shows the warning, a second within 5 s resets;
  after a restart the defaults are there and **Transmit is OFF**; memories,
  logs and card files are untouched.
- V/M: on the VFO it recalls a memory (note "Memory N"); again, back to the
  VFO (note "VFO"); with no memory channels it says so and tunes nothing.

## What the merge needs

- The laptop ARM build and the full `make test` (with `mkfs.vfat`),
  including `test_settings` `test_reset`.
- No settings-byte renumbering: job 03 uses none.
- Two new card apps/files? No — no new card files; Screen Capture writes
  BMPs into the existing `\SHACKBOX\PICTURE` folder.
- New screen strings were added through `lang.py` (English and Japanese);
  the generated `str_id.h`, `str_en.c`, `lang/str_en_base.c` are committed.
