# 60 m (5.3 MHz) in Canada's transmit plan: the rule, the lock, the bench check

Bruce's decision, 2027-01-02 (#299): Canada's plan has 60 m; the US, UK, EU,
Japan and Narrowest plans stay without it. Nothing here has been on the bench
or on the air: **60 m transmit is locked.**

## The rule

Read on 2027-01-02. A programmer's reading, not legal advice. Sources:

- ISED, [RBR-4](https://ised-isde.canada.ca/site/spectrum-management-telecommunications/en/licences-and-certificates/regulations-reference-rbr/rbr-4-standards-operation-radio-stations-amateur-radio-service),
  Issue 3, July 2022: Schedule I items 5 to 9, its provision C21, and
  sections 4 and 11.
- ISED's decisions of [January 2014](https://ised-isde.canada.ca/site/spectrum-management-telecommunications/en/policy-and-technical-framework-amateur-service-use-5-mhz-band)
  (the channels) and [April 2018, SMSE-007-18](https://ised-isde.canada.ca/site/spectrum-management-telecommunications/en/learn-more/key-documents/consultations/decision-proposed-revisions-canadian-table-frequency-allocations)
  (the segment; it did not take over the ITU's 15 W limit).
- Radio Amateurs of Canada, [60 metres](https://www.rac.ca/60metres/): the
  dial frequencies, and "100 W ERP is 100 W into a dipole".

| | |
|---|---|
| Segment | 5351.5-5366.5 kHz, tuned freely |
| Channels, by their CENTRE | 5332, 5348, 5373, 5405 kHz |
| Width | 2.8 kHz at most, in both, measured 26 dB down |
| Emissions | SSB voice (2K80J3E), data (2K80J2D), RTTY (60H0J2B), CW (150HA1A); nothing else |
| Power | 100 W PEP ERP |
| Status | no interference to fixed and mobile stations, and no protection from them |
| Certificate | not Basic alone (as all of HF) |

So "anywhere in the band, not channelized" is right for the segment, and FT8
on 5357 and voice on 5360 are inside it. Outside the segment there are only
the four channels. The **whole signal** has to be inside, not only the dial.

## What ShackBox allows (`src/drivers/tx_guard.c`, `m60_law`)

| What | Counted from the dial | Dials in the segment, kHz | On a channel |
|---|---|---|---|
| USB voice | 170 to 2830 Hz above; the dial inside the segment too | 5351.5-5363.67 | 5330.5, 5346.5, 5371.5, 5403.5 (+-0.07) |
| LSB voice | the same, below | 5354.33-5366.5 | 1.5 kHz over the centre (+-0.07) |
| Data in USB (FT8, FT4, JS8, Olivia) | 0 to 2800 Hz above | 5351.5-5363.7 | 1.4 kHz under the centre only |
| WSPR | 0 to 1700 Hz above | 5351.5-5364.8 | as data, up to 1.0 kHz higher |
| CW | 1 kHz both sides | 5352.5-5365.5 | the centre, +-10 Hz |

- **170 to 2830 Hz** are the points 26 dB down of the TX bandwidth MID
  (300-2700 Hz), 2.66 kHz apart at most; tests/test_ssb_tx.c measures them on the DSP's
  own code. RAC's page gives 5363.7 as the highest USB dial: that is 30 Hz
  more than this filter leaves room for.
- **PSK, ARDOP and XARA** go through the same filter and are counted as voice.
  PSK's tone must be at 300 to 2700 Hz there, not on the filter's slope.
- Refused, "60 m: only SSB voice, CW and data": AM, FM, DSB, digital voice,
  FreeDV, SSTV, Hell, and RTTY (170 Hz shift is about 250 Hz wide; the rule
  gives RTTY 60 Hz).
- Refused, "60 m: 2.8 kHz at most: TBW MID or NAR": SSB with the TX bandwidth
  at WIDE, 4 kHz or 5 kHz. WIDE (100-2900 Hz) is over 2.8 kHz.
- **Power:** not capped. 10 W needs an antenna 10 dB better than a dipole, or
  an amplifier, to reach 100 W ERP. ShackBox knows neither: the operator
  answers for them.
- **SPLIT and dTX:** the transmit frequency is judged. The receiver may be
  anywhere in 5.25-5.45 MHz.
- **Not known to the radio,** as on every band: sound from a PC (MOD Input at
  USB), and the certificate.
- **The antenna sweep** is refused while locked. Once 60 m is open it takes the
  segment, as CW from 5352.5 to 5365.5 kHz, and never a channel.

## The lock

`TX_GUARD_60M_CHECKED` in `src/drivers/tx_guard.h` is 0: on Canada's plan every
key-up at 60 m is refused, "60 m: not bench-checked yet"; on every other plan
it is outside the band, as before. 1, after the check below, opens it in
Canada's plan only.

What our code does at 5.3 MHz, and what is not known:

- **Filter:** the transmitter's low-pass filter for band record 4 (4.7-6.0 MHz)
  is the 40 m one. That is Icom's own choice: read at the pins of its firmware
  in an emulator (705E140). Its firmware transmits at 5255-5405 kHz in four of
  its five region plans.
- **Drive, power, SWR and ALC:** the one HF calibration, as on 80 m and 40 m,
  and as Icom's. No value is missing and none was made up.
- **Not known: the harmonics.** The 2nd harmonic of 5.36 MHz is 10.7 MHz, much
  nearer to that filter's edge than 40 m's own (14.2 MHz). Nobody has measured
  it with our drive. That is the main purpose of the bench check.
- **Not known: the sideband at 5 MHz.** One side only is counted here, though
  `TX_GUARD_HF_SIDEBAND_CHECKED` is 0: both would not fit a channel. At 7.050
  and 14.250 MHz the right one was measured (TX_STATUS.md).

## The bench path: `tx bench60m on [PCT]`

The one way 60 m keys while it is locked, in any plan but a J radio's:

- from the USB console only, with Transmit OFF; never saved, off at every
  start; `tx bench60m off` ends it from any link;
- while it is on, no transmission on any band goes over PCT percent (1 when
  left out), and Max TX Power still holds below it;
- on 60 m only what the rule above allows, and only by the operator's own
  keying (`tx on`, the PTTs, the key): no FT8, WSPR or other automatic source;
- everything else holds: PTT Lock, the SWR fold-back and trip, the time-out.

4 m's bench path stops at 1 %. This one takes a percent, because the harmonics
have to be seen at the power that 60 m will have.

## The bench check (Bruce, at the radio)

Needs: a 50-ohm dummy load for 10 W or more, and the tinySA behind the
50 dB / 50 W attenuator. 10 W is then -10 dBm at the tinySA. Never connect it
without the attenuator, and never key into an open connector.

Setup: SET > Function > Transmit OFF. Dummy load on the antenna connector. On
the USB console `tx region ca`, then `tx bench60m on`, then `tx guard`: it must
say ON, at most 1 %. Then Transmit ON. **To raise the power, turn Transmit OFF
first, give `tx bench60m on 10` and so on, and turn Transmit ON again.**

1. **First carrier.** CW, 5359.0 kHz, 1 %, `tx on 2`, then `tx st`: FORL, REFL
   and SWR. Stop if the SWR is over 2:1 or anything is odd.
2. **Power.** The same at 10, 50 and 100 %: write down FORL, REFL, SWR and the
   watts, beside 7.100 and 3.700 MHz at the same percent.
3. **Harmonics.** Through the attenuator, at 1, 10, 50 and 100 %: 5.359 MHz,
   then 10.718, 16.077, 21.436 and 26.795 MHz, in dB below the carrier. Measure
   7.100 MHz (14.2, 21.3 MHz) in the same setup for comparison. Pass: each at
   least 43 dB below the carrier. RBR-4 gives no figure that we found; 43 dB is
   the US rule's (47 CFR 97.307(d)), which the other bands were held to. Check
   that the tinySA does not make the harmonic itself: 10 dB more attenuation
   must lower all lines by 10 dB.
4. **The places.** At 1 %, CW, `tx on 1` on each:

   | Keys | Refused ("outside the amateur band") |
   |---|---|
   | 5352.5, 5365.5 | 5352.4, 5365.6 |
   | 5332.0, 5348.0, 5373.0, 5405.0 | 5331.9, 5332.1, 5340.0, 5368.0, 5405.1 |

5. **Voice.** TBW MID, a dummy load, a tone or speech into the microphone,
   PTT. USB keys at 5351.5, 5363.6, 5330.5 and 5403.5; not at 5363.7 or
   5332.0. LSB keys at 5354.4 and 5366.5; not at 5354.3.
6. **The sideband.** USB at 5359.0, a 1 kHz tone: the line is at 5360.0, and at
   5358.0 there is next to nothing (40 dB or more below). LSB the other way.
7. **The width.** USB at 5363.6, speech or noise, TBW MID: 26 dB below the
   top, nothing above 5366.5. With TBW WIDE the PTT is refused.
8. **SPLIT:** receive 5395, transmit 5360 USB: keys. Transmit 5395: refused.
9. **Nothing else:** AM and FM at 5359 are refused. After `tx bench60m off`
   every one is refused, "60 m: not bench-checked yet".
10. Transmit OFF. Write the figures here.

Only after Bruce has read them: set `TX_GUARD_60M_CHECKED` to 1, put the
pin in `tools/test_tx_paths.py` right with it, and take "locked" out of the
manual and the release notes. Then, on the air into an antenna: the tuner at
5.3 MHz, which a dummy load does not show.

## Tests

`tests/test_tx_60m.c` (as after the check) and `tests/test_tx_60m_locked.c` (as
released): every source, mode and TX bandwidth every 50 Hz and within 1 Hz
around, against the rule typed by hand; the named dials; SPLIT and dTX; the
bench path; that no other plan allows anything from 4.01 to 6.99 MHz.
`tests/test_tx_guard.c`: the plan's edges. `tools/test_tx_paths.py` pins the lock.
