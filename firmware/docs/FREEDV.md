# FreeDV: the FREEDV.BIN app

FreeDV 700D, 700E and 1600 digital voice (VA3BPF's Open705 #71) runs as
an app, `\IC-705\APPS\FREEDV.BIN`, not inside `APP.BIN`. Bruce decided
this on 2026-12-22. codec2 and its modems add about 435 KB, and `APP.BIN`
runs from RAM with only about 33 KB free against a floor of 32,768 bytes.
An app has the radio and the RAM to itself (docs/APPS.md).

## Starting it and going back

1. `build.py` puts `IC-705/APPS/FREEDV.BIN` on the card with the rest.
2. Open MENU > DIGITAL > APPS in ShackBox and touch **FreeDV**. The radio
   restarts into the app on the band and frequency ShackBox was on, in
   FreeDV, with the sub-mode last chosen (700D the first time).
3. The page shows the sub-mode, RX or TX, the frequency, SYNC, SNR, the
   call sign last heard (for 60 s), our call, and what the PTT will do.
   - **700D / 700E / 1600** choose the sub-mode. It is saved in ShackBox's
     settings (byte 864, as ShackBox's own FreeDV choice was), the one
     setting this app changes.
   - The main dial tunes in 10 Hz steps and the AF dial sets the volume.
   - USB console: `fdv [700D|700E|1600]`, and `gen_tx` (the bench unlock
     below).
4. **EXIT** stops the modem and goes back to ShackBox on the same band,
   frequency and mode, on the page it was started from (docs/APPS.md).

In `APP.BIN` itself FreeDV is not in the mode list, the FIL popup or
`voc fdv`, and `voc` says "FreeDV: not in this build (FREEDV.BIN, MENU >
DIGITAL > APPS)". `make FREEDV=1` still builds it into `APP.BIN` for
work at the desk. That `APP.BIN` is not a release build and is checked
for RAM like any other.

## Receive

The SHARC's FreeDV receiver (RX_FDV) sends the 8 kHz receive audio. The
app's modem task (`apps/freedv/fdv_run.c`, its own FreeRTOS task, which
declares `portTASK_USES_FLOATING_POINT` before it calls codec2) gives
those samples to codec2's FreeDV modem through `modes/fdv.c`, the same
code `APP.BIN` had. The decoded speech goes to the speaker.

## Transmit: locked until the bench check

The app has no transmit path of its own. A FreeDV transmission is the
operator's PTT (MIC, a Bluetooth headset, or the key line), which
`drivers/radio.c` asks `tx_guard` for. These are the same objects
`APP.BIN` is built from, so everything there applies here too:

- **Transmit OFF** (SET > Function, OFF at every power-on): the PTT is
  refused (TXG_TX_OFF).
- **FreeDV is bench-locked**: `GEN_TX_BENCH_FDV 0` in `app/gen_tx.h`.
  Until the FreeDV bench check in docs/TX_STATUS.md is done and that
  switch is set to 1, the PTT in FreeDV is refused (TXG_LOCKED) and the
  app only receives. The page says "TX locked (bench check first)".
- **A bench session**: `gen_tx unlock freedv` from the USB console (not
  the web, not saved, gone at power-off) opens it, as in `APP.BIN`. If
  it is locked again while transmitting, `radio.c` ends the transmission.
- **Max TX Power**, the band plan, the SWR trip and the time-out timer
  hold as in `APP.BIN`. The page shows the power ceiling the PTT will get.

Only while it transmits does the SHARC send the microphone's samples.
Only with those does the modem task give the SHARC modem audio
(`play_tx_put`) and hold the transmitter for the last frame
(`radio_tx_hold`). It does neither outside FreeDV or after EXIT.

Checked by:
- `tests/test_fdv_app.c`: refused with Transmit OFF or locked, nothing
  sent or held; unlocked, one modem sample per microphone sample, then
  let go after the last frame.
- `tools/test_tx_paths.py`: the app's sources name no keying, unlocking or
  transmit state, and only `run()` feeds or holds.
- `tests/test_fdv_tx.c`: the lock itself.
- `tools/test_task_fp.py`: the modem task's FPU declaration.

## Build

- `FREEDV_SRC` in `src/Makefile`: the app, the kit, `modes/fdv*.c` and
  codec2. The link adds newlib's `libm` and a 1 MB FreeRTOS heap
  (`apps/freedv/fdv_kit.c`). 700D's modem takes about 220 KB of it.
- The image check (`app_room.py`, `stack_depth.py` on `fdv_task`) fails
  the build if the app does not fit or its stack is short. Six codec2
  functions size a frame at run time (variable-length arrays, `FDV_VLA`
  in `src/Makefile`) and cannot be bounded that way, so 16 KB of the
  task's 32 KB must be left over rather than the usual 2 KB. On the radio,
  `fdv` on the console shows the least stack the task has had free; check
  it in each sub-mode, receiving and transmitting.
- `tools/fdv_absent.py` fails an `APP.BIN` built without `FREEDV=1` if
  any codec2 or FreeDV symbol is in it.

## codec2 (LGPL-2.1)

FREEDV.BIN links **codec2** 1.3.0 ([drowe67/codec2](https://github.com/drowe67/codec2),
tag 1.3.0, unmodified), by David Rowe and contributors, licensed under
the **GNU Lesser General Public License, version 2.1**. codec2 is the one
LGPL part of ShackBox. `src/Makefile` fetches it into
`src/third_party/codec2/` at build time. It is never committed and never
copied into ShackBox's files, and its source is not read for ShackBox
work. Because ShackBox's full source is public, anyone can rebuild
FREEDV.BIN against their own or a changed codec2 (`make` in `src/`,
build target `build/apps/FREEDV.BIN`) and put it on the card. See
firmware/NOTICE.md and docs/PROVENANCE.md.
