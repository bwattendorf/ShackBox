# cloud/lib-ram-diet: trimming the ARM library's static RAM

Branch `cloud/lib-ram-diet`. Scope: `crates/` and `crates/shackbox-ffi/`
only (no `firmware/`), plus the measurement tool in `tools/`.

Goal: the ARM static library `libshackbox_modes.a` (target
`armv7a-none-eabihf`, the release profile `firmware/build.py` links) keeps
its `.bss` and `.data` in the radio's RAM; it had grown and was pushing the
firmware below its 32768-byte free-RAM floor. Cut at least 24 KB without
losing a feature.

**Result: 74,424 bytes cut** (1,534,288 → 1,459,864 B of `.bss + .data`),
by moving the WEFAX and NAVTEX module state out of statics into caller-lent
memory (the existing `work` pattern). Every `shackbox-ffi` test passes; a
new `tools/lib_ram.py` check caps the total.

All measurements: `llvm-nm --print-size` summing symbols of type `b`/`B`
(`.bss`) and `d`/`D` (`.data`); `r`/`R` (`.rodata`, i.e. `const` and
immutable `static` tables) is **not** counted, as it lives in the code image,
not the RAM the floor measures.

---

## (a) Where the RAM is, and the growth analysis

Totals, `.bss + .data` of `libshackbox_modes.a`, built at each commit with
`cargo build --release -p shackbox-ffi --target armv7a-none-eabihf`:

| commit | when | bss | data | bss+data |
|---|---|---|---|---|
| `f268ee3` (master at 2026-12-21 23:59 ET) | 2026-12-21 22:40 ET | 1,299,985 | 247,776 | **1,547,761** |
| `d91ff2e` (today's master) | 2026-12-22 09:42 ET | 1,290,632 | 243,656 | **1,534,288** |
| `cloud/lib-ram-diet` (this branch) | — | 1,228,384 | 231,480 | **1,459,864** |

**The growth between the two named commits is negative: the library
actually *shrank* 13,473 B** over that window. The only symbols that changed
are the Morse trainer's, which the `morse-lend` merge (2026-12-22 06:53 ET)
moved from statics to a 4-byte lent pointer:

| symbol | f268ee3 | d91ff2e | change |
|---|---|---|---|
| `morse_if::SCORER` | 4,225 | 0 | −4,225 |
| `morse_if::G` | 4,120 | 0 | −4,120 |
| `morse_if::FILE` | 3,076 | 0 | −3,076 |
| `morse_if::CHAPTERS` | 2,056 | 0 | −2,056 |
| (net, all symbols) | | | **−13,473** |

So the "~23 KB grew" in the task brief happened *before* `f268ee3` (it is
already in both commits); by today's master the `morse-lend` fix had clawed
13 KB back. No symbol grew between the two named commits, so there are no
"30 biggest growths" to list — the table above is the whole diff.

What matters for cutting is therefore the **biggest RAM consumers**, not the
(negative) recent deltas. Top of today's master, with notes on whether each
reaches the radio (`firmware/` links with `--gc-sections`, so a module with
no firmware caller is dropped and costs the radio nothing):

| bytes | kind | symbol | firmware callers | nature |
|---|---|---|---|---|
| 910,520 | bss | `rxmode_if::AREA` | yes | **already a shared union** for the big receivers (FT8/FT4/WSPR/JT65/JT9/VARA/detect/Olivia); one at a time. Leave. |
| 64,152 | data | `skim_if::ST` | none | CW skimmer; gc-dropped today |
| 63,872 | bss | `contest_if::G` | yes | contest **log — persistent**, not lent-safe |
| 62,256 | bss | `wefax_if::G` | none | WEFAX decoder/encoder — **cut here** |
| 42,136 | bss | `fdnet_if::ST` | yes | Field Day net log (already has a lent `*_in` path) |
| 38,752 | bss | `ardop_if::S` | yes | ARDOP — already placed in `.highram` by `app.ld`, off the heap floor |
| 34,840 | bss | `log_if::G` | yes | logbook — **persistent**, effectively always open |
| 31,096 | bss | `sstv_if::RX` | yes | legacy static beside the newer `sbx_sstv_rxw_*` lent path (mid-migration) |
| 29,760 | data | `lib.rs::G` (APRS switch) | yes | mutable state (non-zero via niches, not a const table) |
| 25,224 | data | `sat_if::S` | none | satellite slots; gc-dropped today |
| 21,740 | bss | `bbs_if::G` | yes | BBS mailbox — persistent |
| 20,572 | bss | `winlink_if::WORK` | none | gc-dropped today |
| 19,500 | data | `ascope_if::ST` | none | audio scope; gc-dropped today |
| 17,648 | bss | `axsw_if::G` | none | AX.25 switch; gc-dropped today |
| 12,176 | data | `navtex_if::ST` | yes | NAVTEX receiver — **cut here** |

The full per-symbol list for either build is reproducible with
`python3 tools/lib_ram.py --lib <path.a> --top 0`.

Two findings that steered the choice of targets:

* **`.data` here is mutable state, not const tables.** The big `.data`
  symbols (skim, sat, ascope, navtex, `lib.rs::G`) are module state whose
  bytes are non-zero only because of `None`/`EMPTY` niche representations,
  not because a read-only lookup table is embedded. Immutable `static`
  tables (CRC/RS/varicode/Golay tables, etc.) are already in `.rodata` and
  not in this total. So the "make tables `const`" lever yields nothing
  clean here; **the only real lever is lent memory**.
* **`rxmode_if::AREA` (910 KB) is already the shared-work-area pattern** the
  brief mentions, sized to the largest receiver, claimed/released one at a
  time. It is correct as is and was left untouched.

---

## (b) What was cut, and how

Two modules whose state is **ephemeral** (rebuilt when the page opens, so
safe to drop when it closes) and **one-at-a-time** were moved from a static
to caller-lent memory, following the exact `work` pattern already used by
`morse_if`, `sstv_if` and `fdnet_if`:

| module | static removed | now | cut |
|---|---|---|---|
| `wefax_if` (WEFAX) | `G` 62,256 B | `WORK` 4 B | **62,252 B** |
| `navtex_if` (NAVTEX) | `ST` 12,176 B | `WORK` 4 B | **12,172 B** |

Each gains `sbx_<m>_work_size()`, `sbx_<m>_work_init(mem, len)` and
`sbx_<m>_work_done()`; the state lives in the lent area while the page is
open. **Every existing C function keeps its name and signature** (the
module-level `WORK` pointer backs them, as in `morse_if`), so nothing that
already links these symbols fails to link. With no area lent, each call does
nothing and returns its "none" value (0, or −1 for `sbx_navtex_rx_init` /
`sbx_wefax` has no init); the pure helpers (`sbx_wefax_width`,
`sbx_navtex_shows`, `…_mandatory`, `…_subject_name`, `sbx_wefax_tx_seconds`)
work either way. No feature is removed.

Construction is in place (the brief's concern about big stack builds):
`navtex`'s work area is built by writing `rx = None` (no receiver built) and
a small empty sink; `wefax`'s decoder/encoder are written field-by-field
through the pointer, the same by-value build the old first-use `st()` did
(risk parity — see "Not done" for the one follow-up).

### Live-floor impact, honestly

* **NAVTEX has firmware callers**, so once the firmware lends it a work area
  (below) this genuinely frees **~12 KB** of normal `.bss` whenever the
  NAVTEX page is closed — a real rise in the idle free-RAM floor.
* **WEFAX has no firmware caller yet** (the page isn't wired), so
  `--gc-sections` already drops its static and it does not affect the
  *current* floor. Converting it now cuts the library metric by 62 KB and
  **future-proofs the WEFAX page**: when it is wired it will use lent heap
  and won't blow the floor. It merges cleanly with no firmware change.

The bulk of the current firmware-floor fix is the sibling tasks' job
(`cloud/ram-find` / `cloud/ram-rec`, the `rec.c` ~65 KB staging buffers on
the firmware `.bss` side). This branch is the library side plus a NAVTEX
live cut; see the recommendations for more wired migrations.

---

## (c) Tests

* **`crates/shackbox-ffi` tests pass**: `cargo test -p shackbox-ffi --lib`
  → 173 passed, 0 failed (includes the `abi_guard` float-in-signature scan
  and the header-vs-Rust scan, which cover the new `*_work_*` functions).
  The ARM library builds (`--target armv7a-none-eabihf --release`); host
  `cargo clippy -p shackbox-ffi --all-targets` is clean (0 warnings).
* **New per-module tests** (fail without the change — they exercise the lent
  path that did not exist before):
  * `wefax_if`: `with_no_work_area_every_call_does_nothing`,
    `work_init_refuses_a_second_area_and_small_or_null_memory`, and the
    existing round-trip test now lends a work area.
  * `navtex_if`: the same two new tests, and both message tests now lend.
* **RAM-cap check — `tools/lib_ram.py`** builds the ARM library, sums
  `.bss + .data`, prints the total and the biggest symbols, and exits
  non-zero above `DEFAULT_LIMIT` (1,475,000 B). Proof it catches a
  regression:
  * this branch's library: 1,459,864 B → **OK** (50,136 B headroom; exit 0)
  * `f268ee3` / today's-master library (1,547,761 / 1,534,288 B) → **FAIL**
    (exit 1) — the pre-lent totals are above the limit, so the check fails
    without this change.
* **`tools/test_lib_ram.py`** unit-tests the parser (counts only `.bss`/
  `.data`, excludes `.rodata`/code) and the fail-above-limit behaviour on
  fixture `nm` output — fast, no ARM build. `python3 tools/test_lib_ram.py`
  → 3 passed.

Only the checks above were run. Nothing was built or run on a radio (cloud
session, no hardware); nothing transmits and `tx_guard` is untouched.

---

## Firmware callers the laptop must move

Keeping the function names means **nothing fails to link**. To restore
NAVTEX function (and gain the 12 KB), the firmware must lend/return its work
area; WEFAX needs the same only when its page is wired.

* **NAVTEX — needed now** (`firmware/src/app/dig_rx.c`, the shared digital-RX
  driver; `navtex_rx.c` consumes the results):
  * When the NAVTEX mode starts (the `fresh` path around `dig_rx.c:126`,
    before `sbx_navtex_rx_init`), lend a work area:
    `sbx_navtex_work_init(buf, sbx_navtex_work_size())`, `buf` ~12 KB from
    the heap the dig task already uses while a page has it.
  * When the NAVTEX mode stops / the page closes, call
    `sbx_navtex_work_done()` and free `buf`.
  * Until this is added, NAVTEX decodes nothing (every call is a no-op); it
    does not crash and the build is unaffected.
  * Note: `sbx_navtex_rx_init` still builds the `Receiver` on the stack
    (~21 KB, as before — unchanged by this branch; `DIG_STACK_CHECK` already
    covers it). Only the *storage* moved to the lent area.
* **WEFAX — when the page is wired** (no caller today): around the WEFAX
  page's open/close, `sbx_wefax_work_init(buf, sbx_wefax_work_size())` (buf
  ~62 KB from the heap) and `sbx_wefax_work_done()`. The pure
  `sbx_wefax_width` / `sbx_wefax_tx_seconds` need no area.

---

## Not done / recommendations for more live-floor help

Library-only, independently-mergeable changes can only *remove* a static
(and cut the metric) for modules with **no firmware caller**, or for wired
modules whose function names stay (NAVTEX/WEFAX here). The remaining big
wired consumers need either a lockstep firmware change the laptop makes, or
are not lent-safe:

* **`sstv_if::RX` (31 KB) and `fdnet_if::ST` (42 KB)** already have the newer
  `*_rxw_*` / `*_in` lent paths; the firmware still calls the legacy static
  functions too (mid-migration). **Completing those migrations on the
  firmware side** (moving the remaining `sbx_sstv_rx_*` / `sbx_fdnet_*`
  callers to the `_in`/`rxw` forms, then deleting the legacy statics) frees
  ~31 KB + ~42 KB of live `.bss`. Left to the firmware team to avoid
  conflicting with their in-progress work. (fdnet's log is shared over the
  Field-Day session, so its work area must be held for the whole session,
  not just while the page is on screen.)
* **`ardop_if::S` (38 KB)** is already placed in `.highram` by
  `rtos/app.ld` (off the heap floor), with an `ASSERT` that the section is
  ≥ 0x4000. It can be converted to the same lent pattern, but that requires
  editing `app.ld` (drop the `.highram` placement + ASSERT) and
  `ardop_mem.c` — firmware work, and it would not change the floor (it is
  already off-heap). Not attempted here.
* **`contest_if::G`, `log_if::G`, `bbs_if::G`** hold persistent data (the
  contest/field-day log, the logbook, BBS mail) that must survive closing
  the page, so the lent-while-open pattern would lose data — not lent-safe.
* The 0-caller modules `skim`, `sat`, `winlink`, `ascope`, `axsw` can be
  converted the same clean way as WEFAX for further metric cuts +
  future-proofing when those pages are wired; skipped to keep this branch
  focused (one concern per commit, WEFAX already far exceeds the 24 KB
  target).
