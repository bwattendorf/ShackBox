# cloud/ram-find: free static RAM in the firmware's 6 MB

Built by a cloud session on 2026-12-22 with no radio, for the task "find
at least 8 KB of static RAM that can be freed or lent" so the firmware's
RAM line (`tools/ram_margin.py`: `.bss` end to the MMU table in the 6 MB,
`src/Makefile` `RAM_MARGIN` 32768) keeps its margin while the SHARC,
cross-mode, HamClock and bug-fix branches each eat into it. `firmware/`
was allowed for this task only. Nothing transmits; `tx_guard`, the FPGA
link and the watchdog were not touched.

## What was built

### refcal: lend `coarse()`'s FFT scratch from the heap (12 KB)

`app/refcal.c` is the reference-oscillator calibration (a rare, on-demand
run against WWV/CHU). Its FFT scratch — `fre[NFFT]`, `fim[NFFT]`,
`power[NFFT]`, 3 x 1024 floats = **12,288 bytes** — sat in `.bss` all the
time. They are touched only by `coarse()`, which runs on the `refcal`
task between `rings_take()` and `rings_give()` (the IQ ring was already
lent from the heap the same way). So the change bundles them into
`struct rings`: they are taken from the heap when a run or a measurement
starts and given back when it ends, resident only then.

The lend already has `heap_room()` guarding it and the `HEAP_NO_ROOM`
refusal path; the struct just grew by 12 KB, well inside the heap sized
for the largest page.

## RAM line, before and after (measured)

From an ARM build (`make build/app/APP.BIN`, then `ram_margin.py` on the
`.elf`), library `cargo build --release -p shackbox-ffi
--target armv7a-none-eabihf`:

| | `.bss` free below the MMU table |
|---|---|
| before (master) | 27,756 B |
| after            | 40,012 B |
| **delta**        | **+12,256 B** |

Caveat on the absolute figures: this build used `arm-none-eabi-gcc 13.2`
(the only toolchain available in the cloud) and the current-master Rust
library, not the radio's pinned `gcc-arm-none-eabi-9-2020-q2-update`, so
the absolute numbers differ from the real build's (GCC 13 emits larger
code). The **delta of +12,256 B is the portable result** — it is a
`.bss`-location change measured before and after with the same compiler,
so it carries over to the radio's build. (With this cloud toolchain the
baseline was already under `RAM_MARGIN`; the change takes it back over.)

## What was tested

- `tests/test_refcal.c` (host, `gcc`): **28 checks, 0 failed**. Added two
  checks on top of the existing ring lend/leak checks:
  1. a size check that the FFT scratch now rides in the lent block
     (`sizeof(struct rings) >= 2*RING*2 + 3*NFFT*4`) — **it fails without
     the change** (verified by building the new test against the original
     `refcal.c`: `test_refcal.c:47: failed ... 1 failed`);
  2. a drive of `fft()` + the power spectrum through the heap-backed
     `fre`/`fim`/`power` macros (a complex carrier at bin B peaks at
     bin B after the forward FFT), with the heap back to where it was
     after `rings_give()` — proving the arrays work through the heap
     pointer and leak nothing across take/use/give/reopen.
- ARM compile of `refcal.o`: clean, no new warnings (`-Wall -Wextra`).
- ARM link of `APP.elf` and the RAM line above.

### Not tested

- Not on a radio (cloud session, no hardware). The calibration itself
  (tuning, the DSP's IQ, `collect()`) is unchanged and was not re-run; a
  radio check that `refcal` still measures a carrier and reports a trim is
  the remaining step.
- The full host suite was not run to completion here (it is long and
  needs the host library); only `test_refcal` was run, and it is the only
  test that includes `refcal.c`, so no other test is affected by the
  change.

## Candidates found but NOT done, with sizes

Regular `.bss` (counts toward the RAM line), left for a careful change
and a radio test:

- **`app/rec.c` `block` + `first` + `sector` ~66,560 B (65 KB).** The
  RECORD page's card-staging buffers, touched only by the remote (card)
  task: `block` is filled from the audio ring and written to the card
  during a recording or an instant-replay save. A clean lend (take on
  recording/save start, free on stop) is possible and would be the single
  biggest win, but it has several exit paths — `stop()`, `abandon()` (card
  full / write error), and the separate `rec_save` flow (success and
  failure) — each of which must free it, so it deserves its own change
  with a leak test over every path and a radio check. The recording audio
  **ring** (`ring_buf`, 262,144 B) in the same file is NOT a candidate:
  it is written by the radio task's per-sample callback (see below).
- **`app/ids.c` `lba` + `cache` ~20,480 B.** The DMR ID database's
  cluster→LBA map and sector cache, live whenever a DV lookup runs; not
  cleanly tied to one page open/close, so lending needs a known "no
  lookups now" point the firmware does not have today.
- **`app/call_log.c` `list` 23,200 B.** The live RX-history list, kept
  current as calls arrive from the decoders; not page-local. (The file
  block it serialises to is already lent from the heap — this `list` is
  the data itself.)
- **`app/navtex_rx.c` `list` + `file_buf` ~22,284 B.** The decoded NAVTEX
  message list, shared by the dig/gui/remote tasks under critical
  sections and kept across page open/close; lending it would need an
  ownership/lifetime change, not a simple take/give.

Deliberately left alone (not safe or not in the measured 6 MB):

- **Audio-feed rings:** `app/ft8_rx.c` `ring` 524,288 B (shared with
  WSPR), `app/rec.c` `ring_buf` 262,144 B, `app/sstv_rx.c` /
  `app/aprs_rx.c` `ring` 32,768 B each, `app/voc_cmd.c` `ring_rx` /
  `ring_mic` 16,392 B each, `app/hell_rx.c` / `app/autoid_rx.c` `ring`
  16,384 B each. Each is written by the radio task's per-sample callback.
  The firmware deliberately keeps these in `.bss` (see the comment at
  `app/audio_ui.c`: "freed under it, a write in flight would land in
  whatever the heap gave out next"), so they are not safe to lend without
  a producer/consumer handshake the code does not have.
- **`ui/scope.c` `spec_px` 153,600 B, `hist3d` 12,012 B.** The band
  scope's spectrum pixels and 3-D history: the main screen's scope is
  drawn all the time, so these are not page-local. (`wf_px`, the
  waterfall, is already in the `.lowram` section.)
- **`app/dsp_files.c` `fpga_data` 512 KB and `prog_data` 256 KB.** Already
  in the `.lowram` section (RAM under the program, outside the 6 MB), so
  moving or lending them would not change the RAM line. They are also on
  the FPGA/DSP start path.

## How to reproduce the RAM line

```
cargo build --release -p shackbox-ffi --target armv7a-none-eabihf
cd firmware/src
make build/app/APP.BIN \
  SBX_MODES_LIB=<repo>/target/armv7a-none-eabihf/release/libshackbox_modes.a
# or, to read it without the margin gate failing the build:
python3 ../tools/ram_margin.py arm-none-eabi-nm build/app/APP.elf 32768
```
