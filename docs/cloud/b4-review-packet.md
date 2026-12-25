# b4-review-packet — safety review of the PACKET monitor

Branch `cloud/b4-review-packet`, from `origin/beta4`. This is a **report
only**: it changes no firmware, library, test or guard. It reviews
`origin/cloud/b4-packet` (last commit `5abf4893`, 6 commits ahead of
`beta4`): a receive-only 1200/9600 packet monitor card app, `PACKET.BIN`.

The branch under review is **not empty** (6 commits of real work), so the
review went ahead.

## Verdict

**PACKET.BIN has no transmit path.** Every keying path is listed below with
its guard. Nothing in `tx_guard`, the SWR trip, PA protection, the power
cap, the band plan, the watchdog, Transmit-OFF-at-power-on, `RAM_MARGIN` or
any stack margin was changed by the branch. No safety test was weakened.

## What was reviewed

Full diff `origin/beta4..origin/cloud/b4-packet` (32 files). The app's C
(`firmware/src/apps/packet/packet_app.c`, `packet_ui.c`, `packet_rx.c`,
`packet_mon.c`), the receive library (`crates/shackbox-ffi/src/pktmon_if.rs`
and the two firmware headers), the registration edits, the simulator
fixtures, the language strings, and the one changed test and the one new
test.

## Every way it can transmit, and its guard

The app defines no `gen_tx` mode, never calls the transmit gate, and names
no transmit symbol. The paths that *could* key a radio, and why each is
blocked:

| Path | In PACKET? | Guard |
|---|---|---|
| A `gen_tx` transmit mode of the app's own | none defined | there is nothing to arm or key |
| `radio_tx_ask` / `tx_guard_may_key` / `gen_tx_arm`/`_start` | never called | not present in any packet `.c` file (verified by `test_tx_paths.py`, which scans every file) |
| Mic / PTT, or any other source, while the page is open | **refused** | `pkt_rx_want(1)` → `voc_link_listen(&listener)` → `tx_guard_set_rx_page(1)`; `tx_guard` then refuses **every** source (mic, FT8, VOX, BT, console …) in every mode with `TXG_RX_PAGE` |
| The transmitting AX.25 terminal (`sbx_axsw_*`) | **not linked** | `firmware/src/apps/pages.mk` links PACKET.BIN from `packet_app/ui/rx/mon.c` + `kit_disc.c` only; the `axsw` switch is never compiled in. The app's C calls only `sbx_pktmon_*` and `sbx_g3ruh_*` (decoders) |
| The decode library itself | receive only | `pktmon_if.rs` exports only `init/clear/push/read/available/counts`; its one `Modulator` use is inside `#[cfg(test)]` |
| Console `packet` command | receive only | prints status counters; no keying |
| UI keys (MON, LINKS, BAUD, FLT, CLR, EXIT) | receive only | view toggles, a decode-rate toggle, a display filter, a RAM clear; `tune_here()` tunes the **receiver** (`kit_rx_tune`), never transmit |

### The receive-only latch, in detail

`voc_link_listen()` (unchanged, in `beta4`) orders the latch safely:

- set a listener → `tx_guard_set_rx_page(1)` **first**, then the listener;
- clear it → the listener gone **first**, then `tx_guard_set_rx_page(0)`.

So keying is refused before the monitor starts listening and stays refused
until after it stops. `pkt_rx_want(0)` (on `packet_ui_closed`) releases it.
This is the same mechanism POCSAG, AIS and dPMR already use.

## Checklist (from the review brief)

- **Transmit OFF at power-on** — unchanged. The branch touches no power-on
  path; power-on default lives in `tx_guard`/`app/main.c`, not in the diff.
- **Power limit / SWR trip / PA protection / band plan / watchdog** —
  unchanged. No `tx_guard.*`, `radio.c`, `gen_tx*`, `settings.*` or driver
  file appears in the diff.
- **Time limits, channel-busy check, operator identification, bench lock** —
  **not applicable**: there is no transmit path in this app, so there is
  nothing to time, gate on a busy channel, identify, or bench-lock. (If the
  transmitting terminal is built later, the author's note says it would key
  through a `gen_tx` FREQ mode on `TXG_SRC_BBS`, bench-locked by
  `GEN_TX_BENCH_BBS`, with `pkt_csma` channel access — the shape
  `app/pkt_link.c` already uses. That is future work, not in this branch.)
- **Every changed safety test** — **none changed or weakened.**
  `test_tx_paths.py`, `test_app_port.py` and the `tx_guard` tests are
  untouched. The only test edits are: `test_menu_nav.c` (purely additive — a
  `P_PACKET` back-navigation check and the menu count `44→45`), and a new
  `test_packet_mon.c` (monitor-model logic). Neither removes, skips or
  weakens a safety assertion.

## Checks run in this review (independently, same container)

These are the static-analysis / host checks that do **not** need the ARM
toolchain or a radio; I ran them against `origin/cloud/b4-packet` in a
worktree and they reproduce the author's claims:

- `firmware/tools/test_tx_paths.py` → **52574 checks, 0 failed.** This scans
  every firmware `.c` file (the packet files included — confirmed they are
  in its `rglob("*.c")` set, not excluded) and fails if any non-allowlisted
  file names a keying symbol. Its passing with the packet files present is
  the proof that PACKET adds no transmit path.
- `firmware/tools/test_app_port.py` → **48 checks, 0 failed.** The app names
  no driver, register, FPGA word, RAM address, transmit switch or power
  limit; no `app_port_known.txt` line was needed for PACKET.
- Structural checks by reading: `pages.mk` links no transmitter into
  PACKET.BIN; `pktmon_if.rs` exports only receive functions; the
  registration edits (`menu_nav.c`, `app_tiles.c`, `build.py`,
  `sd_paths.h`) are additive; the user-facing note reads
  `PKT_LEGAL = "Receive only; transmit is refused here."`

## Checks that did NOT run here (so, not asserted)

- **The ARM build** (`python3 firmware/build.py`) — no `arm-none-eabi-gcc`
  in this container, so PACKET.BIN was not built for the target and its
  RAM/flash/stack were not measured.
- **The host C tests** that need the ARM toolchain / `mkfs.vfat` / the
  AddressSanitizer runtime — including `test_packet_mon` — could not be
  built or run here. I read `test_packet_mon.c` and `test_menu_nav.c`
  instead and confirmed they are genuine and additive; I did not execute
  them.
- **No radio.** Nothing was tried on an IC-705. The transmit-safety verdict
  does not depend on these: it rests on the static structure (no transmit
  symbol, no transmitter linked) plus the Python guard tests that did run.

## One non-safety observation (not a defect in transmit safety)

On EXIT, `packet_ui_closed()` releases the discriminator listener but does
not restore the receiver's saved `was_hz`/`was_mode` (they are recorded in
`tune_here()` and never used). With `keep_tune = 1` the kit may restore the
prior tune itself; if it does not, the radio would stay on the discriminator
after EXIT. This is receive-side only — it cannot cause a transmission — so
it is outside this review's scope; flagging it only so the radio test (step
6 in the author's plan: "EXIT returns to where it was") actually checks it.

## Bottom line

`cloud/b4-packet` is a clean receive-only addition. It introduces no
transmit path, relies on the existing, unchanged `TXG_RX_PAGE` latch while
its page is open, changes no transmit guard, and weakens no safety test. The
transmit-bearing terminal the item's title also mentions (`axsw`) was
deliberately left unbuilt and unlinked; the library exists on the branch but
PACKET.BIN cannot reach it.
