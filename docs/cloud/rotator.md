# cloud/rotator: antenna rotator control (library)

A `no_std`, allocation-free, panic-free library crate (`crates/rotator`)
and its C interface (`crates/shackbox-ffi/src/rotator_if.rs`,
`include/shackbox_rotator.h`) for driving an az/el antenna rotator from
ShackBox: the Yaesu GS-232A/B command set, the SPID ROT2PROG frame, and a
tracker that turns a satellite az/el track (from `crates/sat`) or a fixed
station bearing into the next position to command.

Nothing here does any I/O (the firmware owns the serial port) and nothing
transmits. **Nothing has been tried against a real rotator controller.**
All angles are centidegrees (hundredths of a degree, `i32`): azimuth
0..=45000, elevation 0..=18000. The firmware converts the `sat` crate's
floating-point look angles to centidegrees before calling in, so no float
crosses the C interface (the `abi_guard` test enforces that).

## What was built

### `crates/rotator` (no_std, no allocation, no panics in non-test code)

- `AzEl` (az/el in centidegrees) and `AzEl::from_deg`.
- `gs232`: builders for every GS-232A/B command — `R L A U D E S C B C2`,
  `Maaa`, `Waaa eee`, `Xn` (1..=4, clamped), `P36`/`P45` — each writing
  ASCII + CR into a caller buffer and returning the length (or `None` if
  the buffer is too small). Whole-degree fields, rounded from centidegrees
  and clamped (az 0..450, el 0..180). A `parse` that reads both the
  GS-232A reply forms (`+0aaa`, `+0aaa+0eee`) and the GS-232B forms
  (`AZ=aaa`, `AZ=aaa EL=eee`, `EL=eee`), tolerant of surrounding
  whitespace, CR/LF and case, returning the azimuth and/or elevation.
- `spid`: the SPID ROT2PROG frame. `set` (13-byte SET), `stop` (STOP),
  `status` (STATUS) and `parse` (12-byte position reply, resolution told
  from the start byte 0x57 vs 0x58). Two documented resolutions:
  `Res::Std { ph, pv }` (0.1-degree, four digits per axis plus a
  resolution byte, command 0x2F / status 0x1F; `Res::STD` uses ph=pv=10)
  and `Res::Hi` (0.01-degree, five digits per axis, command 0x5F / status
  0x6F, reply starts 0x58). Command digits are ASCII; reply digits are the
  raw values 0..9 (see the caveat below). The angle field is
  `(degrees + 360) * scale`, so it never goes negative.
- `track`: a `Tracker` holding `Limits` (az/el soft limits) and a deadband,
  remembering the last position it commanded. `step(bearing_cdeg, el_cdeg)`
  returns `Plan::Move(AzEl)`, `Plan::Hold` (inside the deadband) or
  `Plan::Blocked(Reason)` (elevation below the minimum or above the
  maximum, or no in-range azimuth reaches the bearing). It applies:
  - **soft limits** — a commanded az/el always lies inside the limits; an
    elevation out of range or an unreachable azimuth is reported, not
    commanded;
  - the **360 / 450 overlap rule** — the azimuth it commands is the
    rotator position congruent to the bearing (mod 360 deg) that is in
    range and nearest to where it last pointed, so a pass that crosses
    north from the high side keeps small steps on a 450 rotator (and a 360
    rotator correctly does the one unavoidable unwrap);
  - a **deadband** — a new command only when the target moves at least the
    deadband on azimuth or elevation, so a jittery az/el source does not
    make the rotator chase noise.
  `Limits::AZ360` and `Limits::AZ450` are provided; `reset()` forgets the
  last command at the start of a new pass.

### C interface (`crates/shackbox-ffi`, `sbx_rot_*`)

`sbx_rot_gs232_set` / `_set_az` / `_speed` / `_cmd` (fixed commands by a
`SBX_ROT_GS232_*` code) / `_parse`; `sbx_rot_spid_set` / `_stop` /
`_status` / `_parse`; and the stateful tracker `sbx_rot_track_init` /
`_reset` / `_step` / `_last` (one global, one task, like `track_if`).
Integers and pointers only.

## What was tested (all on the PC, this branch)

- `cargo test -p rotator --release`: 43 unit tests. GS-232 builders format
  the exact command strings; the parser reads both A and B reply dialects,
  azimuth-only, elevation-only, overlap azimuths past 360, whitespace/case,
  and rejects junk; buffers too small return `None`.
- SPID: the two **document worked examples** are asserted byte for byte —
  the standard SET `0x57 '3655' 0x0A '3700' 0x0A 0x2F 0x20` (5.5/10 deg at
  resolution 10) and the high-res SET `0x57 '36554' '36000' 0x5F 0x20`
  (az 5.54 deg) and its raw-digit reply `0x58 3 6 5 5 4 3 6 0 0 0 0x20`.
  STOP and STATUS frames, set/parse round trips over a sweep of az/el at
  both resolutions and at resolution 1, input clamping, zero-resolution
  rejection, and bad-frame rejection (wrong length/start/end byte, a digit
  byte outside 0..9).
- `track`: first step points at the bearing; deadband holds small changes
  and fires on either axis; elevation below/above limits is blocked without
  committing; the 450 overlap avoids the unwrap through north while the 360
  rotator must unwrap; an azimuth outside a narrow window is unreachable;
  `reset` re-chooses the overlap side. A made-up ~10-minute satellite pass
  (NW rise, over the top near north, NE set) is driven through the tracker:
  on a 450 rotator every commanded azimuth step stays under 20 degrees; on
  a 360 rotator exactly one ~357-degree unwrap happens at the crossing; and
  the tracker blocks below the horizon and resumes at AOS.
- C interface: `make -C crates/shackbox-ffi/c test_rotator` then
  `./test_rotator` — builders, both parsers (including the SPID worked
  examples with raw-digit replies) and the tracker, all pass.
- `abi_guard` (the ffi crate's test): no float crosses the C interface.

## Caveat: the SPID reply digit encoding

The published Rot2Prog "version 2.0" document prints reply angle digits as
ASCII, but the Onsala Space Observatory notes
(<https://salsa.oso.chalmers.se/technical/rot2prog>, read 2026-12-22) state
that real controllers return the digits as **raw** values 0..9, and this
parser reads them raw (the SET command still sends ASCII, as both sources
agree). Command and reply byte layouts, the 0.1- vs 0.01-degree split, and
the exact resolution-byte meaning differ between published restatements of
this protocol, so the parser auto-detects the resolution from the reply's
start byte (0x57 vs 0x58) and reads the resolution byte from a standard
reply rather than assuming it. This is coded to the cited documents and
their worked examples; it has not been checked against a real SPID
controller, which is where the remaining ambiguity would be settled.

## What was NOT done or tested

- No real controller of either kind, so no on-the-wire verification of
  either protocol (only the documents' worked examples and self-consistent
  round trips).
- The tracker is reactive (nearest congruent position to the last one): it
  does not look ahead over a whole pass to pre-position on the overlap side
  before a boundary crossing. On a 450 rotator this means a pass that
  approaches the 0/360 boundary from the *low* side still unwraps once; the
  overlap only saves the crossing when the approach is from the high side.
  A pass-aware pre-positioner (using the AOS/LOS azimuths from
  `crates/sat::pass`) would remove that, and is left for later.
- No firmware wiring: the serial driver, the port/baud/model setting
  (GS-232 vs SPID, 360 vs 450, resolution), reading the controller's
  position back on a timer, and the SAT / station-bearing page hooks are
  all firmware work, not in this crate.
- No speed ramping, no GS-232 offset/full-scale calibration commands
  (`O`/`F`), no SPID high-resolution 0.001-degree variant, no network
  (TCP) transport for ROT2PROG.

## Checks run before pushing (this branch, on master d91ff2e)

- `cargo test -p rotator --release` — 43 passed, 0 failed.
- `cargo test -p shackbox-ffi --release --lib abi_guard` — passed.
- `cargo clippy --workspace --all-targets --release -- -D warnings` —
  clean.
- `cargo build --release -p shackbox-ffi --target armv7a-none-eabihf` —
  built (the crate links `no_std` into the ARM static library).
- `make -C crates/shackbox-ffi/c test_rotator && ./test_rotator` — ok.
- `cargo test --workspace --release` was started but did not finish inside
  the time limit (compiling every crate's release test binaries alone
  exceeds it in this environment); nothing had failed when it was stopped,
  and the two pre-existing master failures noted in CLAUDE.md (a shift
  overflow in a `crates/ais` test helper and a `crates/update` test stack
  overflow) are unrelated to this crate.
