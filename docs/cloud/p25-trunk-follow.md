# cloud/p25-trunk-follow

P25 Phase 1 trunk following wired into the scanner, receive only. Built on
a PC, NOT on a radio.

## Base branch

Based on `cloud/p25-trunk-2`, not `master`: that branch adds the receive-
range refusal to `crates/p25trunk` (the follower refuses a grant outside
the radio's receive ranges), which this task relies on. `master` has
`crates/p25trunk` with TSBK grant decoding and the trunk follower already;
`cloud/p25-trunk-2` is one commit ahead of it (the rx-range refusal and
the parser fuzz). The TSBK decoder and the follower are NOT duplicated
here; this task only adds the firmware side.

## What was built

The follower engine (`crates/p25trunk`: C4FM demod, NID/BCH, TSBK grants,
IDEN_UP channel->frequency, follow-and-hunt, encrypted skip, blocked and
out-of-range refusal) and its C interface (`sbx_p25t_*`,
`crates/shackbox-ffi/src/p25t_if.rs`, `include/shackbox_p25t.h`) already
existed. New in this branch, in `firmware/`:

- `firmware/src/app/p25_trunk.c` + `p25_trunk.h`: the P25 trunk-follow
  controller for the scanner.
  - **TRUNK.CSV reader** (`p25t_rd_*`), streamed a piece at a time like
    `scanner_file.c`: control channels (`CC,453.012500` in MHz, or Hz
    without a dot), a talkgroup allow/deny/priority list (`TG,1001`,
    `TG,1002,5`, `TG,1003,DENY`, `TG,1004,PRI,9`), an optional NAC
    (`NAC,293` hex), `UNLISTED,ON/OFF`, and the timers (`SET,HANG_MS,…`,
    `VOICE_MS`, `CC_LOST_MS`, `DWELL_MS`, each held within a range). Bad
    lines are skipped and counted with their line and reason (the first
    few kept); a comment or blank line is ignored; a too-long line is
    counted; a control channel in a cellular band (824-849 / 869-894 MHz)
    or outside the radio's receive ranges (via a `can_tune` callback) is
    refused and counted, never added; talkgroups are de-duplicated (a
    later line wins); the lists are bounded (8 control channels, 64
    talkgroups).
  - **The follower driver**: `p25_trunk_setup` installs the config into
    the follower through `sbx_p25t_*`; `p25_trunk_feed` passes the
    discriminator through; `p25_trunk_poll` runs the follower's timers and
    **routes every tune request through `radio_can_tune`** — a frequency
    the receiver cannot reach is skipped and counted (`refused`), never
    tuned; an accepted one is tuned in P25 mode and counted. The radio's
    receive ranges are given to the follower too (`p25_trunk_rx_range`),
    so it refuses an out-of-range grant itself; `radio_can_tune` is the
    final, authoritative gate. Nothing keys or transmits; no transmit
    setting is touched.
- `firmware/src/include/shackbox_p25t.h`: the FFI header mirrored into the
  firmware include tree (a byte copy of the crate's, as the other
  `shackbox_*.h` are).
- `firmware/docs/SCANNER.md`: a "P25 Phase 1 trunk following" section and
  code-table rows.

## What was tested

- `firmware/src/tests/test_p25_trunk.c` — **91 checks, 0 failed**, built
  and run with the firmware test harness' own flags
  (`-Dmemset=lib_memset …`, `-Iinclude -Iapp …`), the same way `make -C
  firmware/src test` builds it (added to the Makefile `TESTS` list). It
  uses a scriptable stand-in for `sbx_p25t_*` and a fake `radio_can_tune`
  so the driver's logic is deterministic. Covered:
  - the reader: a good file (control channels in MHz and Hz, talkgroups
    with priority and DENY and PRI, NAC in decimal and `0x` hex, UNLISTED,
    timers); de-duplication; eight bad-line reasons (unknown keyword, bad
    frequency, cellular control channel, out-of-range control channel, bad
    talkgroup, bad NAC, out-of-range timer, unknown setting) with the
    reasons recorded; a too-long line; the control-channel list full.
  - `p25_trunk_setup` mapping the config into the follower calls
    (control channels, talkgroups with priority/lockout, NAC, UNLISTED,
    timers) and the receive ranges installed after.
  - the tune gate: **grant -> tune -> return** (control, then a wanted
    voice grant, then back to control, all in P25 mode); **a refused
    (cellular) frequency skipped and counted** while the next is tuned;
    hunting the control list; stop blocking tunes; the discriminator feed
    and the voice-algid call passed through.
  - Proof the test fails without the change: it caught two real bugs
    while being written — a `split()` off-by-one on a comma with no
    trailing space (60 of 91 checks failed) and a frequency-unit bug
    where bare-Hz control channels were misread as MHz (3 checks failed) —
    both fixed, then 0 failed.

- `crates/p25trunk` (unchanged here, base `cloud/p25-trunk-2`): its own
  tests re-run green — **39 passed, 1 ignored** across `src/lib.rs` (5),
  `tests/demod.rs` (6 + 1 ignored), `tests/e2e.rs` (4), `tests/fec.rs`
  (3), `tests/fuzz.rs` (3), `tests/trunk.rs` (18). `tests/e2e.rs` is the
  end-to-end synthetic-TSBK-stream proof of the follower: a clear call
  followed and returned, an encrypted voice call left at once, an
  encrypted grant never tuned, the control channel lost and hunted — all
  from discriminator samples made by the crate's own C4FM/TSBK test
  encoder (`tests/common/mod.rs`, written separately from the decoder).
- The host static library built: `cargo build -p shackbox-ffi --release`
  finished clean; `nm` shows the 20 `sbx_p25t_*` symbols.

Checks NOT run: the full `make -C firmware/src test` suite (it fetches
FreeRTOS and LVGL over the network, not available quickly here) — only
`test_p25_trunk` was built and run, with the suite's exact flags; the ARM
build (`build.py`) and its RAM-margin / stack checks; `cargo clippy` and
the C ABI test over the whole workspace (no Rust was changed on this
branch). Nothing ran on a radio.

## What was NOT done (for the laptop / radio build)

- Wiring `p25_trunk.c` into `APP.BIN` (the Makefile `APP_SRC`), so it is
  compiled into the firmware; left out so the ARM build and its RAM/stack
  checks, which could not be run here, are not affected by an unreferenced
  module.
- A `TRUNK.CSV` path in `sd_paths` and the remote-task file load.
- The radio task feeding the discriminator and calling `p25_trunk_poll`,
  and a P25-mode receiver on the control/voice channels.
- The SCAN page's trunk mode and its screen, a console command, and the
  trunk settings (part of the settings pass).
- Any on-radio test: hearing a real control channel, following a real
  call, the 800 MHz option. P25 800 MHz is out of the IC-705's reach and
  is refused by `radio_can_tune`.
