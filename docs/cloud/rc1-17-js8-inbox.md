# RC1 job 17: JS8 inbox and relay

Branch `cloud/rc1-17-js8-inbox`, from `cloud/b4-rc-next`. JS8's
store-and-forward: a mailbox for `MSG` / `MSG TO:` notes, answering a
`QUERY MSGS`, and a one-hop `>` relay. No settings bytes (a card file);
relaying off by default and nothing keys by itself.

## What is built

### Library — `crates/js8/src/inbox.rs` (the brain)

A `no_std`, allocation-free module that reads a completed JS8 message (the
joined text `render` + `assemble` produce) and keeps the station's
mailbox. JS8's command set (`varicode::COMMANDS`):

- ` MSG` (9) directed at us → a note stored for us.
- ` MSG TO:` (10) directed at us → a note stored for the third station
  named in the first word of the text.
- ` QUERY MSGS` / ` QUERY MSGS?` (12) directed at us → `Action::Query`; the
  caller lists (`for_call`) and delivers (`deliver_text`) its notes.
- `>` (5) directed at us → `Action::Relay`, the text to send on (one hop).

The trailing 16-bit message checksum JS8Core appends to a buffered
command's text is verified and stripped. Notes keep in `Inbox<N>` (newest
when full, an exact duplicate not stored twice), which serialises to one
card file (`\SHACKBOX\CONFIG\JS8INBOX.BIN`): magic `SBXJS8IB`, version, count,
fixed records, a CRC-32; a damaged file loads as empty (harmless). Nothing
keys a radio: a relay or a delivery is handed back as the text the
operator's own send would take.

ShackBox's own (JS8Core leaves the mailbox to its host application, as it
does `assemble`). No new third-party data; the JS8 command set and the
checksum are JS8Core's, already credited in docs/PROVENANCE.md and
`crates/js8/LICENSE-js8core`.

### C interface — `sbx_js8_inbox_*` (crates/shackbox-ffi)

The inbox lives in memory the caller lends (`sbx_js8_inbox_bytes`), like
the receiver. `sbx_js8_inbox_handle` reads a completed message and fills a
`struct sbx_js8_action` (kind + the stored index / the querying station /
the relay text). `_get`, `_deliver`, `_mark`, `_remove`, `_clear`,
`_count`, and `_save` / `_load` / `_save_len` for the card file. Header
`include/shackbox_js8.h`; the firmware copy `firmware/src/include/` is kept
identical.

### Firmware — `app/js8_inbox.c/.h`, wired into JS8.BIN

A thin layer over `sbx_js8_inbox_*`: owns the inbox (an 8 KB static block),
the relay switch (RAM only, OFF at every start — no settings byte), a
pending-send queue, and a dirty flag. `js8_app.c` wires it in the **remote
task only** (so the inbox is touched by one task — no race):

- `js8_inbox_init()` at start.
- `card_poll()` reads `JS8INBOX.BIN` once, feeds each completed message
  heard (our call from SET > My Station; each line fed once; dedup in the
  library), and writes the file when the store changed and no transmission
  is near.
- Console `inbox [relay on|off | clear]`: lists the notes, the relay
  switch and what is queued.
- `js8_rx.c` gains `js8_rx_total()` for the feed cursor; `sd_paths.h` gains
  `JS8INBOX.BIN`.

On a query, the station's notes are queued for the operator to send; on a
relay, the text is queued **only if relaying is on**. The operator's SEND
(the screen, or js8_tx) does the keying through the transmit path that
exists — the inbox references no transmit code at all.

## Test results

Run in the cloud (no ARM build, no radio):

- `cargo test -p js8 --test inbox`: **19 passed, 0 failed** (includes an
  end-to-end group that drives `build_frames` → `unpack` → `render` →
  `assemble` so the parse matches what the receiver produces).
- `cargo clippy -p js8` and `-p shackbox-ffi`: clean.
- C interface `crates/shackbox-ffi/c/test_js8_inbox`: **40 checks, 0
  failed** (built against `libshackbox_modes.a`).
- Firmware glue `firmware/src/tests/test_js8_inbox.c` over the real
  library: **41 checks, 0 failed** (added to the Makefile `TESTS`; compiles
  with no warnings). It links no transmit code.

## Not done / for the merge

- **The ARM build and the radio test** (the cloud cannot build for ARM).
  JS8.BIN gains `app/js8_inbox.c` (`JS8_SRC` in `firmware/src/Makefile`);
  the merge builds it and runs `firmware/src` host tests and the screen
  self-test, then Bruce tests on the radio: a note left by a second JS8
  station appears in `inbox`, survives a restart (the card file), a query
  offers it, and a relay (with relaying turned on) queues the right text —
  all with nothing keying until the operator sends.
- **The on-screen inbox view and a SEND key** are not built: the JS8 page's
  key row is full (six keys, the static-assert is at the screen edge), and
  the LVGL layout is best done with the radio. Today the inbox is driven by
  the console `inbox` command and the automatic card feed. Adding the view
  is a small on-radio step.
- Delivering a note or sending a relay uses the JS8 transmit path, which is
  bench-locked (`GEN_TX_BENCH_JS8` 0) until Bruce's bench check, like all
  JS8 transmit.

## Files

- `crates/js8/src/inbox.rs`, `crates/js8/src/lib.rs`,
  `crates/js8/tests/inbox.rs`
- `crates/shackbox-ffi/src/js8_if.rs`,
  `crates/shackbox-ffi/include/shackbox_js8.h`,
  `crates/shackbox-ffi/c/test_js8_inbox.c`, `crates/shackbox-ffi/c/Makefile`
- `firmware/src/app/js8_inbox.c/.h`, `firmware/src/app/js8_rx.c/.h`,
  `firmware/src/apps/js8/js8_app.c`, `firmware/src/tests/test_js8_inbox.c`,
  `firmware/src/fs/sd_paths.h`, `firmware/src/include/shackbox_js8.h`,
  `firmware/src/Makefile`
- docs: `docs/JS8.md`, `docs/MANUAL.md`, `docs/IDEAS.md`,
  `firmware/docs/SETTINGS_MAP.md`
