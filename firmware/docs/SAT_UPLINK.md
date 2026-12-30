# The satellite uplink (UPLINK on MENU > DIGITAL > SAT, #27)

**Status: built and computer-tested, LOCKED. It has never been on a dummy
load or on the air.** `KIT_UPLINK_BENCHED` (src/apps/kit/kit_uplink.h) is 0
until the checks at the end of this file pass.

## What it does

UPLINK on, for a satellite whose line in SATS.TXT has an uplink: the
operator's own PTT sends there, while the receiver stays on the downlink.

- **FM** (SO-50, the ISS repeater): the satellite's channel, with its CTCSS
  tone. A second tone that switches it on (SO-50's 74.4 Hz) is a key away.
  Rounded to 100 Hz.
- **A linear transponder** (RS-44, FO-29): as far from the middle of its
  uplink as the dial is from the middle of its downlink, the other way
  round if it inverts; then heard in USB and sent to in LSB. `-` and `+`
  move the uplink alone, 50 Hz a touch, 3 kHz at most. Outside the
  passband: held. Rounded to 10 Hz.
- **Doppler**: corrected so that the satellite hears us where it should
  (`sat_uplink_hz`). Set four times a second between overs, never during
  one. Keep SSB overs short: at 145.9 MHz it drifts up to about 40 Hz a
  second near the middle of a high pass, more on 435 MHz.

The IC-705 is half duplex: you cannot hear yourself come back.

## What holds it

- The page keys nothing and asks for nothing. Only the PTT transmits.
- While the page is open and no uplink is on, **every** key-up is refused:
  a satellite's downlink is on the dial (tx_guard, `TXG_SAT`). Before
  this, a PTT there would have sent on the downlink.
- Uplinks only inside 145.800-146.000 and 435.000-438.000 MHz
  (`tx_guard_sat_segment`), and the band plan as everywhere. AO-7's
  432.150 MHz uplink is outside and is refused.
- With an uplink on, only near that uplink (its passband or channel, the
  Doppler and the signal's width): `TXG_SAT_OUT`.
- Nothing while the satellite is below the horizon.
- The page's task says it again four times a second. If it stops for 2
  seconds, tx_guard holds, and cuts an over that is on.
- Transmit OFF, the power limit, the SWR trip, the time-out and the rest
  hold as everywhere.
- Leaving the page, turning TRACK off or picking another satellite ends it.
  Nothing of it is saved.

The parts: `apps/kit/kit_uplink.c` (SPLIT, the tone, the sideband, the
lock), `apps/sat/sat_up.c` (the sums), `tx_guard_sat` (drivers/tx_guard.c),
`txfreq_set_split_mode` (drivers/txfreq.c) and `radio_tx_away`
(drivers/radio.c). Tests: test_kit_uplink, test_sat_list, test_txfreq,
tools/test_tx_paths.py.

## Unlocking it for the bench

On the USB console with the page open: `uplink unlock`. It is not saved,
ends with the page, and is limited to **1 %** (50 mW), which no satellite
will hear. `uplink lock` locks it again; `uplink` says how it stands.

## Bench checks

All into a dummy load at 1 % Max TX Power, an SDR receiving through about
50 dB of attenuation on **both** bands, nothing on an antenna:

1. Simplex unchanged: an FM over on 145.500 with no split; the SDR shows
   it there and nowhere else.
2. Split, same band (145.850 up, 145.800 down): the carrier on 145.850 only,
   from the first millisecond (max hold); the receiver back on 145.800
   after unkey (a signal generator heard).
3. Cross-band (145.850 up, 436.795 down): as 2, and nothing on 70 cm during
   the over; the relays' clicks before TRAS, not after.
4. CTCSS 67.0 Hz: FM demodulated on the SDR (or a deviation meter): the
   tone at 67.0 Hz, 500 Hz ±10 % deviation; voice peaks under 3 kHz total.
5. Out of the satellite sub-band (an uplink of 144.300): refused, nothing
   radiated.
6. Doppler: the uplink moves between overs and not during one.
7. An inverting transponder (USB down, LSB up): LSB on the uplink, and the
   receiver back in USB after every over, ten in a row.
8. The page left, TRACK turned off, and another satellite picked, each
   during an over: the transmitter off at once.
