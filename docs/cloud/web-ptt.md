# cloud/web-ptt: web page PTT gate (library and page script)

**Superseded by `cloud/web-ptt-clean`; do not merge this branch.** Its
history carries C test binaries (about 13 MB each) committed by
mistake; the clean branch has the same work as one commit on the
current master, tested there.

Built by a cloud session on 2026-12-17 with no radio, from the Ideas
list's "Web page audio and PTT" item: "a transmit/PTT button on the page
later must sit behind a password, drop transmit when the connection or
heartbeat is lost, and go through the same SWR trip and transmit
watchdog as everything else". This is the gate between the page and the
transmit code; it never keys anything and does not replace the transmit
switch (OFF by default), power cap, SWR trip or watchdog, which the
firmware's transmit code still checks. PC-tested only. Not merged into
master; Bruce's local session reviews and merges. Not reviewed by a
security specialist.

## What was built

- `crates/webptt` (no_std, no allocation, no floats, no dependencies):
  - `sha256`: SHA-256 and HMAC-SHA256 written from FIPS 180-4 and RFC
    2104; a constant-time compare.
  - `Gate`: the radio keeps only `key_from_password` (salted SHA-256),
    never the password; login by challenge (16 random bytes from the
    caller) and response HMAC(key, "SBX-LOGIN" | challenge); commands
    (keep-alive, PTT on, PTT off, log out) each with a counter that must
    rise and a 16-byte MAC over the challenge, counter and op, so a
    captured command cannot be replayed and none can be forged without
    the key; `ptt(now)` drops when no command has come for the heartbeat
    time (200..10000 ms) or after the longest key-down (1..600 s), and
    stays down until a new PTT on; a page silent for 30 heartbeats is
    logged out; a new challenge ends the session; five wrong responses
    lock logins out for a set time; a wrong response uses the challenge
    up; the millisecond clock may wrap. No password set: the page can
    never ask for transmit.
- `web/webptt.js`: the page side (SHA-256, HMAC, key, login response,
  command MAC) in plain JavaScript, because the radio's page is plain
  HTTP, where browsers do not offer `crypto.subtle`; `web/test/
  webptt.test.js` (node).
- `crates/shackbox-ffi`: `src/webptt_if.rs`, `include/shackbox_webptt.h`
  (`sbx_webptt_init/key_from_password/challenge/login/command/ptt/
  logged_in`, plus the page-side arithmetic for tests; integers and
  pointers only; both files in the `abi_guard` test), `c/test_webptt.c`.

## Tests that ran (all pass)

- `cargo test --workspace --release` (master 9cf28c5 plus this branch):
  136 test binaries, 824 passed, 0 failed, 26 ignored.
- `cargo clippy --workspace --all-targets`: no warnings.
- `cargo build --release -p shackbox-ffi --target armv7a-none-eabihf`:
  builds.
- `make -C crates/shackbox-ffi/c test` (with a clone of Open705): all C
  host tests pass; `test_webptt`: no password refuses everything; a
  wrong login refused; a right one accepted; PTT on, held by keep-alives
  every 600 ms, dropped when they stop; a replayed and a forged command
  refused.
- `node web/test/webptt.test.js`: the JavaScript SHA-256 and HMAC give
  the FIPS 180-4 and RFC 4231 vectors, and the key, login response and
  command MAC equal those in `web/test/webptt.vectors` (made with
  Python's hashlib).
- `crates/webptt/tests/gate.rs`: the same published vectors for the Rust
  SHA-256/HMAC, the shared vectors file, login/PTT/heartbeat, the
  key-down limit (drops at 60 s with keep-alives going), forged MACs
  (other op, other counter, a flipped bit, another password's key),
  replays and older counters, a bad op, log out, a new challenge ending
  the session, the lockout and its end, no password, a password change,
  and the clock wrapping.

## What was NOT tested or done

- No radio, no web server wiring (the existing page sends the console
  password in the clear; this gate is not connected to it), no page
  buttons, no transmit path, no bench test. Anything that keys waits for
  Bruce at the bench with the dummy load.
- The radio's random source for challenges and salts is the firmware's
  job (a weak source weakens the login).
- Nothing is encrypted: anyone on the Wi-Fi can see the audio and the
  commands, and can stop a session by asking for a new challenge (a
  denial of service, which only ever unkeys). Someone who knows the
  password can key the radio within the other limits.
