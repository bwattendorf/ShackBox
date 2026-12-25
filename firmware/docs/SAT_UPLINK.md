# Satellite FM uplink: a design, not built

**Status: design only. Nothing in the firmware transmits to a satellite.**
MENU > DIGITAL > SAT stays receive only (its downlink tuned for Doppler,
`sat_tune.c`). This file says why the uplink was not built in transmit
phase 3, what it needs, and how it should be locked when it is.

## Why it stops here

An FM satellite (SO-50, AO-91, the ISS repeater) listens on one band and
talks on another: for SO-50, uplink 145.850 MHz with a 67.0 Hz CTCSS tone,
downlink 436.795 MHz (AMSAT's FM frequency summary; `docs/sat/SATS.TXT`).
To work it with the IC-705 the radio must, at each key-up, move to the
uplink, transmit with the tone, and come back to the downlink at
key-down. This firmware cannot do that safely today:

1. **No split transmit.** The transmitter keys on `radio.hz`, the one
   frequency the receiver uses (drivers/radio.c). There is no TX
   frequency apart from the receive one, no repeater offset, no duplex
   (`app/memory.h`: "No tone or repeater offset yet"). Retuning to the
   uplink *before* `radio_tx_ask` and back after would mean the PLL and
   band filters (2 m to 70 cm is a band change, with its own relays and
   front-end path) switching inside every key-up, with no measurement of
   how long that takes, whether the T/R sequencing waits for it, or what
   is radiated while it settles.
2. **No CTCSS encoder.** (Built since, 2026-12-23: dsp/tonesq.c adds the
   tone in tx.c's FM path, set by the 5C word, docs/TONE_SQUELCH.md; the
   rest of this item is how it stood.) Nothing makes a sub-audible tone in transmit:
   not the SHARC's FM modulator as this firmware drives it, and not the
   MIC path. Most FM satellites will not open without it.
3. **The MIC path is the one to use** (the task asks for voice through the
   existing radio TX), and it has no place to add a tone: the CTCSS tone
   would have to be added in the SHARC (src/dsp/tx.c's FM path), which is
   a DSP change with its own bench checks (TX_AUDIO.md style), not an
   ARM-side addition.
4. **tx_guard checks the receive frequency.** `tx_guard_may_key` is told
   `radio.hz`; a split transmit must check the *uplink*, and only inside
   the amateur-satellite sub-bands, which tx_guard does not know (its
   band plan is whole amateur bands).

Each of these needs a bench measurement before code. So, as the task
allows, the work stops at this design.

## What it needs, in order

| # | Piece | Where | Check |
|---|---|---|---|
| 1 | A TX frequency apart from the RX one (`radio.tx_hz`, 0 = simplex) honoured by the keying: set the synthesiser to `tx_hz` before TRAS, back to `radio.hz` after unkey | drivers/radio.c `tx_on`/`tx_off` | bench: SDR on both bands; time from tune to settled; nothing radiated before the PLL lock (spectrum, max hold, through ~50 dB attenuation); the receive path back after |
| 2 | Cross-band (2 m up, 70 cm down and the reverse): the band relays and filters at each key-up | radio.c, the band-select words | bench: the relays' timing against TRAS; power into a dummy load at 1 % only; SWR on both antennas paths |
| 3 | tx_guard checks the transmit frequency: `tx_guard_may_key(src, tx_hz, mode, 0)` | radio.c tx_poll | host test: a split with `tx_hz` out of band refused |
| 4 | A satellite sub-band table: uplinks only in 145.800-146.000 MHz and 435.000-438.000 MHz (IARU Region 1/2/3 band plans' satellite segments; the US 2 m segment as in the ARRL band plan) | drivers/tx_guard.c, `tx_guard_sat_uplink(hz)` | host test against the published band plans (cite them in PROVENANCE.md) |
| 5 | A CTCSS encoder: 67.0-254.1 Hz (the EIA/TIA-603 tone list), ~500 Hz deviation, in the SHARC's FM path | src/dsp/tx.c, a new ARM word | bench: deviation meter or SDR FM demod: tone at 500 Hz ±10 %, voice peaks at 2.5-3 kHz, no tone in SSB |
| 6 | Uplink Doppler: the same correction as the downlink, of the other sign (`sat_doppler_hz` on the uplink), updated between overs, not during (an FM satellite tolerates ±5 kHz; at 145.9 MHz Doppler is at most ±3.5 kHz, so one setting per over is enough) | app/sat_tune.c, a `sat_uplink_hz` | host test like test_sat_list's Doppler checks |
| 7 | SATS.TXT gains an uplink and a tone column; the page shows them; PTT on the SAT page keys to the uplink | docs/sat/SATS.TXT, apps/sat/sat_list.c, sat_ui.c | host tests on the parser |
| 8 | Its own lock and source (below) | gen_tx.h-style switch, tx_guard.h | test_tx_paths |

## The lock it should have

- A bench switch, `SAT_UPLINK_BENCH 0` (beside gen_tx's, a one-line
  unlock after the bench checks above), and the USB console's `sat uplink
  unlock` for the bench only, not saved.
- Its own tx_guard source, **TXG_SRC_SAT_UP**, the operator's own (PTT,
  not automatic: no tries limit), key-down at most 30 s (FM satellite
  overs are short; the ISS repeater's etiquette is shorter still), and
  the uplink refused outside item 4's sub-bands and whenever the satellite
  is below the horizon (the sat task knows its elevation).
- Max TX power stays 1 % by default; a satellite at 1 % of 5 W (50 mW) is
  not heard, so the page should say so rather than raise it.

## Bench checks (when it is built)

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
6. Doppler: a simulated pass (the sim's clock) moves the uplink by the
   expected amount between overs and not during one.

## What phase 3 did instead

Nothing for the satellite: no code, no lock, no tx_guard source (an unused
source would be a limit nobody asks for). This file and its row in
docs/TX_STATUS.md are the whole of it.
