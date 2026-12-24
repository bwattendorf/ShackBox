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
`codeplug-radio`, from `beta4` with `cloud-rest` merged):

| Piece | In the default build? | What it does |
|---|---|---|
| 1. CODEPLUG.BIN reader (`app/cp_card.c`) | yes | opens `\SHACKBOX\CONFIG\CODEPLUG.BIN` a block at a time, checks it, says why a file is refused |
| 2. Caller line (`app/cp_call.c`, `call_ui.c`) | **no**: only with `CPLUG=1` (`make clean` first) | names a heard DV station and talk group from the code plug; IDS.BIN as before without one |
| 3. Pages (picker, callsign search, nearest) | not built yet | waits for the memory change (branch `memmap`) |
| 4. Picking a channel | not built yet | waits for the memory change |

Why: APP.BIN's RAM is full (CLAUDE.md "APP.BIN IS FULL"). Piece 1 leaves
33,076 bytes free (floor 32,768). The caller line needs 7,788 bytes more
than there is (a `CPLUG=1` build has 24,980 free). The memory change
frees about 660 KB; after it is merged, `CPLUG=1` becomes the default and
pieces 3 and 4 are built.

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
   channel 12 (150.000 MHz, outside the band plan).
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

### Piece 2: the caller line (`CPLUG=1` build only)

Only on a card built with `make clean; make CPLUG=1` (until the memory
change is merged, this build is over the RAM floor and FAILS to link: so
this section is for after the memory change, or for a bench build with
the floor check off, which is never released). Receive only.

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
   IDS.BIN as before.
7. **No stall.** Callers looked up while audio plays: no drop-outs; a
   first call may show the ID for a moment before the name (the lookup
   is in the card task, and given up on after 1.5 s).

### Transmit check (Bruce present; dummy load, low power)

The code plug must change nothing about transmit. With the test
`CODEPLUG.BIN` on the card:

1. Power on: Transmit is OFF (SET > Function); a key-up is refused,
   `transmit is off (SET > Function)`.
2. Transmit ON, Max TX Power at its lowest, dummy load on: one short FM
   key-up on 146.520 MHz behaves as on beta.3 (keys, Po as before).
3. Tune 150.000 MHz (channel 12's frequency, outside the band plan):
   the key-up is refused, `TX refused: outside the amateur band`, as
   without a code plug.
4. Transmit OFF again.

### Pieces 3 and 4 (not built yet)

The code plug pages (zones, then channels; a site's modes; callsign
search; nearest repeaters from GPS, "GPS off" / "no GPS fix" said) and
picking a channel (frequency, mode, offset or split, tones, DMR colour
code / slot / talk group, YSF DG-ID, NXDN RAN, M17 CAN, D-STAR UR/RPT1/RPT2
through the radio's own setters; a TX OFF channel receive-only; tx_guard
deciding at every key-up) are not on the radio yet. Their steps go here
when they are built, after the memory change.
