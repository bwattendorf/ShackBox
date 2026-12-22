# cloud/sota-spot: SOTA spotting (offline library only)

Branch `cloud/sota-spot`, 2026-12-21, cloud session. Crate
`crates/sotaspot` and its C interface (`include/shackbox_sota.h`,
`sbx_sota_*`, `crates/shackbox-ffi/src/sota_if.rs`).

## Nothing may connect to SOTA yet

Bruce approved writing SOTA spotting code on 2026-12-21. SOTA's API terms
(summarised in `firmware/docs/POTA_SOTA.md`) say developers join the
Reflector's "API-consumers" group, new applications get read-only access
(spot posting denied), and **software written with AI may not connect
without the SOTA team's prior approval**. That approval has not been
given. So this branch has **no network code at all**, and the firmware
must not send these bytes to SOTA (or read SOTA's spot list over the
network) until the SOTA team approves ShackBox in writing. Tests use only
hand-made answers; nothing here ever talked to SOTA's servers.

## Built

- `reference`: summit references `ASSOC/RR-NNN` (e.g. `W1/HA-001`): parse
  (spaces and lower case taken), check (1-4 letters/digits with a letter,
  `/`, two letters, `-`, three digits 001-999), print in capitals, and the
  two-part form a spot list gives (`associationCode` + `summitCode`). Each
  refusal says why (codes -1..-6). It checks the form only, not that the
  summit exists.
- `spot`: a spot to post (activator, summit, frequency in Hz, mode,
  comment, poster), every field checked, and its JSON body with exactly
  the fields SOTA's reflector shows for a new spot: `id` 0,
  `activatorCallsign`, `associationCode`, `summitCode`, `frequency` (MHz
  text, "14.062"; more decimals only when needed), `mode`, `comments`,
  `posterCallsign`. A body always fits 320 bytes (tested at the worst
  case); a short buffer is refused, never cut.
- `auth`: the operator's token in two header lines (`Authorization:
  Bearer` and `id_token`), refused if it could change the request (empty,
  over 4096 bytes, a space, CR, LF or non-ASCII). `mask` shows "********"
  (nothing of the token, not even its length) or "(none)". No type in the
  crate stores the token.
- `list`: the spot list answer (a JSON array) into fixed records: `id`,
  `timeStamp` (also as Unix seconds), `callsign` (spotter),
  `activatorCallsign`, `activatorName`, `associationCode`, `summitCode`,
  `frequency` (text or number, MHz, to Hz), `mode`, `comments`,
  `summitDetails`. Other fields (`userID`, `highlightColor`, anything new)
  are skipped; non-ASCII becomes `?`; entries without an activator are
  counted as skipped; spots past the caller's room are counted.
- `json`: the bounded JSON reader behind it (every step moves forward or
  stops; nesting at most 64).
- `queue`: up to N spots waiting for Wi-Fi. Nothing is offered while
  offline; oldest first; back-off 30 s doubling to 10 min (settable,
  clamped), give up after 6 tries, a final refusal at once, spots over 1
  hour old are taken out (a late spot sends chasers to an activation that
  is over). Every spot that will not be sent comes back to the caller
  once, with why (full, refused, gave up, too old); handles carry a
  generation so a spent handle never names a newer spot; the seconds
  counter may wrap.
- C interface: caller-lent work area (about 10 kB: a 16-spot queue and a
  24-spot list), `sbx_sota_ref_check`, `_queue_in`, `_next_in`,
  `_next_due_in`, `_body_in`, `_auth_headers`, `_mask`, `_sent_in`,
  `_failed_in`, `_expired_in`, `_cancel_in`, `_stats_in`, `_status_in`
  ("SOTA: 2 waiting, 5 sent, 1 lost; login ********"), `_list_read_in`,
  `_list_get_in`, `_set_policy_in`. Integers and pointers only (abi_guard
  checks the header). C texts are read with a length limit (never an
  unbounded scan).

## Tested (on the PC only)

- `cargo test -p sotaspot`: 24 tests. References (good, each kind of bad,
  every short string from a small alphabet), body text exactly as expected
  incl. escaped quotes, the frequency text read back to the same Hz, the
  worst-case body length, each field refused; headers, CR/LF and other
  bad tokens refused, the mask never containing the made-up token (50
  tokens generated at run time, "FAKE-TEST-TOKEN-..."); the made-up list
  (numbers or text for `id`/`frequency`, null, non-ASCII and surrogates,
  unknown nested fields, bad entries, room limits), not-a-list errors,
  deep nesting; queue order, offline, back-off values, give-up, refusal,
  full, expiry, stale handles, wrap-around, and a 20 000-step random run
  where every spot pushed is sent, handed back once, or still queued.
- Fuzz of the list reader (`tests/list.rs`): every cut of the answer,
  every byte replaced by 11 troublesome values, 20 000 random mutations
  and random inputs: no panic, always returns (the test finishing is the
  no-endless-loop check), never stores more than the room.
- `crates/shackbox-ffi/c/test_sota.c`: the C interface the way the
  firmware would use it (odd-address work, short work refused, body,
  headers, status line without the token, retry, give-up record, expiry,
  full queue counts, the list and its records, a bad list clearing the
  old one, a done work refused).
- The full checks (see the end of this file for the run's results).

## Not done / not known

- **Connecting** (posting a spot, reading the live list): waits for the
  SOTA team's approval. Then: the SSO sign-in (OpenID; not built, not
  documented here), HTTPS from the firmware, and checking every field
  name against SOTA's documentation page, which refused automated reading
  (robots.txt) on 2026-12-21. The POST field names come from SOTA's
  public reflector, the list field names from an earlier read of the docs.
- Not documented, so left out: the mode words SOTA accepts (the operator's
  word is sent, checked only for form), the comment length limit (63 is
  ours), the spot `type` or any other field not shown in the reflector's
  example, what an answer to a POST contains, error answers' shape, rate
  limits.
- Whether a summit exists (SOTA's `summitslist.csv` on the card would do;
  not built), summit names and points.
- The firmware page (SOTA side of the POTA/SOTA screen), saving the queue
  to the card across a restart, the Wi-Fi-up hook, the token's entry
  screen (masked) and where it is kept.
- APRS spotting gateways (they transmit: transmit switch, cap, watchdog).
- ARM RAM and time not measured (work area about 10 kB on the PC).

## Checks run (2026-12-21, this branch)

- `cargo test --workspace --release`: 2035 passed, 0 failed, 31 ignored
  (the ignored ones are older real-audio tests, unchanged).
- `cargo clippy --workspace --all-targets --release -- -D warnings`: clean.
- `cargo build --release -p shackbox-ffi --target armv7a-none-eabihf`: builds.
- C tests (`crates/shackbox-ffi/c`): `test_sota` and the other 53 that do
  not need an Open705 clone pass (incl. `test_tx_only_size`). Not run here:
  the 8 that include Open705's `modes.h` (test_host, test_wspr, test_ft8,
  test_ft4tx, test_rtty, test_hell, test_fmhell, test_ardop): no Open705
  clone in this container; none of them touches this branch's code.
- Work area on the PC (x86-64): 11 423 bytes; ARM size not measured.
