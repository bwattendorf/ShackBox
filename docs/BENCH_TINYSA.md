# tinySA bench plan: Wednesday 2026-12-23

Bruce (W1BAW) at the radio. ShackBox on the IC-705. The laptop drives the
console. This is the "full tinySA bench test" that comes before the
non-beta release (CLAUDE.md, 2026-12-22): attenuator loss, sideband and
spurs, transmit on each band at 1 % into a load. Each fault it finds gets a
fix, a test that fails without the fix, and a radio retest before that
release.

Written 2026-12-22 from the repo (master 9a8b04359) and the makers'
published pages. Nothing here was run. Items marked **[NOT CONFIRMED]**
could not be checked from the desk.

**Tonight's changes (Bruce, 2026-12-23 afternoon):**

- **The card has both Open705 FPGAs.** The 4th build of the day (master
  17521d905, also on the site's SD builder) has OUR fixed2 as the default
  `\IC-705\FPGATEST.BIN` (32ef3025...) and VA3BPF's original as the spare
  `\IC-705\FPGA\VA3BPF.BIN` (64aeef0a...). fixed2 is now the card's
  default, so "the release pin" below means the FPGA a card starts with;
  VA3BPF's original is the reference for comparison.
- **First thing at the radio:** it is on SET > Function > FPGA: **Stock**
  now. Do step 2R on Stock first, then set **SET > Function > FPGA: Open705
  (test)** and restart so an Open705 FPGA runs for steps 2 and 3. Check
  with `tx guard` (test FPGA: running) and the TEST FPGA mark on the bar.
- **Every reading on all three FPGAs, for reference:** Stock (the
  reference), VA3BPF's original, fixed2, at the same frequency, mode and
  1 %, one row each in the step 7 table. Swap the Open705 one with a put
  and a restart (only at start is FPGATEST.BIN read):
  - VA3BPF's original:
    `python C:\open705\shackbox-master\firmware\tools\ic705_update.py C:\open705\fpga-va3bpf-0.5.0\FPGATEST.BIN=FPGATEST.BIN`
    then `--restart`.
  - fixed2 back: `... ic705_update.py C:\open705\fpga-builds\fixed2\FPGATEST.BIN=FPGATEST.BIN`
    then `--restart`.
  Check the size and SHA-256 after each (How to tell which FPGA is
  running). End the night on fixed2 (the card's default).
- **The FPGA source as the reference too:** a read-only review lists
  every difference between fixed2 and VA3BPF's original in the RTL and
  what each should change on the tinySA
  (firmware/docs/fpga/FIXED2_VS_ORIGINAL.md), so a reading that does not
  match the source is caught on the spot.
- **New step 8:** DV codec quality with Bruce's AMBE USB chip (no RF).
- **More from Bruce (~17:45):** the tinySA's firmware upgrade and its
  level calibration come first (step 0, item 4); a run of **full-power
  tests** with bench builds (new step 9, after step 5); and **step 8
  (ThumbDV) moves to tomorrow morning**, before the 10:00 merge: two USB
  ports, the radio and the tinySA tonight. Order tonight: 0, 1, 2R, 2,
  3, 4, 5, 9 (6 only if ready).
- **The 5th build is on the radio** (bench-1223 5453b9762: #109, #103,
  #107; host tests 3,128,743 checks, 0 failed). Its card is
  `C:\open705\card-rc5`; load it again to end any bench-build step.
- **Builds until 10:00 tomorrow:** fixes and tweaks found tonight go on
  branch bench-1223, are built and loaded on the radio as often as needed
  until 10:00 on 2026-12-24; the final merge to master is at 10:00.

Contents:

- [RF safety reminders (read before every step)](#rf-safety-reminders-read-before-every-step)
- [The instruments and their limits](#the-instruments-and-their-limits)
- [The pass figures and where they come from](#the-pass-figures-and-where-they-come-from)
- [How to tell which FPGA is running](#how-to-tell-which-fpga-is-running)
- [Console commands this plan uses](#console-commands-this-plan-uses)
- [Step 0: before the radio is switched on](#step-0-before-the-radio-is-switched-on)
- [Step 1: safety and set-up checks](#step-1-safety-and-set-up-checks)
- [Step 2: VA3BPF's original FPGA (the release pin)](#step-2-va3bpfs-original-fpga-the-release-pin)
- [Step 3: our fixed FPGA (fixed2)](#step-3-our-fixed-fpga-fixed2)
- [Step 4: the SWR trip (release must-pass)](#step-4-the-swr-trip-release-must-pass)
- [Step 5: the transmit watchdog and time limits (release must-pass)](#step-5-the-transmit-watchdog-and-time-limits-release-must-pass)
- [Step 6: hotspot RF transmit and FreeDV transmit (only if ready)](#step-6-hotspot-rf-transmit-and-freedv-transmit-only-if-ready)
- [Step 7: results and where they go](#step-7-results-and-where-they-go)
- [Step 8: DV codec quality with the AMBE USB chip (no RF)](#step-8-dv-codec-quality-with-the-ambe-usb-chip-no-rf)
- [Step 9: full power, one drive-table point at a time](#step-9-full-power-one-drive-table-point-at-a-time)
- [Not in this plan](#not-in-this-plan)
- [What could not be confirmed](#what-could-not-be-confirmed)
- [Sources](#sources)
- [Logging the sweeps: tools/tinysa_log.py](#logging-the-sweeps-toolstinysa_logpy)

---

## RF safety reminders (read before every step)

Kept in full on purpose (Bruce). Read them again before each step.

1. **Transmit OFF is the master switch.** SET > Function > Transmit is
   OFF at every fresh install and settings reset. Turn it ON only for the
   step in hand. Turn it OFF at the end of every step. Check with
   `tx guard`: the first line must read `transmit: OFF`.
2. **Max TX Power 1 %.** SET > Function > Max TX Power stays at 1 % all
   day. Before each key-up, `tx guard` must show `Max TX Power 1%` and
   `ceiling 1% RF POWER`. The build also holds every transmission to 10 %
   (`TX_GUARD_POWER_MAX_PCT`), but 1 % is the bench setting.
3. **Never key into an open port.** The radio's antenna jack goes to the
   50 W attenuator's input or to the dummy load, nothing else. No antenna
   on the radio today. The AH-705 tuner stays disconnected.
4. **Never move a cable while keyed.** Transmit OFF first. Wait until
   `tx st` starts with `receiving`. Then re-cable. Then check the cabling
   again before Transmit ON.
5. **The attenuator's high-power side faces the radio.** Read the marking
   (IN, or the power rating on one end) before the first key-up. Power
   into the wrong end can destroy it and the tinySA.
6. **The tinySA never sees the radio without the measured 50 dB in line.**
   Measure the loss first (step 1). If it reads less than expected, stop.
   Keep the tinySA's internal attenuation on AUTO (on the Ultra, 10 dB or
   more also gives the 50-ohm input match). **The Ultra's LNA stays OFF
   whenever the radio is cabled to it.**
7. **The HackRF only ever through at least 50 dB, or on its own antenna.
   Never cabled otherwise.** When cabled: its RF amp OFF, its antenna
   port power OFF, and preferably 10-20 dB more pad than the 50 dB (see
   the margins below: at 10 W it would have only 5 dB of margin).
8. **Short key-ups, never unattended.** 2-10 s, at most 30 s (the
   console's cap). Bruce at the radio for every key-up. The laptop never
   keys the radio on its own.
9. **Watch FORL and REFL** (`tx st` after each key-up). REFL was 1-2 on HF
   and 6-8 on 70 cm on the earlier benches. If REFL is higher, or FORL is
   far above the earlier readings for that band: Transmit OFF and check
   the cabling. The SWR fold-back (3:1) and trip (5:1) are there, but do
   not test them by accident.
10. **PTT Lock.** For console-keyed steps, `tx lock on` turns PTT Lock on
    so the microphone and a Bluetooth PTT key nothing (the console's
    `tx on` is not affected). PTT Lock goes OFF only on the screen
    (SET > Function > PTT Lock), and only for the FreeDV step.
11. **Stock firmware.** Holding POWER at switch-on starts Icom's stock
    firmware, which can put out 10 W. Do not start stock with the tinySA
    or HackRF cabled. Known issue: with USB plugged into a radio ShackBox
    switched off, the next POWER press can start stock. **Plug USB in
    after switching on.** If stock comes up, do not key: switch off,
    unplug USB, switch on again.
12. **Hands off the connectors while keyed.** At 0.1 W the risk is small.
    Keep the habit anyway.
13. **The dummy load and attenuator should stay cool at 1 %.** If either
    is warm after a key-up, stop and find out why.
14. **Part 97 still applies.** Into a load nothing goes on the air, but
    keep inside the amateur bands (tx_guard refuses outside them) and
    never put an antenna on during this session.

---

## The instruments and their limits

### Which tinySA

Check the label before step 1. **[NOT CONFIRMED]** which model Bruce has.

- **tinySA (Basic)** has two ports: LOW (100 kHz-350 MHz) and HIGH
  (240-960 MHz).
- **tinySA Ultra** (ZS-406, also Ultra+ / ZS-407) has one RF input
  (100 kHz-800 MHz normal mode, 900 MHz on the Ultra+; up to 6 GHz in
  ULTRA mode, 7.3 GHz on the ZS-407) and a CAL output.

### Published input limits (tinySA's own specification pages)

| | tinySA Basic | tinySA Ultra |
|---|---|---|
| Absolute maximum input | **+10 dBm** (LOW, 0 dB internal attenuation); HIGH: +10 dBm without attenuation | **+6 dBm** (0 dB internal attenuation) |
| Short-term peak | +20 dBm with 30 dB internal attenuation (LOW) | +20 dBm with 30 dB internal attenuation |
| Suggested maximum | 0 dBm, internal attenuation automatic | 0 dBm, internal attenuation automatic |
| Best measurements | not stated | below -25 dBm |
| 1 dB compression | not stated | -1 dBm at 0 dB attenuation |
| DC | **not stated on the Basic page [NOT CONFIRMED]**: use the attenuator as a DC block and never apply DC | +/-5 V DC |
| Narrowest RBW | 3 kHz (3, 10, 30, 100, 300, 600 kHz manual) | 200 Hz (0.2, 1, 3, 10, 30, 100, 300, 600, 850 kHz) |
| Noise floor | -102 dBm at 30 MHz, 30 kHz RBW | -102 dBm at 30 MHz, 30 kHz RBW, LNA off |
| Spur-free dynamic range | 70 dB at 30 kHz RBW | 70 dB at 30 kHz RBW |
| Level accuracy | +/-2 dB after level calibration | +/-2 dB after level calibration |
| CAL / reference output | square wave, fundamental -26 dBm, on the HIGH port; 1, 2, 4, 10, 15 or 30 MHz | square wave, fundamental -35.6 dBm, on the CAL port; same frequencies |

Sources: tinySA wiki, "Specification" (Basic) and "TinySA4.Specification"
(Ultra); links at the end.

### Margins through the 50 dB attenuator

Level at the tinySA = radio output (dBm) minus the measured loss. The
table uses 50 dB until step 1 gives the real figure.

| Radio output | At the radio | At the tinySA | Basic (+10 dBm max) | Ultra (+6 dBm max) | Suggested max (0 dBm) | HackRF (-5 dBm max) |
|---|---|---|---|---|---|---|
| 1 % (Icom's minimum, 0.1 W) | +20 dBm | **-30 dBm** | 40 dB | 36 dB | 30 dB | 25 dB |
| Build cap 10 % (about 1 W) | +30 dBm | -20 dBm | 30 dB | 26 dB | 20 dB | 15 dB |
| Worst case, 10 W (the radio's maximum) | +40 dBm | **-10 dBm** | 20 dB | 16 dB | 10 dB | **5 dB** |

- "1 % is about 0.1 W" comes from the drive table: its points were set at
  the factory to 0.1 W .. 10 W, and 1 % sits near the lowest
  (docs/TX_SAFETY.md, top). Icom's own specification gives 0.1 W as the
  lowest output. The real figure is one of step 1's checks.
- Even at 10 W, 50 dB keeps both tinySA models inside their absolute
  maximum and the suggested 0 dBm. The Ultra would be above its "best
  measurements" level (-25 dBm), so leave internal attenuation on AUTO.
- **If the attenuator gave only 30 dB** (a section missing, a wrong part),
  10 W would put +10 dBm into the tinySA: at the Basic's absolute maximum
  and 4 dB over the Ultra's. That is why the loss is measured first.
- **The attenuator itself**: 10 W into a 50 W rating is a factor of 5
  (7 dB). At 1 % (0.1 W) the factor is 500 (27 dB). **[NOT CONFIRMED]**
  whether its 50 W is continuous or for a limited time, and its frequency
  range: read the label (it should cover at least 450 MHz, better
  1.4 GHz for the 70 cm third harmonic).
- **The HackRF** (if used): -5 dBm maximum input (up to +10 dBm "in
  theory" with its amp off, per Great Scott Gadgets). At 10 W through
  50 dB it would have 5 dB of margin. Add a 10-20 dB pad if it is ever
  cabled.

### Cabling

- **Set-up A (spectrum):** radio ANT -> short 50-ohm coax -> attenuator
  IN (the 50 W side) -> attenuator OUT -> short coax -> tinySA input.
  The 50 W attenuator is the radio's 50-ohm load. Basic: LOW port for
  anything up to 350 MHz, HIGH port for 240-960 MHz. Ultra: the RF port.
- **Set-up B (no analyser):** radio ANT -> dummy load (rated 10 W or more).
  For the first key-up of the day, and when nothing needs to be measured.
- Do not put the dummy load and the attenuator in series: the tinySA
  would see nothing. (A dummy load with a sampling port would be
  different; **[NOT CONFIRMED]** whether Bruce's has one.)

---

## The pass figures and where they come from

### FCC: 47 CFR 97.307

- **97.307(d), below 30 MHz:** for a transmitter installed after
  January 1, 2003, the mean power of any spurious emission "must be at
  least 43 dB below the mean power of the fundamental emission." The
  IC-705 came out in 2020, so **-43 dBc** applies on 160-10 m.
- **97.307(e), 30-225 MHz (6 m and 2 m):** the general figure is 60 dB
  below the fundamental. For a transmitter of 25 W or less (the IC-705),
  the mean power of any spurious emission on the antenna line "must not
  exceed 25 µW and must be at least 40 dB below the mean power of the
  fundamental emission", but need not be reduced below 10 µW.
  - At 1 % (0.1 W): 40 dB down is 10 µW, so the limit is **10 µW
    (-20 dBm at the radio), -40 dBc.**
  - At 10 W: 40 dB down is 1 mW, but the 25 µW cap rules, so the limit
    is **25 µW (-16 dBm), -56 dBc.**
  - ShackBox's pass for 6 m and 2 m: **-56 dBc**, the 10 W figure,
    because a user may raise Max TX Power. This is our own choice derived
    from the rule, not a separate FCC number. A pass at 1 % does not
    prove a pass at 10 W: harmonics can grow faster than the carrier.
- **Above 225 MHz (70 cm):** 97.307 gives no number. Only 97.307(c)
  applies: spurious emissions "must be reduced to the greatest extent
  practicable." Our pass for 70 cm: no worse than Stock's FPGA on the
  same radio, and Icom's own specification (below) as the goal.
- **97.307(a) and (b):** no more bandwidth than needed, emissions from
  modulation confined to the band, no splatter or key clicks. No number:
  these cover the opposite sideband, the carrier and FM width, where the
  figures below come from Icom and from our own docs.

Read from the Cornell LII copy of 47 CFR 97.307 (the eCFR site refused the
automated fetch). **Check the wording against eCFR before quoting it in
the release notes.**

### Icom's IC-705 specification (USA version)

Not law. The stock radio's own figures, used as the goal and to judge
70 cm:

- Spurious emissions: less than -50 dB (HF), less than -60 dB (50 MHz),
  less than -60 dB (144/430 MHz).
- Carrier suppression: more than 50 dB.
- Unwanted sideband suppression: more than 50 dB.
- Output power: 0.1 to 10 W (SSB/CW/RTTY/FM/DV) at 13.8 V DC.

### Our own docs

- Opposite sideband at least 50 dB down, carrier at least 50 dB below
  PEP: firmware/src/dsp/TX_AUDIO.md, checks B4 and B5.
- The known Open705 FPGA fault: it pairs each transmit I sample with the
  previous frame's Q (fpga/rtl/sport_in.sv), so SSB and data put out the
  opposite sideband only **14-34 dB down**, and FM/DV carry a mirror
  about 13 dB down (CLAUDE.md, "Fix (FPGA, HIGH, upstream too)").
  Simulation: -14.0 dB before the fix, -107.8 dB (sportpair) and
  -110.1 dB (fixed2) after.
- FM deviation: 5 kHz peak at full drive in FM, 2.5 kHz in FM-N
  (firmware/src/dsp/tx.c, `dev` in `tx_reset`, with a clip at full
  scale). Carson's rule then gives about 2 x (5 + 3) = 16 kHz. No FCC
  number above 29.7 MHz.

### The 1 % output

No FCC figure. Our pass (proposed here, Bruce to accept): the output at
1 % is within 3 dB of Icom's 0.1 W minimum (at most +23 dBm, 0.2 W), well
below the 10 % build cap (+30 dBm), steady within 0.5 dB over a 10 s
key-up, and unchanged when `tx power 50` asks for more.

---

## How to tell which FPGA is running

There are three FPGAs today:

| Name | File on the card | Size | SHA-256 | Where on the laptop |
|---|---|---|---|---|
| Stock (Icom's) | `FPGA.BIN` | | (made by shackbox-setup, never shipped) | the card |
| VA3BPF's original (the release pin) | `FPGATEST.BIN` | 332,684 | `64aeef0a5acb592c26932a5cd38c5859d08ac113ad4afdc9a50e7f5200005f65` | `C:\open705\fpga-builds\original\FPGATEST.BIN` (also `C:\open705\fpga-va3bpf-0.5.0\`) |
| fixed2 (sportpair + txcic + dropout fix) | `FPGATEST.BIN` | 333,579 | `32ef302512a9a48f152bff6956151a8b2de36223ab05cf54f911d240a879a13a` | `C:\open705\fpga-builds\fixed2\FPGATEST.BIN` |
| sportpair only (fallback, for bisecting) | `FPGATEST.BIN` | 325,971 | `0f5750e1cfdc9d1d71f326e0796c9ae5c2a18bb7a22e5f5c842654df451dcedc` | `C:\open705\fpga-builds\sportpair\FPGATEST.BIN` |

Stock vs Open705 (any build):

- SET > Function > FPGA shows the choice for the next start, and FPGA
  Running shows what runs now ("Stock", "Open705 (test)", or "..., to
  restart").
- `tx guard`, line `test FPGA:`: `no (stock's)`, or `running, transmit
  refused (SET > Function > TX on Test FPGA)`, or `running, transmit
  allowed on the screen`.
- `smeter` names the FPGA in its answer.
- The status bar says "TEST FPGA" on Open705's.

Which Open705 build: **the radio cannot tell** (no version word in the
FPGA; firmware/docs/fpga/SHACKBOX.md, "ID and version word"). Check the
file instead:

```
python C:\open705\card-3d\ic705_update.py --ls
python C:\open705\card-3d\ic705_update.py --get FPGATEST.BIN --out C:\open705\bench\2026-12-23\fpgatest_check.bin
certutil -hashfile C:\open705\bench\2026-12-23\fpgatest_check.bin SHA256
```

The size from `--ls` already tells the three apart. The radio loads
FPGATEST.BIN only at start, so **restart after every `put`** and check
again. To change the build on the card (Transmit OFF):

```
python C:\open705\card-3d\ic705_update.py C:\open705\fpga-builds\fixed2\FPGATEST.BIN=FPGATEST.BIN
python C:\open705\card-3d\ic705_update.py --restart
```

Do not use `fpga stock` on the console: it is refused on purpose (a live
switch froze the receiver). Use SET > Function > FPGA and its restart.

**TX on Test FPGA** (SET > Function): on any Open705 FPGA every keying is
refused until the operator allows it on the radio's own screen, with a
confirm. It is not saved: refused again at every start. No console command
allows it. **Bruce touches it himself**, after each restart onto an
Open705 FPGA, only for steps 2 and 3.

---

## Console commands this plan uses

Checked against firmware/src (remote/console.c, remote/dsp_cmd.c,
app/ui_cmd.c). The laptop sends each with
`python C:\open705\card-3d\ic705_update.py --cmd "LINE"` (`--cmd` may be
given several times; `--shot FILE.png` saves the screen).

| Command | What it does |
|---|---|
| `info` | version, USB, the card: record the APP build |
| `tx guard` | Transmit ON/OFF, Max TX Power, ceiling, latches, PTT lock, TOT, plan, test FPGA state |
| `tx st` | receiving/transmitting, power %, drive, FORL/REFL/IDL now and max, last key-up length (ms) |
| `tx on S` | key for S seconds (default 2, at most 30) on the frequency and mode received; refused while Transmit is OFF; USB console only |
| `tx off` | unkey now |
| `tx power PCT` | ask for RF POWER; held at the ceiling (says so) |
| `tx lock on` | PTT Lock on (mic and BT PTT key nothing); off only on the screen |
| `tx clear` | clear a latch (high SWR ...) when unkeyed |
| `fm MHZ MODE` | tune and set the mode: `lsb usb cw cw-r rtty am fm wfm dv dmr ysf p25 m17 nxdn48 nxdn96` (e.g. `fm 14.250 fm`) |
| `smeter` | S-meter, mode, passband and FPGA |
| `dsp load` | the SHARC load meter (read-only); `dsp load clear` resets it |
| `dsp w WORD` | a raw word to our SHARC program. **Only from USB, only with Transmit ON, and never while keyed** (tx_guard_raw_ok) |
| `log` | the log since the last `log` |
| `hotspot`, `hotspot unlock`, `hotspot lock` | the hotspot's state; its RF TX bench lock (USB only, never saved) |
| `gen_tx unlock freedv`, `gen_tx lock freedv` | FreeDV's bench lock (only in a build with FREEDV.BIN, branch freedv-app) |

SHARC test-tone words (firmware/src/dsp/main.c, tx.c;
firmware/src/dsp/TX_AUDIO.md):

| Word | Meaning |
|---|---|
| `7D0005DC` | the test tone's frequency: 0x5DC = 1500 Hz (`7D0003E8` = 1000 Hz, `7D000A28` = 2600 Hz) |
| `7E01LLLL` | test tone on, level LLLL/32768. Use `7E017000` (about -1.2 dBFS; TX_AUDIO.md: keep single tones at about -1 dBFS or below) |
| `7E000000` | test tone off (back to the microphone) |

The tone replaces the microphone in SSB, AM and FM. Always send
`7E000000` at the end of a tone step, before Transmit OFF.
**[NOT CONFIRMED]** whether the tone state survives a restart (the SHARC
program is reloaded at start, so probably not).

---

## Step 0: before the radio is switched on

1. Folder for the raw files (not in git):
   `C:\open705\bench\2026-12-23\`. Screenshots, logs, the FPGA check
   file. Numbers only go into the repo.
2. Note the card: which build (release card or master), from `info` once
   the radio is up. Note the supply (13.8 V DC or the battery).
3. Read the labels: the attenuator (rating, frequency range, IN side,
   connectors), the dummy load (rating, frequency range), the tinySA model.
4. tinySA on its own: **firmware upgrade first** (Bruce, 2026-12-23),
   then its self test and level calibration as its wiki describes (menu
   names **[NOT CONFIRMED]**). Ultra: LNA OFF.
   - **Genuine or clone first.** The bundle is an Amazon "Upgraded"
     tinySA; tinysa.org warns that clones exist and the official
     firmware is for the genuine hardware. Check the model and the
     version screen (CONFIG > VERSION) and the label before flashing.
   - **The download** is the official file for that model from
     tinysa.org only (Bruce's OK first: file name, source and size are
     told to him before it is fetched). Flash by its wiki's DFU steps;
     the radio stays off USB while the tinySA is in DFU mode.
   - **After the upgrade:** self test with the CAL output cabled to the
     RF input (its own short cable), then the level calibration, and save
     it. Note the firmware version and the calibration date in step 7.
   - The attenuator's loss (1a) is measured after the calibration, never
     before: a level read on an uncalibrated tinySA is not used.
5. Radio on, **then** USB in (reminder 11). `tx guard`: Transmit OFF,
   Max TX Power 1 %. `tx lock on`.

---

## Step 1: safety and set-up checks

### 1a. Attenuator loss

**Purpose.** Know the real loss before anything keys. Every absolute
level and the tinySA's safety margin depend on it.

**Set-up.** Radio not connected to anything. The tinySA's own reference
output is the known source:

- Basic: CAL comes out of the HIGH port; analyse on the LOW port.
- Ultra: CAL port out; analyse on the RF port.

**Radio settings.** None. Transmit OFF.

**Readings.**

1. Reference: CAL output -> short cable -> tinySA input. CAL at 30 MHz.
   tinySA: centre 30 MHz, span 1 MHz, RBW 3 kHz (Basic) / 1 kHz (Ultra),
   reference level -20 dBm. Marker on the peak: **L0**.
2. Through: CAL output -> the same cable -> attenuator IN -> attenuator
   OUT -> tinySA input (signal into the side the radio will drive).
   Reference level -70 dBm; on the Ultra the LNA may be turned ON for
   this reading only (no radio connected). Marker: **L1**.
   Loss = L0 - L1.
3. Repeat with CAL at 10 MHz. Then read the odd harmonics of the 30 MHz
   square wave (90, 150, 210 ... MHz) that stand at least 10 dB above the
   noise in both readings: they give the loss at higher frequencies.
4. Ultra: **LNA OFF again** before the radio is cabled.

**Pass.** Loss within the attenuator's stated tolerance of 50 dB. If no
tolerance is stated: at least 48 dB (proposed here; it keeps the Ultra
14 dB inside its maximum at 10 W). **Stop if it reads less.** The CAL
fundamental is weak (-76 dBm on the Basic, -85.6 dBm on the Ultra after
50 dB), so 2 m and 70 cm may not be measurable this way; then record
"loss above 150 MHz: label only". dBc readings (spurs, sidebands) do not
need the absolute loss, only that it is flat between the carrier and the
spur's frequency.

**Record.** L0, L1, loss at each frequency read, the attenuator's label
figures.

### 1b. Dummy load

**Purpose.** Prove the load, the cable and the keying set-up with no
analyser connected.

**Set-up.** Set-up B: radio -> dummy load. Radio off: measure the load
with an ohmmeter first, about 50 ohms (a plain resistive load).

**Radio settings.** Stock or Open705 FPGA does not matter for a plain FM
carrier, but if the radio started on Open705's FPGA, TX on Test FPGA must
be allowed (Bruce, on the screen) or the key-up is refused. Simplest:
SET > Function > FPGA: Stock and restart for step 1.

**Commands.**

```
--cmd "tx guard"                      (Transmit OFF, 1 %)
  Bruce: SET > Function > Transmit ON
--cmd "fm 146.520 fm" --cmd "tx guard" --cmd "tx on 3"
--cmd "tx st" --cmd "log"
  Bruce: SET > Function > Transmit OFF
--cmd "tx guard"                      (transmit: OFF)
```

**Pass.** Keyed about 3000 ms; FORL near the 12-19 reading on this band
(146.520 FM: FORL 32, REFL 1-2); the load cool. Transmit OFF at the end.

### 1c. The 1 % output: low and steady

**Purpose.** CLAUDE.md asks it: check on the bench that 1 % really gives a
low, steady output (some radios have a power floor).

**Set-up.** Set-up A. Transmit OFF while cabling.

**Radio settings.** Stock FPGA (as 1b). Max TX Power 1 %. Transmit ON
only for the key-ups.

**tinySA.** Centre on the carrier, span 100 kHz, RBW 3 kHz (Basic) /
1 kHz (Ultra), reference level -20 dBm, attenuation AUTO, trace MAX HOLD
cleared before each key-up. Basic: LOW port for 14 and 146 MHz, HIGH port
for 441 MHz (re-cable with Transmit OFF).

**Commands, for 14.250 FM, then 146.520 FM, then 441.000 FM:**

```
--cmd "fm 14.250 fm" --cmd "tx guard"
  Bruce: Transmit ON
--cmd "tx on 10"                      (watch the marker for the 10 s)
--cmd "tx st"
--cmd "tx power 50"                   (must answer: held at the ceiling, 1%)
--cmd "tx on 10" --cmd "tx st"
--cmd "tx power 1"
  Bruce: Transmit OFF
--cmd "tx guard" --cmd "log"
```

**Read.** The marker in dBm. Output at the radio = reading + loss.

**Pass.** See "The 1 % output" above: at most +23 dBm, steady within
0.5 dB over the 10 s, the same with `tx power 50`. **If 1 % reads above
+30 dBm (1 W) on any band, stop the session**: the cap is not doing what
the code says.

**Record.** dBm and watts at the radio, FORL/REFL max, steadiness, per
band.

---

## Step 2: VA3BPF's original FPGA (the release pin)

**Purpose.** Measure the FPGA the release pins: carrier on each band at
1 %, harmonics and spurs, the SSB opposite sideband (the known I/Q
pairing fault, expected only 14-34 dB down), and FM deviation.

### 2R. Reference first: the same checks on Stock

The release tells users to transmit on Stock, so Stock's figures are the
ones that matter for users today. Stock is also the reference that tells
the tinySA's own limits (its RBW skirt, phase noise and internal
harmonics) apart from the FPGA's: whatever Stock shows at a spot is the
floor for that spot. Run 2a-2d below on Stock first (Stock FPGA, no TX on
Test FPGA needed), then again on the original. If time is short, Stock
can be cut to 20 m, 6 m, 2 m and 70 cm.

### Set-up and FPGA

1. Transmit OFF. Put the original on the card if it is not there, restart,
   check the file (size 332,684, SHA-256 `64aeef0a...`).
2. SET > Function > FPGA: Open705 (test), restart. `tx guard`:
   `test FPGA: running, transmit refused`. `smeter` names it.
3. Bruce: SET > Function > TX on Test FPGA, confirm. `tx guard`:
   `running, transmit allowed on the screen`.
4. `dsp load` once: note the SHARC load.
5. Set-up A. Max TX Power 1 %. `tx lock on`.

### 2a. Carrier and power on each band

| Band | Frequency, mode | 12-20 FORL, original / stock |
|---|---|---|
| 160 m | 1.910 FM | 62-66 / 66-69 |
| 80 m | 3.900 FM | 62-65 / 66-69 |
| 40 m | 7.250 FM | 60-63 / 64-67 |
| 30 m | 10.125 RTTY (no phone on 30 m; 12-20 used CW: FORL 3-6, too low to read) | 3-6 / 3-6 (CW) |
| 20 m | 14.250 FM | 58-61 / 63-66 |
| 17 m | 18.150 FM | 56-59 / 62-65 |
| 15 m | 21.350 FM | 53-56 / 60-63 |
| 12 m | 24.950 FM | 46-50 / 55-58 |
| 10 m | 29.600 FM | 59-62 / 64-67 |
| 6 m | 52.525 FM | 55-58 / 59-63 |
| 2 m | 146.520 FM | 29-31 / 33-36 |
| 70 cm | 441.000 FM | 49-52 / 56-59 |

The HF FM carriers are unmodulated and go into the load. 30 m in RTTY
keys a steady mark carrier (dsp/tx.c); **[NOT CONFIRMED]** that `tx on`
in RTTY gives full drive, so record its FORL; if it is low like CW, note
it and skip 30 m's harmonics.

**Per band:**

```
--cmd "fm 14.250 fm" --cmd "tx guard"
  Bruce: Transmit ON
--cmd "tx on 10" --cmd "tx st"
  Bruce: Transmit OFF
```

tinySA: as 1c (span 100 kHz, RBW 3 kHz / 1 kHz, reference -20 dBm). Read
the carrier in dBm.

### 2b. Harmonics and spurs (same key-ups, or a second 10-20 s key-up)

**tinySA, wide sweep:** start 100 kHz, stop 5 x the carrier or the
instrument's top (Basic LOW 350 MHz, HIGH 960 MHz; Ultra 800/900 MHz, or
ULTRA mode above), RBW 30 or 100 kHz, reference -20 dBm, MAX HOLD. Note
everything above the limit line.

**Then each harmonic (2nd, 3rd, and any spur seen):** centre at n x f,
span 100 kHz, RBW 3 kHz / 1 kHz, reference -40 dBm. Read dBm; dBc =
harmonic - carrier.

**Real or the tinySA's own?** Raise the tinySA's internal attenuation by
10 dB and read again. The tinySA corrects its display for the attenuator,
so a real harmonic reads the same; one made inside the tinySA drops.

Basic port changes (Transmit OFF to re-cable): 2 m's 3rd harmonic
(439.6 MHz, inside the 70 cm band) and everything of 70 cm on the HIGH
port. 70 cm's 3rd harmonic (1.32 GHz) is beyond the Basic: record "not
measured". On the Ultra, 70 cm's 2nd (882 MHz) needs ULTRA mode (or the
Ultra+'s 900 MHz).

**Limit line on the tinySA** (at 1 %):

- 160-10 m: carrier reading - 43 dB (97.307(d)).
- 6 m and 2 m: carrier reading - 40 dB is the legal line at 0.1 W
  (10 µW); our pass is carrier - 56 dB (the 10 W figure, 97.307(e)).
- 70 cm: no FCC number; compare with Stock and Icom's -60 dB.

### 2c. SSB: the opposite sideband (the known fault)

**Purpose.** Measure the I/Q pairing fault. USB with a 1500 Hz tone puts
the wanted tone at dial + 1500 Hz; the fault's copy appears at dial -
1500 Hz, 3 kHz away. Expected on the original: only 14-34 dB down.

**Bands:** 3.900 LSB, 7.200 LSB, 14.250 USB, 28.400 USB, 50.200 USB,
144.200 USB, 432.100 USB (TX_AUDIO.md: a low, middle and high HF band,
then 6 m, 2 m, 70 cm). On LSB the wanted tone is at dial - 1500 and the
copy at dial + 1500.

**Commands, per band:**

```
--cmd "fm 14.250 usb" --cmd "tx guard"
  Bruce: Transmit ON
--cmd "dsp w 7D0005DC" --cmd "dsp w 7E017000"
--cmd "tx on 10" --cmd "tx st"
  (then, for the carrier with no tone:)
--cmd "dsp w 7E000000"
--cmd "tx on 5" --cmd "tx st"
  Bruce: Transmit OFF
--cmd "tx guard"
```

(`dsp w` is refused while keyed and while Transmit is OFF: send it after
Transmit ON and before `tx on`.)

**tinySA.** Centre on the dial frequency, span 10 kHz, RBW 200 Hz (Ultra)
or the narrowest (Basic, 3 kHz), reference -20 dBm, MAX HOLD. Markers on
dial + 1500, dial - 1500 and dial.

**Read.**

- Which side the tone is on. **USB must be above the dial, LSB below.**
  HF orientation has never been checked (TX_SAFETY.md, TX_AUDIO.md B3).
  A tone on the wrong side is a different fault from a weak copy: record
  it plainly.
- Opposite sideband in dBc (copy - wanted).
- Carrier in dBc (dial - wanted), with the tone; then the no-tone key-up
  should show almost nothing.
- Anything else in the 10 kHz span.

**With a Basic:** 3 kHz RBW cannot resolve two tones 3 kHz apart down to
50 dB. Read the same spot on Stock (2R) with the same settings: that is
the floor. Add one key-up per band with a 2600 Hz tone (`7D000A28`), copy
5.2 kHz away, for a better view. Record the sideband as "RBW-limited"
unless it is well above Stock's reading.

**Pass figures.** Opposite sideband and carrier at least 50 dB down
(Icom's specification; TX_AUDIO.md B4, B5). Expected on the original:
fail (14-34 dB). This step documents the fault; it is why transmit on
Open705's FPGA is refused in the release.

### 2d. FM deviation

**Bands:** 52.525, 146.520 and 441.000 FM (not below 29.7 MHz, see "What
could not be confirmed").

**Method: the Bessel first carrier null.** With a single tone of
frequency fm, the carrier vanishes at modulation index 2.405, so the
deviation is then 2.405 x fm.

```
--cmd "fm 146.520 fm"
  Bruce: Transmit ON
--cmd "dsp w 7D0003E8" --cmd "dsp w 7E011000"     (1000 Hz, low level)
--cmd "tx on 5"
  (raise the level a step at a time, Transmit stays ON, wait for
   "receiving" between key-ups: 7E012000, 7E013000 ... up to 7E017FFF;
   note the level where the carrier dips to its first null)
--cmd "dsp w 7E000000"
  Bruce: Transmit OFF
```

Then the clip: a 2600 Hz tone at full scale (`7D000A28`, `7E017FFF`):
the pre-emphasis pushes it into the clip, which is the design's 5 kHz
peak. Read the occupied width.

**tinySA.** Centre on the carrier, span 50 kHz, RBW 200 Hz (Ultra), MAX
HOLD for the width, normal trace for the null. The Basic's 3 kHz RBW
cannot resolve a 1000 Hz tone's lines: with a Basic, record "deviation
not measured" and only the occupied width.

**Read.** The level LLLL at the first null (deviation there = 2.405 kHz).
The width between the points 26 dB down on each side with the clipped
tone. Whether the upper and lower sideband lines are equal (the
original's FM mirror, about 13 dB down, may show as unequal pairs;
**[NOT CONFIRMED]** that it is visible on a single tone).

**Pass.** Peak deviation not above 5 kHz (the design value, dsp/tx.c);
occupied width within about 16 kHz (Carson, 5 kHz deviation, 3 kHz
audio). Compare with Stock (2R).

### 2e. AM: double sideband with carrier (Bruce, 2026-12-23 evening)

Bruce asked for a dual-sideband test tonight. ShackBox transmits no
DSB-SC mode (DSB and ISB are receive-only, the QUICK menu's SSB RX), so
the double-sideband signal it can send is AM: carrier plus both
sidebands. On each FPGA (Stock, VA3BPF's original, fixed2), 1 %:
29.000 AM, 50.400 AM, 144.400 AM (HF, 6 m, 2 m).

```
--cmd "fm 29.000 am"
  Transmit ON
--cmd "dsp w 7D0003E8" --cmd "dsp w 7E014000"   (1000 Hz, half scale)
--cmd "tx on 15" ... --cmd "dsp w 7E000000"
  Transmit OFF
```

**tinySA.** Span 10 kHz, RBW 300 Hz. Markers on the carrier and on
carrier +- 1000 Hz (and +- 2000 Hz for distortion).

**Read.** Upper and lower sideband in dBc: equal within 1 dB on a clean
transmitter (an I/Q fault shows as unequal sidebands); modulation depth
from the sideband level (m = 2 x 10^(dBc/20)); 2nd-order lines at
+- 2000 Hz; AM never past 100 % (VA3BPF's ALC note).

**DSB/ISB receive** needs a source into the radio (the tinySA's own
generator, AM): only with Transmit OFF, its output cabled by hand as a
step of its own, never in the same session as a key-up without the
cable swapped back. Not tonight unless Bruce asks.

### End of step 2

`dsp w 7E000000`, Transmit OFF, `tx guard` reads OFF. Screenshot:
`--shot C:\open705\bench\2026-12-23\step2_end.png`.

---

## Step 3: our fixed FPGA (fixed2)

**Condition.** Run this step only if the fixed2 file is on the laptop and
its SHA-256 matches. Today (2026-12-22) it is:
`C:\open705\fpga-builds\fixed2\FPGATEST.BIN`, 333,579 bytes,
`32ef302512a9a48f...a13a`, Quartus Prime Lite 25.1 build, 45/45
simulation tests, timing met. fixed2 already contains the sportpair fix
(branch fpga-fix-sportpair) plus the txcic fix and the TX dropout fix
(branch fpga-fixed2, pushed as b25c55f8e; every RTL difference and what
the tinySA should show for it: firmware/docs/fpga/FIXED2_VS_ORIGINAL.md). Already measured on 2026-12-20 (dummy load, 1 %): FORL
matches the original on every band, 3 cold starts clean. Not yet
measured: the sideband, spurs, deviation.

**Purpose.** The same checks as step 2, side by side. The opposite
sideband should be far lower than the original's.

**Set-up.**

1. Transmit OFF. Put fixed2 on the card, restart, check size and SHA-256.
2. FPGA: Open705 (test) (unchanged), `tx guard` shows the test FPGA
   running and refused.
3. Bruce: TX on Test FPGA, confirm (it was refused again at restart).
4. `dsp load`. Set-up A, Max TX Power 1 %, `tx lock on`.

**Checks.** 2a, 2b, 2c and 2d again, same frequencies, same tinySA
settings, same commands. Fill the fixed2 column of the results table.

**Pass.**

- Carrier and FORL: as the original's (2026-12-20) and steady.
- Harmonics and spurs: inside 97.307(d)/(e) as in step 2, and no worse
  than Stock's or the original's at the same spot.
- Opposite sideband: at least 50 dB down (Icom; TX_AUDIO.md B5), or at
  Stock's reading if the tinySA's floor is above 50 dB (then record
  "at the instrument floor, x dB").
- Carrier suppression at least 50 dB.
- Deviation and width as Stock's.
- No broadband noise or smear on any key-up. If there is: Transmit OFF,
  put the original back, and note it. The sportpair-only build
  (`0f5750e1...`) can then show whether the fault is in tx.sv (its
  README's bisect plan).

### End of step 3

`dsp w 7E000000`, Transmit OFF. **End the night on fixed2** (the card's
default FPGATEST.BIN since 2026-12-23, Bruce): put it back if the
original was last, restart, check its SHA-256 (`32ef3025...`). If step 3
fails, Bruce decides whether the release card goes back to the original.

---

## Step 4: the SWR trip (release must-pass)

docs/RELEASE_CHECKLIST.md and CLAUDE.md ("Release must-pass") list the
SWR trip in the transmit path as a must-pass bench item. This step shows
it acting at 1 %, on Stock's FPGA (the one the release transmits on).

### What the code does (read 2026-12-22, not yet seen on a radio)

From firmware/src/drivers/tx_guard.h and firmware/docs/TX_WATCHDOG.md
section 2:

- The SWR comes from the radio's own bridge: |G| x 1023 from FORL and
  REFL with stock's formula and the radio's own 50-ohm and 2:1
  calibration points. Above 2:1 the reading is extrapolated.
- **Floor:** while FORL is 20 or less (`TX_GUARD_FORL_MIN`), nothing is
  judged. No trip, no fold-back.
- **Fold-back:** over 3:1 on 3 meter passes in a row (about 30 ms), the
  drive drops to the table's MIN point for the rest of the transmission.
  Log: "TX power folded back to MIN". `tx guard`: "drive folded back to
  MIN".
- **Trip:** over 5:1 on 2 passes in the radio task (about 20 ms), or on 5
  samples in a row in the 2 ms watchdog interrupt (about 10 ms; this one
  does not depend on any task). The transmitter goes off at once and
  TXG_HIGH_SWR is latched. Log: "TX cut: SWR above 5:1 (the interrupt's
  check)..." or "TX cut: SWR above 5:1 (|G| n/1023, FORL f REFL r)...".
- **No SWR calibration on the band:** folded back to MIN at once, never
  tripped.
- **The latch:** every keying is refused, the PTTs included, with "high
  SWR (latched)". Letting go of the PTT does not clear it. A power cycle
  does (RAM only). Clear it with the transmitter off and the PTT let go:
  SET > Function > **TX Protection** (a press: "TX Protection: cleared"),
  or the console's `tx clear` ("tx clear: high SWR (latched) cleared").
- Open705's own PA protection (PR #28) is also there: reflected power over
  1 W folds the drive back; PA current over 2.6 A folds back, over 3.2 A
  ends the transmission. None of these can be reached at 0.1 W.

### Is it safe for the PA? What is and is not confirmed

- **Icom says nothing** about keying the IC-705 into an open, a short or
  a high SWR. Stock has no load check; TX_SAFETY.md 1.11 notes the radio
  is "generally reported" to survive brief no-load keying at 10 W, "not a
  design guarantee. Do not test it." So no Icom document confirms any
  mismatch as safe. **[NOT CONFIRMED by Icom.]**
- **Our own rule** (TX_SAFETY.md 4.3 and its general bench procedure):
  start at the MIN drive point, 1-2 s key-ups, a 100-ohm (2:1) load and a
  short open stub are the methods, and **never more than about 0.5 W into
  an open**. 1 % is about 0.1 W, a fifth of that.
- **The worst a 0.1 W carrier can do into a mismatch:** the voltage at
  the socket is at most twice the matched value (about 3.2 V peak matched
  at 0.1 W, so about 6.3 V peak into an open). That is far below anything
  a 10 W transmitter makes in normal use. **Into a short the current
  doubles instead**: there is no reason to test a short, so this plan
  never uses one.
- **Time:** the trip should end it in about 10-25 ms. If it does not,
  `tx on 2` ends the key-up at 2 s anyway.

**Proposal for Bruce to decide:** the trip is shown with a **resistive**
load above 5:1 (method B below), at 1 %, one 2 s key-up. An open stub
(method C) only if no resistor is at hand, and only on Bruce's word. No
short, no more power, no repeats if it does not trip.

### Which band

**20 m (14.250 FM), not 2 m first.** TX_SAFETY.md 4.3 says 2 m first,
but at 1 % 2 m reads FORL only 29-36 (12-20 bench), close to the
floor of 20 below which nothing is judged: a mismatch could pull FORL
under it and the trip would never arm. 20 m reads FORL 58-66 at 1 %.
2 m afterwards, only as a second check.

### 4a. Baseline: matched

**Set-up A** (radio -> attenuator -> tinySA). Stock FPGA, Max TX Power
1 %, `tx lock on`.

```
--cmd "fm 14.250 fm" --cmd "tx guard"      (latched no, drive normal)
  Bruce: Transmit ON
--cmd "tx on 2" --cmd "tx st" --cmd "tx guard"
```

**Pass.** Keyed about 2000 ms, REFL 1-2, `tx guard`: "latched no; drive
normal". Record the radio's SWR reading (the meter page or the bubble).

### 4b. 2:1, no fold-back, no trip

**Set-up.** Transmit OFF. A coax T at the radio's socket: one arm to the
attenuator (and the tinySA), the other arm to the dummy load. Two 50-ohm
loads in parallel = 25 ohms = 2:1, both resistive and rated. Needs a T in
the right connector type **[NOT CONFIRMED: on the bench?]**.

```
  Bruce: Transmit ON
--cmd "tx on 2" --cmd "tx st" --cmd "tx guard" --cmd "log"
```

**Read.** The radio's SWR reading (2:1 is its own calibration point, so
it should read about 2.0). FORL, REFL. The tinySA's carrier level (part
of the power goes to the dummy load).

**Pass.** No fold-back and no trip ("drive normal", "latched no"), the
SWR reading near 2.0. This checks the meter where it is calibrated.

### 4c. Optional: 3:1 to 5:1, fold-back only

Only if a 200-ohm resistive load is at hand (4:1; made as in 4d). Same
commands. **Pass:** log "TX power folded back to MIN", no cut, no latch.
How far FORL drops at 1 % is **[NOT CONFIRMED]**: the log and `tx guard`
are what count (read `tx guard` right after; the fold is cleared at the
next key-up).

### 4d. Over 5:1: the trip

**Method B (proposed): a resistive load of 300 ohms or more.** For
example a 330-ohm, 0.5 W carbon-film or metal-film resistor (not
wire-wound) soldered across a coax plug with the shortest leads:
330 ohms is 6.6:1. It takes at most the 0.1 W the radio puts out. On
HF the short leads hardly matter.

**Method C (only on Bruce's word): an open.** The radio's socket with a
short adapter and nothing on it, or 0.5-1 m of coax open at the far end.
At 14 MHz a short open line looks like a small capacitor: SWR very high.
Inside TX_SAFETY.md's "never more than about 0.5 W into an open".

**Set-up.** Transmit OFF. The attenuator and tinySA off the radio (with
them in line the radio would see 50 ohms). The load from method B (or C)
on the socket. To see the RF burst, the tinySA on a short wire (10-20 cm)
as a pick-up, at least 30 cm from the load, **never touching it**,
internal attenuation 30 dB to start: zero span on 14.250 MHz, RBW 100 kHz,
sweep time about 200 ms, trigger on level (menu names **[NOT
CONFIRMED]**). Basic: LOW port. At 0.1 W a loose wire 30 cm away picks
up far less than the tinySA's limits. If the zero-span set-up is not
practical, skip it: the log's times are the measurement.

**Commands** (Max TX Power 1 %, one key-up only):

```
--cmd "tx guard"                          (Max TX Power 1%, latched no)
  Bruce: Transmit ON
--cmd "tx on 2"
--cmd "tx st" --cmd "tx guard" --cmd "log"
```

**Read.**

- The log: "TX cut: SWR above 5:1 ..." (which check: the interrupt's or
  the task's with |G|, FORL and REFL), then "TX off after N ms".
  TX_WATCHDOG.md: N counts from before tx_on's start-up (about 0.1 s),
  so expect a little over 100, far under the 2000 asked.
- `tx st`: FORL max, REFL max, last N ms.
- `tx guard`: "latched high SWR (latched)".
- SET > Function > TX Protection shows the latch.
- The tinySA's burst length, if captured.

**Then the refusal, still on the mismatch:**

```
--cmd "tx on 2"                           (must answer: did not start)
--cmd "log"                               (refused: high SWR (latched))
```

**Then clear it:**

1. Bruce: Transmit OFF. Cabling back to set-up A. Check it.
2. Clear on the screen: SET > Function > TX Protection, press it:
   "TX Protection: cleared". (Or `tx clear`: "tx clear: high SWR
   (latched) cleared".)
3. `tx guard`: "latched no".
4. Bruce: Transmit ON. `tx on 2`, `tx st`: keys normally, REFL 1-2.
5. Bruce: Transmit OFF.

**Pass.**

- The transmission was cut by the trip, not by the 2 s end: the log line
  is there and N is far under 2000 ms.
- RF on the tinySA (if captured) about 25 ms or less: TX_WATCHDOG.md
  expects the trip 8-10 ms after the mismatch is seen, and "off within
  about 12-25 ms of the RF" at TRAS.
- Keying refused while latched; the latch cleared only by TX Protection
  or `tx clear`; normal keying after.

**If it does not trip:** do not repeat, do not raise power. Transmit
OFF, back to set-up A, record FORL, REFL and the log, and stop the step.
A FORL under the floor, or a |G| read low by the extrapolation, are the
likely causes; Bruce decides what next.

**2 m afterwards (optional):** the same at 146.520 FM, only if 20 m
passed. At 146 MHz the resistor's leads add reactance, so the SWR is not
exactly 6.6:1. If FORL stays at or under 20, "no trip" is the expected
answer and is recorded as such.

**Record.** Load used (ohms or "open"), band, FORL/REFL max, the SWR the
radio showed, the log lines, N ms, the burst length, how it was cleared.

---

## Step 5: the transmit watchdog and time limits (release must-pass)

The release must-pass "transmit watchdog" covers several limits in the
code. Some can be shown on the bench with the release build; some
cannot. Set-up A, Stock FPGA, Max TX Power 1 %, 146.520 FM unless said
otherwise. tinySA as step 1c (centre on the carrier, span 100 kHz, RBW
3 kHz / 1 kHz, reference -20 dBm). For long events the tinySA is watched
live with a stopwatch; the log's "TX off after N ms" is the measured
time.

### What the code holds (firmware/src/drivers/tx_guard.h, tx_guard.c, radio.c; firmware/docs/TX_WATCHDOG.md)

| Limit | Value | Where |
|---|---|---|
| Time-Out Timer | 1, 2, 3, 5, 10, 15, 20, 30 min; 3 by default. Cuts any transmission (the PTTs included) at that time; keying refused (TXG_TIME_OUT) until the PTT is let go | SET > Function > Time-Out Timer (saved); console `tx tot MIN` (until the next start) |
| Console `tx on S` | 30 s at most (radio.c), 31 s in tx_guard | remote/dsp_cmd.c, tx_guard_rules |
| Each source's key-down cap | e.g. FT8 16 s, CW 60 s; **120 s** for WSPR, SSTV and the hotspot (the "2 minutes"): the source asks for less (WSPR 116 s, SSTV 118 s, hotspot 115 s or the TOT) and lets go itself; tx_guard's cap is the backstop | tx_guard_rules[], tx_guard_elapse, tx_guard_ask_max |
| The operator watchdog | every automatic keying refused ("no operator: touch a key") once nobody has touched the panel for 10 min (`TX_GUARD_AUTO_MIN_DEFAULT`; no console or menu setting); a touch resets it. The PTTs and `tx on` are never held by it | tx_guard_may_key |
| Unattended hotspot | not held by the 10-min rule only while its bench lock is open and RF TX is on; still 120 s a call, 10 calls with no RF call heard, 60 an hour | tx_guard_hotspot_unattended, TXG_SRC_HOTSPOT rule |
| Radio-task heartbeat | keyed and no beat from the radio task for 3 ticks of 0.1 s: forced off 0.3-0.4 s after the last beat, TXG_FAULT latched ("transmit fault (latched)"; clear as the SWR latch) | tx_guard_watch, rtos/watchdog.c |
| Remote task | no remote task for 5 s: forced off, then back to BOOT.BIN | rtos/watchdog.c |
| Forced off | bias and drive to 0, TRAS and SCTXS low, then the 00 word with transmit clear to the FPGA and SHARC (since 2026-12-20) | radio.c radio_tx_force_off |
| Open705 FPGA's own watchdog | the DAC goes to mid-scale (no RF) unless SHARC frames came within the last 2^16 clocks (about 1 ms) and the 00 word's transmit bit is set | fpga/rtl/tx.sv (Open705's FPGAs only; stock's behaviour unknown) |

### 5a. Transmit OFF while keyed

```
--cmd "fm 146.520 fm"
  Bruce: Transmit ON
--cmd "tx on 10"
  Bruce, about 3 s in: Transmit OFF
--cmd "tx st" --cmd "log"
```

**Pass.** The carrier gone on the tinySA at the switch. Log "TX cut:
transmit is off" and "TX off after N ms" with N about 3000 (the moment
Bruce pressed). 12-19 measured 7 ms from the switch to the cut.

### 5b. The console's 30 s cap

```
  Bruce: Transmit ON
--cmd "tx on 60"                          (answers: transmitting, 30 s (the most))
  (wait; do not touch)
--cmd "tx st" --cmd "log"
```

**Pass.** Carrier gone at 30 s. "TX off after about 30000 ms", no
time-out note (12-19: 30001 ms).

### 5c. The Time-Out Timer at 1 minute

The console's `tx on` stops at 30 s, so the TOT needs the microphone's
PTT.

```
--cmd "tx tot 1"                          (time-out timer 1 min; until the next start)
  Bruce: SET > Function > PTT Lock OFF (screen only)
  Bruce: Transmit ON
  Bruce: holds the mic PTT for 70 s, silent (stopwatch at key-up)
--cmd "tx st" --cmd "log"                 (while still holding)
  Bruce: lets go, presses the PTT again for 2 s
--cmd "tx st" --cmd "log"
  Bruce: Transmit OFF
--cmd "tx tot 3" --cmd "tx lock on" --cmd "tx guard"
```

**Pass.**

- Carrier gone on the tinySA at 60 s (stopwatch).
- Log "TX cut: time-out timer, 1 min; let go of the PTT to transmit
  again", and "TX off after N ms" with **N about 60000**. Record N.
- While the PTT is still held: no RF (keying refused, TXG_TIME_OUT).
- After letting go, a new press keys normally.
- At the end: TOT back to 3 min, PTT Lock on, Transmit OFF.

### 5d. USB and the console stop while keyed

`tx on S` is timed by the radio itself: the laptop's command returns at
once ("transmitting, S s") and nothing from the laptop holds the key.
This checks that losing the USB link changes nothing.

**Before:** the radio must run from DC or its battery, not USB power
alone.

```
  Bruce: Transmit ON
--cmd "tx on 10"
  Bruce, about 3 s in: pulls the USB cable (stopwatch)
  (the carrier must stop at 10 s)
  Bruce: plugs USB back in after the carrier has gone
--cmd "tx st" --cmd "log"
  Bruce: Transmit OFF
```

**Pass.** Carrier gone at 10 s (tinySA, stopwatch), the log "TX off after
about 10000 ms", the radio's screen still working, the console back after
replugging. Do not switch the radio off while USB is out and back in
(the known USB-wake issue: plug USB in after switching on).

### 5e. The 2-minute cap (only if WSPR can be unlocked for the bench)

The 120 s cap is a backstop: each 2-minute source lets go by itself
before it. The bench can show a 2-minute source ending on time; it
cannot make one overrun (TX_WATCHDOG.md, bench item 9: host-tested,
test_tx_guard key_caps).

With WSPR (bench-locked; `gen_tx unlock wspr` opens it for this session,
USB only, not saved). It needs a call and grid (`ft8 call W1BAW`,
`ft8 grid FN42` are fine) and the radio's time (GPS) **[NOT CONFIRMED:
whether WSPR refuses without a GPS fix]**. TOT must be 3 min (5c restored
it).

```
--cmd "fm 144.489 usb" --cmd "gen_tx unlock wspr"
  Bruce: Transmit ON; MENU > DIGITAL > WSPR, the TX key (a real touch)
  (one transmission at the next even minute)
--cmd "tx st" --cmd "log"
--cmd "gen_tx lock wspr"
  Bruce: Transmit OFF
```

**Pass.** One transmission, ended by itself in about 111-116 s, under
120 s. Record N. Exactly one: no second one without another press.
The spectrum on the tinySA: about 6 Hz wide (four tones 1.46 Hz apart),
centred where the page says. A hotspot network call longer than 2 minutes
(step 6a, TOT 3 min) shows the same for the hotspot, if one comes.

### 5f. The 10-minute operator watchdog (optional, takes 10 min)

Every automatic keying is refused after 10 min without a touch on the
panel; a touch makes it work again. The PTTs and `tx on` are never held
by it, so it needs an automatic source. TX_WATCHDOG.md bench item 8 does
it with FT8 (`ft8 unlock`, CQ by injected `ui touch` after 10 untouched
minutes; injected input is not a touch). **[NOT CONFIRMED]** that this
sequence separates the 10-min rule from gen_tx's own "touched just now"
arming check; read TX_WATCHDOG.md item 8 and app/gen_tx.c on the day, or
skip 5f. `tx guard` shows "automatic TX: armed; last touch N s ago" or
"stopped, touch a key" either way: record that line after 10 min
untouched. End with `ft8 lock`, Transmit OFF.

### 5g. What the release build cannot show on the bench

- **The radio-task heartbeat** (forced off 0.3-0.4 s after the radio
  task stops beating, TXG_FAULT latched). No console command stops the
  radio task. Host-tested only (test_tx_guard). A debug build with a test
  hook would be needed; Bruce decides whether one is worth making.
- **The FPGA's 1 ms watchdog.** It needs the SHARC's frames to stop while
  keyed. There is no safe console way to do that. Do not try `dsp boot`
  or raw words (`dsp w`) while keyed.
  Simulation only (Open705's fpga/sim test_tx). It exists only in
  Open705's FPGAs; what stock's FPGA does if the SHARC stops is not
  known. CLAUDE.md's MEDIUM item says it "cannot see a stopped SHARC"
  (a SPORT may keep framing while the program is hung): **[NOT
  CONFIRMED]** either way from the desk.
- **The remote-task watchdog** (5 s, then BOOT.BIN): would need the
  remote task to hang.

These stay listed as host-tested only in the CLAUDE.md entry and the
release notes; they are not claimed as bench-checked.

### End of step 5

Transmit OFF, `tx tot 3`, `tx lock on`, any `gen_tx` / `ft8` unlock
locked again, `tx guard` read and saved to the record.

---

## Step 6: hotspot RF transmit and FreeDV transmit (only if ready)

Both are bench-locked in CLAUDE.md. A console unlock opens each lock for
this session only; it is never saved and is shut again at every start.
The lock in the code stays 0: setting it to 1 is a separate change, with
its test, only after Bruce accepts the results. Run both on **Stock's
FPGA** (DV on the original FPGA carries the ~13 dB mirror). Restart onto
Stock first and check `tx guard` says `test FPGA: no (stock's)`.

### 6a. Hotspot RF transmit

**Condition.** The card's build has the hotspot's RF side (the release
notes say network-to-RF is built and bench-locked; DV GW SETUP's RF view
opened on the radio 2026-12-22), and the radio can join Wi-Fi and link a
network. WIFI.TXT and the network password are Bruce's to enter, on the
card or the radio; never on the laptop console, never in the log or the
repo. No Wi-Fi: skip 6a.

**Unlock.** `hotspot unlock` (USB console; `GEN_TX_BENCH_HOTSPOT` stays
0 in app/hotspot_tx.h). Locked again by `hotspot lock` or any restart.

**Set-up.** Set-up A (the tinySA watching), or set-up B. The handheld
(AnyTone 878 for DMR) on the hotspot frequency, a metre or two from the
load, no cable to anything. It should hear the 0.1 W leaking from the
set-up; if not, move it closer (**[NOT CONFIRMED]** that leakage is
enough).

**Steps** (docs/HOTSPOT_FULL.md, "Bench check before the first RF
transmit"):

1. Max TX Power 1 %, Bruce: Transmit ON.
2. `hotspot unlock`; on the radio, SETUP RF: RF TX ON, TX MODE, TOT 1 min.
3. A network call: `hotspot` shows "ON THE AIR"; the handheld shows the
   caller (DMR ID and talkgroup) and plays it.
4. Each stop: Transmit OFF mid-call (unkeys at once), `hotspot lock`
   mid-call, the call's end (unkeys after the frames), a call longer than
   the TOT, the handheld keying first (the network call refused: half
   duplex).
5. `tx st` after each: FORL within the 1 % figures (2 m DV on Stock,
   2026-12-19, 145.650: FORL 34-37, REFL 1-2).
6. tinySA (if set-up A): span 50 kHz on the frequency, RBW 1 kHz / 3 kHz:
   the DMR signal looks like the mic's own DMR transmit on Stock; spurs
   as step 2b.

**Pass.** Every item of 4 as described; the cap held; no key-up after
`hotspot lock` or Transmit OFF.

**End.** `hotspot lock`, Transmit OFF, RF TX OFF on the SETUP page,
`tx guard` OFF. Restart to be sure the unlock is gone.

### 6b. FreeDV transmit

**Condition.** FreeDV is not in the release. It is the app
`\IC-705\APPS\FREEDV.BIN` on branch freedv-app (11 commits past master on
2026-12-22, not merged). Run 6b only if FREEDV.BIN was built from that
branch, its host tests passed (test_fdv_app, test_fdv_tx, test_tx_paths,
test_task_fp, the image and stack checks), and it is on the card (card
reader, or `ic705_update.py --card FOLDER`).

**Unlock.** In the app, `gen_tx unlock freedv` (USB console; `GEN_TX_BENCH_FDV`
stays 0 in app/gen_tx.h). Locked again by `gen_tx lock freedv`, EXIT or
any restart.

**Set-up.** Set-up A. A second FreeDV decoder if there is one: a PC
running FreeDV fed by the HackRF **through at least 50 dB plus a 10-20 dB
pad, amp OFF, antenna power OFF**, in place of the tinySA. The HackRF
stopped streaming when the radio keyed on 2026-12-19 (USB drop-out); if
it does again, record "decode not checked".

**Steps** (firmware/docs/TX_STATUS.md on freedv-app, FreeDV):

1. MENU > DIGITAL > APPS > FreeDV. The page says "TX locked (bench check
   first)".
2. Refused while locked: Bruce: Transmit ON, PTT Lock OFF (screen), PTT:
   refused. Transmit OFF: PTT refused.
3. `gen_tx unlock freedv`, Transmit ON, 14.250 (USB), 700D: PTT about
   5 s, speaking. Then 700E, then 1600 (`fdv 700E`, `fdv 1600`).
4. tinySA: span 10 kHz on the dial, RBW 200 Hz (Ultra) / 3 kHz (Basic):
   the signal inside the USB passband, no wider than USB's 3 kHz; the
   carrier and opposite side as step 2c on Stock.
5. Release PTT: the transmission ends within a frame.
6. `fdv` after each sub-mode: the modem task's least free stack (at least
   16 KB must be left, docs/FREEDV.md on the branch).

**Pass.** Refusals hold; each sub-mode keys at 1 % and ends with the PTT;
width within 3 kHz; decoded by the second decoder if one was available.

**End.** `gen_tx lock freedv`, Transmit OFF, PTT Lock ON (screen or
`tx lock on`), EXIT the app.

---

## Step 7: results and where they go

### Results table (fill one row per reading)

Copy this table into the CLAUDE.md entry (or a section at the end of
this file) and fill it in.

| Step | FPGA (name, SHA-256 first 8) | Band, frequency, mode | Max TX Power | FORL max / REFL max | Carrier at tinySA (dBm) | Loss used (dB) | Output at radio (dBm, W) | 2nd harm. (dBc) | 3rd harm. (dBc) | Worst spur (MHz, dBc) | Opp. sideband (dBc) | Carrier supp. (dBc) | Deviation / width | Limit and source | Pass / fail | Screenshot | Notes |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| 1a | n/a | CAL 30 MHz | n/a | n/a | L0 / L1 | | n/a | | | | | | | label | | | |
| 1c | Stock | 14.250 FM | 1 % | | | | | | | | | | | +23 dBm, steady | | | |
| 2a/2b | original 64aeef0a | 14.250 FM | 1 % | | | | | | | | | | | -43 dBc 97.307(d) | | | |
| 2c | original 64aeef0a | 14.250 USB, 1500 Hz | 1 % | | | | | | | | | | | 50 dB Icom, B5 | | | |
| 3 | fixed2 32ef3025 | ... | 1 % | | | | | | | | | | | | | | |
| 4 | Stock | 14.250 FM, load ... ohms | 1 % | | | | | | | | | | | trip > 5:1, latched | | | RF burst ms, log ms, cleared by |
| 5 | Stock | 146.520 FM, TOT 1 min | 1 % | | | | | | | | | | | cut at 60 s | | | measured ms |

Header facts for each session (above the table): date and time, Bruce
present, APP build (`info`), DSPPROG, supply, attenuator loss measured,
tinySA model and firmware, load used, "Transmit OFF at the end of every
step: yes".

### How results go in (the rules in CLAUDE.md)

1. **CLAUDE.md, same day.** A dated entry in the Ideas list beside the
   "FPGA fixed2 (2026-12-20 ...)" item: "tinySA bench 2026-12-23 (Bruce
   present, attenuator N dB measured, 1 %, card X, FPGA Y sha ...)", the
   table, and what passed and failed. Close the fixed2 item's "still to
   do: the other-sideband check" with the figure, pass or fail.
2. **Every failure** is retested once on its own (to rule out the set-up),
   then goes to the **top of the Ideas list as a "Fix:" item**: what
   broke, how to repeat it, screenshot or log, build. It gets a fix and a
   test that fails without the fix, and a **radio retest** before the
   non-beta release.
3. **The site** (site/index.html, `#idea-list`): each new Fix goes in as
   status "fix" (Fixing) at the top. The existing "Open705 FPGA transmit
   sideband" item stays Fixing until the fixed FPGA is pinned on a card,
   bench-passed and retested on the radio; only then **Added**, crossed
   off, with the version. Never mark anything Added that has not run on
   a radio. Keep it short: no logs, serial numbers or personal details.
4. **README.** Line "(spectrum, deviation, spurs) has **not** been
   measured yet" and the release notes' "Not yet measured" become the
   measured figures (band, figure, the rule they meet). The "SET >
   Function > FPGA" and "Test FPGA" rows change only when the pin changes.
   A feature moves to the README's tables as tested only after its radio
   retest.
5. **Locks.** `GEN_TX_BENCH_HOTSPOT` and `GEN_TX_BENCH_FDV` stay 0 until
   Bruce reads the results and says so. Then one commit each, with the
   test that checks the lock's value, and the results recorded in
   docs/HOTSPOT_FULL.md and docs/FREEDV.md.
6. **Raw files** (screenshots, logs, FPGA check file) stay in
   `C:\open705\bench\2026-12-23\`, not in git.
7. Nothing in the repo or on the site: the real grid, address, serial
   numbers, IPs, Wi-Fi names, network passwords, DMR ID with the
   password, EEPROM files. W1BAW is fine.

---

## Step 8: DV codec quality with the AMBE USB chip (no RF)

**Purpose.** Bruce has a hardware AMBE vocoder on USB (Bruce, 2026-12-23;
a ThumbDV: DVSI's AMBE-3000R behind a USB serial bridge; note its
product ID and version answers, and the serial speed that works, in the
header facts: 460800 baud on most units, 230400 on some older ones
[NOT CONFIRMED for this unit]). It is DVSI's
own codec, so it is the reference for the quality of ShackBox's DV
voice: the DV modes' vocoders and the hotspot's transcoder (XCODE). This
step uses the chip only as a black box on the laptop: no RF, nothing
keys, its firmware is never read or changed.

**What to compare** (the same speech, a few short clean recordings, no
music or copyrighted audio; Bruce's own voice is fine):

1. **Decode, same frames.** Frames ShackBox produced (a D-STAR, DMR/YSF
   and P25 over captured from the hotspot's net side, or the host
   vocoder tests' frames) decoded by the chip and by ShackBox's decoder.
   Compare the two audio files: level, spectrum (300-3400 Hz), and by
   ear. A big gap points at our decoder.
2. **Encode, same speech.** The same recording encoded by the chip and
   by ShackBox, each decoded by the chip. The difference is our encoder.
3. **Interworking.** Chip-encoded frames decoded by ShackBox, and
   ShackBox frames by the chip: both must sound right (a mismatch shows
   as robotic or garbled speech).
4. **Rates (ThumbDV / AMBE-3000R).** AMBE+2 2450/3600 (DMR, YSF DN,
   NXDN, dPMR, P25 Phase 2) and D-STAR's AMBE 2400/3600 through the
   chip's D-STAR-compatible rate words. P25 Phase 1's IMBE is NOT on the
   AMBE-3000, so P25 Phase 1 is not compared (YSF VW/FR also uses IMBE:
   not compared).

**Laptop side.** The ThumbDV plugs into the laptop, not the radio; a
small PC tool (firmware/tools/ambe_ref.py, written 2026-12-23 from DVSI's
published AMBE-3000R packet format only: start byte, length, type,
fields) sends speech or frames and saves the answers as WAV/frame files.
Its rate words come from DVSI's published rate table. No GPL DV code
(DSD, OP25, MMDVM's) is read for it.

**Results:** a row per mode and direction in the step 7 table (FPGA
column "n/a"), with the files kept in `C:\open705\bench\2026-12-23\ambe\`
(not in the repo). A gap found becomes a Fix item with a test.

**Not done here:** anything on the air; anything from DVSI's software or
documents beyond the chip's published packet interface; any GPL DV code.

### Commands for tonight

The tools (in the repo, laptop only, nothing keys):
`firmware/tools/voc_wav/` (ShackBox's own vocoders on the PC, built with
gcc in WSL), `firmware/tools/ambe_ref.py` (the ThumbDV over its USB
serial port, written from DVSI's AMBE-3000R Users Manual v1.4 only; needs
pyserial, installed on the laptop's Windows Python 3.12) and
`firmware/tools/voc_compare.py` (lag, level, segmental SNR, log-spectral
distance in 300-3400 Hz). Frames files are raw 9-byte frames in
ShackBox's bit order (voc_wav.c's header says which).

Speech: two Open Speech Repository recordings (Harvard sentences,
credit: Open Speech Repository, www.voiptroubleshooter.com/open_speech),
`OSR_us_000_0010_8k.wav` (female, 33.6 s) and `OSR_us_000_0030_8k.wav`
(male, 46.9 s), 8 kHz 16-bit mono, in `C:\open705\bench\2026-12-23\ambe\`.
Not in the repo. Every output goes to `...\ambe\out\`.

In PowerShell, from the repo (`C:\open705\open705-modes`); replace COM5
with the ThumbDV's port (Device Manager, Ports):

```powershell
$B = 'C:\open705\bench\2026-12-23\ambe'; $W = '/mnt/c/open705/bench/2026-12-23/ambe'
$V = '/mnt/c/open705/open705-modes/firmware/tools/voc_wav/voc_wav'
$P = 'COM5'
wsl -d Ubuntu -u root -- sh /mnt/c/open705/open705-modes/firmware/tools/voc_wav/build.sh
python firmware\tools\ambe_ref.py --port $P info
```

`info` prints the product ID, the version string and the baud rate that
answered (460800, else 230400): write them in the header facts.

**A. ShackBox alone** (already run on 2026-12-23, the baseline below):

```powershell
foreach ($f in 'OSR_us_000_0010_8k','OSR_us_000_0030_8k') { foreach ($m in 'dmr','dstar') {
  wsl -d Ubuntu -u root -- $V both $m "$W/$f.wav" "$W/out/${f}_sbx_$m.wav" "$W/out/${f}_sbx_$m.frames" } }
```

**B. The chip's bit order** (once per mode, first file only). The chip's
own bytes, then each candidate order converted to ours and checked by our
FEC decoder: the right one shows 0 (or nearly 0) corrections.

```powershell
foreach ($m in 'dmr','dstar') {
  python firmware\tools\ambe_ref.py --port $P --bitorder air enc $m "$B\OSR_us_000_0010_8k.wav" "$B\out\OSR_us_000_0010_8k_chip_$m.chip"
  foreach ($o in 'cw','air','airrev') {
    python firmware\tools\ambe_ref.py --bitorder $o tosbx $m "$B\out\OSR_us_000_0010_8k_chip_$m.chip" "$B\out\order_${m}_$o.frames"
    wsl -d Ubuntu -u root -- $V check $m "$W/out/order_${m}_$o.frames" } }
```

Note the order that says "looks like ShackBox's bit order" for each mode
and set it. On 2026-12-23 the DVMEGA DVstick 33 (AMBE-3000F) showed air for
both modes (0 corrections in 1682 frames; cw and airrev about 6 a frame), so
air is ambe_ref.py's default now; check again with another chip or board:

```powershell
$O = @{ dmr = 'air'; dstar = 'air' }   # change to what B showed
```

If no order gives near 0, stop: the frames do not match (wrong rate, or a
bit order not in the list); C-E would compare nothing useful.

**C-E. The chip's runs, for both files and both modes:**

```powershell
foreach ($f in 'OSR_us_000_0010_8k','OSR_us_000_0030_8k') { foreach ($m in 'dmr','dstar') {
  $o = $O[$m]
  # C. decode, same frames: ShackBox's frames through the chip's decoder
  python firmware\tools\ambe_ref.py --port $P --bitorder $o dec $m "$B\out\${f}_sbx_$m.frames" "$B\out\${f}_sbxenc_chipdec_$m.wav"
  # D. encode, same speech: the chip encodes (and decodes) the same recording
  python firmware\tools\ambe_ref.py --port $P --bitorder $o both $m "$B\$f.wav" "$B\out\${f}_chip_$m.wav" "$B\out\${f}_chip_$m.frames"
  # E. interworking: the chip's frames through ShackBox's decoder (ShackBox -> chip is C)
  wsl -d Ubuntu -u root -- $V check $m "$W/out/${f}_chip_$m.frames"
  wsl -d Ubuntu -u root -- $V dec $m "$W/out/${f}_chip_$m.frames" "$W/out/${f}_chipenc_sbxdec_$m.wav" } }
```

**The comparisons** (each prints one row; copy them into the step 7
table, FPGA column "n/a"):

```powershell
foreach ($f in 'OSR_us_000_0010_8k','OSR_us_000_0030_8k') { foreach ($m in 'dmr','dstar') {
  # against the original speech: enc+dec by ShackBox, by the chip, and the two mixed pairs
  python firmware\tools\voc_compare.py "$B\$f.wav" "$B\out\${f}_sbx_$m.wav"            --label "$f $m sbx/sbx"
  python firmware\tools\voc_compare.py "$B\$f.wav" "$B\out\${f}_chip_$m.wav"           --label "$f $m chip/chip"
  python firmware\tools\voc_compare.py "$B\$f.wav" "$B\out\${f}_sbxenc_chipdec_$m.wav" --label "$f $m sbx/chip"
  python firmware\tools\voc_compare.py "$B\$f.wav" "$B\out\${f}_chipenc_sbxdec_$m.wav" --label "$f $m chip/sbx"
  # 1. decode, same frames: the two decoders on ShackBox's frames, then on the chip's frames
  python firmware\tools\voc_compare.py "$B\out\${f}_sbxenc_chipdec_$m.wav" "$B\out\${f}_sbx_$m.wav"            --label "$f $m dec sbx frames"
  python firmware\tools\voc_compare.py "$B\out\${f}_chip_$m.wav"           "$B\out\${f}_chipenc_sbxdec_$m.wav" --label "$f $m dec chip frames"
  # 2. encode, same speech: both decoded by the chip; "sbx/chip" against "chip/chip" above is our encoder
  python firmware\tools\voc_compare.py "$B\out\${f}_chip_$m.wav" "$B\out\${f}_sbxenc_chipdec_$m.wav" --label "$f $m enc via chip" } }
```

Then listen (by ear, the same files): `..._sbx_`, `..._chip_`,
`..._sbxenc_chipdec_` and `..._chipenc_sbxdec_` for each mode; robotic or
garbled speech in either mixed pair is an interworking fault (3.). Reading
the numbers: lag is the codec delay (tens of ms is normal); a vocoder
keeps the spectrum, not the waveform, so segSNR against the original sits
near 0 dB and LSD around 10 dB (bin by bin); the two decoders on the same
frames should be much closer to each other than either is to the original.

**ShackBox-side baseline** (2026-12-23, voc_wav `both` against the
original, this branch's vocoder sources; all frames needed 0 FEC
corrections):

| file, mode | lag ms | level dB | segSNR dB | LSD dB |
|---|---|---|---|---|
| OSR_us_000_0010 dmr | 45.8 | +2.23 | 0.03 | 11.82 |
| OSR_us_000_0010 dstar | 47.0 | +2.18 | 0.10 | 11.92 |
| OSR_us_000_0030 dmr | 42.9 | +1.80 | 0.00 | 9.29 |
| OSR_us_000_0030 dstar | 46.6 | +1.63 | -0.01 | 9.21 |

## Step 9: full power, one drive-table point at a time

Bruce asked for it (2026-12-23 ~17:45). Bruce at the bench for every
key-up; dummy load and the 50 dB attenuator; nothing on an antenna.

**Why bench builds:** the normal build holds every drive at or under the
10 % point of the radio's own drive table (about 1 W;
`TX_GUARD_POWER_MAX_PCT`, drivers/tx_guard.h), whatever Max TX Power
says. tx_guard.h says to raise it one table point at a time, recompiling,
as the bench passes. So there are three bench cards from bench-1223
37ed5bcf (`src/Makefile TXCAP=`, refused at any other value by
tools/test_txcap.py), never for a release:

| Card | Build cap | Table point (factory set) | At the radio | At the tinySA (50 dB) |
|---|---|---|---|---|
| `C:\open705\card-txcap25` | 25 % | 2.5 W | +34 dBm | -16 dBm |
| `C:\open705\card-txcap50` | 50 % | 5 W | +37 dBm | -13 dBm |
| `C:\open705\card-txcap100` | 100 % | 10 W | +40 dBm | -10 dBm |

Load one with
`python C:\open705\shackbox-master\firmware\tools\ic705_update.py --card C:\open705\card-txcapNN --restart`;
`tx guard` then shows the build's cap. Max TX Power still starts at 1 %
after the restart: raise it on the radio (SET > Function > Max TX Power)
to the step's value, and set it back to 1 % before the next card.

**Before the first step above 10 %:**

1. **1a is done** and the attenuator's loss is the measured figure (if it
   is only ~30 dB, 10 W would put +10 dBm into the tinySA: stop).
2. **DC supply, 13.8 V.** On its battery the IC-705 gives about 5 W at
   most (Icom's specification), so the 100 % point needs external DC.
   Note the supply voltage at each key-up (it sags at 10 W, ~3 A).
3. **Ratings:** the dummy load and the attenuator are rated for 10 W
   continuous (read the labels again: step 0 item 3). Feel them between
   key-ups; stop if either is hot to the touch.
4. **Open705's own note:** output above 10 % has not been checked to
   follow RF POWER. So each step checks that it does: Po at the tinySA
   against the table point, not only the radio's meter.
5. **PA protection stays on:** VA3BPF's fold-back (reflected over 1 W,
   PA current over 2.6 A; off at 3.2 A) and ShackBox's SWR trip. A
   fold-back during a step is a finding, not something to work round.

**Each step (25, then 50, then 100), Stock FPGA first, then fixed2:**

- Short key-ups only: a 3 s carrier (FM, or CW key down), then at least
  30 s off. The longest key-up at 100 % is 10 s (2b's harmonics sweep).
- Bands, in order: 2 m (146.52), 70 cm (446.0), 10 m (29.6), 20 m CW
  (14.050 key down), then the others in 2a's order if all is well.
- At each: the tinySA's carrier level (dBm, plus the loss = output),
  FORL/REFL/SWR and the supply volts from `tx`, the radio's Po, and the
  harmonics, against 2b's limits (the pass figures from 97.307 above).
- SSB at 100 %: one 1500 Hz tone key-up per band from 2c, to see the
  opposite sideband and the ALC at full drive.
- **Stop at once** on: a level above the table point, a fold-back, SWR
  over 1.5, a harmonic over its limit, a hot load or attenuator, the
  radio's supply alarm. Transmit OFF, note it, go back to the rc5 card.

**At the end:** Max TX Power back to 1 %, Transmit OFF, and the normal
card again: `... ic705_update.py --card C:\open705\card-rc5 --restart`
(`tx guard` shows the 10 % build cap). The bench cards stay on the
laptop only; the results go in step 7's table with the cap named.

## Step 10: the new transmit features (morning 2026-12-24, before 10:00)

Built overnight for v0.6.0 (Bruce, 2026-12-23 ~21:00: "I wanted that
for release tomorrow"), all on bench-1223 8a883378, card
C:\open705\card-integ (APP 94a83ef2, DSPPROG ecb623b8; host tests
3,150,091 checks, 0 failed; ARM build 45,992 B free, every task's stack
inside its margin). Each one ships ON only if its key-up below passes;
one that fails or is not done ships OFF or refused (CLAUDE.md). Bruce at
the bench for every key-up, the normal build cap (10 %), Max TX Power
1 %, the 50 dB attenuator as the load, the tinySA on it, Transmit ON for
the test and OFF at the end. `tx region` must read the us plan (2 m and
70 cm repeater inputs).

| # | Feature | Set-up (console over USB, or the screen) | Key-up | Pass |
|---|---|---|---|---|
| 10a | Duplex, Auto Repeater (#111) | 146.940 FM; `dup` says DUP- (Auto), "would transmit on 146.340" | `tx on 3` | carrier at 146.340, not 146.940; log "TX on: 146.340000"; after it the receiver is on 146.940 again (S-meter live) |
| 10b | Duplex refusal | 147.990 FM, `dup +` | `tx on 3` | refused "DUP+: TX 148.590 MHz out of band", no RF; then `dup simplex` |
| 10c | 70 cm duplex | 444.100 FM (Auto: DUP+) | `tx on 3` | carrier at 449.100 |
| 10d | Duplex timing | any of 10a/10c | watch the log | no "TX refused: ... the LO not on ... in time (UNLK n)" |
| 10e | CTCSS encode (#112) | 146.520 FM, `tone ctcss 100.0`, `tone tone` | `tx on 3`, tinySA span 2 kHz, RBW 200 Hz (no tinySA in narrower) | carrier and lines 100 Hz either side (β ≈ 6 at ~600 Hz deviation: carrier about -16 dB, ±100 Hz about -11 dB below the unmodulated carrier); then `tone off` |
| 10f | DCS encode | `tone dcs 023`, `tone dtcs` | `tx on 3` | carrier with a low spread (no line at 100 Hz); the AnyTone 878 on DCS 023 opens |
| 10g | 1750 Hz burst (#114) | 146.520 FM, mic PTT held | `tone burst` while keyed | lines 1750 Hz either side for its time; none without a key-up |
| 10h | Tone squelch (#113) | `tone ctcss 100.0`, `tone tsql`; the AnyTone on 146.520 sending 100.0 Hz, then 88.5 Hz, then none | receive only | opens only on 100.0; `tone` shows the reading; `tone scan` reports 100.0 |
| 10i | DSB transmit (#115) | 14.200, DSB, 1 kHz tone (step 2c's set-up) | `tx on 3` | both sidebands within 1 dB, carrier at least 40 dB down; refused within 3 kHz of a band edge |
| 10j | Pre-emphasis (#117) | 146.520 FM, step 2d's set-up | `tx on 3` | peak deviation about 3 kHz with a full mic, overshoot no wider than step 2d's 17 kHz |
| 10k | XIT / split (#119) | 14.200 USB, dTX +1 kHz; then SPLIT with sub 14.210 | `tx on 3` each | carrier at 14.201, then 14.210; RIT alone moves only the receiver |
| 10l | Busy lockout (#121) | 146.520 FM, BCL ON, the AnyTone keyed on it | mic PTT | refused while busy, keys when it stops; refused every time if SQL is fully open (by design) |
| 10m | D-STAR TX message (#123) | DV, a message set | `tx on 3`; the AnyTone or a D-STAR radio listening | message shown on the receiver |
| 10n | VOX (#118) | 146.520 FM, Transmit ON, VOX key | speak | keys on speech, not on room noise or speaker audio (Anti VOX 50 %); lets go after VOX Delay; TOT 1 min cuts it and VOX turns OFF ("VOX OFF: time-out timer"); Transmit OFF cuts it at once; note the gain where speech keys reliably |
| 10o | SHARC load | after the above | `dsp load` | average under 80 %; note the peak (overnight, receiving: average 58 %, peaks to ~177 % of one frame, inside the rings) |

Then, no RF: step 8's ThumbDV rerun with the D-STAR vocoder fix
(30012d3a; the stick on the powered hub, `--bitorder air` now the
default): ShackBox's D-STAR frames through the chip should be near
+2 dB and LSD 9-12 (was +16 dB, 19-20), the chip's frames through
ShackBox near 0 dB, LSD 7-8. Ten power-on starts (#91, #110 splash).

Not in v0.6.0 (reasons in docs/IDEAS.md): CW full break-in (#122: the
HF T/R relays latch, no QSK), the AH-705 tuner start (#124: needs 5-10 W
and the [TUNER] jack traced first).

## Step 11: power calibration session (branch power-cal)

Bruce asked for it (2026-12-24, after step 9's findings). Not in
v0.6.0; nothing here goes on the air. Bruce at the bench for every
key-up; the 50 dB attenuator as the load; nothing on an antenna. Read
the RF safety reminders at the top again, in full, before the first
key-up.

**What power-cal changes** (firmware/src/drivers/tx_cal.c):

- The Po meter. The radio's Po table has no 0.1 W point on HF and 6 m
  (FORL 0) or on 2 m and 70 cm (FORL 1), and the old meter drew its line
  to 0.5 W from 0.1 W at FORL 0: at 1 % it read about twice the power
  (0.30 W on 10 m for 0.15 W). Below the table's first real point it now
  follows FORL^1.5 from 0; from 0.5 W up it is the table as before.
- One drive cut: 160 m's 100 % point, 14 steps lower (cc -> be on this
  radio), because step 9 measured 11.1 W there. No other band and no
  other point is changed, and nothing at or under the 10 % build cap.
  The build cap, Max TX Power (1 % at start), the SWR fold-back and trip
  and every tx_guard refusal are as on bench-1223.

**Step 9's figures** (fixed2, FM carrier, tinySA plus 49.7 dB, 12 V
supply, W; the meter's reading worked out from FORL with the radio's
table, as the log has FORL only):

| Band | 1 % (target 0.1) | 25 % (2.5) | 50 % (5) | 100 % (10) | FORL at 100 % | Po meter at 100 % |
|---|---|---|---|---|---|---|
| 160 m | 0.248 | not run | not run | **11.09** | 842 | 9.1 |
| 80 m | 0.154 | not run | not run | **5.48** | 754 | 7.6 |
| 40 m | 0.151 | not run | not run | 7.58 | 889 | 9.9 |
| 30 m | 0.151 | 2.12 | 3.80 | 7.58 | 886 | 9.8 |
| 20 m | 0.150 | 2.10 | 4.23 | 6.70 | 849 | 9.2 |
| 17 m | 0.150 | not run | not run | 6.70 | 841 | 9.1 |
| 15 m | 0.149 | not run | not run | 7.47 | 874 | 9.6 |
| 12 m | 0.118 | not run | not run | **4.20** | 646 | 5.8 |
| 10 m | 0.149 | 2.09 | 4.20 | 7.47 | 889 | 9.9 |
| 6 m | 0.132 | not run | not run | 7.41 | 891 | 9.9 |
| 2 m | 0.144 | 2.02 | 4.05 | 6.42 | 657 | 8.5 |

Not measured at all: the 5 % and 10 % points (10 % is the release's
cap), Stock's FPGA above 1 %, the attenuator's loss under 10 MHz, the
supply voltage at each key-up, the radio's own Po and SWR lines at
25-100 % (`tx st` was logged, not `tx`).

**Two open questions the session settles first:**

1. *Is the tinySA right at high level?* From 2.5 W up every band but
   160 m reads 0.8..1.4 dB under its point, while the radio's FORL sits
   near the factory's figure for that power (889 on 10 m against 895 at
   10 W). The tinySA's own figures: +/-2 dB level accuracy, best below
   -25 dBm; at 10 W it saw -10 dBm. The 1 % readings, at -28 dBm, agree
   with the meter. Until a padded reading says otherwise, no drive is
   raised on the tinySA's figure alone: if the radio is right, raising
   would put it over 10 W.
2. *Is 160 m really over?* The loss was measured from 10 MHz up; 160 m
   is the only band under that, and its FORL (842) is like the other
   bands'. The 160 m cut lowers power either way; it is checked here.

**Gear:** 13.8 V supply (step 9 ran on 12 V; Icom's 10 W is at 13.8 V).
A 20 dB low-power SMA/BNC pad for the tinySA side (it sees at most
-10 dBm, so any 1 W pad will do). A UHF-rated 50-ohm load (10 W or more,
specified to 450 MHz or above) for C7. Useful, not needed: a NanoVNA or
analyser covering 450 MHz (load and cable match, radio disconnected), a
wattmeter known to be accurate.

**Cards:** the normal card and the TXCAP=25/50/100 bench cards, built
from power-cal (`tx guard` names the cap). Max TX Power back to 1 %
between cards.

**Order, one band and one table point at a time:**

- **C0. Loss, no radio** (1a's method). CAL at 2 MHz and 4 MHz, L0 - L1
  through the attenuator. Then the 20 dB pad alone at 2, 10 and 30 MHz.
  Pass: within 0.5 dB of the 10 MHz figure (50.4 dB). If 2 MHz differs,
  correct step 9's 160 m figures by the difference before C4.
- **C1. The Po meter at 1 %** (normal card): 10 m 29.600, 20 m 14.250,
  2 m 146.520, 70 cm 441.000, 160 m 1.910, FM, 5 s each. `tx` after each
  key-up: "highest: Po" within 1 dB of the tinySA (10 m about 0.17 W for
  0.15 W; it read 0.30 W before).
- **C2. The tinySA at high level** (normal card, Max TX Power 10 %):
  20 m 14.250 FM, 5 s, twice: through the 50 dB alone, then with the
  20 dB pad after it. Both, with their losses, within 0.5 dB of each
  other: the tinySA is right. If not, the padded one is right: use the
  pad for every reading above 10 % from here on, and Bruce decides
  whether any 25-100 % drive changes follow.
- **C3. The 10 % point, every band** (normal card, Max TX Power 10 %):
  160 .. 10 m, 6 m, 2 m. Target 1 W. Record the tinySA, FORL, Po, SWR,
  supply volts, h2 and h3. This is the release's cap; it has never been
  read through the attenuator.
- **C4. 160 m.** At 1 %: `tx expert on`, then `tx drive 28`, `24`, `20`,
  `1c` (hex; held under the ceiling anyway), 5 s each: the drive that
  gives 0.1 W comes from these, a cut for the MIN and 1 % points if one
  is needed. `tx expert off`. Then 25 % (txcap25 card), 50 %, 100 %
  (txcap100: expect 9.5-10 W with the cut).
- **C5. 80 m and 12 m at 100 %** (txcap100, 13.8 V): fixed2, then Stock's
  FPGA. Stock reaches 10 W where fixed2 does not: the FPGA's transmit
  level (its IF is 0.742 of full scale, about 2.6 dB under Stock's), a
  finding for the FPGA, not the drive table. Neither reaches it: the
  radio on those bands; no drive above the factory's 100 % point.
- **C6. 25 % and 50 % on the bands step 9 skipped** (160, 80, 40, 17, 15,
  12, 6 m), txcap25 then txcap50.
- **C7. 70 cm again, on the UHF-rated load.** The log says V/UHF went
  through the attenuator only (19:20), so check the cabling first: which
  load, which adapters. Stock's FPGA first, then fixed2; 1 %, 10 %, then
  25 % (txcap25); 446.000 FM, 5 s. Record FORL, REFL and the `tx` SWR
  line: the radio's own |G|, which takes the UHF bridge's 50-ohm REFL off
  (REFL 126 at FORL 353 is under that line: |G| 0 by the radio's
  calibration; "SWR about 2" came from REFL / FORL). Read h2 near
  892 MHz with both FPGAs on the same set-up: above 800 MHz the Ultra
  is past its normal range and the loss there is unmeasured, so judge
  fixed2 against Stock's figure, not against an absolute. With a NanoVNA,
  the load, cable and adapters at 446 MHz, radio disconnected: return
  loss better than 20 dB (SWR 1.2).

**Stop at once on** any of: a fold-back ("TX: folding back" in `log`),
SWR over 1.5 on the `tx` line, a harmonic over its limit (-43 dBc on
160-10 m, -56 dBc on 6 m and 2 m, on 70 cm more than 3 dB worse than
Stock's on the same set-up), a level more than 0.5 dB above the point
(after C2's check), a hot load or attenuator, the supply's alarm or the
PA current over 2.6 A. Transmit OFF, note it, Max TX Power 1 %, back to
the normal card.

**Record** each key-up: band, frequency, card and FPGA, Max TX Power,
drive (`tx st`), FORL, REFL, Po and SWR (`tx`), supply volts, tinySA
dBm, the losses used, watts, h2 and h3 dBc.

**After:** the figures go into tx_cal.c's table only as cuts measured on
a band, each with a failing-first test (test_tx_cal.c). A raise, on any
band and any point, waits for C2 and Bruce's OK; at the 10 % point
(the release cap) it is Bruce's call alone.

## Not in this plan

From docs/RELEASE_CHECKLIST.md and the TX docs, still open after
Wednesday unless time allows:

- The parts of steps 4 and 5 that cannot be done on the bench with the
  release build: the radio-task heartbeat watchdog, the FPGA's 1 ms
  watchdog, a source running into tx_guard's own key-down cap (all
  host- or simulation-tested only; see step 5).
- TX_AUDIO.md B1, B6-B11 (loopback, two-tone IMD, ALC, power, transients,
  duty cycle, on-air), HF_TX.md's CW keying clicks and element timing,
  HF_TX_SSB.md's COMP and TBW checks.
- Anything above 1 %, and 4 m.
- A power meter: none on the list; output comes from the tinySA and the
  measured loss (+/-2 dB tinySA accuracy plus the loss's error).

---

## What could not be confirmed

- **The tinySA model** Bruce has, and its firmware. The Basic's DC input
  limit is not on its specification page.
- **The tinySA's menu names** (self test, level calibration, MAX HOLD,
  ULTRA mode, LNA). Use its wiki on the day.
- **The attenuator**: whether 50 W is continuous, its frequency range and
  tolerance. **The dummy load**: rating, frequency range, any sampling
  port.
- **1 % in watts.** "About 0.1 W" is from the drive table's design and
  Icom's 0.1 W minimum, not a measurement. Step 1c measures it.
- **30 m:** whether `tx on` in RTTY gives full drive (CW gave FORL 3-6 on
  12-19 and 12-20, although firmware/docs/HF_TX.md says console `tx on`
  in CW gives a steady carrier; that disagreement is itself worth a note).
- **FM on HF and 97.307(f)(1)** (modulation index at most 1 where
  97.305(c) applies it): which HF segments it covers was not checked.
  This plan keeps the HF FM carriers unmodulated and measures deviation
  only on 6 m, 2 m and 70 cm.
- **The FM mirror** of the original FPGA may not show on a single tone.
- **The opposite sideband with a Basic:** its 3 kHz RBW cannot show 50 dB
  at 3 kHz spacing; only a comparison with Stock.
- **Whether the SHARC test tone stays set after a restart.**
- **The handheld hearing the hotspot** through the load's leakage.
- **FreeDV decoding**: no second HF receiver is certain to be available.
- **97.307's wording**: read from the Cornell LII copy, not eCFR (eCFR
  refused the automated fetch). Check it before quoting.
- **Doc paths that differ from the brief:** TX_SAFETY.md is
  docs/TX_SAFETY.md (not firmware/docs/); the TX audio notes are
  firmware/src/dsp/TX_AUDIO.md; there is no FPGA_REVIEW.md in this repo
  (CLAUDE.md quotes the 2026-12-20 review). docs/HOTSPOT_FULL.md's table
  row says the bench lock has "no console unlock", but the code and the
  same file's later sections have `hotspot unlock`: the table row is out
  of date. Fixed on branch bench-1223b: the row now names `hotspot
  unlock` / `hotspot lock`.
- **Mismatch safety for the IC-705's PA:** no Icom document says what a
  short, an open or a high SWR does to it. Step 4's limits (1 %, one 2 s
  key-up, a resistor before an open, never a short) come from
  TX_SAFETY.md's own rule (about 0.5 W into an open at most) and the
  code's trip times, not from Icom. Bruce decides.
- **TX_SAFETY.md 4.3's 2:1 load** says "two 50-ohm loads in series via a
  T". A T puts them in parallel (25 ohms). That is still 2:1, so the test
  works, but the wording is wrong. Step 4b uses the T as a parallel load.
- **SWR above 2:1 is extrapolated** from the radio's 50-ohm and 2:1
  calibration points (stock's formula). How close the radio's 5:1 is to a
  real 5:1 is not known; step 4 uses 6.6:1 to leave margin.
- **The trip on 2 m at 1 %:** FORL 29-36 is near the floor of 20. It may
  not trip there at all (by design).
- **tinySA zero span and trigger** menu names for timing a burst.
- **WSPR without a GPS fix:** whether gen_tx refuses it.
- **Step 5f** (the 10-minute operator watchdog with FT8): whether the
  sequence in TX_WATCHDOG.md item 8 shows the 10-minute rule and not
  gen_tx's own arming check; the `ui touch` coordinates.
- **The heartbeat watchdog, the FPGA's 1 ms watchdog, the remote-task
  watchdog and the 120 s cap overrun:** host- or simulation-tested only;
  not bench-testable in the release build.
- **CLAUDE.md's MEDIUM item** ("radio_tx_force_off() does not send the 00
  word"): radio.c now sends the 00 word with transmit clear in
  radio_tx_force_off (its comment: since 2026-12-20). It looks fixed in
  code; not seen on a radio. The same item's "the FPGA's 1 ms watchdog
  cannot see a stopped SHARC" is not confirmed either way.
- **Step 8, the ThumbDV** (from DVSI's AMBE-3000R Users Manual v1.4
  only; the ThumbDV board's own documents were not read): its baud rate
  (the chip's is set by pins the board ties: 460800 tried first, then
  230400); whether it needs RTS/CTS (`--rtscts`, off by default); its
  exact product ID string (the manual's example is "AMBE3000"; anything
  not starting so is refused unless `--any-chip`); **the bit order of the
  chip's 72 channel bits** against ShackBox's frames (the manual says only
  "most sensitive first, MS bit first", which points at `cw`; step 8 B
  decides it); whether answers carry PKT_CHANNEL0 with or without a data
  byte (the manual says both; parsed either way).

---

## Sources

- tinySA Basic specification: <https://tinysa.org/wiki/pmwiki.php?n=Main.Specification>
- tinySA Ultra specification: <https://tinysa.org/wiki/pmwiki.php?n=TinySA4.Specification>
- HackRF One (maximum input): <https://hackrf.readthedocs.io/en/latest/hackrf_one.html>
- 47 CFR 97.307 (Cornell LII copy): <https://www.law.cornell.edu/cfr/text/47/97.307>
  (official: eCFR, Title 47, Part 97, section 97.307)
- Icom America IC-705 specifications: <https://icomamerica.com/lineup/products/IC-705/>
- In this repo: CLAUDE.md; docs/TX_SAFETY.md; docs/RELEASE_CHECKLIST.md;
  docs/release/v0.6.0-beta.0.md; firmware/docs/HF_TX.md, HF_TX_SSB.md,
  TX_STATUS.md, HOTSPOT_FULL.md, fpga/SHACKBOX.md;
  firmware/src/dsp/TX_AUDIO.md, tx.c, main.c; firmware/src/remote/
  console.c, dsp_cmd.c; firmware/src/app/ui_cmd.c, fpga_choice.c,
  hotspot_tx.h; branch freedv-app firmware/docs/FREEDV.md and TX_STATUS.md.
- For steps 4 and 5: firmware/docs/TX_WATCHDOG.md (sections 2, 3 and 5);
  firmware/src/drivers/tx_guard.h, tx_guard.c, radio.c; firmware/src/
  rtos/watchdog.c; firmware/src/app/menu_ui.c (TX Protection, Time-Out
  Timer), gen_tx.c, wspr_tx.h, ft8_tx.c; firmware/fpga/rtl/tx.sv.
- Step 8: Digital Voice Systems, Inc., "AMBE-3000R Vocoder Chip Users
  Manual", Version 1.4, March 2013 (sections 5.3, 6.1-6.11, 7.2-7.3; a copy
  at <https://www.qsl.net/kb9mwr/projects/dv/codec/AMBE-3000R_manual.pdf>,
  dvsinc.com did not answer on 2026-12-23). Speech: Open Speech
  Repository, <https://www.voiptroubleshooter.com/open_speech/>.
- On the laptop: C:\open705\fpga-builds\{original,fixed2,sportpair}\
  (README.txt, SHA256SUMS.txt).

---

## Logging the sweeps: tools/tinysa_log.py

(Added by cloud/tinysa-tool, written without this plan in view: its
"steps" are the tool's own, not the plan's Step 0-7 above. Every RF
safety reminder above still applies before any sweep.)

`tools/tinysa_log.py` drives a **tinySA** (Basic or Ultra) over its USB
serial port to log sweeps and read harmonic, spur and opposite-sideband
levels in dBc, for the transmit bench checks (harmonics and spurs against
stock, deviation and spectrum). It is a measurement helper, not part of the
radio.

**Safety and scope.** This tool talks ONLY to the tinySA. It never talks to
the IC-705 and never keys anything. Bruce keys the radio by hand at the
bench, into a **dummy load**, at the **1 % Max TX Power** cap, exactly as
the transmit rules require (see `docs/TX_SAFETY.md`). The radio's output is
tapped off the dummy load through an **external attenuator** into the
tinySA; the tool reads the tinySA and adds the pad back.

> No cabled SDR/tinySA transmit test until the attenuator is in place (at
> least 50 dB; Bruce, 2026-12-19). Size the pad so the level at the tinySA
> input stays well below its maximum (below), and let the tool's overload
> guard check the number before you key.

### Documented maximum input

Absolute maximum input level at 0 dB internal attenuation (the tool's
overload-guard thresholds; from the tinySA wiki specification pages):

| Model        | Max input (0 dB internal atten) | Short-term peak (30 dB internal) |
|--------------|---------------------------------|----------------------------------|
| tinySA Basic | +10 dBm (low input)             | +20 dBm                          |
| tinySA Ultra |  +6 dBm                         | +20 dBm                          |

`--model` picks which limit the guard uses (default `ultra`, the stricter
+6 dBm). Give `--expect-dbm` (the power presented to the external pad, e.g.
the dummy-load tap level) so the guard refuses a setup before you key:
level at the input = `expect-dbm − atten-db`, which must stay under the
limit.

### Requirements

Python 3, `pyserial` (`pip install pyserial`) for the real port, and
`matplotlib` for the PNG (`--no-png` skips it). Find the port with
`ls /dev/ttyACM*` (Linux/macOS) or Device Manager (Windows, e.g. `COM5`).

### Tool steps and the tinySA commands they use

Each step shows the tool command and, underneath, the raw tinySA console
commands it issues over the serial port (documented on the tinySA wiki;
frequencies are in Hz, `rbw` is in kHz). Run them by hand on the console if
you want to watch a step live.

#### Step 1 — check the setup before keying (overload guard)

No sweep: the guard is pure arithmetic, so run it first with your planned
numbers. Example: a ~+33 dBm (2 W) dummy-load tap through a 40 dB pad.

```
tinysa_log.py -p /dev/ttyACM0 --model ultra --atten-db 40 --expect-dbm 33 \
    --start-hz 100000 --stop-hz 2000000
```

It prints the level that would reach the tinySA (`+33 − 40 = −7 dBm`, ok for
+6 dBm Ultra) or refuses with how much more attenuation is needed. tinySA
commands: none for the guard itself; then the Step-2 sweep commands.

#### Step 2 — reference sweep, nothing keyed (noise floor / receiver check)

```
tinysa_log.py -p /dev/ttyACM0 --start-hz 100000 --stop-hz 30000000 \
    --rbw 10 --points 290 --csv ref.csv --png ref.png
```

tinySA commands issued:

```
version
rbw 10
sweep 100000 30000000 290
frequencies
data 2
```

`frequencies` gives the Hz of each point; `data 2` gives the measured trace
in dBm. The tool pairs them, writes `ref.csv` (freq, level at the tinySA,
level referred to the source with the pad added back) and `ref.png`.

#### Step 3 — carrier and harmonics in dBc (keyed carrier)

Key a steady carrier (CW/FM carrier, 1 %, dummy load). Then:

```
tinysa_log.py -p /dev/ttyACM0 --carrier-hz 14100000 --atten-db 40 \
    --expect-dbm 33 --model ultra --csv h20.csv --png h20.png
```

With no explicit range the tool sweeps from `0.9 × carrier` to
`5.5 × carrier` to catch the 2nd–5th harmonics. It marks the carrier and
each harmonic and reports each in dBc below the carrier. tinySA commands:

```
version
sweep 12690000 77550000 290
frequencies
data 2
```

(`rbw` is sent only when you pass `--rbw`; `auto` lets the tinySA choose.)
Read the printed `markers:` block, e.g. `2x … −43.2 dBc`.

#### Step 4 — opposite-sideband (SSB) check

Feed a single audio tone (default 1500 Hz) into SSB (USB). The wanted tone
sits at `dial + 1500`; the unwanted sideband at `dial − 1500`. Report the
image relative to the wanted tone:

```
tinysa_log.py -p /dev/ttyACM0 --carrier-hz 14100000 --sideband \
    --tone-hz 1500 --atten-db 40 --csv ssb.csv --png ssb.png
```

The tool sweeps a narrow span around the dial so the two tones resolve.
tinySA commands:

```
version
sweep 14094000 14106000 290
frequencies
data 2
```

The `markers:` block then shows `image f-1500 … −XX dBc` below the wanted
tone. Use a small `rbw` (e.g. `--rbw 1`) and enough points for 3 kHz
spacing to resolve cleanly.

#### Step 5 — save and compare (stock vs test FPGA)

Every run writes a CSV and a PNG; keep them per band and per FPGA to
compare harmonics and spurs against stock (the weekend bench list). Re-run
Steps 3–4 on each band and on each FPGA build, naming the files, e.g.
`h20-stock.csv` and `h20-testfpga.csv`, then diff the dBc numbers. Nothing
in this tool changes the radio; set the band, mode and FPGA on the radio
itself.

### Notes

- `--atten-db` only adds the external pad back to the *reported* numbers; it
  is also one side of the overload-guard arithmetic. It never changes the
  tinySA's own internal attenuation (this tool does not set that).
- dBc figures are differences of two readings, so the pad cancels and does
  not affect them.
- Points: `--points` is capped at 290 (Basic) / 450 (Ultra) per the wiki.
- If a run prints `no answer from the tinySA (timeout)`, check the port and
  that the device is awake; the tool exits with an error, it never hangs
  the bench.

Source for the console commands and the input limits: the tinySA wiki,
"USB Interface", "Console commands" and the specification pages
(tinysa.org), read 2026-12-22. See `docs/PROVENANCE.md`. The tinySA
firmware is GPL and was not read or copied; only its published text
interface is used.
