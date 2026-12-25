# New card apps from the finished libraries (beta.4 and later)

Bruce, 2026-12-24 night: "can we make radio pages for the 40 apps". There
are 43 library interfaces in crates/shackbox-ffi/include that no firmware
source calls (counted on beta4-int, 2026-12-24, by searching for each
header's main `sbx_` prefix; by reading, not on a radio). Every new page is
a card app on the app kit (docs/APP_PLATFORM_PLAN.md), never in APP.BIN,
and reaches the radio only through the kit, so the IC-7110 can reuse it.

## New apps (10, from 15 libraries)

| Order | App | Libraries | What it does | Needs |
|---|---|---|---|---|
| 1 | NETS | netfinder | net list, what is on now and next, a touch tunes it | kit |
| 2 | AWARDS | awards, logsync | DXCC, WAS, VUCC, POTA and SOTA progress from the log; ADIF export since last time | kit, log on the card |
| 3 | PROP | prop | which bands are likely open to a place, by hour | kit; solar numbers typed, or Wi-Fi later |
| 4 | MESSAGES | traffic | ARRL radiogram and ICS-213 forms, saved on the card | kit |
| 5 | MAP | map, mapfile | offline street map with APRS stations and your position | kit, a map file on the card |
| 6 | ROUTE | route | repeaters along a GPX track or route | kit, the user's repeater list |
| 7 | CUBESAT | bpsk1200 | 1200 baud satellite telemetry, receive only | kit audio feed |
| 8 | PACKET | il2p, fx25, g3ruh, axsw | newer packet formats, 9600 baud, a terminal with several links | discriminator feed; transmit bench-locked |
| 9 | P25 TRUNK | p25p2 (and crates/p25trunk) | follow a P25 system, receive only, no decryption, cellular refused | discriminator feed |
| 10 | DX CLUSTER | dxc | live DX spots, a touch tunes | Wi-Fi in the kit; OFF by default, the user types the server |

Q65 (crates/q65, receive only, no C interface yet) goes into JT9.BIN.

## Better versions of pages we have (15 libraries)

- FT8: ft8pick (whom to answer). APRS: beacon, smartbeacon, digi, webmap.
- SAT: satup (uplink and Doppler plan), rotator. CWSKIM: cwassist.
- Voice: eq (mic and receive EQ), rxgrp (P25, NXDN and D-STAR group
  filters), webmic, crossmode (hotspot).
- Base radio: battery (time left), sntp (clock over Wi-Fi), tz (local time).

Transmit parts (digi, eq on transmit, webmic, crossmode) go through
tx_guard and stay bench-locked until Bruce's check.

## Waiting for a written yes (3)

iax2 (AllStarLink), sota (SOTA Management Team), vara_rx (EA5HVK). A page
may be prepared, but it never connects or ships ON before the answer is in
docs/SERVICES.md.

## Duplicates and the rest (10)

Bruce, 2026-12-24 night: "if any is a duplictae please clean up the list
and the code and the ui". Checked one by one against the firmware:

- Removed (branch beta4-dedupe): antenna, ascope, nmea. The firmware has
  its own SWR sweep, AUDIO page and GPS/track logger, and nothing else
  used these.
- Kept, other code is built on them: log (contest, POTA, awards, Field
  Day), sat (the SAT uplink planner), tonesq (code plugs, CHIRP, SAT),
  civ (CHIRP, the CI-V safety rules).
- Kept, not duplicates: ids (search by callsign, which the radio cannot
  do yet: for the DMR contact picker), sideband (ISB transmit, which the
  firmware does not have).
- codeplug: being built already (branch codeplug-radio).
- UI: the CLOCK page and HAMCLOCK.BIN do the same job; the CLOCK tile
  starts HAMCLOCK.BIN and the old page goes, in batch 1 of the moves.

## Order of work

After the kit and batch 1 of the moves. Apps 1-7 need no Wi-Fi and no
transmit, so they come first and can be shared out to cloud sessions once
the kit is merged. Each one: failing-first tests, simulator screens, the
self-test's `ui` checks, a manual section, a workbench item and an issue,
and its radio test steps.
