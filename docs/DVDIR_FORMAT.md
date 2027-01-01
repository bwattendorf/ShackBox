# DVDIR.BIN — the digital-voice network directory card file

ShackBox's hotspot (MENU > DV > DV GW) and D-STAR DR mode let the operator pick a
network from a browsable list instead of typing hosts. The list lives on the
SD card as `\SHACKBOX\CONFIG\DVDIR.BIN`, built by `tools/dvdir_fetch.py` on a
PC (or, later, by the radio itself over Wi-Fi). The `dvdir` Rust crate reads
it; `crates/shackbox-ffi/src/dvdir_if.rs` is the C interface.

This file is the one spec both the Rust crate and the Python tool follow.
They are kept byte-for-byte identical by `crates/dvdir/tests/python_cross.rs`.

Nothing in this directory holds a password and nothing here keys the radio.

## Entry kinds (on-card codes — never renumber)

| code | kind | linkable today |
|---|---|---|
| 0 | DMR master | yes |
| 1 | XLX (for DMR) | yes |
| 2 | YSF reflector | yes |
| 3 | M17 reflector | yes |
| 4 | P25 reflector | yes |
| 5 | NXDN reflector | yes |
| 6 | D-STAR DExtra (XRF) | yes (the D-STAR link ShackBox builds) |
| 7 | D-STAR DPlus (REF) | **no** — carried, greyed out |
| 8 | D-STAR DCS | **no** — carried, greyed out |
| 9 | D-STAR repeater | n/a (tunes, not a network link) |
| 10 | talk-group name | n/a |
| 11 | FCS (C4FM) reflector room | **no** — carried, greyed out |

DPlus (REF), DCS and FCS are listed so the operator can see them, but their
link handshakes are not built (see `crates/hsnet` on `cloud/hotspot-nets`), so
an entry's `supported` byte is 0 for them and the picker greys them out. An
FCS room carries no host or port in its list (both are derived from the room
id at link time, per the FCS host-file description), so an FCS entry's host is
empty and its port 0; its `name` is the `FCS…` designator (server + room) and
its `number` is the digits after `FCS` (so `FCS00199` → number 199).

## Byte layout

All multi-byte integers are little-endian. Latitude/longitude are 1e-7
degrees; `0x80000000` (i32::MIN) means "no position". A frequency is kHz.

### Header (16 bytes)

| offset | size | field |
|---|---|---|
| 0 | 4 | magic `"SBDV"` |
| 4 | 1 | version (1) |
| 5 | 1 | flags: bit 0 = built from DVRef data (show "Directory data: DVRef (CC BY 4.0)"); other bits 0. Readers ignore unknown bits. |
| 6 | 2 | reserved (0) |
| 8 | 4 | build time, seconds since the Unix epoch (0 = unknown) — the file's age |
| 12 | 4 | entry count |

### Each entry (132 bytes)

| offset | size | field |
|---|---|---|
| 0 | 1 | kind (code above) |
| 1 | 1 | supported (1/0) |
| 2 | 2 | reserved (0) |
| 4 | 4 | number (reflector/master/TG number, 0 if none) |
| 8 | 2 | port (0 = use the protocol's default) |
| 10 | 2 | flags (D-STAR repeater: the module letter as a byte; else 0) |
| 12 | 4 | lat_e7 |
| 16 | 4 | lon_e7 |
| 20 | 24 | name (NUL-padded, printable ASCII) |
| 44 | 64 | host (NUL-padded) |
| 108 | 24 | location / country / description (NUL-padded) |

### Trailer (4 bytes)

CRC-32 (the zip/PNG polynomial `0xEDB88320`) over the header and all entries.

A reader refuses a file that is too short, has the wrong magic or version, a
count that overruns the bytes, an unknown kind code, or a CRC that does not
match — never a panic. Flipping any single byte of a good file makes the
reader refuse it (tested exhaustively).

## Favourites — DVFAV.BIN

The operator's starred entries live in `\SHACKBOX\CONFIG\DVFAV.BIN`. A
favourite is keyed by kind + number, or (when the kind has no number, e.g.
M17) by an FNV-1a hash of the lower-cased name, so a favourite survives a
directory rebuild and a change of the name's case.

| offset | size | field |
|---|---|---|
| 0 | 4 | magic `"SBFV"` |
| 4 | 1 | version (1) |
| 5 | 1 | reserved (0) |
| 6 | 2 | key count |
| 8 | n×12 | keys: kind (1) + reserved (3) + number (4) + name_hash (4) |
| end | 4 | CRC-32 over everything before it |

## Credit for DVRef data

DVRef (https://dvref.com/) publishes its reflector data under CC BY 4.0
(https://dvref.com/aup/). The format has no room for text, so a file built
from DVRef lists sets header flags bit 0 and the reader shows the credit
"Directory data: DVRef (CC BY 4.0)"; `dvdir_fetch.py` prints DVRef's
attribution line when it writes such a file. The records are reshaped into
this format (that is the "changes were made" the licence asks to state).

DVRef's documented list endpoints are YSF, DMR networks, M17 (MREFD), P25 and
NXDN (`tools/dvdir_fetch.py` `SOURCES`; its D-STAR listings are disabled). FCS
and XLX are **not** DVRef endpoints: they are read from their own published
host files (`FCS_Hosts.txt`, `XLXHosts.txt`) passed with `--from`, so a build
that includes only those does not set the DVRef flag. One DVDIR.BIN can mix
any of these sources; the DVRef flag is set when any DVRef list contributed.

## Source list formats the builder reads

`tools/dvdir_fetch.py` and `crates/dvdir/src/parse.rs` read the published
amateur digital-voice host-file formats (see docs/PROVENANCE.md for the
source and date). One entry per line; a line is ignored from its first `#`.

- DMR masters (`DMR_Hosts.txt`): `name dmrid host password port` (whitespace).
  **The password is read and dropped — it never reaches DVDIR.BIN.**
- XLX (`XLXHosts.txt`): `name;host;default_room` (name is the XLX number;
  room 4001 = module A).
- YSF (`YSFHosts.txt`): `id;name;description;host;port;default_room`.
- FCS (`FCS_Hosts.txt`): `designator;name;[description]` (the designator is
  `FCS` + digits, server + room, e.g. `FCS00199`). No host or port in the
  file: both are derived from the room id at link time, so the entry's host
  stays empty. FCS is carried but not linkable yet (greyed out).
- M17 (`M17Hosts.txt`): `name host port` (name like `M17-XXX`; module at
  link time; default UDP port 17000).
- P25 (`P25Hosts.txt`), NXDN (`NXDNHosts.txt`): `number host port`.
- D-STAR DExtra (`DExtra_Hosts.txt`), DPlus (`DPlus_Hosts.txt`), DCS
  (`DCS_Hosts.txt`): `name host` (no port in the file; the port comes from
  the protocol).
- D-STAR repeaters (user CSV): a header row then rows; columns CALL (needed),
  GATEWAY, MODULE, FREQUENCY/FREQ, LAT, LON (both needed), NAME/LOCATION.
  A Maidenhead grid helper exists for CSVs that give a grid instead of
  lat/lon.
- Talk-group names (user CSV): columns NETWORK, NUMBER/TG (needed),
  NAME (needed).

Bad lines are skipped and counted, never fatal. Country is not present in the
host files (left blank); the YSF description and the repeater LOCATION fill
the location field, and a user can add country text in the CSVs.
