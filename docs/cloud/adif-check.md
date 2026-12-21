# cloud/adif-check: ADIF band, MODE and SUBMODE checked against the spec

Task (Bruce, 2026-12-20): check `crates/logbook`'s ADIF band table and the
MODE/SUBMODE values we write against the published ADIF specification, fix
the differences with tests that fail first, record the source.

## Source

ADIF **3.1.8**, released 2026-10-12, the newest version listed on
https://adif.org/ (page updated 3 November 2026):
https://adif.org/318/ADIF_318.htm, read 2026-12-20. Sections used: II.B
(import-only values are read, never written), III.A (enumerations are
case-insensitive), III.B.4 Band, III.B.10 Mode, III.B.25 Submode, III.C.1
(MODE is an Enumeration, SUBMODE a String). Neither adif.org nor the
specification page states a licence or terms of use. Recorded in
`docs/PROVENANCE.md`.

## Differences found and fixed

Each fix has a test that failed on master first
(`crates/logbook/tests/adif_spec.rs`, the new test in
`crates/emergency/src/checkin.rs`, `crates/awards/tests/adif.rs`); the
failing runs are in the commits' messages.

1. **Bands.** The 18 bands we had (2190m to 23cm) match the spec's edges
   exactly. Missing: 560m (0.501-0.504), 8m (40-45), 5m (54.000001-69.9),
   4m (70-71), 13cm (2300-2450), 9cm (3300-3500). Added. 6cm and up start
   beyond a `u32` of Hz (the log's frequency type), so they cannot be
   reached from a frequency and are left out (said in `band.rs`). Names stay
   upper case ("20M"): valid, enumerations are case-insensitive.
2. **MODE/SUBMODE written.** The writer put the log's mode name straight
   into MODE and never wrote SUBMODE. Now `logbook::mode` (tables from
   III.B.10 and III.B.25) maps it: FT4, JS8, Q65, FST4 -> MFSK + submode;
   PSK31/63/125, QPSK31 -> PSK + submode; USB/LSB -> SSB + submode;
   FMHELL, HELL80, FSKH245, SLOWHELL -> HELL + submode; JT65A/B/C -> JT65;
   NAVTEX -> TOR; DSTAR, DMR, C4FM, M17, FREEDV -> DIGITALVOICE + submode.
   Plain modes (CW, AM, FM, SSB, FT8, WSPR, JT65, JT9, MSK144, RTTY, SSTV,
   PKT, ARDOP, OLIVIA, HELL, FAX) are written as MODE alone.
3. **Import-only values** (II.B): all 42 import-only Mode values (PSK31,
   DSTAR, C4FM, FMHELL, HELL80, JT65A ...) were written as MODE. Each is a
   submode in III.B.25, so it is now written as that mode + submode.
4. **Names with no ADIF value.** DV, P25 and NXDN were written as MODE,
   which is not an enumeration value. The spec has no submode for P25 or
   NXDN. What it does say: MODE is an Enumeration, SUBMODE a String
   ("use enumeration values for interoperability"). So: P25 and NXDN ->
   MODE DIGITALVOICE, SUBMODE "P25"/"NXDN" (text, not enumerated: another
   program may not know it); DV (digital voice, system unknown) ->
   DIGITALVOICE with no submode; YSF -> DIGITALVOICE/C4FM.
5. **Reading.** SUBMODE was ignored, and DIGITALVOICE (12 characters) was
   cut to "DIGITALV" in the 8-character mode field. The reader now takes a
   SUBMODE that belongs to its MODE and fits the field (MFSK/FT4 -> FT4),
   reads DIGITALVOICE alone as DV, and keeps the MODE for a submode that is
   too long (OLIVIA 8/250 -> OLIVIA) or not that mode's (CW + USB -> CW).
   Everything written reads back to the same name.
6. **Dupes.** FREEDV, YSF, P25 and NXDN counted as data in `mode_group`;
   they are digital voice, so now phone (as DMR, C4FM, M17 already were).
7. **crates/emergency**: the net log wrote MODE DV/DMR/C4FM/P25/NXDN/M17
   and its own SUBMODE for USB/LSB. It now gives logbook USB, LSB, DSTAR
   (its DV is D-STAR), DMR, C4FM ... and logbook writes MODE/SUBMODE
   (one SUBMODE per record).
8. **crates/awards** has its own ADIF writer/reader: MODE now goes through
   `logbook::mode::to_adif` and SUBMODE is read (`from_adif`).

## Left alone, and why

- **firmware/** (not touched: off-limits for cloud sessions). Read only:
  `firmware/src/app/pota.c` and `contest.c` write their own ADIF. Their
  mode mapping is right for what they log (FT4 -> MFSK/FT4, PSK31 ->
  PSK/PSK31 in contest.c, DSTAR/DMR/C4FM/M17 -> DIGITALVOICE). But pota.c's
  band table stops at 70cm and lacks 560m, 8m, 5m, 4m (and 33cm, 23cm,
  13cm, 9cm), and pota.c's `adif_mode` does not map PSK31/63/125 to PSK
  (contest.c does PSK31 only). For the laptop session: use the crate's
  table or copy the six new bands, and map PSK names.
- `ADIF_VER` in headers stays 3.1.4: everything ShackBox logs today
  (DIGITALVOICE since 3.1.3, M17/FREEDV and submm since 3.1.4) is in
  3.1.4. The submode table also holds 3.1.5+ values (FT2, FREEDATA,
  RIBBIT ...) so files from other programs read right; if ShackBox ever
  logs one of those, bump `ADIF_VER`.
- `crates/awards` band slots (NAMES) do not include 560m, 8m, 5m: that is
  the award-slot list, not ADIF output; contacts there get no award slot.
- The spec's own Mode table (III.B.10) and Submode table (III.B.25)
  disagree in a few places (e.g. PSK125C12, PSK250C6 only in the Mode
  table; MFSK128 MFSK128L missing a comma). `mode.rs` uses III.B.25.
- CLAUDE.md still says "the ADIF band table is unchecked" (cloud sessions
  do not edit it): it can say checked against 3.1.8 once merged.

## Checks that ran (2026-12-20, this branch)

- `cargo test --workspace --release --no-fail-fast`: 2011 passed, 0
  failed, 31 ignored.
- `cargo clippy --workspace --all-targets -- -D warnings`: clean.
- `cargo build --release -p shackbox-ffi --target armv7a-none-eabihf`: ok.
- `make -C crates/shackbox-ffi/c test OPEN705=$PWD/firmware`: all C tests
  pass (only the log header's comment changed on the C side).
- Not run: the firmware's own tests (firmware/ untouched), anything on a
  radio, and no file written here was imported by another logging program.
