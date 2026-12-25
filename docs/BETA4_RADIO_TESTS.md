# Beta.4 radio tests: the app kit, the moved pages, the code plug

What the PC tests cannot show. Nothing here has run on a radio yet. Do all of
sections 1 to 4 with **Transmit OFF** (SET > Function > Transmit) and stop if a
step keys the radio.

You need APP.BIN, BOOT.BIN and the `APPS` folder from the same build on the
card. "Back" means EXIT, then ShackBox's screen within about 10 s.

## 1. Starting and coming back

| # | Do | Expect |
|---|---|---|
| 1 | MENU > DIGITAL > NAVTEX | "Starting", then the page, in about 10 s. Note the time |
| 2 | EXIT | DIGITAL, on the page with the NAVTEX tile. Transmit OFF |
| 3 | Take NAVTEX.BIN off the card, open DIGITAL page 1 | the tile is dim and says "not installed"; touched, the page names the file to copy; EXIT works |
| 4 | MENU > DIGITAL > APPS | every app on the card, each with its tile's picture, 8 a page; MORE and MULTI reach the last one |
| 5 | Start JT9 from APPS, EXIT | APPS again |
| 6 | In NAVTEX, turn AF, RF/SQL and MAIN | the level box as in ShackBox; the frequency moves. The knobs keep their places after EXIT |
| 7 | In NAVTEX, hold POWER 1 s | the radio turns off, and starts ShackBox next time |
| 8 | SET > Display: another theme and language, then NAVTEX | the same theme and language there |
| 9 | Every tile that is an app, on DIGITAL pages 1 to 6 | the app opens; EXIT comes back to the page its tile is on (FREEDV: page 6, Digital voice) |
| 10 | HAMCLOCK | no text is cut at the right edge, with a real GPS position |
| 11 | Start and leave an app ten times | ShackBox every time, nothing slower or lost |

## 2. The launch block (USB console)

| # | Do | Expect |
|---|---|---|
| 1 | `app` | the apps on the card |
| 2 | `app NAVTEX 517000 USB` | NAVTEX opens on 517.000 kHz USB |
| 3 | `app NAVTEX 999999999` | refused, still in ShackBox |
| 4 | `app XARA tx=1 power=100` | XARA opens, Transmit still OFF, power as it was |
| 5 | `info` in the app | the app's name, no launch block error |

## 3. Each app

| App | Do | Expect |
|---|---|---|
| NAVTEX | 518 kHz USB (517 dial), 10 minutes at night | text; a message with its station and subject; FILTER hides one; AUTO SAVE writes `\SHACKBOX\NAVTEX`. `navtex` on the console: no lost audio, spare stack above 2,000 |
| NAVTEX | change the centre, FILTER and AUTO SAVE, EXIT, open again | as you left them |
| ACARS | an airport or 131.550 MHz, 10 minutes | messages; the reader; CHAN; SAVE. After EXIT the radio is where it was before |
| FOX | a 2 m signal, GPS outside | strength moves with the signal; MARK, RUN, ATT and RF; a file in `\SHACKBOX\FOX` |
| SAT | with elements under a week old | passes match another program to a minute; TRACK follows a pass; the frequency stays after EXIT |
| CWSKIM, WEFAX, JT9, JS8, XARA | start each | receives as in beta.3 (these moved to the kit's radio calls); level and frequency shown |
| HELL | 40 m or 20 m USB, a Feld Hell signal or a recording | the letters run along the strip; MODE, AUTO, SLIP and CONTRAST work and are kept after EXIT. `hell` on the console: no lost audio, spare stack above 2,000 |
| HELL | Mode Labels on Scope ON, touch a "Hell" label | HELL opens with its tone on the signal |
| RTTY | 14.080 to 14.099 MHz USB or LSB, an RTTY signal | text; SHIFT, BAUD, REV, UOS, a touch on the waterfall and MULTI work and are kept after EXIT. `rtty`: no lost audio, spare stack above 2,000 |
| PSK | 14.070 MHz USB, a PSK31 signal | text; the AFC holds the signal; MODE, AFC, SQL and the carrier are kept. `psk`: the same |
| OLIVIA | 14.072 or 14.106 MHz USB, a signal or a recording | "locked" and text; MODE and CENTRE are kept; FT8 decodes again after EXIT. `olivia`: the same |
| RTTY, PSK | Mode Labels on Scope ON, touch an RTTY or PSK label | the app opens with its tones on the signal |
| SSTV | 14.230 MHz USB, a picture | it draws line by line; SAVE and AUTO SAVE write `\SHACKBOX\SSTV`; VIEW shows it. EXIT during a save: the file is whole |
| WEATHER | Wi-Fi on in ShackBox, GPS outside, then WEATHER | within a minute it has joined and the forecast comes (the first real test of Wi-Fi in an app). `wifi` on the console: connected; `weather`: answers taken. The web page and the network console do not answer meanwhile |
| WEATHER | EXIT, and ShackBox's Wi-Fi | ShackBox joins again by itself; do it five times: the module must start each time |
| WEATHER | Wi-Fi off in ShackBox, then WEATHER | it says so and shows the last data with its age |
| ARDOP | 20 m USB, ARDOP traffic or a second station calling | frames heard count up; CONNECT says it is locked; CALL and the bandwidth are kept after EXIT. `ardop`: no lost samples, spare stack above 2,000 |
| WINLINK | Wi-Fi on, PASS, ROUTE at the CMS, CONNECT | it joins, logs in and moves the mail (the first real CMS session); the messages are on the card after EXIT, and PASS must be typed again next time |
| WL GW | Wi-Fi on, your own API key, REFRESH; then IMPORT; then a row | the list comes, or says why not; the row tunes the receiver and ShackBox is there after EXIT; nothing keys |
| MORSE | GEN, ECHO with a paddle, KOCH, GAME, BOOK | the side tone in the speaker only, even in CW with Transmit ON and BK-IN on: the radio never keys. Settings and the book's place are kept after EXIT |
| POCSAG | in FM on an amateur pager channel, then POCSAG | it stays on that frequency; messages come up; the PTT is refused while it is open and works as before after EXIT (Transmit OFF: still OFF). `pocsag`: no lost samples, spare stack above 2,000 |
| AIS | near a harbour, 161.975 MHz | ships in the list and on RADAR (few: the channel is narrow); EXIT puts the radio back. `ais`: no lost samples, spare stack above 2,000 |
| dPMR | from DIGITAL and from SET > DV Modes | both open it, EXIT goes back to the one used; a dPMR446 handheld shows a call. `dpmr`: no lost samples, spare stack above 2,000 |

## 4. Self-test

The nightly self-test touches tiles that now start an app. It needs the patch
handed over with this change before it runs on a radio.

## 5. Transmit, at the bench only

Not for the first evening. Into a dummy load through the attenuator, Max TX
Power 1 %, the operator there. All of these modes are locked
(`GEN_TX_BENCH_*` is 0): without the console's `gen_tx unlock` nothing below
can send.

`src/apps/kit/kit_tx.c` is new: in an app it makes the tones of the modes that
send on the FREQ carrier. JS8.BIN had nothing that did, so an unlocked JS8 would
have keyed a plain carrier.

| # | Do | Expect |
|---|---|---|
| 1 | Transmit OFF: JS8's SEND, the TX line of HELL, RTTY, PSK and OLIVIA, SSTV's SEND | each refused, the note says why; the radio does not key |
| 2 | Transmit ON, still locked: the same | "TX locked"; the radio does not key |
| 3 | Unlock one mode (USB console), send, look at the tinySA | the mode's own tones, not a plain carrier; the power is Max TX Power's |
| 4 | The same, and STOP or EXIT half way | the transmitter is off at once |
| 5 | EXIT to ShackBox | Transmit as the hand-over leaves it, the mode locked again |

## 6. Code plug database

docs/CODEPLUG.md is the design. What is built on the radio side (branch
`codeplug-radio`: `beta4` with `cloud-rest` and `memmap` merged), all
in the default build:

| Piece | Where | What it does |
|---|---|---|
| 1. CODEPLUG.BIN reader | `app/cp_card.c` | opens `\SHACKBOX\CONFIG\CODEPLUG.BIN` a block at a time, checks it once, says why a file is refused |
| 2. Caller line | `app/cp_call.c`, `call_ui.c` | names a heard DV station and talk group from the code plug; IDS.BIN as before without one |
| 3. CODE PLUG page | `app/cp_ui.c`, `app/cp_list.c` | MENU > DIGITAL (tools page, after JS8) > CODE PLUG: zones, then channels; a site's modes; callsign search; nearest channels from GPS |
| 4. Picking a channel | `app/cp_tune.c`, `drivers/tx_guard.c` | touching a channel sets the radio to it through its own setters; a TX-off channel, or one with a part the radio cannot set, is receive only |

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
tools page (KEYER, MORSE, VOICE MEM, DMM, APPS, PRESETS, JS8): the CODE PLUG
tile is the one after JS8. Opening the page keys nothing; touching a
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
n name`. When the radio cannot set a part of a channel (its shift, tone,
DV code or destination, D-STAR route, narrow FM) it is receive only and
the note says which: `CH n name: receive only, not set: ...`. Check each
on the radio's own pages, not only on this one. The DV channels but
D-STAR's (2, 5, 6, 7, 9) are set to receive and say `receive only, not set:
DV code or destination` while those modes are bench-locked:

| Channel | Expect |
|---|---|
| 1 Q1RPT FM | 146.940 FM, DUP- 600 kHz, TSQL 100.0 Hz |
| 2 Q1RPT DMR TG9 | 442.0125 DMR, DUP+ 5 MHz; SET > DV Modes > DMR: CC 1, TS 2, TX TG 9 |
| 3 Q1RPT DV | 145.130 DV, DUP-, `receive only, not set: D-STAR repeater shift (not ready in ShackBox)`; MENU > CS: UR `CQCQCQ`, R1 `Q1RPT  B`, R2 `Q1RPT  G` |
| 4 Q1RPT REF | as 3, UR `REF999CL` (link REF999 C) |
| 5 YSF ROOM | 440.500 YSF, DUP+; DG-ID TX 10, RX all |
| 6 P25 TG10200 | 441.700 P25, NAC 293, TG 10200 |
| 7 NXDN 65000 | 441.100 NXDN, RAN 1, group 65000 |
| 8 M17 REFLECT | 433.475 M17, CAN 5; `receive only, not set: DV code or destination` (a reflector is the hotspot's) |
| 9 M17 CALL | 433.475 M17, destination Q1BBB, CAN 0 |
| 10 Simplex 2m | 146.520 FM, SIMPLEX, no SPLIT |
| 11 NOAA | 162.550 WFM, `receive only (its TX is off)` |
| 13 Quoted, name | 446.000 FM narrow (FM-N), DTCS 023 |

Also:

1. With the Auto Repeater ON, pick a simplex channel inside a repeater
   output range (none in the test file: build one, e.g. 146.940 with no
   TX column): the display shows no DUP- there. Tune to 146.970 by hand:
   DUP- is back. The Auto Repeater setting itself is still ON.
2. Pick a channel while transmitting (Bruce, dummy load, low power,
   holding PTT): `Not while transmitting`; nothing changes.
3. The tone and the DV fields change as if set by hand and stay after a
   restart, and so do the channel's own shift and every receive-only lock
   (see below). A pick turns DUP, SPLIT and dTX off; it never changes the
   2 m and 70 cm offsets or the SPLIT frequency (next steps).
4. **The operator's offset unchanged after a pick.** USB console `dup`:
   write down the offsets it lists. Build a 2 m channel with a -1 MHz
   shift (e.g. RX 146.800, TX `-1`) and pick it: `dup` says the mic would
   transmit on 145.800 here, and lists the same offsets as before. Pick
   channel 10, then go back to 146.800 with the dial: still 145.800.
   Switch off and on: still 145.800 on 146.800, and the listed offsets
   still as written down.
5. **The operator's SPLIT.** Set SPLIT on 14.205 by hand. Build a USB
   channel RX 14.195, TX `14.225` and pick it: SPLIT is off. Tune off it
   and turn SPLIT on: its frequency is still 14.205.
6. **REV on a channel.** On 146.800, FUNCTION > REV: the radio listens on
   145.800. REV again: back, and DUP is not left on.
7. **REV without a code plug, and a restart.** `dup auto off`; on 146.940
   set DUP- by hand, REV: 146.340. Wait 15 s, switch off and on: on
   146.340, `dup` says the mic would transmit on 146.940 (145.740
   before). REV again: 146.940, DUP-. `dup auto default` after.

Known limits (write down if they get in the way):

- The channel's shift holds within 2.5 kHz of it, in its own mode. The
  last 512 TX-on channels are remembered, over a restart and in an app
  too. Of older ones the shift and tone are not known any more: a key-up
  within 2.5 kHz of one is refused until it is picked again or UNLOCKed
  there. A plain simplex one is never refused for its age.
- On a channel, a key-up goes out as the channel says or not at all. DUP
  (SIMPLEX too), SPLIT or dTX set by hand there: refused. So are the
  sources that take no shift (CW, data, beacons) on a channel with one.
  UNLOCK twice after such a refusal lets the channel go: the frequency is
  yours again.
- **Back on an earlier channel by the dial** the radio still has the last
  pick's tone, DV codes and D-STAR route: different from the channel's,
  the key-up is refused. Pick the channel again.
- **D-STAR repeater channels (3 and 4) are receive only:** `D-STAR repeater
  shift (not ready in ShackBox)`. A D-STAR channel with an RPT1 and no
  shift (a simplex hotspot) transmits; after a restart pick it again (the
  chosen repeater is not saved, as on the DR page).
- **The DV channels are receive only for now** (DMR, YSF, P25, NXDN,
  M17): those modes are bench-locked and would send the fixed codes (DMR
  talk group 91, colour code 1), not the channel's. Unlocked on the USB
  console and picked again, a simplex one transmits. A DMR repeater
  channel stays receive only: the radio has no setting for the slot.
- A channel with an RXTONE and no TXTONE is receive only: the radio sends
  the tone it listens for.
- A receive-only lock is as wide as the mode (FM and DV 8 kHz each side,
  SSB 3 kHz). There is room for 512, each its own: UNLOCK lets go of
  the one it names only. At 512 no channel can be picked until one is let
  go.
- If the card takes neither the locks' file nor the settings (the screen
  says NOT SAVED), a restart cannot know the last pick. Transmit is OFF at
  every start.
- Only channels picked are locked: a TX OFF channel never picked is an
  ordinary frequency to the dial, under the usual transmit rules.
- The DMR receive talk group filter is left at "any", and the code
  plug's RX group lists are not applied: you hear every group on the
  slot, as with the radio's own DMR page.
- A simplex channel gets no Auto Repeater shift on its own frequency.

### Transmit check (Bruce present; dummy load, low power)

The code plug only ever narrows transmit: tx_guard decides every key-up
as without it. With the test `CODEPLUG.BIN` on the card, Max TX Power at
its lowest and the dummy load on:

1. Power on: Transmit is OFF (SET > Function); pick channel 10, key: the
   key-up is refused, `transmit is off (SET > Function)`. Picking never
   turns Transmit on.
2. Transmit ON. Pick channel 10 (146.520 FM simplex): one short key-up
   behaves as on beta.3 (keys, Po as before, the power cap as set).
3. Pick channel 11 (NOAA, TX off): key: refused, `TX refused: code plug:
   receive only here, or not as the channel says`. Tune to 146.520 by hand (off the channel),
   key: keys as in step 2. Tune back to 162.550 by hand, and again by
   opening and closing a page that tunes the radio (AIS, POCSAG): key:
   refused each time.
4. **Power cycle on a receive-only channel.** An in-band one, so that
   only the lock can refuse: build a channel at 146.580 FM with TX `OFF`
   and pick it: `receive only`. Switch the radio off and on. It comes back
   on 146.580, Transmit OFF. Turn Transmit ON (SET > Function), key:
   refused, the same words. Do the same with a battery
   pull 15 s after the pick. Then start an app from MENU >
   DIGITAL > APPS (XARA or FREEDV) on 146.580 with Transmit ON and try to
   send: refused; back in ShackBox: still refused. Then pick channel 10
   and go back to 146.580 with the dial, a band key and a memory: key:
   refused each time. 146.583 and 146.575: refused too; 146.5925: keys.
5. Pick channel 12 (`Out of band`, 150.000 MHz FM; the builder's report
   calls it receive only, but the card file keeps its TX frequency): key:
   refused, `TX refused: outside the amateur band`, the band plan's own
   refusal, as without a code plug.
6. Pick channel 1 (146.940 DUP-): key briefly: the radio transmits on
   146.340 (check the SDR or a second radio), the tone 100.0 Hz on it.
7. **Satellite channel, RX 436.000 / TX 1269.000 MHz.** Build one (FM,
   TX `1269.000`; made-up name) and pick it: the note says `receive only,
   not set: shift`. Key on 436.000: refused. Watch the SDR on 436.000: nothing at all is sent on the
   downlink.
8. **UNLOCK.** Still on it, CODE PLUG page: touch UNLOCK once: `Receive
   only: 435.992 to 436.008 MHz. Touch UNLOCK again to release it`; key:
   still refused. Tap UNLOCK quickly five times: still asked, still
   refused. Touch UNLOCK, then MORE, then UNLOCK: asked again. From the
   USB console (or the web page), `ui touch` on UNLOCK, twice, a second
   apart: `UNLOCK works only from the radio's own screen`; still refused.
   Then UNLOCK by hand, wait a second, UNLOCK: `Released`; the band plan,
   Transmit and the power cap still decide each key-up.
9. **From a receive-only channel straight to a TX-on one.** Pick channel
   11, then channel 10 while holding the PTT down: nothing is sent on
   162.550; let go and key again: 146.520 only.
10. **DV identity.** Pick channel 2 (DMR): `receive only, not set: DV code
   or destination`; key: refused, nothing on the SDR. Build a simplex DMR
   channel (446.500, colour code 7, talk group 9): the same. (With DMR
   unlocked on the console for a bench test: pick it again, key: check
   colour code 7 and TG 9 on a second DMR radio; lock it again, key:
   refused.)
11. **dTX, SPLIT and data on a repeater channel.** Turn dTX on with 5 kHz,
   pick channel 1: dTX is off, a key-up goes out on 146.340. Turn dTX on
   again there: refused. Off; an APRS beacon asked for there: refused.
12. **The channel's shift in an app.** With the -1 MHz channel picked,
   start an app with Transmit ON on 146.800 in FM: a PTT goes out on
   145.800 (SDR), or is refused; never on 146.200.
13. **A pick on the way to transmitting.** With an APRS beacon or an FT8
   reply queued, touch a channel: `Not while transmitting`, nothing
   changes. No transmission is left running on the new channel.
14. **The last pick's tone.** Two FM repeater channels with different
   tones (A 146.940, 100.0; B 147.120 `+0.6`, 88.5): pick A, pick B, back
   to 146.940 with the dial, key: refused, nothing on 146.340 (SDR). Pick
   A again, key: 146.340 with 100.0.
15. **SIMPLEX by hand.** On 146.940 after picking A: FUNCTION > DUP until
   SIMPLEX, key: refused, nothing on 146.940 or 146.340. In USB there:
   refused.
16. **The locks' file.** With a receive-only channel picked, switch off,
   take the card out, delete `IC-705\CPLOCKS.BIN` on a computer (keep a
   copy), start: the main screen says all of it, that nothing keys and how
   to let go (MENU > DIGITAL > CODE PLUG, UNLOCK twice), and a red line
   stays there; key on any frequency: refused, until UNLOCK twice, which
   answers each touch even with CODEPLUG.BIN off the card. Put the copy back and
   start: refused again if a channel was picked or UNLOCKed since the copy
   (it is older), until UNLOCK twice; then the channel alone is refused.
   UNLOCK on it afterwards lets go of it alone.
17. **An app from before beta.4** (beta.3's XARA.BIN) with a channel
   picked and Transmit ON: it starts with Transmit OFF.
18. Transmit OFF again.
