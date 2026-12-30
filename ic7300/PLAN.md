# ShackBox on the Icom IC-7300: the plan

For the original IC-7300, firmware 1.43. Not the MK2.

Our modes run as apps from the SD card, on top of Icom's own firmware, with
JJ1BBY's app loader. We do not replace the radio's firmware in this job.
Receive only. Nothing here has run on a real radio.

Where each fact comes from: **[tool]** measured here with JJ1BBY's real build
tool; **[source]** read in the SDK's source (commit 21cd2a48); **[LINCE]**
reported by EA2OY in LINCE-7300's documents; **[open]** not confirmed.

## What the loader gives an app

| Thing | What we get |
|---|---|
| Receive audio | 48 kHz, 16-bit, mono, 36 samples a call, about 1,333 calls a second [source]. The 48 kHz is marked as an assumption in the tool's profile, so our apps check it against the clock. The call is an interrupt: no floating point in it |
| Screen | An overlay of 480 x 272 in 256 colours; boxes, lines, triangles, circles and 5x7 text in four sizes [source]. No call to copy a picture in |
| Touch and keys | Finger position, and every key's number. An app can take the touches and leave the dial to the radio [source] |
| Dial | Stays the radio's. We read the frequency |
| Time | The radio's own clock, local time, whole seconds [source]. The radio has no other time source |
| SD card | Two files open at once. No list of a folder's files [source] |
| Settings | One small file per app [source] |
| Tuning | An app can set the frequency, 30 kHz to 74.8 MHz, and the mode. It can not read the mode [source], so it could not put it back: our apps leave the mode alone and ask the operator to set AM or USB |
| Work in the background | Threads of the lowest priority, stack up to 64 KB [source] |
| Memory | 155,648 bytes for an app's code and small data together [tool]; 1,042,000 bytes left of a 1 MB area, and another 256 KB [tool] |
| Transmit | Possible, with a permission called "tx". **We do not ask for it** |

An app may use only registers d0 to d15 and no NEON: the radio's system does
not save the others when it changes thread [source].

## What the radio lacks next to the IC-705

| Thing | IC-7300 | How we know |
|---|---|---|
| GPS | No receiver | JJ1BBY's model table: "has no GPS receiver" |
| Wi-Fi | None | JJ1BBY's model table: "has no wireless LAN" |
| D-STAR and other digital voice | None | JJ1BBY's model table: "has no D-STAR (DV)" |
| 2 m and 70 cm | None: receive ends at 74.8 MHz | The same table, and Icom's published range |
| Battery | None: 13.8 V DC, 21 A on transmit | Icom's specification lists only that supply |
| Bluetooth | No call for it in the SDK | **[open]**: we found no Icom page that says so in words |

So: no exact time without the operator or WWV, and no position except a typed
one. APRS, NOAA weather radio, the hotspot and every digital voice page have
nothing to work on here.

## Which of our library parts fit

Measured here: each part built for this processor, optimised for size, and
linked alone. "Code" counts against the 155,648 bytes, less about 20 KB for
the screen and the app itself. "RAM" can go in the 1 MB area.

| Part | Code | RAM | Verdict |
|---|---|---|---|
| wwv | 2,556 | 176 | **Fits.** App 1 |
| hell | 2,360 | 120 | **Fits.** App 2 |
| jt9 | 17,708 | 821,096 | **Fits**, and fills most of the 1 MB. App 3 |
| jt65 | 17,656 | 905,324 | Fits, tightly. Has decoded real recordings on a PC (docs/cloud/jt65.md), never a radio's audio. Not one of the three |
| skimmer (CW) | 23,840 | 64,144 | Fits. Needs its load on the radio measured |
| cwassist, with the skimmer | 26,324 | 66,456 | Fits |
| ale | 7,972 | 1,632 | Fits |
| ncdxf | 9,405 | 0 | Fits: needs only time and tuning |
| selcal | 4,700 | 460 | Fits, but most SELCAL is on VHF airband, out of range. HF only |
| logbook (500 contacts) | 6,780 | 68,004 | Fits with work: typing on the screen, two files at once |
| contest | 5,612 | 0 | Fits with work: the same, and it needs the logbook |
| pota (300 contacts) | 8,228 | 53,264 | Fits with work: no GPS, so the park is typed |
| msk144 | not measured since it changed | about 70,000 | Fits by size. Since 2026-12-27 it reads the real format, strong pings only. JJ1BBY's own MSK144 app already does this here |
| q65 | 15,988 | 512,520 | **Do not use**: our own code, decodes no real signal |
| fst4w | 16,008 | 919,028 | **Do not use**: the same |

The finished apps, with the screen and everything else: WWV 15,988 bytes of
code, HELL 20,504 and JT9 31,056 ([README.md](README.md) has the rest).

## What LINCE already does well

LINCE-7300 (EA2OY, GPL-3.0) has about 30 apps in version 0.8 (2026-12-30), by
its README: FT8, JS8, SSTV, WSPR with the NCDXF beacons, RTTY, PSK, Olivia,
CW with several stations at once, Feld Hell, NAVTEX, DSC, SELCAL, weather fax,
a time check against WWV and CHU, a logbook and more. Its author reports 0.8
running on a real IC-7300, not yet each app by itself.

So WWV, HELL, BEACONS and CW SKIMMER here are no longer things it lacks. Its
README lists no JT9, JT65 or ALE.

LINCE is GPL and ShackBox is MIT: we learn facts from it and copy nothing.

## Our apps and LINCE's on one card

**The published LINCE download and our apps can not mix.** The loader opens
only apps signed with the key made on the computer that built that loader.
LINCE's download has its own key, and LINCE also changes the loader.

What should work, and is not tried: build LINCE from its source and our apps
in the same folder on one computer, so one key signs all of them, with
LINCE's changed loader. Two limits then:

- The loader lists 20 apps at most. LINCE's and ours together are more.
- LINCE's larger loader leaves less room for every app.

Such a build is for the owner's own radio. Giving it to others brings in the
GPL for LINCE's parts, and it holds Icom's firmware, which nobody may pass on.

## The order of work

1. The shared part: audio in, 48 to 12 kHz, screen, touch, settings, memory.
2. WWV: the time code, and how far the radio's clock is off.
3. HELL: the Feld Hell picture.
4. JT9 receive.

Later, by use: ALE, the CW skimmer, the NCDXF beacons, then the logbook.

One app source for both radios is the aim: the same app on the IC-7300's
loader and, after rc2, on ShackBox's own app kit on the IC-705. Only the thin
layer below the app would differ. The IC-705 half is not started.

## Transmit: ideas only, no code

Hell, JT9 and CW memories could send. That needs its own safety review, and
Bruce at the radio with a dummy load. To settle first: a master switch that
starts OFF; a power limit, and whether an app can read the power set; the SWR
reading; a longest key-down time that holds even when the app hangs; what
happens when the card is pulled or the loader stops the app during a
transmission; and band limits by country.

## A full ShackBox firmware for this radio: a later step

Known:
- The processor is of the IC-705's family (Renesas RZ/A1), with the same
  screen size.
- Others have rebuilt Icom's 7300 package byte for byte, and an emulator
  starts Icom's 1.43 (docs/RADIO_RESEARCH.md, JJ1BBY).
- The radio keeps two copies of its program, and the original can be started
  by holding POWER [LINCE].

Unknown:
- How to start our own program in place of Icom's.
- The DSP, the FPGA and the transmit chain: no open driver known to us.
- Where the calibration is kept, and how to read it safely.

Risks:
- This radio makes 100 W. A fault in our transmit code can destroy the final
  stage, or put a bad signal on the air.
- A failed write can leave a radio that does not start.
- There is no spare IC-7300 on the bench.
