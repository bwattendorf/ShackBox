# cloud/porting-receivers

Task (Bruce, beta.4 cloud): update `docs/PORTING.md` for two receivers (see
CLAUDE.md "Portability to other radios" / "two independent receivers"): which
firmware calls assume a single receiver, a proposed per-receiver interface, and
the IC-7110's known facts from public sources only. Describe, don't change
firmware. Docs only.

**Nothing here ran on a radio. No Icom file was read or downloaded.** The
IC-7110 facts come from `docs/RADIO_RESEARCH.md` (which cites Icom's own
published material); this branch added no new IC-7110 claims of its own.

Branch from `origin/b3-int`. Firmware read-only for the survey; no firmware,
site or CLAUDE.md file changed.

## Built

- `docs/PORTING.md`, new **section 4 "Two receivers"** (the old "Order for a
  real port" section renumbered to 5; its internal numeric references, which
  point to items in section 3's list, are unchanged):
  - **Two senses of "two receivers", flagged so they are not confused:**
    `docs/INTEGRATION.md` and `shackbox_rxmode.h` call the two heavy software
    *mode* decoders (WSPR and FT8) sharing one RAM work area "the two
    receivers" — a RAM-budget matter inside one radio. This section is about a
    second *physical* RF receiver (the IC-7110's headline feature; the IC-9700
    also has one). A rename would help when a port is written.
  - **What assumes a single receiver today** (read on `b3-int`), with
    file:line: the one global `struct radio_state radio`
    (`drivers/radio.h:40-67`) touched directly by ~120 `.c`/`.h` files; the
    single RSPI3 "radio task" that owns the chain (`radio.h:74-117`); the one
    SHARC demod chain and the single-stream audio tap
    (`drivers/scope_rx.h`, `app/main.c`'s `audio_sample` fan-out); the one
    FPGA scope/IQ stream (`drivers/fpga_link.h`); the one sub-CPU LMX2571 LO
    (`drivers/sublink.h`); one transmit frequency and no VFO B
    (`radio_tx_freq`, and `app/civ.c:250` "VFO B, A=B, exchange: not here");
    and the one-receiver UI.
  - **A proposed per-receiver shape** (sketch only, not to build until such a
    radio ships): make the receiver an object (`radio_rx(i)` / `RX_COUNT` from
    the board, with a `#define radio radio_rx(RX_MAIN)` shim so the ~120 sites
    keep working and a one-receiver board is unchanged); a receiver index
    through the control path; a tagged per-receiver audio tap and fan-out; two
    scope sources; the second-VFO UI; tx_guard still guarding the one transmit
    frequency; real CI-V VFO A/B. The modes (`crates/`) stay shared and
    receiver-agnostic.
  - **Cost note**: on a two-receiver radio this is a large, separate chunk on
    top of the section-3 layer; a first port can ship single-receiver
    (`RX_COUNT` 1) and add the second receiver later, since every ShackBox
    feature works on one receiver. Matches RADIO_RESEARCH.md's estimate.
- `docs/PORTING.md` small cross-references: the top status block notes this
  branch's addition; section 3 item 5 (radio control) points to section 4; the
  section-5 order note adds that a second physical receiver is a later chunk.

## Tested

- None to run: docs only, no code. Cited file:line references were checked by
  reading on `b3-int` (`drivers/radio.h`, `drivers/scope_rx.h`,
  `drivers/fpga_link.h`, `drivers/sublink.h`, `app/civ.c:250`); the ~120-file
  count of direct `radio.<field>` references is a grep measurement on `b3-int`,
  not exact.

## Not done

- No firmware change (not in scope): the per-receiver interface is described,
  not built.
- The IC-7110's demodulation path (FPGA vs DSP), CPU and head-to-RF-unit link
  are not public, so the second-demod-chain work cannot be sized beyond
  RADIO_RESEARCH.md's "no useful estimate yet". Wait for a shipping radio and a
  teardown.
