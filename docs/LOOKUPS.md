# LOOKUP: a heard station's cached call lookups

Hold a row of the FT8 page (FT8, FT4 or JT65) and the LOOKUP popup opens
for the station that sent that message: what the card's lookup cache holds
for its call, one record per service (QRZ, HamQTH, RadioID, aprs.fi), each
on two lines: the name, town, state and country (RadioID's DMR ID), then
the grid, DXCC entity, CQ and ITU zones and the record's age, "stale"
once it is older than the service's freshness (30 days; aprs.fi 15
minutes). With no GPS time the age is left out. aprs.fi's record brings
its credit line. The release of the held row picks nothing and answers
nothing.

**From the card only.** This firmware fetches nothing: the radio has no
TLS yet, and the lookups' rules (docs/cloud/lookups.md: off until the
operator turns a service on and enters credentials, HTTPS only, only
stations heard, a daily cap) belong to the fetcher that will write the
cache. The popup builds no request, names no login, password or key,
writes nothing to the card and changes no setting; it never tunes or
keys (`tools/test_tx_paths.py`).

## The file

`\SHACKBOX\CONFIG\LOOKUP.BIN` (`LOOKUPS_FILE`, `SDF_LOOKUP` in
`src/fs/sd_paths.h`): shackbox-modes' card cache (`shackbox_lookup.h`,
`sbx_lookup_cache_*`): fixed 192-byte slots, each with its CRC, read
through `sbx_lookup_cache_find` (a call's freshest good record from a
service). The first 64 slots (12 KB) are read; a longer file is reported
and not shown. Nothing writes it yet; it is not the hotspot map's
`LOOKUP.CSV`.

## Memory

The file is read (by the remote task, `cfg_file.c`) into 12 KB lent from
the heap (`page_mem_take`) only until the popup's lines are made, then
given back; refused, the popup says so. Nothing stays in `.bss` but the
popup's few pointers.

## Files

- `src/app/lookup_view.c` the lines (no LVGL), host tested:
  `src/tests/test_lookup_view.c` on the library's PC build, else the
  simulator's stand-in `src/sim/fake_lookup.c`.
- `src/app/lookup_ui.c` the popup; `src/app/ft8_ui.c` the held row.
- `sim/scripts/lookup.txt`: the popup in the simulator, from a made-up
  `sim/card/SHACKBOX/CONFIG/LOOKUP.BIN` only the stand-in reads.

## Not checked on a radio

The long press on a row (LVGL's 400 ms) with the radio's touch panel,
and that its release never answers the row.
