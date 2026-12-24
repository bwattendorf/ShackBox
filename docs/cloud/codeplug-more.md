# cloud/codeplug-more: more code-plug import and export

Built by a cloud session on 2026-12-24 with no radio, on branch
`cloud/codeplug-more` (from `codeplug`, which holds the first code-plug
work). PC-tested only; nothing keys a radio and nothing here changes
`tx_guard`, Transmit or Max TX Power. Not merged into master; Bruce's
local session reviews and merges. `firmware/`, `site/` and `CLAUDE.md`
were not touched; `web/` was.

Everything is in `crates/codeplug` (Rust) and mirrored in
`web/codeplug.js` (the browser builder), and every piece is checked
**byte for byte** on both sides against a Rust golden in
`crates/codeplug/tests/golden/` (both `cargo test -p codeplug` and
`node web/test/codeplug.test.js`). Sources for every external format are
in `docs/PROVENANCE.md`; the code-plug import/export table is in
`docs/CODEPLUG.md`.

## Built and tested

### Icom memory-channel CSV import (`crates/codeplug/src/icommem.rs`)

A second Icom importer, alongside the D-STAR repeater list: the
memory-channel CSV that CS-705 and the IC-705's own SD-card export
(`IC-705\Csv\MemoryCh\*.csv`) write. The exact header and a data row came
from a real IC-705 memory export and the IC-705 Advanced Manual
(PROVENANCE). Handled: `Dup` OFF/DUP+/DUP- with `Offset`, or `Split` ON
(transmit on `Frequency(2)`); `Mode` FM / FM-N (narrow) / AM / USB / LSB /
CW / RTTY / DV; the `TONE` tone-squelch type with `Repeater Tone`,
`TSQL Frequency`, `DTCS Code` and `DTCS Polarity`; DV keeps UR / RPT1 /
RPT2; the group becomes a zone; the `;` + decimal-comma locale form.
Each row takes the lowest free channel number (the Icom CH No is
group-relative). A split channel's own `(2)` tone settings are reported
`value dropped`. Golden: `icommem.txt`. Fixture:
`tests/data/icommem/MEM.csv` (fictional: Q-calls, ocean grids).

Builder: a dropped `*MemoryCh*`-style file is classified `icommem`
(distinguished from the repeater list by `CH No` + `TSQL Frequency` /
`DTCS Polarity` and no `Repeater Call Sign`).

### DVRef reflector lists into DESTINATIONS (`crates/codeplug/src/dvref.rs`)

Through `crates/dvdir`: the importer runs dvdir's published host-file
line parsers over a DVRef list and turns each reflector into a
DESTINATIONS row.

- **YSF** (`YSFHosts.txt`): a YSF reflector destination (its ID, host,
  port).
- **P25** (`P25Hosts.txt`), **NXDN** (`NXDNHosts.txt`): a P25 / NXDN
  reflector (REFLECTOR type, number, host, port).

Left out on purpose (reported nowhere, simply skipped): D-STAR
(XRF/REF/DCS) and M17 reflectors, because a code-plug reflector
destination for those modes needs a module letter (A..Z) that the host
files do not carry — the operator adds those by hand in
DESTINATIONS.CSV. DMR masters and XLX servers are networks, not talk
targets, so they are not destinations either. DVRef's AUP allows a site
to read the lists (CLAUDE.md, Bruce 2026-12-23). Golden: `dvref.txt`.
Fixtures: `tests/data/dvref/{YSFHosts,P25Hosts,NXDNHosts}.txt`
(fictional). Builder: files named `*YSFHosts*` / `*P25Hosts*` /
`*NXDNHosts*` are classified and imported.

### Export to CHIRP generic CSV (`crates/codeplug/src/chirpcsv.rs::write`)

The reverse of the CHIRP importer, writing the exact column names
`crates/chirp` documents (Location, Name, Frequency, Duplex + Offset, the
five tone columns + CrossMode, Mode, Skip, Comment, URCALL / RPT1CALL /
RPT2CALL). Duplex is always `+`/`-` (the exact shift) or `off`, so a
round trip through this crate reproduces every analog and D-STAR field;
the test imports the export back and asserts no row is refused. The
digital-voice network modes (DMR, YSF, P25, NXDN, M17) have no CHIRP
representation and are left out. Golden: `own.chirp.csv`. JS: `writeChirp`.

### Export to AnyTone CPS files (`crates/codeplug/src/anytone.rs`)

`write_channels` / `write_talkgroups` / `write_zones` write the
documented AnyTone AT-D878UV/D578UV/D868UV columns: Channel.CSV (analog
FM and DMR channels: name, RX/TX, A-Analog/D-Digital, band width, the
CTCSS/DCS decode and encode tones, Contact + Call Type + TG/DMR ID, Color
Code, Slot, PTT Prohibit for TX OFF), TalkGroups.CSV (the DMR talk groups
and private/all contacts) and Zone.CSV (members and RX frequencies joined
with `|`, the member field quoted when a name holds a comma). AnyTone
holds FM and DMR, so the D-STAR/YSF/P25/NXDN/M17 channels are left out
(the CHIRP export carries the D-STAR ones); the receive group list is
written `None` (AnyTone keeps it in a file this crate does not read). A
round trip through our own AnyTone importer keeps every field. Golden:
`own.anytone.txt`. JS: `anytoneChannels` / `anytoneTalkgroups` /
`anytoneZones`.

## Checks that ran

- `cargo test -p codeplug` — 14 tests, 0 failed (debug).
- `cargo clippy -p codeplug` — clean (no new warnings; no `allow`).
- `cargo fmt -p codeplug`.
- `cargo build -p codeplug --target armv7a-none-eabihf` — the crate is
  `no_std`; the new `dvdir` dependency builds for the firmware target.
- `cargo build -p shackbox-ffi` — the firmware C-interface crate, which
  depends on codeplug, still builds.
- `node web/test/codeplug.test.js` — 14 tests, 0 failed; the browser
  builder gives the same problems, CSV and card file, byte for byte, as
  the Rust goldens, for every new importer and exporter.

## Not done (left for the laptop / Bruce)

- **A browser render of the page's new export buttons** has not been
  taken. The save area now offers `chirp.csv` (CHIRP, analog + D-STAR)
  and `Channel.CSV` / `TalkGroups.CSV` / `Zone.CSV` (AnyTone, analog +
  DMR) built from the same tested exporters, and `node` loads the module
  and passes the page's no-inline-script / nothing-fetched test, but no
  headless screenshot of the download buttons was taken (no change to the
  build logic they call, which is tested).
- **Icom repeater/memory export** (ShackBox → an Icom repeater list or
  memory CSV): not built. CHIRP and AnyTone cover the common round trips.
- **D-STAR / M17 reflectors from DVRef into DESTINATIONS**: skipped
  (they need a module letter the host files lack). A future option: ask
  the operator for a default module, or import them without a module into
  a separate "reflectors to finish" view.
- **A real CS-705 / IC-705 memory export and a real DVRef list** have not
  been run through either side (the fixtures are hand-written to the
  published formats). Try one real file of each before relying on it.
- Nothing here has run on a radio (there is no radio in a cloud session);
  these are PC/browser tools and never key.
