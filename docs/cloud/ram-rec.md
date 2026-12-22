# cloud/ram-rec: lend the RECORD page's card-staging buffers from the heap

Built by a cloud session on 2026-12-22 with no radio, for the task of
reclaiming the ~64 KB of static RAM that `app/rec.c`'s card-staging buffers
hold in `.bss` all the time but only use while a recording or an instant
replay is being written. The candidate was found by `cloud/ram-find`
(`docs/cloud/ram-find.md` on that branch). `firmware/` was allowed for this
task only. Nothing transmits; `tx_guard`, the FPGA link and the watchdog
were not touched.

## What was built

`app/rec.c` had three static card-staging buffers, all owned by the remote
(card) task:

- `block[65536]` — a part of the WAV file, filled from the audio ring (a
  recording) or the replay source (a save) and written to the card.
- `first[512]` — the file's first sector, kept so its header's lengths can
  be patched in at the end.
- `sector[512]` — a scratch sector.

`block` + `first` (66,048 B) are touched **only** while a recording or a
save is being written, so they are now bundled into one heap allocation:

```c
struct rec_stage { uint8_t block[65536] ...; uint8_t first[512] ...; };
static struct rec_stage *stage;         /* lent while recording or saving, else 0 */
```

- `stage_take()` takes it from the FreeRTOS heap (`heap_room()` first, so a
  job with no room is refused with `E_NOMEM` instead of the malloc-failed
  hook stopping the program). Called once a recording (`start()`) or a save
  (`save_begin()`) begins, before the card is touched, and held across the
  card task's turns until the session ends.
- `stage_free()` (idempotent) gives it back on **every** way out:
  - `stop()` success;
  - `abandon()` (card full, a write error in `put_block()`, `finish()`'s
    `fat_stream_end` error, nothing heard, switched off while saving);
  - `save_done()` — the single choke point for every save ending — **only
    when `!st.recording`**, because a save asked while recording is refused
    there (`st.recording` is set) without having taken the block, so it must
    not free the one the recording holds (recording and saving are mutually
    exclusive owners: `start()` refuses while `saving`, `save_begin()`
    refuses while `st.recording`);
  - `start()`'s three early-return failure paths after the take
    (`sdp_write_dir`, no names left, the empty file not made);
  - `rec_poll()`'s "card gone while recording" branch.

The 256 KB recording audio **`ring_buf`** was left alone, as the task and
`ram-find` require: it is written by the radio task's per-sample callback
(`rec_sample`), so freeing it under a write in flight would corrupt memory.

`sector[512]` was **left in `.bss`** (not lent). `length_of()` reads a
file's WAV header with it during `look()`, which runs on `REC_LOOK` (the
page listing its files) when nothing is being recorded, so it is not tied
to a record/save session and cannot be taken/given on that boundary. It is
only 512 B; lending it too would need `length_of()` to carry its own
buffer, a separate change with its own stack-depth check.

## RAM line, before and after (measured)

ARM build with **arm-none-eabi-gcc 13.2.1** (the toolchain available in the
cloud), current-master Rust library
(`cargo build --release -p shackbox-ffi --target armv7a-none-eabihf`), then
`tools/ram_margin.py` on `build/app/APP.elf`:

| | `.bss` free below the MMU table in the 6 MB |
|---|---|
| before (master) | 27,756 B |
| after            | 93,732 B |
| **delta**        | **+65,976 B** |

(The before figure of 27,756 B matches `cloud/ram-find`'s measured
master baseline exactly.)

Caveat on the absolute figures (same as `ram-find`): this build used
arm-none-eabi-gcc 13.2.1, not the radio's pinned
`gcc-arm-none-eabi-9-2020-q2-update`, so the absolute numbers differ from
the real build's (GCC 13 emits larger code; with this cloud toolchain the
master baseline is already under `RAM_MARGIN` 32768, and the change takes it
well over). The **delta of +65,976 B is the portable result** — it is a
`.bss`-location change (block+first out of `.bss`, now from the heap)
measured before and after with the same compiler, so it carries over to the
radio's build. The ~68 B shortfall from the raw 66,044 B of buffers removed
is `.bss` section rounding under `-fdata-sections`/`--gc-sections`.

The lent `struct rec_stage` is 66,048 B, taken only during a recording or
save. The heap (`HEAP_BYTES` = 1 MB: 320 KB in `.bss` + 704 KB in BOOT.BIN's
unused gap) is sized for the largest page, and `heap_room()` refuses the job
(`E_NOMEM`, nothing lent) if there is not the room at the moment — so the
change never makes the radio stop; at worst a recording is refused when the
heap is short. Whether 64 KB is free during a real recording on the radio is
the remaining radio check (see below).

## What was tested

Host tests built with the host `gcc` and the counted-heap mock
(`tests/host/rtos.h`: `host_heap_used` / `host_heap_blocks`). `mkfs.vfat` /
`fsck.fat` (dosfstools) drive a real FAT image in RAM.

- `tests/test_recfile.c`: **309 checks, 0 failed** (was 230; **+79 new
  checks**). A new `test_heap()` drives every way out of a recording and a
  save, with injected card errors, and after each one checks the heap is
  back to where it started (`host_heap_blocks` to baseline — the leak
  check) and the file is byte-identical (`holds`/`holds8k`, as before):
  - recording: success, nothing heard (abandon), a card write error naming
    the file (`finish()` → abandon, `fail_entry()` injects it), switched off
    (`rec_flush` → stop), the card gone mid-recording, and no heap room
    (refused `E_NOMEM`, nothing lent);
  - the block is **UP** (`host_heap_used > base`, `host_heap_blocks ==
    base + 1`) while a recording or save is on — the check that fails
    against the old `.bss` buffers (which allocate nothing);
  - a save asked **while recording** is refused `E_BUSY` and the
    recording's block is **not** freed under it (`host_heap_blocks` stays
    `base + 1`), the key check for the `save_done` guard;
  - `rec_save`: short (one turn), long (lent across turns), nothing to save
    (`E_EMPTY`), a card write error (abandon), no heap room (`E_NOMEM`),
    switched off mid-save, and the card gone mid-save.
  - `test_not_freed` also now checks the block is given back on the
    `E_NOTFREED` stop-success path (a card error on the free step, file
    kept).

  **Proof the test fails without the change:** the same new `test_recfile.c`
  built against the original `app/rec.c` (via `git show HEAD:…`) gives
  **309 checks, 20 failed**; the first failure is
  `tests/test_recfile.c:746: failed: host_heap_used > h0` (the block is not
  lent, so the heap does not grow while recording), followed by the
  `host_heap_blocks == base + 1` checks and the `E_NOMEM` refusal checks
  (the old code records regardless of heap room).

- `tests/test_replay.c` (instant replay's store and its `rec_save` path,
  includes `rec.c`): **31085 checks, 0 failed** — the replay save still
  writes a byte-identical 8 kHz WAV that reads back (tone at 0.01 dB).

- ARM compile of `rec.o`: clean, no new warnings (`-Wall -Wextra`).
- ARM link of `APP.elf` and the RAM line above.

### Not tested

- **Not on a radio** (cloud session, no hardware). The remaining radio
  checks: that a recording and an instant-replay save still work and the
  files play back; that the ~64 KB lend succeeds during a real recording
  (the RECORD page open, Wi-Fi/other tasks live) rather than being refused
  for want of heap; and the brown-out/long-recording behaviour.
- The full host suite was not run to completion here (it needs the modes
  library build and the Python tool checks). The two tests that include
  `rec.c` — `test_recfile` and `test_replay` — were built and run and pass;
  no other test includes `rec.c`.
- `tools/stack_depth.py` fails the full `APP.BIN` build in this cloud
  toolchain on an unbounded LVGL redraw recursion
  (`refr_obj → lv_obj_redraw → refr_obj`), identically before and after this
  change — a pre-existing analyzer limitation with GCC 13, unrelated to
  `rec.c`. The `APP.elf` links and the RAM line above was read from it.
