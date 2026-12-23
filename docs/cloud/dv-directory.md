# cloud/dv-directory — a browsable directory of digital-voice networks

A directory of DMR masters, XLX, YSF, M17, P25, NXDN and D-STAR reflectors
(plus D-STAR repeaters and talk-group names) for the hotspot (MENU > DV GW)
and D-STAR DR mode, so the operator picks a network from a list instead of
typing hosts. Nothing here transmits, links a reflector or holds a password.

Status: the **library (part 1), the PC tool (part 2) and the C interface are
built and tested on the PC**. The **firmware picker and pages (parts 3-5) are
NOT built** — a documented stub, below, for the laptop session. Nothing has
run on a radio.

## Built and tested (PC only)

### 1. Library — `crates/dvdir` (no_std, no alloc, only libm for GPS)

- `parse`: one-line parsers for the published host-file formats (DMR master,
  XLX, YSF, M17, P25, NXDN, D-STAR DExtra/XRF, DPlus/REF, DCS) and user CSVs
  for D-STAR repeaters and talk-group names. Blank/comment lines skipped; bad
  lines reported (`Short`/`BadValue`/`BadHost`/`BadHeader`/`TooLong`), never a
  panic. A Maidenhead-grid helper for repeater CSVs that give a grid.
  **A DMR master's password is read past and dropped**: it never reaches an
  `Entry` or the card file.
- `Builder`/`Dir`: the compact card file `DVDIR.BIN` (format:
  `docs/DVDIR_FORMAT.md`) with the build time (its age) and a CRC-32.
  `Dir::open` refuses a short, wrong-magic, wrong-version, oversized,
  unknown-kind or corrupt file. Search by name / number / country, filter by
  kind (`Query`), and `Nearest` (closest-first by GPS, D-STAR repeaters).
  DExtra is `supported`; DPlus/DCS are carried but `supported = false` for
  greying out.
- `Favourites`: a small starred set keyed by number or name hash, its own
  tiny `DVFAV.BIN` with a CRC.

### 2. PC tool — `tools/dvdir_fetch.py`

Builds `DVDIR.BIN` in the exact same format. Offline by default (`--dir` /
`--from` read local list files); `--fetch` downloads only sources whose terms
are confirmed (`SOURCES[*].terms_ok`, all `False` today) with User-Agent
"ShackBox" and nothing personal sent. The DMR password is dropped.
`--selftest` builds from the bundled made-up samples and verifies.

### FFI — `crates/shackbox-ffi/src/dvdir_if.rs` + `include/shackbox_dvdir.h`

Open a validated `DVDIR.BIN` the firmware holds; browse, filter by
kind/name/country, find the nearest D-STAR repeaters, and keep favourites by
entry index. The struct carries kind/number/port/module/host so the picker
fills NET/SERVER/PORT/MODULE; no password is exposed.

## What was tested, and proof it catches regressions

All checks were run in this session (release build, Rust 1.97, Python 3):

- `cargo test -p dvdir` — **34 host tests pass** (18 parser, 15 card-file,
  1 Rust↔Python cross-check). clippy clean; builds for `armv7a-none-eabihf`.
- `python3 -I tools/test_dvdir_fetch.py` — **14 Python tests pass**;
  `tools/dvdir_fetch.py --selftest` passes.
- `crates/dvdir/tests/python_cross.rs` — the Python tool and the Rust
  `Builder` produce a **byte-identical** `DVDIR.BIN` from the same samples,
  the Rust `Dir` opens the Python file, and no password leaks.
- `make test_dvdir && ./test_dvdir` — the full C ABI (struct size/offsets,
  open/get, a single-byte corruption refused, filter, nearest, favourites
  file round trip and corrupt refused) passes.

The two headline guarantees were checked by deliberately breaking them and
confirming a test fails (then reverted):

- **Password is dropped.** Mutating `dmr_line` to keep the password in the
  `loc` field made `parse::dmr_master_keeps_name_host_port_and_drops_password`
  and `cardfile::end_to_end_parse_then_build_then_read_drops_password` FAIL
  ("password leaked into the card file"); both pass unmutated.
- **A corrupt card file is refused.** Mutating `Dir::open` to skip the CRC
  check made `cardfile::every_single_byte_flip_is_refused` FAIL
  ("byte 5 flip was accepted"); it passes unmutated.

## Not built (parts 3-5): the firmware picker and pages — for the laptop

These need `firmware/` C, the simulator and a radio, so they are left as a
documented stub rather than pushed half-working (per the task). The library
and C interface above are everything the firmware needs.

1. **DV GW > SETUP picker** (the SERVER key opens it): a list page driven by
   `sbx_dvdir_open` on `\SHACKBOX\CONFIG\DVDIR.BIN`, with a network-type
   filter and a search box (`sbx_dvdir_filter`), a favourites view
   (`sbx_dvfav_*`), and a PICK key that fills NET/SERVER/PORT/MODULE from the
   chosen `struct sbx_dv_entry` (kind, number, host, port, module). The
   password stays a field the operator types; it is never in the list. Grey
   out entries with `supported == 0` (DPlus/DCS).
2. **D-STAR DR mode LINK**: the same picker restricted to the D-STAR kinds
   (XRF supported; REF/DCS greyed out), and the nearest-repeater list
   (`sbx_dvdir_nearest`) for choosing a repeater by distance.
3. **Hotspot page status**: show the linked network, reflector/master,
   module or talk groups, and the last calls heard (the heard list is the
   hotspot's, not this crate's).
4. **`/hotspot` web page**: the same status and picker over Wi-Fi, from a
   small JSON feed, like `web/aprsmap.html`.
5. **On-radio Wi-Fi refresh**: an optional, OFF-by-default, at-most-daily
   fetch that writes a fresh `DVDIR.BIN`, sharing the one HTTPS fetch layer
   with weather / propagation / PSKReporter / the heard-fetch work (a thin
   shared layer, not a second client), User-Agent "ShackBox", nothing
   personal sent. The radio can parse the same host-file formats with
   `crates/dvdir::parse` and write with `Builder`.

Also for the laptop: add the picker/refresh settings bytes in the settings
pass (renumber at the int16 merge), the nightly UI test walking the picker,
and the site workbench entry (move to Added only after it runs on a radio).

## Coordination

- Wire framing (which packet logs in / keeps alive / unlinks, per network)
  is `crates/hsnet` on `cloud/hotspot-nets`. This crate is the **directory**
  only (which master/reflector/server/module to link, DVDIR.BIN). Keep them
  separate: the picker reads an entry here, then hands its host/port/module
  to the hsnet framing.
- DPlus (REF) and DCS are greyed out here because `hsnet` builds DExtra (XRF)
  for D-STAR, not the DPlus/DCS handshakes.
- The DMR/P25 per-contact / talk-group picker over `IDS.BIN` is a separate
  task (`cloud/ids-pick`). This task's talk-group records are only names for
  the directory, not a second contact-picker UI.

## Sources and clean room

Only published data-file *format descriptions* were read (the WPSD hostfiles
manual page and the M17 protocol spec), written in our own words and cited in
`docs/PROVENANCE.md`; no gateway or reflector source code (MMDVMHost,
Pi-Star, WPSD, the *Gateway / *Reflector programs) was read. All sample lists
are made up (`example.org`, `XRF999`, made-up DMR IDs and talk groups). No
list was downloaded or committed; `tools/dvdir_fetch.py` fetches nothing until
a human confirms a source's terms allow automated download and reuse.
