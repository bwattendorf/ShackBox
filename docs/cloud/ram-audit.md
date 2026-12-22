# RAM audit — static RAM map of APP.BIN (cloud/ram-audit)

READ-ONLY report. No code was changed; the only file written is this one.
This is the broad map of what sits in the radio's RAM and where room could
come from; the near-term update-RAM shortfall is a separate branch
(cloud/update-ram) and is not touched here.

**The numbers below are from a REAL ARM build**, not estimates. Built
2026-12-22 from master `d91ff2e` on x86-64 Linux:

- Rust modes library: `cargo build --release -p shackbox-ffi
  --target armv7a-none-eabihf` → `libshackbox_modes.a`.
- Firmware: `make -C firmware/src all` with the pinned ARM toolchain
  (gcc-arm-none-eabi 9-2020-q2-update, same as build.py) and
  `SBX_MODES_LIB` pointed at that `.a`. This links the real
  `firmware/src/build/app/APP.elf` (APP.BIN = 2,713,192 bytes).
- Sizes read with `arm-none-eabi-size -A`, `nm --print-size` and
  `objdump -t` on `APP.elf` (the final linked image, `--gc-sections`
  applied, so dead statics are already gone). Symbols attributed to their
  source by grepping the definitions.

So every size is what the linker actually places; the disposition column
is this session's reading of the code and is the part to sanity-check.

---

## The one thing to understand first: RAM is four separate regions

`rtos/app.ld` splits RAM into four regions. **Only the first is scarce.** A
buffer's region decides how much reclaiming it actually helps, so the table
lists it for every symbol.

| Region | Range | Length | Used | Free | What lives there |
|---|---|---:|---:|---:|---|
| **RAM** (tight) | 0x20100000 | 6.00 MB | 6,258,620 | **32,836 (32 KB)** | `.text` + `.data` + `.bss` + MMU table |
| LOW (.lowram) | 0x20010200 | 982,528 | 978,432 | 4,096 | DMA-fillable buffers |
| BOOTGAP (.bootgap) | 0x20750000 | 720,896 | 720,896 | 0 | bulk of the FreeRTOS heap |
| HIGH (.highram) | 0x209D1000 | 94,208 | 83,808 | 10,400 | buffers filled before read |

Section sizes in `APP.elf` (real build):

```
.text      2,617,284   (code; RAM region)
.bss       3,529,048   (RAM region)
.data         95,904   (RAM region)
.mmu_table    16,384   (RAM region, required by TTBR0)
.lowram      978,432   (LOW region)
.bootgap     720,896   (BOOTGAP region)
.highram      83,808   (HIGH region)
```

**The 32 KB margin is in the RAM region only** (this is what
`tools/ram_margin.py` prints and what a merge eats). Freeing a `.bss`/`.data`
byte buys that margin 1:1. Freeing a `.lowram`, `.bootgap` or `.highram`
byte frees real RAM but does **not** help the 32 KB margin — it helps the
other regions (XARA/apps, the heap, the DMA pool), which matter for their
own reasons.

The FreeRTOS heap is ~1 MB split across two regions: `low` (327,680 bytes,
in `.bss`, so inside the tight region) + `gap` (720,896 bytes, in
`.bootgap`). Total 1,048,576 — the "1048576 total, 720896 in the BOOT gap"
Bruce saw on the radio. The heap is the *pool things are lent from*, not a
reclaim target; but note 320 KB of it currently sits in the tight region.

---

## Top 30 static-RAM users (real linked image)

Disposition codes:
**HEAP** = lend from the heap only while its page/feature is active (the
established `page_mem_take` / rxmode-claim pattern) · **BOOT** = load-time
only, reusable after start · **TUNE** = resize to measured peak · **FLASH**
= move const data to `.rodata`/flash · **POOL** = it *is* a shared pool, not
a user · **KEEP** = resident by design / required.

| # | Bytes | KB | Region | Symbol | Module | Disposition |
|--:|------:|---:|---|---|---|---|
| 1 | 910,520 | 889 | .bss | `rxmode_if::AREA` | shackbox-modes shared RX scratch (FT8/FT4/WSPR/VARA/JT65/JT9/Olivia/detect) | **HEAP** — biggest single lever |
| 2 | 720,896 | 704 | .bootgap | `gap` | FreeRTOS heap, BOOT-gap part (`rtos/heap.c`) | POOL |
| 3 | 524,288 | 512 | .lowram | `fpga_data` | FPGA bitstream load buffer (`app/dsp_files.c`) | **BOOT** |
| 4 | 524,288 | 512 | .bss | `ring` | FT8/WSPR 16 s audio ring (`app/ft8_rx.c`, shared by `wspr_rx`) | **HEAP** (writer rework) |
| 5 | 327,680 | 320 | .bss | `low` | FreeRTOS heap, low part (`rtos/heap.c`) | POOL (relocate out of tight region) |
| 6 | 262,144 | 256 | .lowram | `prog_data` | DSP program (DSPPROG) load buffer (`app/dsp_files.c`) | **BOOT** |
| 7 | 262,144 | 256 | .bss | `work_mem_int` | LVGL internal heap pool (`LV_MEM_SIZE`, `lv_mem_core_builtin.c`) | **TUNE** |
| 8 | 262,144 | 256 | .bss | `ring_buf` | voice-record ring, 8 s (`app/rec.c`) | **HEAP** (while recording) |
| 9 | 153,600 | 150 | .lowram | `wf_px` | scope waterfall pixels (`ui/scope.c`) | KEEP (LOW region) |
| 10 | 153,600 | 150 | .bss | `spec_px` | scope spectrum pixels (`ui/scope.c`) | KEEP / TUNE (sized to `MAXR`) |
| 11 | 65,536 | 64 | .bss | `ring` | voice-memory playback ring (`drivers/play_tx.c`) | **HEAP** (while playing) |
| 12 | 65,536 | 64 | .bss | `block` | record write block (`app/rec.c`) | **HEAP** (while recording) |
| 13 | 59,664 | 58 | .bss | `dv_area` | DV shared union — DMR/YSF/P25/NXDN/M17/D-STAR (`modes/dv_area.h`) | **HEAP** (while a DV mode runs) |
| 14 | 38,752 | 38 | .highram | `ardop_if::S` | shackbox-modes ARDOP session | KEEP (already moved to HIGH) |
| 15 | 38,400 | 38 | .lowram | `draw_buffer` | LVGL frame draw buffer (`gui/lv_port.c`) | KEEP (LOW region, display needs it) |
| 16 | 32,768 | 32 | .bss | `tx_bufs` | web console output, 2 browsers (`wifi/web.c`) | **HEAP** (while web client up) |
| 17 | 32,768 | 32 | .bss | `tx_buf` | TCP stream TX (`wifi/netcon.c`) | **HEAP** (while connection open) |
| 18 | 32,768 | 32 | .bss | `ring` | APRS AFSK audio ring (`app/aprs_rx.c`) | **HEAP** (while APRS page open) |
| 19 | 32,768 | 32 | .bss | `ring` | SSTV audio ring (`app/sstv_rx.c`) | **HEAP** (while SSTV page open) |
| 20 | 32,768 | 32 | .bss | `ring` | scope audio ring (`drivers/scope_rx.c`) | KEEP (feeds the always-on scope) |
| 21 | 32,768 | 32 | .bss | `audio_r` | web streaming audio, right (`wifi/web.c`) | **HEAP** (while web audio up) |
| 22 | 32,768 | 32 | .bss | `audio` | web streaming audio, left (`wifi/web.c`) | **HEAP** (while web audio up) |
| 23 | 29,760 | 29 | .data | `shackbox_modes::G` (top-level) | shackbox-modes top-level globals | FLASH where const; else HEAP |
| 24 | 28,896 | 28 | .bss | `conns` | web connection table (`wifi/web.c`) | **HEAP** (while web up) |
| 25 | 23,200 | 23 | .bss | `list` | recording file list (`app/rec.c`) | **HEAP** (while REC page open) |
| 26 | 20,572 | 20 | .bss | `winlink_if::WORK` | shackbox-modes Winlink work | **HEAP** (while Winlink active) |
| 27 | 17,676 | 17 | .bss | `list` | NAVTEX message list (`app/navtex_rx.c`) | **HEAP** (while NAVTEX page open) |
| 28 | 17,648 | 17 | .bss | `axsw_if::G` | shackbox-modes AX.25 switch (BBS/packet) | **HEAP** (while packet/BBS active) |
| 29 | 16,392 | 16 | .bss | `ring_rx` | Network Terminal RX ring (`app/voc_cmd.c`) | **HEAP** (while NT active) |
| 30 | 16,392 | 16 | .bss | `ring_mic` | Network Terminal mic ring (`app/voc_cmd.c`) | **HEAP** (while NT active) |

Just past the cut (for context): two `.highram` rings 16,384 each
(`app/ardop.c` rx_ring, `app/dig_rx.c`), `vbuf` 16,384 (`fs/fat.c`
read-back), `scope_dv` 16,384 (`drivers/scope_rx.c`), `lba` 16,384
(`app/ids.c`), then a long tail of 4–12 KB per-mode `*_if` statics in the
Rust library (navtex/dpmr/acars/pocsag/audio/tonesq/sat, in `.data`/`.bss`).

---

## What is already lent (don't double-count)

The library `.a` on its own holds ~1.50 MB of `_if` statics, but most never
reach `APP.elf`: the firmware already lends them from the heap via each
mode's `*_work_size()` + a `take`/`give` callback (the pskrep/emg/SSTV
pattern, `page_mem.h`). `--gc-sections` then drops the unused static. So the
resident Rust statics in the real image are just: `rxmode_if::AREA` (the big
shared scratch), `ardop_if::S` (moved to HIGH on purpose), the top-level
`G`, and a handful of small `_if` globals. The lend pattern is working; the
table above is what is **left** resident.

---

## How much is recoverable — honestly

Recovery splits by region, and the sums do **not** simply add, because
lending just moves a buffer into the shared ~1 MB heap: two buffers that are
live at the same time still both need room in the heap. So the real question
per buffer is "is it live at the same time as the other big ones?"

### Tier 1 — the structural win (tight RAM region): ~1.4–1.75 MB
`rxmode_if::AREA` (889 KB) and the FT8/WSPR `ring` (512 KB) are the two
giants in the tight region, and both are used **only while one weak-signal
RX mode is open** (and only one such mode runs at a time). Together they are
1.40 MB of `.bss`. They cannot both be lent into *today's* 1 MB heap at once
(1.40 MB > 1.00 MB). The clean fix is the architecture the boot-heap /
lib-ram-diet / update-ram work is already heading toward:

1. Move the **whole** heap out of the tight region — the `low` part
   (320 KB, Tier-1 bonus) into `.bootgap` and/or into the `.lowram`
   load-time buffers freed after boot (Tier 3). 
2. Then lend `AREA` and the FT8 ring from that out-of-region heap while a
   weak-signal page is open.

Net effect on the 32 KB margin: up to **≈1.43 MB** (AREA + ring leave
`.bss`) **+ 320 KB** (`low` heap part leaves `.bss`) ≈ **1.75 MB of tight
RAM** reclaimed. This is the decisive lever, but it is a real refactor, not
an edit: the FT8-ring and scope-ring writers run every sample and must be
reworked to "armed only while the page is open" (see `app/audio_ui.c`, which
deliberately keeps its own ring static for exactly this reason), and the
heap must be proven big enough for the active mode plus whatever else that
mode's page allocates.

### Tier 2 — incremental heap-lending (tight region): ~150–350 KB
Feature buffers still resident in `.bss`/`.data` that could join the
existing lend pattern, listed with their rough group totals:

- recording: `ring_buf` 256 KB + `block` 64 KB + `list` 23 KB = **343 KB**
- Wi-Fi/web: `tx_bufs` + `audio` + `audio_r` + `conns` + `rx_bufs` ≈ **130 KB**
- DV union `dv_area` **58 KB**; play_tx ring **64 KB**
- NAVTEX/APRS/SSTV per-page rings **~82 KB**
- Network Terminal rings **32 KB**; `winlink_if::WORK` 20 KB; `axsw_if::G` 18 KB

Only a fraction is reclaimable *net*, because several (Wi-Fi/web, recording)
can be live at the same time as an RX mode, so they need their own heap room
concurrently. A safe, low-risk subset — the ones that never run alongside a
weak-signal RX page (NAVTEX, APRS, SSTV, DV, NT, Winlink, packet) — is on
the order of **150–250 KB** and fits easily in the existing heap.

### Tier 3 — load-time buffers after boot (LOW region): ~768 KB
`fpga_data` (512 KB) + `prog_data` (256 KB) in `.lowram` exist only to load
the FPGA bitstream and the DSP program at start-up; after boot they sit idle
in the nearly-full 960 KB LOW region. Reusing them after boot (as a heap
arena, as XARA's lent RAM, or to relocate the heap's `low` part out of the
tight region — see Tier 1) recovers **~768 KB of RAM**. It does not directly
grow the 32 KB margin, but it is the natural home for the relocated heap that
*does*. CLAUDE.md already flags "the 512 KB FPGA image buffer once a radio
test shows it unused after start" — this confirms it from the map, and adds
the 256 KB DSP-program buffer.

### Tier 4 — tune / flash: ~30–260 KB, higher risk
- `work_mem_int` (LVGL pool) 256 KB: shrink to LVGL's measured high-water
  mark (instrument `lv_mem_monitor`); risky — too small stalls the UI.
- `spec_px`/`wf_px` (scope, 300 KB total) are sized to `UI_SCOPE_ROWS_MAX`;
  if the real max rows is smaller, trim `MAXR`.
- Top-level `shackbox_modes::G` (`.data`, 29 KB) and the small `*_if`
  `.data` globals: the genuinely const parts belong in `.rodata`/flash.
  Small wins, but `.data` is in the tight region so every KB counts.

### Headline
From a real build: the tight 32 KB margin can realistically grow by
**~1.5–1.75 MB** with the structural heap-relocation + AREA/FT8-ring lend
(the large, already-planned effort), plus **~150–250 KB** of low-risk
incremental lends available much sooner. Separately, **~768 KB** of
load-time `.lowram` is reusable after boot (the natural place to put the
relocated heap). None of this is a quick edit; the big numbers are a
refactor with a sample-rate-writer rework and a heap-capacity proof.

---

## Suggested order for the laptop (not done here)

1. **Measure peaks first** (read-only on the radio): FreeRTOS heap
   high-water with each big page open; LVGL `lv_mem_monitor` peak. These
   decide how big the relocated heap must be and whether `work_mem_int` can
   shrink.
2. **Tier 3**: confirm `fpga_data`/`prog_data` are untouched after boot
   (they already carry `.lowram`); free/repurpose them, giving the heap a
   home outside the tight region.
3. **Tier 1**: relocate the heap `low` part out of `.bss`, then make
   `rxmode_if::AREA` caller-lent (the claim API already exists — pass a heap
   block in) and lend the FT8/WSPR ring, with the writer armed only while
   the page is open.
4. **Tier 2**: fold the never-concurrent-with-RX feature buffers (NAVTEX,
   APRS, SSTV, DV, NT, Winlink, packet, web) into `page_mem_take`.
5. Keep `tools/ram_margin.py` as the gate; every step should show the margin
   growing.

---

## Appendix — commands and exact figures

```
cargo build --release -p shackbox-ffi --target armv7a-none-eabihf
PATH=<arm-gcc>/bin:$PATH SBX_MODES_LIB=.../libshackbox_modes.a \
    make -C firmware/src -j all
arm-none-eabi-size -A firmware/src/build/app/APP.elf
arm-none-eabi-nm --print-size --radix=d firmware/src/build/app/APP.elf
arm-none-eabi-objdump -t firmware/src/build/app/APP.elf
python3 firmware/tools/ram_margin.py <nm> .../APP.elf 32768
```

- APP.BIN 2,713,192 bytes; APP.elf tight-region use 6,258,620 of 6,291,456;
  **free 32,836 bytes (32.0 KB)** below the MMU table at 0x206fc000.
- Heap total 1,048,576 = `low` 327,680 (`.bss`) + `gap` 720,896 (`.bootgap`).
- Sum of all `.bss`+`.data`+`.lowram`+`.bootgap`+`.highram` symbols:
  5,424,080 bytes (matches the section totals, so nothing is unaccounted).
- Library `.a` alone: 117 `.bss`/`.data` symbols totalling 1,534,288 bytes;
  most are gc'd or lent and never resident in APP.elf (see "already lent").

Build: real. Dispositions: this session's code reading — confirm on the
radio before acting. Nothing was changed and no PR was opened.
