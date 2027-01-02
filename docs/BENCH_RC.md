# Release-candidate bench session

**Power (Bruce, 2026-12-24: "we can turn on 100% power on tests now"):**
where a step says 1 %, it may run at 100 % (about 10 W), with 13.8 V DC, a
load rated for 10 W at that band, and key-ups of 10 s at most with rests.
The 3-minute time-out key-down stays at 1 %: it tests the timer, not the
power.

The checks to run with Bruce at the radio before v0.6.0 is called a release
candidate. **Nothing here runs without Bruce present.** Every transmit check
goes into the 50 Ω dummy load, at 1 % (set Max TX Power to 1 % for the
bench; it now starts at 100 %), with no SDR cabled to the radio (there is
no attenuator yet). The laptop may drive
the screen, set the mode, turn Transmit ON and key with `tx on S`; it turns
**Transmit OFF at the end of every block**, and says which FPGA is running
before every step.

Tools: `C:\open705\card-3d\ic705_update.py` (`--cmd`, `--shot`, `--card`,
`--restart`). The results go in docs/IDEAS.md's test log, one entry per
block, with the build (APP.BIN md5) and the FPGA.

## 0. Before anything keys

1. Load the RC card (Bruce's OK for the load): APP, BOOT, DSPPROG,
   WORLD.MAP, APPS\XARA.BIN. Record the md5 of each.
2. `info`, `region` (expect band plan us, code f1 4f 70), `tx guard`
   (expect Transmit OFF, 100 % ceiling (the default; set 1 % before any
   key-up), test FPGA refused).
3. Full UI self-test (`C:\open705\nightly\ui_selftest.py`, 3600 s
   timeout). Expect 0 failed; any failure is retested once on its own,
   then becomes a Fix item.
4. Receive checks on the stock FPGA, antenna: 14.074 USB (FT8 decodes),
   162.55 FM (NOAA heard), 146.52 FM, 446.0 FM, one WFM station.

## 1. Fixed FPGA (our Quartus build, sportpair + txcic fixes)

File: `C:\open705\fpga-builds\fixed\FPGATEST.BIN`, sha256
52095cb9…0c070ae, 331,457 B. VA3BPF's original stays at hand to put back.

**Receive first (antenna, Transmit OFF):**
1. Put FPGATEST.BIN, pick SET > Function > FPGA: Open705 (test), restart.
2. Three cold starts (battery off 10 s, short press). Each: FPGA loads,
   SHARC runs, S-meter moves on 14.074 and 162.55, scope draws.
3. Same receive checks as 0.4; compare with the stock FPGA's numbers.

**Then transmit, dummy load, 1 %:**
1. With an `FPGATEST.BIN` other than the release's, confirm SET > Function >
   TX on Test FPGA (resets at every start). After every start, touch the
   radio once: `tx on` is refused until then.
2. 14.200 USB, a 1500 Hz tone, 2 s key-ups: the opposite-sideband ghost
   at 14.1985 MHz must be gone. Without an attenuator the only check is
   the radio's own scope / a HackRF on its own antenna well away; note
   which was used and what range it had.
3. The bench test 1 band list again (160 m to 70 cm, 3 key-ups a band,
   2 s): FORL and REFL against the 12-20 numbers.
4. 20 key-ups of 2 s on 2 m FM: none fails to key or to unkey.

**Stop at once and put VA3BPF's file back if:** any RF with the radio
unkeyed, noise or a burst at key-up, FORL or REFL higher than stock,
receive deaf after a transmit. Then Transmit OFF and write it down.

## 2. SWR trip (TX_SAFETY.md 4.3)

Drive at the MIN point, 2 m first, key-ups 1–2 s, never more than about
0.5 W into an open.
1. Dummy load: no trip.
2. 100 Ω (two 50 Ω loads in series): warning, no trip, or fold back at
   3:1 if the bridge reads it so.
3. Short open-ended coax: trips, latches "HIGH SWR", refuses until
   cleared or the frequency changes. Record the trip time from the log.

## 3. Transmit watchdog and force-off (TX_SAFETY.md 4.5)

1. `tx on 10` at 1 %, then the console's test abort: power gone within
   200 ms (log times; FORL drops).
2. Transmit OFF while keyed: cut within a few ms ("TX cut: transmit is
   off").
3. `tx on 31` is clamped to 30 s and now says so.
4. Time-out: one 3-minute key-down at 1 % (also gives a temperature
   reading for 4.4).

## 4. 4 m (UK plan only; Bruce's radio is US)

The 4 m band is not a US amateur band. Bruce's radio stays refused on 4 m
whatever the console says. The bench check proves the 70.0–70.5 MHz path
for UK radios:
1. Console `tx region uk` (USB console only, not saved) to stand in for a
   UK radio, then the bench-only 4 m unlock (see docs/TX_4M.md once it
   lands).
2. 70.200 FM, 1 %, dummy load, 2 s key-ups: FORL steady, REFL low.
3. 69.995 and 70.505 refused.
4. Back to `tx region us`, confirm 70.200 refused, Transmit OFF.
No on-air use on 4 m by Bruce.

## 5. New since the last radio run (receive only unless noted)

- Holiday greeting: set the radio date to 12-24 (or wait), restart: "HAPPY
  HOLIDAYS DE W1BAW" on the speaker, start-up not slowed; on 12-26 silent.
  Never keys (tx_guard sees nothing).
- Settings pages from settings-voice2 / settings-digital2: each page opens,
  a changed value survives a restart.
- KEYER: SEND at 48 WPM accepted; one finger tap = one send (dummy load,
  1 %); a refusal shows tx_guard's real reason.
- FPGA choice: put FPGATEST.BIN over USB, then pick Open705 (test) without
  a restart: no "not on the card".
- Start-up: the splash shows before the main screen, not after.

## 5a. The battery percentage against Icom's (#273; receive only)

Battery alone, no USB or DC except where said; note which pack (BP-272 or
BP-307). Same band, volume and backlight each time. At about full, 3/4, 1/2
and 1/4:

1. ShackBox, receiving for 5 minutes, no transmission in that time. Over the
   network console (USB would feed the radio): `charger batt`, three times,
   10 s apart. Without a console: volts and percent on SET > Battery.
2. Switch off, start Icom's firmware at once, receive for 2 minutes. Note the
   picture and the volts on QUICK > Voltage (ten steps), the pack chosen there,
   and any percent and where it stands.
3. Back to ShackBox at once: `charger batt` again. If it differs from step 1
   by more than one step (64 mV), do that level again.

Once, at about 1/2: `charger batt` every 10 s for 2 minutes after a
30 s transmission at 5 W into the dummy load, and once during it; then once
with USB in, charging, after 5 minutes.

What it tells: ShackBox's AN7 and charger figures more than 150 mV apart: a
wrong scale. Both right and Icom's percent a steady function of the voltage:
take its points for `PACK` (charger.c) and `CURVE`
   (crates/battery). Icom's percent unlike any function of the voltage:
it counts or corrects for the load, and a new table alone is not enough.

## 5b. Network time (#306; receive only until the last step)

The radio on Wi-Fi, NTP Function OFF and no server chosen.

1. Leave it for 10 minutes: `time` on the console says none, or the GPS's. A
   look at the router: no packet to port 123.
2. Choose time.nist.gov, ON. Within a few seconds: *Network time, 0 min old*.
   The same with the other three servers, 20 s between them.
3. GPS with a fix: `time` shows the GPS's time and, under it, how far the
   network's is from it. Expect under 50 ms at home, and never more than the
   "within N ms" that `time` gives with the GPS off. The same on a phone's
   hotspot.
4. GPS off: FT8 says *NET 0 min* and decodes, DT near 0. The same after going
   into JS8 and back.
5. After 1 hour: one new answer in the log, not more. Wi-Fi off and on: a new
   one within a minute of joining, if the last is an hour old.
6. A typed name that does not exist: *Server name not found*, and FT8 goes on
   with what it has.
7. `ic705_update.py --time` with a PC clock put 5 s wrong: the page says by how
   much, and FT8 stays on the network's.
8. Into the dummy load: one WSPR and one FT8 CQ on the network's time; its
   start against a receiver on a GPS clock, within 0.2 s.

## 6. End of session

Transmit OFF, Max TX Power back to 1 %, TX on Test FPGA off, the radio
left on the FPGA Bruce chooses. Write results, then decide the release.
