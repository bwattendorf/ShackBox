# cloud/rx-groups: receive group filters (`crates/rxgrp`, `sbx_rxgrp_*`)

Library only, PC-tested. Nothing transmits, no network code, no firmware
pages. `crates/rxgrp` is `no_std`, allocation-free, `#![forbid(unsafe_code)]`
(the only `unsafe` is in the FFI shim `crates/shackbox-ffi/src/rxgrp_if.rs`,
as every FFI module has). It decides whether an already-decoded
digital-voice call is one the operator wants to hear, and gives a short
"held back" reason for the screen.

The firmware's P25 / NXDN / D-STAR receivers already report the
destination (P25 talk-group and source unit, NXDN RAN and group, the
D-STAR header call fields). This crate holds only the match rules; it
takes those decoded values (integers and call fields) and returns a
`Decision`.

## The rules

### P25 talk-group filter and NXDN RAN/group filter (`group.rs`)

`GroupFilter` (P25, and the group part of NXDN):

- up to `MAX_GROUPS` (8) allowed group IDs (`add_group`, bounded, rejects
  duplicates);
- an **ANY** switch: with ANY on, every *group* call passes;
- an own radio ID (`set_our_unit`): a **private (individual) call** passes
  only when it is addressed to that ID.

Decision for a `Dest`:

- `Dest::Group(g)` → `Pass` if ANY is on or `g` is in the list, else
  `Held(GroupNotAllowed)` ("group not in list").
- `Dest::Unit(u)` → `Pass` only if `u` equals our own ID, else
  `Held(NotOurUnit)` ("private call, not for us"). **ANY never opens
  another radio's private call** — ANY is about group traffic; a private
  call is for us or it is not.

`NxdnFilter` wraps a `GroupFilter` with a RAN gate:

- a wanted RAN (`set_ran`, `None` = any RAN; `Some(r)` requires an exact
  match; `r > 63` is rejected and the wanted RAN is left unchanged);
- **RAN 0 is a real RAN, not a wildcard** — use `None` (FFI: a negative
  value) for "any RAN".
- `check(ran, dest)` holds `Held(RanMismatch)` ("wrong RAN") when the RAN
  differs, **before** the group is looked at (a RAN is like a colour code:
  the wrong network is not ours); otherwise the group rules decide.

Group / unit IDs are `u32` so one type serves P25 (16-bit talk-groups,
24-bit units) and NXDN (16-bit groups and units).

### D-STAR DSQL — digital call-sign squelch (`dsql.rs`)

`Dsql` reads the D-STAR header call fields through the existing
`dstar-dr` crate (`Call`, `call8`, `parse_header`, `Heard`), so the
call-field format is not duplicated.

- With DSQL **off**, every signal passes (plain receive).
- With DSQL **on**, the audio opens only for a header whose **UR CALL** is
  addressed to our own call sign (`set_my`). Call-sign squelch keys on UR
  (who the call is addressed to); RPT1/RPT2/MY are present on the `Heard`
  a caller passes and are kept for display/logging but do not gate the
  audio.
- A **CQ** call (`CQCQCQ`) is held unless `set_open_on_cq` is turned on.
- Any other destination → `Held(NotForUs)` ("not addressed to our call").
- Matching ignores letter case and trailing spaces (`w1abc` matches
  `W1ABC   `). A `/`-prefixed gateway route is never our own call.

## C interface (`sbx_rxgrp_*`, `include/shackbox_rxgrp.h`)

One P25 filter, one NXDN filter and one DSQL, each a static (one task).
The check functions return a reason code: `0` passes, a positive code is
held; `sbx_rxgrp_reason(code)` gives a NUL-terminated string for the
screen. `sbx_rxgrp_dsql_check_header` takes a raw 41-byte header and
returns `-1` for a short/bad-CRC header. See the header file for the full
list.

## Tested

Host tests (`cargo test`), every rule, plus a fuzz sweep:

- `tests/group.rs`: empty filter holds all; each allowed group passes and
  others held; ANY passes all groups; private call passes only to our ID
  (and never under ANY to another radio, and never without an ID set);
  `add_group` bounded to 8 and rejects duplicates; `group`/`count`
  read-back; `reset`; NXDN RAN gates before the group; any-RAN; out-of-range
  RAN rejected and old one kept; RAN 0 is a real RAN; every held reason
  string.
- `tests/dsql.rs`: off passes all; on passes only our own call; case /
  trailing-space insensitive; nothing ours with no call set; CQ held then
  opened by `open_on_cq`; decision from a parsed `Heard`; `/` gateway UR
  not ours; `set_my` rejects bad calls; `reset`.
- `tests/fuzz.rs`: 200k iterations each over `GroupFilter`, `NxdnFilter`
  and `Dsql` with junk group IDs, RANs, radio IDs and raw UR bytes — no
  panic, and `passed()`/`reason()` stay consistent with the variant;
  stored group count never exceeds the cap.
- `crates/shackbox-ffi/c/test_rxgrp.c`: the C interface the way the
  firmware calls it, including a D-STAR header built in C (CRC-16/X.25) and
  the reason strings.

### Checks that actually ran before pushing

- `cargo test --release -p rxgrp` — pass (fuzz 3, group 11, dsql 9).
- `cargo test --release -p shackbox-ffi --lib` — pass (169, incl.
  `abi_guard::no_float_arguments_or_returns`: the FFI passes no float by
  value).
- `cargo clippy --release -p rxgrp --all-targets -- -D warnings` and
  `-p shackbox-ffi --lib -- -D warnings` — clean.
- `cargo build --release --target armv7a-none-eabihf -p rxgrp` and
  `-p shackbox-ffi` — both build.
- `make -C crates/shackbox-ffi/c test_rxgrp && ./test_rxgrp` — `ok`.

Not run to completion in the session's time budget: the whole-workspace
`cargo test --workspace --release`, `cargo clippy --workspace
--all-targets` and the full `make -C crates/shackbox-ffi/c test` suite
(each recompiles ~70 crates and timed out). The change only adds the new
`rxgrp` crate and one module + dependency to `shackbox-ffi`, so no other
crate's behaviour changes; the touched crates were checked as above.

## Not done / for the laptop

- Not wired into the firmware: no SET pages, no receiver hook that calls
  these filters, no settings bytes. This is the library and its C
  interface only.
- Not on a radio; tested on host only.
- DSQL implements call-sign squelch (UR vs our call). D-STAR *code*
  squelch (CSQL, a numeric code) is a separate existing feature and is
  not changed here.
- P25 and NXDN unit-ID widths are carried as `u32`; the firmware passes
  whatever its receivers decode.
