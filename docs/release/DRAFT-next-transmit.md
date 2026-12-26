# DRAFT: transmit section for the next release notes

**DRAFT, not a release-notes file.** Text for the transmit part of the
next release's notes (the release after v0.6.0-beta.0). The version name
and the rest of the notes are Bruce's to decide. Figures are from
[docs/MANUAL.md, Bench results for this release](../MANUAL.md#bench-results-for-this-release).

---

### Transmit: OFF until you turn it on, then full power

- **SET > Function > Transmit is OFF until you turn it on**, on the
  radio. It then stays as you left it, over a power-off too; after a
  start nothing keys by itself until you touch the radio. While it is
  OFF, nothing keys the radio.
- **Full power.** This release allows the radio's full 10 W (Bruce's
  decision, 2026-12-24). Earlier betas held every transmission to 10 %;
  that hold is gone.
- **SET > Function > Max TX Power starts at 100 %** on a new install or
  after a settings reset. A value you saved before is kept: if you had
  1 % from an earlier beta, step it up yourself. No feature or knob goes
  above it. It steps 1, 2, 5, 10, 25, 50, 100 %.
- **Bench first.** For a first test of anything new, set Max TX Power to
  1 % and transmit into a dummy load, with an SDR or spectrum analyser
  (attenuated) watching.
- The SWR fold-back and trip, the PA protection, the time-out timer, the
  watchdogs and the band plan still hold for every transmission.

**Full power by band** (bench, 2026-12-23: into a 50 dB attenuator, read
on a tinySA Ultra, 12 V supply; approximate, the tinySA reads within about
2 dB at these levels):

| Band | Power at Max TX Power 100 % |
|---|---|
| 160 m | 11.1 W (a little over 10 W) |
| 80 m | 5.5 W |
| 40 m, 30 m | 7.6 W |
| 20 m, 17 m | 6.7 W |
| 15 m, 10 m | 7.5 W |
| 12 m | 4.2 W |
| 6 m | 7.4 W |
| 2 m | 6.4 W |

**Known open points (power is not yet calibrated):**

- The radio's Po meter reads high at low power (about twice the true
  power).
- 160 m runs a little over 10 W (about 11 W).
- 80 m and 12 m run low.
- The 70 cm second harmonic (-52 dBc) is to be measured again on a
  UHF-rated load.
- A calibration session follows.

### New transmit features, all on in this release

Bruce, 2026-12-24: every new transmit feature ships on, and the ones not
yet checked are tested after the release.

**Checked on the bench, 2026-12-24** (1 %, about 0.25 W, into the
attenuator, tinySA watching):

| Feature | Result |
|---|---|
| Duplex and Auto Repeater | 146.940 FM transmitted on 146.340 (DUP- 600 kHz), receiver back on 146.940 |
| Out-of-band refusal | 147.990 DUP+ refused ("TX 148.590000 MHz outside the band plan"), no RF |
| 70 cm duplex | 444.100 transmitted on 449.100 (DUP+ 5 MHz) |
| DSB transmit | 14.200, 1 kHz tone: both sidebands equal, carrier 51.5 dB down; refused at 14.348 (near the band edge) |
| FM pre-emphasis | 146.520: 2600 Hz full-scale clip 16.5 kHz wide at -26 dB (17.5 kHz before) |
| dTX (XIT) | +1.00 kHz at 14.200 USB transmitted on 14.201 |
| SPLIT | Dial 14.200, split 14.210: transmitted on 14.210 |
| RIT | +1.00 kHz alone: transmitted on 14.200 (RIT moves only the receiver) |

**In this release, not yet checked on the bench:**

- CTCSS encode: the 100 Hz tone was seen on the carrier; a radio decoding
  it has not been tried yet.
- DCS.
- Tone squelch (TSQL), with a second radio.
- The 1750 Hz tone burst.
- Tone scan.
- Busy channel lockout.
- VOX, with a microphone.
- The D-STAR TX message, on a D-STAR receiver.

How to use them: [docs/MANUAL.md, FM repeaters](../MANUAL.md#fm-repeaters-duplex-tones-split-and-busy-lockout),
[VOX](../MANUAL.md#vox-the-vox-key) and
[DSB and ISB](../MANUAL.md#dsb-and-isb-receive).
