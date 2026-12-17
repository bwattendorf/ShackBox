# cloud/fd-net: Field Day networked logging (library)

**Superseded by `cloud/fd-net-clean`; do not merge this branch.** Its
history carries C test binaries (about 13 MB each) committed by
mistake; the clean branch has the same work as one commit on the
current master, tested there.

Built by a cloud session on 2026-12-17 with no radio, from the Ideas
list's Field Day item ("networked logging over Wi-Fi so every station in
the tent shares one log and one dupe list, and a running points tally").
PC-tested only; no Wi-Fi code (the firmware carries the bytes). Not
merged into master; Bruce's local session reviews and merges.

## What was built

- `crates/fdnet` (no_std, no allocation; uses `logbook::band` for band
  names):
  - `Log<N>`: the shared log seen by one node (station 1..255): each
    node's own numbered entries, kept only in order; contacts (time,
    kHz, mode group, call, class, section) and voids (strike out any
    node's entry); dupe rule ARRL Field Day's (call + band + mode group;
    the earliest by time, node, number counts, so every node decides the
    same); `tally()` (counting contacts, dupes, struck out, points: phone
    1, CW and digital 2, by mode), `is_dupe()` for the entry screen.
    Up to 16 nodes.
  - `wire`: ENTRY, STATUS and REQUEST messages ("FD", version, type,
    sender, body, CRC-16), strict parsing, and `handle()`: an ENTRY is
    taken if it is the next of its node; a STATUS showing entries this
    node lacks gets a REQUEST to its sender (up to 32 at a time); a
    REQUEST to this node is answered with ENTRYs.
- `crates/shackbox-ffi`: `src/fdnet_if.rs`, `include/shackbox_fdnet.h`
  (`sbx_fdnet_init/log/void/status/receive/is_dupe/tally/entry`, a send
  callback; one log of 1024 entries, 42 kB static; integers and pointers
  only; both files in the `abi_guard` test), `c/test_fdnet.c`. Named
  `sbx_fdnet_` so as not to mix with the contest crate's `sbx_fd_`
  scoring functions (power multiplier, bonuses), which the screen uses
  with this tally's points.

## Tests that ran (all pass)

- `cargo test --workspace --release` (master f85936d plus this branch):
  128 test binaries, 767 passed, 0 failed, 21 ignored.
- `cargo clippy --workspace --all-targets`: no warnings.
- `cargo build --release -p shackbox-ffi --target armv7a-none-eabihf`:
  builds.
- `make -C crates/shackbox-ffi/c test` (with a clone of Open705): all C
  host tests pass; `test_fdnet` logs contacts, checks dupes, takes a
  hand-made ENTRY from another node (which makes one of ours a dupe),
  refuses a damaged copy, answers a STATUS with the right REQUEST bytes,
  strikes a contact out, and checks the score at each step.

`crates/fdnet/tests/net.rs` (a simulated broadcast network: each message
reaches each other node or is lost independently, with random delays, so
reordered; each node sends STATUS now and then):

- Four stations, 300 contacts from a small pool of calls (so dozens of
  dupes), at 0 %, 30 % and 60 % message loss: every node ends with the
  same entries and exactly the same score as a reference computed
  directly from all the contacts. Ticks to agree after the last contact:
  13 (0 %), 88 (30 %), 1171 (60 %); a tick is one message delay unit,
  with a STATUS from each node every third tick on average.
- The same contact logged at two stations: one counts, one dupe, on every
  node; a void makes the other count.
- A station cut off for 200 contacts catches up when it comes back.
- Entries out of order wait for the gap; repeats are ignored.
- Limits: a full log refuses and counts; off-band contacts, bad text and
  a seventeenth node are refused.
- Messages: round trips; every single-bit change and every cut of an
  ENTRY refused; 20 000 random messages never answer, panic or change
  the log.
- `tally()` of 2000 entries: about 4 ms on the PC (it is about n^2 / 2
  comparisons; not measured on the ARM, expect several times longer).

## What was NOT tested or done

- No Wi-Fi, no radios, no real network; the firmware side (UDP socket,
  a STATUS timer, the entry screen, the shared score page) is not built.
- No security: anyone on the tent's Wi-Fi who speaks the format can add
  entries (a shared key or a node allow-list would be the next step).
- At high loss catching up is slow (entries are kept only in order; a
  reorder buffer would help). Big clubs may need more than 1024 entries
  (the C side's constant; about 41 bytes each) or the SD card.
- Field Day's exchange is not checked against the section list; the
  GOTA station, W1AW bulletin and other bonus rules are left to the
  contest crate and the operators.
