# Beta.4 radio tests

Each beta.4 feature gets its radio test steps here before it is called
done (CLAUDE.md, "APP PLATFORM IS BETA.4": beta.4 work is on branch
`beta4` and needs a lot of radio testing with Bruce). Receive steps need
the radio on DC + USB + antenna; nothing keys unless a step says so, and
every transmit step is on a dummy load at low power with Bruce at the
bench.

Write down for each run: the build (branch and commit), the card, what
was seen, pass or fail, and the log lines (`log` on the USB console) for a
failure.

## Code plug database

docs/CODEPLUG.md is the design. What is built on the radio side (branch
`codeplug-radio`: `beta4` with `cloud-rest` and `memmap` merged), all
in the default build:

| Piece | Where | What it does |
|---|---|---|
| 1. CODEPLUG.BIN reader | `app/cp_card.c` | opens `\SHACKBOX\CONFIG\CODEPLUG.BIN` a block at a time, checks it once, says why a file is refused |
| 2. Caller line | `app/cp_call.c`, `call_ui.c` | names a heard DV station and talk group from the code plug; IDS.BIN as before without one |
| 3. CODE PLUG page | `app/cp_ui.c`, `app/cp_list.c` | MENU > DIGITAL (tools page, after PRESETS) > CODE PLUG: zones, then channels; a site's modes; callsign search; nearest channels from GPS |
| 4. Picking a channel | `app/cp_tune.c`, `drivers/tx_guard.c` | touching a channel sets the radio to it through its own setters; a TX-off channel is receive only |

The `CPLUG=1` switch of the first build is gone: with the memory change
merged the default build has about 800 KB free.

### The test file (made-up data only)

Never put real RadioID or RepeaterBook data in the repo. For the bench,
build the card file from the made-up test plug that ships with the crate:

1. Open the code plug builder (`web/codeplug.html`, the site's
   `codeplug.html`; it runs offline and uploads nothing).
2. Drop the five files of `crates/codeplug/tests/data/own/`
   (`CHANNELS.CSV`, `DESTINATIONS.CSV`, `RXGROUPS.CSV`, `ZONES.CSV`,
   `PEOPLE.CSV`) on "Drop CSV files here". Region "USA and others", then
   **Build the code plug**. Expected report, as
   `crates/codeplug/tests/golden/own.problems` lists it: 14 channels, 11
   destinations, 5 stations, 23 rows refused
   (the file was made with them: a channel again, a bad mode, tone, code,
   name, destination, position, site, RX group; an unknown zone channel;
   bad people rows), and 2 channels receive-only: channel 11 (TX off) and
   channel 12 (150.000 MHz, outside the band plan). Only channel 11 is
   receive-only in the card file itself (no TX frequency); channel 12
   keeps its TX frequency there, and the radio's band plan refuses it at
   the key-up (transmit check, step 5).
3. Under "Check and save", the `CODEPLUG.BIN` link saves the card file.
   Its bytes must equal `crates/codeplug/tests/golden/own.bin` (8,704
   bytes; `fc /b` on Windows, `cmp` on Linux): the builder and the Rust
   compiler write the same file. If they differ, stop and report it; do
   not use the file.
4. Make three bad copies for the refusal steps:
   - `BADCRC.BIN`: `CODEPLUG.BIN` with one byte near the end changed (any
     hex editor; not the first 16 bytes);
   - `NOTCP.BIN`: any text file renamed;
   - `SHORT.BIN`: `CODEPLUG.BIN` cut to its first 8,192 bytes.

For the caller-line steps on the air, a second plug with stations you
will really hear can be built from your own RadioID download
(`user.csv`, dropped on the builder with the five files). It stays on
your card and PC only: never commit it, never attach it to an issue.

### Piece 1: the reader (default build)

The card's console command is `ids` (USB console), which now prints a
`CODEPLUG.BIN:` line after IDS.BIN's.

1. **No file.** Card without `\SHACKBOX\CONFIG\CODEPLUG.BIN`; start the
   radio. `ids` says `CODEPLUG.BIN: none`. DMR / D-STAR calls show their
   callers from IDS.BIN exactly as on beta.3 (same names for the same
   IDs).
2. **The test file.** Copy `CODEPLUG.BIN` to `\SHACKBOX\CONFIG\`, start
   the radio. Within 5 s `ids` says `checking (N%)`, then
   `ready, 14 channels, 3 zones, 5 stations, N sites` (write down N:
   the test channels name up to 4 sites, Q1RPT, Q2YSF, Q3P25, Q4M17), and
   `log` has a `CODEPLUG.BIN: 14 channels, 5 stations` line. The check
   runs once: `ids` again a minute later shows the same `checks 1`.
3. **No stall while checking.** With a big file (build one from a full
   RadioID `user.csv`, your own download, kept off the repo), restart and,
   while `ids` still says `checking`, listen to a DMR or D-STAR call and
   turn the dials: the audio must not drop out and the screen must not
   stall. Note how long the check takes (`ids` until `ready`).
4. **Refusals.** Replace `CODEPLUG.BIN` with each bad copy (renamed to
   `CODEPLUG.BIN`), one at a time, with the radio running (card out, copy,
   card in) or restarted. Within 5 s, or after the check for the CRC one,
   `ids` and the log say exactly (the texts of docs/CODEPLUG.md):
   - `BADCRC.BIN`: `refused (code plug damaged (CRC))`
   - `NOTCP.BIN`: `refused (not a code plug file)`
   - `SHORT.BIN`: `refused (code plug damaged (sizes))`

   Each time the callers come from IDS.BIN as in step 1. A refused file
   is not checked again: `checks` does not grow while it stays.
5. **Change and removal.** Put the good file back: `checking`, then
   `ready` (checked again, as it changed). Delete it: `none` within 5 s.
6. **Card out.** Take the card out while `ready`: no lockup; `ids` says
   `none` or `refused (card read error)`; put it back: `ready` again
   without a restart.

### Piece 2: the caller line

Receive only. Use your own plug with stations you will really hear (see
above: it stays off the repo); the made-up test file has no station on
the air.

1. **DMR by ID.** A station in your plug's PEOPLE calls: the call line
   shows its callsign, name and place from the code plug (not IDS.BIN's
   text, where they differ), `ID nnnnnnn` under it. A station that is a
   private contact in DESTINATIONS shows the contact's name.
2. **Talk group name.** A group call to a talk group named in
   DESTINATIONS shows `TG 91 <name>`.
3. **Not in the plug.** A caller not in it: its talker alias if it sends
   one, else the ID number; IDS.BIN is not asked.
4. **D-STAR, YSF, M17 by callsign.** A caller in PEOPLE: its name and
   place; `/suffix` and the D-STAR message are kept.
5. **NXDN, P25 by ID.** As step 1 with the NXDN or P25 ID column.
6. **No people.** A plug without PEOPLE (a CHIRP import): callers from
   IDS.BIN as before. No CODEPLUG.BIN at all: the same.
7. **No stall.** Callers looked up while audio plays: no drop-outs; a
   first call may show the ID for a moment before the name (the lookup
   is in the card task, and given up on after 1.5 s).

### Piece 3: the CODE PLUG page

With the test `CODEPLUG.BIN` on the card. MENU > DIGITAL, the operator's
tools page (KEYER, MORSE, VOICE MEM, DMM, APPS, PRESETS): the CODE PLUG
tile is the one after PRESETS. Opening the page keys nothing; touching a
channel tunes the radio (piece 4).

1. **No file / checking / refused.** Without the file the page says `No
   code plug: put CODEPLUG.BIN in SHACKBOX\CONFIG`; right after the card
   goes in, `Checking CODEPLUG.BIN: n%` (counting up), then the zones;
   with `BADCRC.BIN` as the file, `CODEPLUG.BIN refused: code plug
   damaged (CRC)`. No list is shown in any of these.
2. **Zones.** The title is `Zones (* all channels)`; rows `* (14)`,
   `Test Site (4)`, `Digital (4)`, `Simplex (2)`.
3. **A zone.** Touch `Test Site`: title `Zone Test Site   1-4 / 4`, rows
   1 to 4, each with its number, name, frequency, mode and shift (1
   `-0.600`, 2 DMR `+5.000`, 3 and 4 DV `-0.600`). Touch `Simplex`:
   channels 10 and 13, no shift.
4. **All channels, paged.** ZONES, then `* (14)`: rows 1-8, title `All
   channels   1-8 / 14`; MORE: 9-14 (channel 11 `RX only`); MORE again:
   back to 1-8. Turn MULTI past the last row: the next page; before the
   first: the page before.
5. **Site.** Pick channel 2 (touch it), then SITE: `Site Q1RPT: its
   modes`, channels 1, 2, 3 and 4. Pick channel 10 (no site) and SITE:
   `Pick a channel with a site first`.
6. **Callsign search.** CALL, type `Q1`, OK: `Stations from Q1`, Q1AAA
   (`9990001  Alpha Tester, Testville`) and Q1BBB. CALL, empty, OK:
   `Stations from *`, all five stations of the file. CALL `X`: `Nothing
   here`.
7. **Nearest.** With GPS off (SET > GPS): NEAR says `GPS is off: no
   nearest list`. With GPS on and no fix (indoors): `No GPS fix yet`.
   With a fix: the test file's made-up sites are at sea (10.5 N 30.25
   W), more than three degrees from anywhere you are, so `Nothing here`
   is right. For a real list, add a made-up channel with your own LAT and
   LON to a copy of `CHANNELS.CSV` (kept off the repo), build, and NEAR
   lists it first, with its distance (`0 km` to a few km) in front.
8. **Card out.** Take the card out while the page is open: the page
   says the file is gone (no lockup); put it back: the list comes back.

### Piece 4: picking a channel (receive)

Touching a channel sets the radio; the note at the bottom says `Tuned CH
n name`, and what could not be set (`; not set: ...`). Check each on the
radio's own pages, not only on this one:

| Channel | Expect |
|---|---|
| 1 Q1RPT FM | 146.940 FM, DUP- 600 kHz (the 2 m offset), TSQL 100.0 Hz |
| 2 Q1RPT DMR TG9 | 442.0125 DMR, DUP+ 5 MHz; SET > DV Modes > DMR: CC 1, TS 2, TX TG 9 |
| 3 Q1RPT DV | 145.130 DV, DUP-; MENU > CS: UR `CQCQCQ`, R1 `Q1RPT  B`, R2 `Q1RPT  G` |
| 4 Q1RPT REF | as 3, UR `REF999CL` (link REF999 C) |
| 5 YSF ROOM | 440.500 YSF, DUP+; DG-ID TX 10, RX all |
| 6 P25 TG10200 | 441.700 P25, NAC 293, TG 10200 |
| 7 NXDN 65000 | 441.100 NXDN, RAN 1, group 65000 |
| 8 M17 REFLECT | 433.475 M17, CAN 5; `not set: DV code or destination` (a reflector is the hotspot's) |
| 9 M17 CALL | 433.475 M17, destination Q1BBB, CAN 0 |
| 10 Simplex 2m | 146.520 FM, SIMPLEX, no SPLIT |
| 11 NOAA | 162.550 WFM, `receive only (its TX is off)` |
| 13 Quoted, name | 446.000 FM narrow (FM-N), DTCS 023 |

Also:

1. With the Auto Repeater ON, pick a simplex channel inside a repeater
   output range (none in the test file: build one, e.g. 146.940 with no
   TX column): the note says `the Auto Repeater adds a shift`.
2. Pick a channel while transmitting (Bruce, dummy load, low power,
   holding PTT): `Not while transmitting`; nothing changes.
3. The radio's own settings change as if set by hand: the 2 m and 70 cm
   offsets, DUP, SPLIT, the tone and the DV fields stay as picked after a
   restart (they are saved), the receive-only refusal does not (see
   below).

Known limits (write down if they get in the way):

- A repeater channel's offset becomes the band's offset (SET > Function
  > the 2 m / 70 cm offset): picking channel 2 sets 70 cm's to 5 MHz for
  every 70 cm repeater after it. A shift the band offset cannot hold
  (not whole kHz, over the radio's maximum, or across bands) goes in as
  SPLIT.
- The DMR receive talk group filter is left at "any", and the code
  plug's RX group lists are not applied: you hear every group on the
  slot, as with the radio's own DMR page.
- The Auto Repeater (SET > Function) is not turned off by a simplex
  channel; it is said instead (step 1 above).

### Transmit check (Bruce present; dummy load, low power)

The code plug only ever narrows transmit: tx_guard decides every key-up
as without it. With the test `CODEPLUG.BIN` on the card, Max TX Power at
its lowest and the dummy load on:

1. Power on: Transmit is OFF (SET > Function); pick channel 10, key: the
   key-up is refused, `transmit is off (SET > Function)`. Picking never
   turns Transmit on.
2. Transmit ON. Pick channel 10 (146.520 FM simplex): one short key-up
   behaves as on beta.3 (keys, Po as before, the power cap as set).
3. Pick channel 11 (NOAA, TX off): key: refused, `TX refused: code plug
   channel: receive only`. Tune to 146.520 by hand (off the channel),
   key: keys as in step 2.
4. Pick channel 11 again, switch the radio off and on: the refusal is
   gone with the restart (not saved), and Transmit is OFF again.
5. Pick channel 12 (`Out of band`, 150.000 MHz FM; the builder's report
   calls it receive only, but the card file keeps its TX frequency): key:
   refused, `TX refused: outside the amateur band`, the band plan's own
   refusal, as without a code plug.
6. Pick channel 1 (146.940 DUP-): key briefly: the radio transmits on
   146.340 (check the SDR or a second radio), the tone 100.0 Hz on it.
7. Transmit OFF again.
