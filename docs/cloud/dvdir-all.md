# cloud/dvdir-all — DV network directory, every network (issue #104)

Branch `cloud/dvdir-all`, from `bench-1223`. PC-testable only; no firmware/,
site/ or CLAUDE.md edits; no live fetches. One concern: extend `crates/dvdir`
so the browsable DV-network directory (DVDIR.BIN) covers every network DVRef
and the published host files offer, with the FCS (C4FM) network added.

## What this branch changes

**FCS (C4FM) reflector support — new.** The directory now carries FCS
reflector rooms:

- A new kind `Kind::FcsReflector` (on-card code **11**, `SBX_DV_FCS`), carried
  but **not linkable yet** (`supported` = false, greyed out in the picker,
  like D-STAR REF/DCS — ShackBox builds no FCS link).
- A parser `Parser::fcs_line` and the Python `parse_fcs` read an FCS host
  file: `designator;name;[description]`. The designator is `FCS` + digits
  (3-digit server + 2-digit room, e.g. `FCS00199` = FCS001 room 99). There is
  **no host or port in the file** — both are derived from the room id at link
  time — so an FCS entry's host is empty and its port 0. `name` holds the
  designator, `number` the digits after `FCS`, `loc` the room name.
- `tools/dvdir_samples/FCS_Hosts.txt` (made-up rooms) and the wiring so the
  tool reads it with `--dir` / `--from fcs=FCS_Hosts.txt`, in the same build
  order as the Rust cross-check.
- Favourites of an FCS room are keyed by kind + number, so they survive a
  rebuild.

Sources for the FCS facts (published docs only, no gateway/reflector source
read): the "How WPSD hostfiles work" article
(https://w0chp.radio/articles/how-wpsd-hostfiles-work/ — an FCS hostfile
carries room names/descriptions, address/port derived from the room id, one
hostfile per mode) and the SharkRF openSPOT4 FCS-connector manual
(https://manuals.sharkrf.com/openspot4/en/fcs-connector.html — the server +
room id numbering). Recorded in `docs/PROVENANCE.md`.

## What was already here (unchanged, confirmed covered)

The crate already builds ONE DVDIR.BIN from these networks, all tested on
made-up host-file / API samples, with the DVRef 6-hour-per-list fetch limit in
`tools/dvdir_fetch.py`:

- DVRef list endpoints: **YSF, DMR networks, M17 (MREFD), P25, NXDN** (CC BY
  4.0, credit kept: header flag + the "Directory data: DVRef (CC BY 4.0)"
  footer; `tools/dvdir_fetch.py` prints the attribution; 6-hour cache per
  list; nothing is fetched unless the user asks, and this branch adds no live
  fetch).
- Host-file formats also read: **XLX** (`XLXHosts.txt`), D-STAR DExtra/XRF,
  DPlus/REF, DCS, a D-STAR repeater CSV and a talk-group CSV.

## DVRef scope note (why FCS and XLX are host files, not DVRef endpoints)

The task named "YSF, FCS, XLX, P25, NXDN, M17". DVRef's documented list
endpoints are YSF, DMR networks, MREFD (M17), P25 and NXDN (its D-STAR
listings are disabled); that is what the tool's `SOURCES` already pulls, and
what other DVRef-built host-file generators pull. **FCS and XLX are not DVRef
API endpoints** — they are their own published host files. So:

- **XLX** was already supported via `XLXHosts.txt` (`parse_xlx`,
  `Kind::Xlx`) and `--from xlx=`; no change needed, and no DVRef XLX source
  was invented.
- **FCS** is added as its own host-file parser (above), read with
  `--from fcs=`.

A build that mixes DVRef lists with FCS/XLX host files sets the DVRef credit
flag only when a DVRef list contributed; an FCS/XLX-only build does not.

Could not verify DVRef's OpenAPI schema live this run (the schema URL needs an
interactive permission the headless run cannot get, and dvref.com is
robots-disallowed to the fetch tool); the endpoint set above matches the
existing repo provenance (read 2026-12-23) and an independent DVRef-built
host-file generator, so no DVRef source was added or changed.

## Tests (all run, all pass)

- `cargo test -p dvdir` (debug and release): parser tests incl.
  `fcs_designator_name_no_host`, `fcs_bad_designator_refused`; card round
  trip `fcs_entry_round_trips_and_is_greyed_out`; the exhaustive single-byte
  flip test still refuses every corruption.
- `cargo clippy -p dvdir --all-targets`: clean (the workspace no-panic /
  no-index lints hold; the parser uses no unwrap, panic or indexing).
- `crates/dvdir/tests/python_cross.rs`: Rust `Builder` and
  `tools/dvdir_fetch.py` write byte-for-byte identical DVDIR.BIN from the
  made-up sample set (now 12 lists, 23 entries, 3 FCS rooms), and the Rust
  reader opens the Python file; FCS rooms carry no host and are greyed out;
  the DMR password never reaches the card.
- `tools/test_dvdir_fetch.py`: 33 tests pass, incl. `test_fcs`,
  `test_fcs_bad_designator`; selftest builds from all 12 lists.
- `crates/shackbox-ffi/c/test_dvdir.c` (`make test_dvdir`): the C ABI carries
  an FCS record, reports it unsupported with an empty host, and still refuses
  a one-byte corruption.

## Not done / out of scope

- No live DVRef fetch and no new DVRef endpoint (FCS/XLX are not DVRef
  endpoints; adding unverified endpoint URLs would break the provenance rule).
- No firmware wiring (the DV GW picker's FCS row, the FCS link handshake) —
  that is firmware/ work for the laptop; FCS stays greyed out until a link is
  built.
- Real FCS/XLX/DVRef data is never committed; all samples are made up.

## cloud-rest (2026-12-24)

Live DVRef fetch: tools/dvdir_fetch.py already fetches DVRef's documented
list endpoints when asked (--fetch --enable ..., 6-hour limit per list,
cached, credited, OFF unless asked), but it was not run live: DVRef's API
guide refused the fetch tool (HTTP 403) so the endpoints could not be
checked again, and a live run needs Bruce's callsign and contact. No
fetch on the radio (its TLS is not proven there).
