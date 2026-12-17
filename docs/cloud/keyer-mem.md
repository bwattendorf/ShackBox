# cloud/keyer-mem: CW keyer memories with contest fields

**Superseded by `cloud/keyer-mem-clean`; do not merge this branch.** Its
history carries C test binaries (about 13 MB each) committed by
mistake; the clean branch has the same work as one commit on the
current master, tested there.

Built by a cloud session on 2026-12-17 with no radio, from the Ideas
list's contest mode item ("CW and voice keyer memories"; the CW part:
voice memories are another session's cloud/voicemem). PC-tested only.
Not merged into master; Bruce's local session reviews and merges.

## What was built

- `crates/kmem` (no_std, no allocation; uses `cw::morse` to check the
  text): templates with `{MYCALL} {CALL} {RST} {NR} {EXCH} {NAME}
  {CLASS} {SECT} {GRID}` (any case), `{{`/`}}`; `{NR}` at least three
  digits; cut numbers (none, 0 as T and 9 as N, or the full A U V 4 E 6
  B D N T) for `{RST}` and `{NR}` only (calls are never cut); upper case,
  spaces collapsed; `<AR>`-style prosigns checked against the keyer's
  table. An empty field, an unknown field, a stray brace, a character the
  keyer cannot send or an overflow is an error, never half a message.
  `Memories`: eight 64-byte templates, checked when stored, with a
  contest default set (CQ, exchange, TU, my call, repeat number, his
  call, QRZ?, AGN?).
- `crates/shackbox-ffi`: `src/kmem_if.rs`, `include/shackbox_kmem.h`
  (`sbx_kmem_defaults/set/get/expand`, a context struct of strings and
  the serial; integers and pointers only; both files in the `abi_guard`
  test), `c/test_kmem.c`. Text only: it keys nothing; the CW keyer's
  path (transmit switch, power cap, watchdog) decides.

## Tests that ran (all pass)

- `cargo test --workspace --release` (master f85936d plus this branch):
  128 test binaries, 765 passed, 0 failed, 21 ignored.
- `cargo clippy --workspace --all-targets`: no warnings.
- `cargo build --release -p shackbox-ffi --target armv7a-none-eabihf`:
  builds.
- `make -C crates/shackbox-ffi/c test` (with a clone of Open705): all C
  host tests pass; `test_kmem` fills the default exchange ("K1ABC 5NN
  T1N" for serial 19), stores and fills a Field Day reply with a prosign,
  refuses bad templates and an empty call, and queues the text to the CW
  keyer through `sbx_cw_send` (then drops it; nothing is keyed).
- `crates/kmem/tests/kmem.rs`: every field and all three cut modes
  (599 as 5NN and ENN, serial 9 as TTN, 1234 as AUV4, 0 as 000), field
  names in any case, spaces and prosigns, every error kind, the default
  memories, every expanded character known to `cw::morse`, and 20 000
  random templates (errors or sendable text, never a panic).

## What was NOT tested or done

- No radio, no screen (the F1..F8 keys of the contest entry screen), no
  saving the memories to the card, no auto-increment of the serial on
  logging (the contest crate's log gives the next serial), no
  "ESM"-style automatic sequencing.
