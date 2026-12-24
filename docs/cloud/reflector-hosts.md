# Reflector host list — `crates/reflectors` (issue #93)

Branch `cloud/reflector-hosts`, from `bench-1223`. PC-testable only; no
firmware, site or CLAUDE.md change. Nothing here transmits or opens a
socket.

## Why

The old `XRFnnn.xreflector.net` names no longer resolve (seen on the radio
2026-12-23), and no single domain covers the XRF reflectors now (hundreds
are under `openquad.net`, hundreds more under `xrefl.net`). So the hotspot
takes each reflector's host from the operator's own list on the card,
`\SHACKBOX\CONFIG\REFLECT.CSV`. The firmware reader for that file already
landed on master (`firmware/src/app/refl_list.c`, documented in
`firmware/docs/HOTSPOT.md`). This crate is its **PC-testable twin**: the
same format, re-derived in Rust, so a web page or PC tool can read and
check the file the same way the radio does.

## What was built

`crates/reflectors` — `no_std`, no allocation, no floating point, no
dependencies. Pure: text in, records out.

- `line(&[u8]) -> LineResult` — one line to `Entry`, `Skip` (empty,
  `#` comment, `NAME,...` header) or `Bad`.
- `count(&[u8]) -> (entries, bad)` — tallies a whole file's text.
- `find(text, name, net) -> Option<Entry>` — the first entry whose name
  matches (case-insensitively) and whose network is the one asked or
  `Net::Any`.
- `pick(text, net, typed, name) -> Pick` — the host chosen exactly as the
  firmware's `refl_pick` does (see below), with `From::{None,Typed,List}`.
- `Net` (`Any`/`Dmr`/`Ysf`/`M17`/`Dextra`, numbered as the firmware's
  `enum hs_net`), `Net::word()`.
- Constants `NAME_MAX` 16, `HOST_MAX` 39, `LIST_MAX` 8192.

`Entry` keeps the name and host in fixed byte buffers (no heap) and exposes
them as `&str`.

## The format (REFLECT.CSV)

One reflector a line: `NAME,HOST[,PORT][,NETWORK]`

- **NAME**: 1..16 letters, digits, `-` or `_` (`XRF757`, `M17-M17`),
  matched case-insensitively, kept as written.
- **HOST**: a name or IPv4, letters/digits/`.`/`-`, 1..39; no `..`, no
  leading/trailing `.` or `-`, no `-` straight after a `.` (the firmware's
  `dextra_host_ok`).
- **PORT**: 1..65535, or empty for the network's own default.
- **NETWORK**: `DEXTRA`, `DMR`, `YSF` or `M17` (any case), or empty for any
  network. A third field that is a network word with no fourth field is the
  network (`REFLECTOR,ysf.example.net,YSF`).

Spaces around each field are dropped; a trailing `\r` is ignored. Lines
starting with `#`, empty lines, and a header row whose first field is
`NAME` are skipped. Any other line that does not read is a bad line: skipped
and counted. In a lookup the first fitting line wins.

Which host `pick` uses:

- **DExtra**: a typed host with a `.` always wins; a bare name typed in
  HOST (`XRF757`) is looked up (kept as typed if not in the list; added
  2026-12-24 on cloud-rest, firmware and crate together); an empty one
  means the reflector name (`XRF757`) is looked up.
- **DMR / YSF / M17** (no reflector-name field): a typed SERVER with a `.`
  (a host or IPv4) is kept as typed; a bare name (`M17-M17`) is looked up
  for that network, and if it is not found it is kept as typed. An empty
  typed value here means no host (`From::None`).

The full firmware reference, with the on-card rules (8.3 name, moved from
`\IC-705` at start, read once at ~8 KB), is `firmware/docs/HOTSPOT.md`.

## Sources: what is allowed, what is not

**No host list is shipped** — the list is the operator's own, as the
firmware already states. On where the entries may come from:

- **Allowed — DVRef** (https://dvref.com/), the reflector directory that
  took the YSF registry over in 2025. Its public reflector data is under
  **Creative Commons Attribution 4.0** (https://dvref.com/aup/), so a user
  may build their REFLECT.CSV from it with credit, within DVRef's fetch
  limit (one fetch per list per IP every 6 hours). The actual DVRef fetch
  and the richer `DVDIR.BIN` directory are the separate DV-network-directory
  work (issue #104, `crates/dvdir`, `tools/dvdir_fetch.py`); this crate only
  reads the simple hand-editable REFLECT.CSV.
- **Allowed — the operator's own knowledge.** They type each reflector's
  host and port, or copy from a reflector operator's own published page.
- **Not used — GPL gateway/host files.** Pi-Star's and WPSD's bundled host
  files, and the `*Gateway`/`*Reflector` programs' lists, come from GPL
  projects; their data is **not copied into this repo** and no such source
  was read. (The published *format* of those host files is documented for
  `crates/dvdir` from WPSD's manual page, facts only — see
  `docs/PROVENANCE.md` — but no list contents are shipped.)
- **Not used — `xreflector.net` names.** They no longer resolve; the
  firmware still tries the old `xrfNNN.xreflector.net` as a last resort for
  DExtra, which simply fails.

All reflector names, hosts and ports in the tests are made up
(`example.net`/`example.com` and RFC 5737 `192.0.2.x`); any match with a
real reflector is chance.

## Tested (PC only)

`cargo test -p reflectors --release` — **35 tests, 0 failed**. They cover:
each field combination (name+host, +port, +network, third-field-as-network,
empty-port default), case-insensitive network words, IPv4 hosts, space
trimming, trailing `\r`, every skip and bad-line case (one field, empty
name/host, bad host punctuation, port out of range / non-numeric, bad
network word, a fifth field, a space in a field), name/host length at and
over the limit, `count` on a mixed sample and on empty text, `find`
(case-insensitive, network-respecting, `Any` matches any, empty/missing
name, first-fitting-wins), the full `pick` matrix for DExtra and
DMR/YSF/M17 (typed wins, empty-typed lookup, bare-name lookup, bare name
not in list kept as typed, wrong-network bare name kept as typed, empty on
DMR with nothing typed), `Net::word`, and a no-panic sweep over every byte
value and junk inputs.

Also checked: `cargo fmt --check -p reflectors`, `cargo clippy -p
reflectors --all-targets -- -D warnings` (clean), and a `no_std` build for
`armv7a-none-eabihf`.

## Not done

- The firmware side (reading the card, the hotspot link) is already on
  master; this crate does not change it and is not yet wired into
  `firmware/` or `crates/shackbox-ffi` (no C interface added — the firmware
  has its own reader). A later task could replace `refl_list.c` with a thin
  FFI over this crate if that is wanted; left out here to avoid a firmware
  change.
- No REFLECT.CSV builder/validator CLI tool. The DVRef fetch and the
  browsable directory live in the separate issue #104 work.
- No radio test (no radio in a cloud session).

## cloud-rest (2026-12-24)

REFLECT.CSV is wired into the hotspot (app/refl_list.c, on master since
2026-12-23), and now a bare name typed in DExtra's HOST is looked up too
(#93; test_refl_list 119/0, reflectors 36/0). Not on a radio.
