# Transmit safety audit: stock IC-705 vs Open705 (2026-12-15)

Research only. No code was changed and the radio was not touched. Before
Open705 transmits on HF, or above bench power on any band, this is how the
stock firmware protects the transmitter, what Open705 does today, what is
missing, and what to build first.

**ShackBox's power limits now (updated 2026-12-24):** this audit
describes Open705 as it was on 2026-12-15, when it had no hard power
ceiling (sections 2 and 3, item 2). ShackBox has one now, in
`drivers/tx_guard.c/.h`, host-tested and checked on the bench into a
dummy load (December 2026). For this release Bruce chose full power
(2026-12-24: "No go full power it is 10 watts and the radio is able to
handle it"):

- **Transmit switch.** SET > Function > Transmit is OFF until the operator
  turns it on, on the radio, and then stays as left (settings byte 344,
  only 0xA7 is ON; `tx_enable_remember`, Bruce, 2026-12-26). After every
  start all but the mic PTT, the BT PTT and the key wait for a touch
  (firmware/docs/TX_WATCHDOG.md, 2b). While it is OFF, `tx_guard_may_key` refuses every source first.
- **Max TX Power**, SET > Function: the operator's ceiling, 1..100 % of
  RF POWER, stepped 1, 2, 5, 10, 25, 50, 100 % on the radio
  (`app/tx_enable.c`). **100 % (full power, 10 W) by default** on a new
  install, and for a saved byte (345) of 0 or out of range
  (`TX_GUARD_MAX_POWER_DEFAULT`); a value the operator saved is kept.
  Earlier betas started at 1 %. For a first bench test, set 1 %.
- **The build's ceiling**, `TX_GUARD_POWER_MAX_PCT`: **100 %** in this
  release. Earlier betas held it at 10 %, the radio's calibrated 10 %
  drive point (set at the factory to about 1 W, a tenth of the 10 W
  point).
- **The ceiling in force** is the lower of the two (`tx_guard_ceiling`), so
  Max TX Power, up to full power. The
  RF POWER percentage is clamped to it (`tx_guard_power`, also for the
  console's `tx power`), and the drive DAC target is held at or under the
  ceiling's point on the band group's calibrated table
  (`tx_guard_drive_target`), also for a drive set by hand.
- **By hand:** `tx drive` and `tx bias` are taken only in expert mode
  (`tx expert on`: USB console only, not saved, off at power-on); the bias
  is held to the radio's calibration + `TX_GUARD_BIAS_MARGIN` (0x10).
- **Slew:** from the MIN point the drive climbs `TX_GUARD_SLEW_UP` (5)
  steps a poll toward its target, full power in 0.3 to 0.4 s; down at once
  (`tx_guard_slew`). One step a poll took 1.5 to 1.8 s at every key-up
  (measured 2026-12-25). It climbs one step a poll while no RF comes out
  yet (SSB before the first word, the gaps in CW), and for the rest of a
  transmission in which anything lowered the drive: the PA's protection,
  the SWR fold, RF POWER turned down (`tx_guard_protect`).
- **A full REFL reading:** the reflected power's sensor has 10 bits. A
  reading at its end (`TX_GUARD_REFL_FULL`, 1020) counts as an SWR over
  5:1 (`tx_guard_gamma_refl`), so transmit goes off: on 70 cm at full
  power an open would else work out as 2.3:1 [INF, from the calibration].
  By Bruce's radio's calibration a sudden 10 W (SSB, CW) reads full from
  SWR 2.5 up on HF and 50 MHz, 2.4 on 430, 2.1 on 70 and 7 on 144 MHz [INF].
  So the interrupt waits 20 ms on a full reading (`TX_GUARD_FAST_FULL`),
  not 10: the next poll halves the drive and the true SWR decides, off over
  5:1, folded back under it.
- **What a percentage is:** a point on the drive table, not measured
  watts. The table's points (MIN, 1, 5, 10, 25, 50, 100 %, TUNE) were set
  at the factory to a measured Po of 0.1 W .. 10 W, so 1 % is near the
  lowest point [INF].
- **Full power on the bench (2026-12-23, into a 50 dB attenuator, tinySA,
  12 V supply):** 4-11 W by band (160 m 11.1 W, 80 m 5.5 W, 12 m 4.2 W,
  the others 6.4-7.6 W; table in docs/MANUAL.md, "Bench results for this
  release"). Not yet calibrated: the radio's Po meter reads about twice
  the true power at low power, 160 m runs a little over 10 W, 80 m and
  12 m run low, and the 70 cm second harmonic (-52 dBc) is to be
  measured again on a UHF-rated load.
- **PA temperature (built 2026-12-26; host-tested, radio check pending):**
  stock's two steps (1.3) from THML, the reading stock itself uses, given to
  `tx_guard_temp_feed` at every poll. 531 and over: the drive at MIN (stock
  scales it by a byte instead; MIN is lower). 598 and over, or the sensor
  open or shorted: every keying refused, a transmission cut by the normal
  way down. Back only under 371, on three readings in a row. A reading no
  good sensor gives puts the drive at MIN at once and counts as a bad sensor
  at the third (0.3 s in transmit), and three good ones end that: one false
  reading neither frees a hot PA nor locks a warm radio. A restart (opening
  a card app is one) forgets the heat flags, so a first reading of 371 or
  over starts at MIN until under it. THML is asked for ten times a second in
  transmit and twice in receive. **A reading counts only while new ones
  come** (the number of reports is watched, not the value, and each is as old
  as its arrival, not as the look that finds it): none since the
  start, refused; none for 2 s, MIN; none for 5 s, refused and cut; back
  after three new ones.
- **Battery or external DC (the same):** 50 % (the table's 5 W point) at
  most unless the charger says DC, and said so in the last 3 s, and the
  PA's supply (VDL) is fresh and over stock's 5 W threshold, and the
  radio's thresholds were read. USB, no answer and not known count as the
  battery. DC lost in a transmission lowers the drive in the same poll that
  sees it: VDL falls at the next reading, 0.1 s at most in transmit. It stays
  lowered until that transmission ends from the second such VDL on, or from
  the charger's own word (once a second); one VDL alone holds nothing. A
  charger poll that failed to read VBUS is not counted: the 3 s cover it. RF
  POWER itself is kept as set (under Max TX Power); the ceiling is asked at
  every drive. A second
  setting, **Max TX Power (Batt)** (byte 922, 1..50 %), can only lower it.
- **Supply voltage (the same):** stock's curve and filter (1.2) in the
  drive's own steps, from the radio's thresholds. At or under the lowest:
  drive 0 at once, refused, and a transmission cut at its third such reading,
  running or not (a flat battery comes back each time the drive goes down).
  Thresholds not read or not plausible: 5 W at most. **Note:** at 12 to
  12.5 V under load the curve gives less than 10 W, as stock's does.
- **Time-out timer:** ends every source (tested for each). A PTT (mic or
  Bluetooth) goes on counting where the PTT stopped until the transmitter
  has been off for 1 s at a time. VOX, the key or an automatic source keyed
  between neither starts that time again nor adds its own to it. The key's
  and VOX's own overs start at 0: their pauses are Morse's and speech's.
  After a time-out the PTT must stay let go for 1 s, so a PTT that flaps cannot
  start it again.
- **The bench check without heat:** `tx temp N` (USB console) puts a
  made-up THML in place of the real one only while it is the hotter; `tx
  temp off` or a restart ends it. `tx st` and `tx guard` say the reading,
  the source, the ceiling and why.
- **Supply too high (the same; ours, what stock does is not known):** VDL
  821 counts (15.9 V, Icom's upper limit) and over, the end of the scale
  too, on the raw reading, not the filtered one, and also when the radio's
  thresholds were not read. The first such reading holds the drive at MIN at
  once. The third, with no three good ones running between, refuses every
  keying and cuts a transmission by the normal way down: 0.3 s in transmit,
  1.5 s in receive. Back by itself after three running under 801 (15.5 V);
  one false reading costs only the MIN drive for three readings (0.3 s, in
  receive 1.5 s). "supply voltage too high" on the screen; "supply
  voltage not read yet" while the sub-CPU has no sample since the start (it
  says 1023 then), refused just the same. **The scale has
  not been checked against a voltmeter at this end:** the volts come from
  stock's own conversion. `tx volt N` (USB console) puts in a made-up reading
  for this check alone, only while it is the higher; `tx volt off` or a
  restart ends it.
- **TX Delay (the same; bench check pending):** stock's setting (1.8) by its
  band groups, by the transmit frequency, OFF by default, 10 to 30 ms (the
  steps of 5 ms are ours). `tx_on` waits it once both transmit lines are
  active (TRAS and SCTXS) and before the SHARC's transmit bit and the PA's
  bias, on the way that keys, after `tx_guard_may_key`; after it every latch,
  the switch and the code plug are asked again, and if one says no nothing
  has been sent. The watchdog is told before and after. The time-out and the
  length of a transmission count from before it, so nothing gets longer. At
  the end the bias goes off first, as always, and the lines after it.
  - **Not proven: which of our lines the SEND socket follows.** No document
    here names it. The delay holds whichever of the two it is (both are
    active first), and is worth nothing if it is neither. An amplifier only
    after the scope check in docs/BETA4_RADIO_TESTS.md section 6 G.
  - What it does in each mode: everything starts later by the delay and
    nothing is cut off where the radio does the timing, as the modulators
    and the keyer start from the transmit bit or later. **Not so with a
    straight key, nor on a bug's dash side:** there the hand times the
    element, and the first one of each key-up is short by the delay (and by
    the key-up itself, as without it). Voice: the first 30 ms at most of speech are not
    sent (the key-up itself already takes longer). CW: the first element of
    a key-up is late, not short; the rest of that over keeps its timing.
    With BK-IN each new key-up has the delay again. DV: the frames start
    after it and run unbroken. FT8, FT4, JT65, JS8, WSPR: later by at most
    0.03 s in a slot that forgives far more. Packet and ARDOP: the turn-round
    is longer by it. The antenna sweep: each of its steps is a key-up, up to
    0.75 s in 25 steps. The hotspot too. No mode is left out.

Sources and tags, in the style of Open705's own notes:

- **[FW 0x...]**: read in Icom's stock main-CPU image, E1.40 (`705E140.dat`,
  already on this machine in `firmware/` of every Open705 clone and in
  `C:\open705\card\IC-705\`). It was decoded read-only with Open705's
  MIT-licensed `decoder/ic705_decode.py` into WSL `/tmp` and disassembled
  with the pinned `arm-none-eabi-objdump`. Main image load address
  0x20005000. Only behaviour, constants and addresses are recorded here. No
  Icom code is copied, and nothing was uploaded.
- **[O705 file:line]**: Open705 source, `/root/open705-scope/src` (the
  `memory` branch, HEAD 12c67bb), read-only.
- **[DOC]**: Icom's public manuals (Basic/Advanced manual text as mirrored on
  manualslib and manualshive) and one published bench measurement (links at
  the end).
- **[INF]**: inferred and not proven. **[OPEN]**: not found.
- **Calibration values are not given.** Where stock reads a threshold from
  the radio's EEPROM calibration block, only its location is named. Each
  radio has its own values, and they are private.

The stock calibration struct is RAM `0x203EBD97`, a copy of the EEPROM from
`0x3FD00`, so struct offset `+X` is EEPROM `0x3FD00 + X` (Open705 already
reads the power, Po, SWR, ALC and bias tables from there,
[O705 radio.c:1455-1531]).

---

## 1. Stock protections

### 1.1 How the stock firmware sets the drive (the one place where limits meet)

Every software power limit ends in one routine, **[FW 0x200626F4]**. Each
pass computes a target for the drive DAC (DAC 1 channel 0, the TX drive
level) and moves the DAC toward it. In order:

1. **Start from RF POWER**, a byte of 0..255 at `0x20380709`.
2. **Hard zero (TX inhibit).** If flag `0x203806F5` bit 3 is set (the
   over-temperature inhibit, 1.3), flag `0x203806F6` bit 0 is set (the
   temperature sensor is faulty, 1.3), or predicate **[FW 0x2000D548]** is
   true, the target is 0.
3. **Tune and service paths.** When flag `0x203809C4` bit 7 is set, the
   target is the calibration table's **TUNE** point (struct `+0x65 + 8g`).
   An exception is when a 4-character code compare at **[FW 0x2010C9D8]**
   matches. That looks like the adjustment/service mode, which then takes a
   power from a fixed table [INF].
4. **Over-temperature power-down.** If flag `0x203806F5` bit 5 is set, RF
   POWER is scaled by `struct[+0x86] / 255` (EEPROM `0x3FD86`).
5. **Percent to drive.** The setting is mapped to a drive value through the
   7-point power table (struct `+0x5E + 8g`; Open705 reads the same table as
   `CAL_POWER`), with straight lines between points.
6. **Low-power cap.** If **[FW 0x2000E478]** is true (flag byte
   `0x2038003D`), the drive is capped at the table's third point (the 0.5 W
   point). The module around it (`0x2000Dxxx`–`0x2000Exxx`) looks like the
   tuner/tune-carrier logic [INF].
7. **Supply-voltage limiter**, **[FW 0x200625A8]**, in 1.2.
8. **Slew limit.** When flag `0x20380268+10` is set, the DAC moves **one
   step per call** toward the target (`0x20380268+6` follows `+7`). It never
   jumps.
9. **Frequency compensation.** On HF a factor looked up by frequency
   (**[FW 0x20062674]**, 11 entries), on 50 MHz/VHF/UHF a frequency table
   (`0x202E092C`), and on band records of one type (type 6, meaning [OPEN])
   a per-group factor at struct `+0x135 + g`. The result is written to DAC 1
   channel 0 (G+0x4E, G = `0x203E1B30`).

Power control is therefore **open-loop through the drive DAC** in firmware,
plus slow software limiters. Open705 measured an **analog ALC** in hardware:
the sub-CPU's ALCL reading rises and the power stops growing with IF level
above about 0.03 FS ([O705 docs/ic705/DSP.md "Transmit from our SHARC
program"], [O705 dsp/tx.c:12-15]). The drive DAC appears to set that loop's
reference [INF]. Stock's SHARC program was not analysed. It may also limit
the IF level [OPEN].

### 1.2 Supply voltage (battery 5 W, 13.8 V 10 W)

**[FW 0x200625A8, 0x200624C4, 0x20062368]**

- **Input:** the Vd value at G+0x29E, which is also the Vd meter, meter
  index 6, the only TX meter also shown while receiving
  ([FW 0x200B5C08, 0x200B4D4C]). It is the sub-CPU's **VDL**, block bytes
  0x29/0x2A, raw: stock's link parser puts hi x 128 + lo there
  ([FW 0x201215B4, 0x20121BBC], traced 2026-12-26), and the limiter compares
  it with the thresholds unscaled. Bruce's radio read 674 (13.1 V). It is filtered with hysteresis:
  it follows a falling reading at once and a rising one only once it is 20
  counts higher (**[FW 0x20062574]**).
- **Thresholds:** four bytes in the EEPROM calibration block, struct
  `+0x133`, `+0x134`, `+0x18D`, `+0x18E` (EEPROM `0x3FE33/34/8D/8E`). Each is
  converted to ADC counts as `((b - 4) * 1709 / 100) * 1023 / 3300`. The
  same thresholds serve all five band groups. Values are per radio and not
  copied here.
- **Curve** (a power ceiling, `min(requested drive, ceiling)`):
  - Vd at or below the lowest threshold: ceiling 0, **no transmit**.
  - Between the two low thresholds: ceiling rises linearly from the 2.5 W
    table point to the 5 W point.
  - Between the two high thresholds: ceiling rises from about the drive for
    7.5 W ((5 W point + 10 W point)/2, scaled) to the full requested drive,
    and never falls below the 5 W point.
  - Above the top threshold: no limit.
- **[DOC] check:** a published bench test found flat power above about 13 V,
  a linear fall from 13 V to about 11.8 V, a switch to 5 W at about 11.8 V,
  and a toggle between 5 W and about 7.5 W at about 11.6 V. That is exactly
  this curve with its 20-count hysteresis. On the BP-272 (7.4 V) the same
  curve gives the 5 W ceiling and cuts transmit when the pack sags too far.
  The menu settings "Max TX Power (Battery Pack)" (0.5/1/2.5/5 W) and "Max TX
  Power (DC 13.8 V)" (0.5/1/2.5/5/10 W) are further user ceilings [DOC].
- Strings `HI Voltage`, `LOW BATTERY` and `VOLTAGE` exist in the image. The
  over-voltage behaviour was not traced [OPEN]. Icom specifies 13.8 V ±15 %
  (11.7–15.9 V) [DOC].

### 1.3 PA temperature: the "two-step protection"

**[FW 0x20060788]**, called from [FW 0x200D3A08]. It runs every 10th pass
and whenever TX/RX changes.

- **Input:** G+0x2A0 (`0x203E1D30+0xA0`), a 10-bit reading: the thermistor
  **THML** that the sub-CPU reads, block bytes 0x2B/0x2C, raw
  ([FW 0x201215B4, 0x20121BBC], traced 2026-12-26), powered through `TEMP_PWS` (sub
  register 2 bit 2) [O705 docs/ic705/IO_MAP.md]. Bruce's radio reads 91 to
  96 cool. Higher counts mean
  hotter [INF from the table's order].
- **Sensor check:** a reading of **≥ 983 or ≤ 6** (open or short) sets
  `0x203806F6` bit 0, "Temp Sensor Defective". The drive target is then 0:
  **no transmit with a broken sensor.**
- **Levels** (thresholds at `0x202E0562`, constants in the image, not
  calibration): 0 | **371** | **531** | **598** | 1023 counts. Each level's
  action is in `0x202E056C`:

  | Level | Counts | Power-down (bit 5) | TX inhibit (bit 3) |
  |---|---|---|---|
  | 0 | < 371 | clear | clear |
  | 1 | 371–530 | keep | keep |
  | 2 | 531–597 | **set** | keep |
  | 3, 4 | ≥ 598 | set | **set** |

  "Keep" is the hysteresis. Once inhibited, transmit stays off until the
  reading falls below 371. Power-down scales RF POWER by `struct[+0x86]/255`
  (1.1 step 4). Inhibit zeroes the drive (1.1 step 2). The level also sets a
  value of 0/105/124 at G+0x32D, whose meaning is [OPEN].
- **[DOC] check:** the Advanced manual describes "a 2 step protection
  function to protect the final power amplifiers in case the antenna SWR
  becomes high. The function detects the power amplifier temperature":
  step 1 power down, step 2 TX inhibit, then "wait until the power amplifier
  cools down". The TEMP gauge shows it. `TX INHIBIT` is a stock screen
  string.

### 1.4 High SWR

- **No firmware SWR fold-back or cut-off was found.** The SWR routines
  (**[FW 0x200B59BC]** for |Γ| and 0x200B5A44 for the meter scale) are
  called only by the meter dispatcher [FW 0x200B5C08] and by an SWR-graph
  helper ([FW 0x200B5CF8], capped at 75). Neither feeds the drive target.
- Stock relies on (a) the **temperature** two-step above, which Icom's own
  manual presents as the high-SWR protection, and (b) whatever the analog
  ALC/APC loop does with the reflected detector. Older Icom designs feed REF
  into the APC to fold power back. On the IC-705 this is **unconfirmed**
  without the service manual's schematic [OPEN].
- Consequence for Open705: if an analog fold-back exists, it is not ours to
  remove. But Open705's drive path is not stock's, and nothing proves the
  hardware alone saves the PA at 10 W into an open line. **Assume no SWR
  protection; build one** (4.2).

### 1.5 ALC ("high adr control")

- No IC-705 setting or circuit called "ADR" was found. The nearest fits are
  the **ALC** and the **drive DAC (DAC 1 ch 0)**, both covered here.
- ALC is analog. The sub-CPU reads ALCL. Stock's meter is
  `(ALCL − A)·8191/(B − A)` with A and B from EEPROM `0x3FD87 + 4g`
  ([FW 0x200B5AA4], [O705 radio.c:1490-1495]).
- In stock, the ALC is a meter. Nothing in the drive routine reads ALCL.
  The loop is hardware.

### 1.6 Power settings per band

- **Five calibration groups:** HF, 50 MHz, 70 MHz, VHF and UHF. Each has an
  8-point drive table (MIN, 1, 5, 10, 25, 50, 100 %, TUNE) at EEPROM
  `0x3FD5E`, Po calibration (FORL at 0/0.1/0.5/1/2.5/5/10 W), SWR (FORL/REFL
  on 50 Ω and on 2:1) and ALC.
- RF POWER 0..100 % maps onto that table (1.1). The US model's ceiling is
  10 W on DC and 5 W on battery [DOC].
- PA bias: FIDV (final) and DIDV (driver) per group at EEPROM `0x3FE24`
  [O705 radio.c:1439-1456].

### 1.7 Transmit outside the amateur bands

- Stock has strings `is out of the band.` and, US version, `You can transmit
  on 4630 kHz` (Alaska emergency). Icom radios refuse PTT outside the
  version's TX band table [DOC, general Icom behaviour].
- The table and the check were **not located** in code [OPEN]. Treat stock
  as "TX only inside the version's amateur allocations" from its documented
  behaviour.

### 1.8 Time-out timer, PTT lock, TX delay

- **Time-Out Timer:** OFF/3/5/10/20/30 min "to prevent an accidental
  prolonged transmission" [DOC; string at FW `0x2035C304`].
- **PTT Lock:** inhibits all transmission [DOC].
- **TX Delay** per band (HF, 50, 70, 144, 430: OFF/10..30 ms): delays RF
  after keying so a slow external amplifier or relay is switched first [DOC;
  strings at FW `0x20359EF0`...]. Ours: SET > Function > TX Delay (top).

### 1.9 T/R switching (from Open705's emulator trace of stock, [O705 radio.c:1381-1405])

- **Key-up:** gate RX audio; `02` word bit 12; 35 ms; TRAS (P5_0) high;
  4 ms; RXS/VRXS/URXS low; RX off; sub-CPU told (register 11); 40-bit frame
  to TX (preamp bypassed); drive DAC; SCTXS high; 2 ms; DSP TX bit (00 word
  bit 23).
  - On HF, a ~10 ms pulse on a latching relay's set coil.
  - Then DAC 1 ch 1 (0x61/0x6C/0x6A).
  - The PA bias comes **last**.
- **Key-down:** reverse order, **PA bias off first**, the relay's reset coil
  for 11 ms on HF.
- So the PA has no bias while the relays move: no hot switching.

### 1.10 Tuner (AH-705)

- Stock has Tuner Select, AUTO TUNE/PTT Start, Tune Memory and Antenna
  Memory menus. The drive routine has a TUNE-point path and a low-power cap
  (1.1 steps 3 and 6) [FW; tuner link INF].
- How stock drives the AH-705 control lines was **not traced** [OPEN].

### 1.11 PTT with no load

- Stock has no load-presence check. An open antenna port means SWR → ∞. The
  reflected power heats the PA, and the temperature two-step (1.3)
  eventually acts.
- At 10 W the IC-705 is generally reported to survive brief no-load keying,
  but this is not a design guarantee. Do not test it.

---

## 2. Open705 today

`src/drivers/radio.c` is "radio.c" below. Status: **P** present, **p**
partial, **A** absent.

| Protection | Status | Where and how |
|---|---|---|
| **Power control** | p, open-loop | `tx_drive_of()` maps `radio_tx_power` % through the EEPROM power table, straight lines, MIN at 0 % [radio.c:1546-1564]. Default **10 %** [radio.c:1424]. Written to DAC 1 ch 0 in one step at key-up [radio.c:1749-1750]; **no slew** (stock ramps one step a call). The idle drive value is 0 [radio.c:570, 607]. **No voltage limiter, no battery 5 W ceiling, no hard ceiling** (Open705 on 2026-12-15; ShackBox's ceiling is at the top of this page). The ALC loop is the hardware's only. |
| Drive by hand | risk | Console `tx drive HEX` sets **any 00..FF**, bypassing the table [remote/dsp_cmd.c:297-302]. `tx power 0..100` [dsp_cmd.c:303-309]. |
| PA bias | p | From EEPROM per group; no group means no bias, hence no PA [radio.c:1533-1543, 1667-1677]. Console `tx bias F D` sets **any** value [dsp_cmd.c:318-327]. Bias goes off first at key-down [radio.c:1787-1788]. |
| RF POWER on screen | misleading | MULTI's RF POWER shows `s.rf_power`, **default 100 %**, but it is **not connected** to `radio_tx_power` (still 10 %) [app/radio_ui.c:523, 549-553, 604]. If someone wires it up without care, power jumps to 10 W. |
| **SWR** | A (meter only) | `radio_tx_gamma()` / `radio_tx_swr_x10()` port stock's formula [radio.c:1586-1627], read every poll while transmitting [radio.c:1826-1850], shown on the meters and the SWR page. **Nothing acts on it.** |
| **PA temperature** | A (built since: top of this file) | Not read. The meter page says "TEMP not read" [app/meter_ui.c:224]. TEMP_PWS is kept on (sub reg 2 = 0x04) [radio.c:821-843], so the sensor has power, but its reading's place in the sub block is unknown. |
| **Supply voltage** | p (meter; built since: top of this file) | `read_vd()` = AN7 × 9.189 mV [radio.c:1658-1664], every second in RX and at each TX meter pass. **Not used to limit power.** It is also suspect: AN7 through 0.359 to a 3.3 V ADC saturates at about 9.2 V, so it **cannot show 13.8 V**. The meter would read wrong on external DC (check on the bench). |
| Drain current | p (meter) | `radio_tx_id_ma()` is one linear point [radio.c:1651-1654]. No over-current trip. |
| **ALC** | p (meter) | ALCL from the sub-CPU [radio.c:1840-1849]. No software loop. Our SHARC drives FM/CW at 0.25 FS, about 8× into the hardware ALC; SSB peaks at 0.03 FS, AM carrier 0.015 [dsp/tx.c:52-55, 12-15]. **SSB has no limiter**: mic audio × `MIC_GAIN` 10 [dsp/tx.c:62] can push peaks into the ALC, whose attack time is unknown (splatter risk). |
| **Out-of-band TX inhibit** | **A** | `tx_poll()` keys wherever the receiver is (`radio.rx`), with **no band-edge check** [radio.c:1903-1922]. Receive coverage (`radio_can_tune` [radio.c:264-271]) is TX coverage. The PA has bias wherever `bias_group()` ≥ 0: **every HF frequency 30 kHz–30 MHz, 108–200 MHz (airband, marine, public safety), 400–470 MHz (including 406 MHz EPIRB)**. 30–74.8 MHz is not tunable today, so 6 m is unreachable. |
| **Time-out** | P | Mic/BT PTT: **180 s** (`PTT_MAX_S`) [radio.c:1856-1858, 1884-1886]. Console `tx on S`: at most 30 s [radio.c:1905-1906]. FT8: 14 s [app/ft8_tx.c:24, 274-276]. Digital tail ≤ 800 ms [radio.c:1682, 1945-1948]. Not configurable. |
| PTT sources | risk | Mic PTT P5_5 **and a Bluetooth headset's PTT** [radio.c:1864; drivers/bt.c:766], live from boot. No PTT lock. |
| **TX lock gates** | P (UI only) | AUTO TUNE, XFC and VOX keys call `no_transmit()` ("No transmit yet") [app/radio_ui.c:1463-1467, 1507-1509]. FT8 TX is locked at every start until console `ft8 unlock` (not saved) [app/ft8_tx.c:89-90, 365-369]. The BBS is compile-time locked (`BBS_TX_LOCKED`) [app/bbs.h:34; bbs.c:19-20]. **The mic PTT, the BT PTT and console `tx on` are not gated.** |
| Console reach | risk | The `tx` command [remote/console.c:50] works over **USB, the network console and the web page** [app/main.c:501-503]. A password is required over the network console and the web: with no `CONSOLE_PASSWORD` in WIFI.TXT the web page serves only a "closed" note, every data request is 403 and port 7050 sends the client away (`web_guard_open`, ShackBox 2026-12-22); `tx on`, `go` and `md` are USB console only. The web page logs in once with **POST /login** and is then authorised by an **HttpOnly session cookie** (web-audit M1), so the console password no longer travels in a URL or lands in browser history or the log [wifi/web.c; wifi/web_sess.c]; `p=` in the query is still accepted for command-line tools. `dsp w` raw words can also start the SHARC's full-scale IF test tone (7E 03) [dsp/tx.c:43-47]. |
| TCI reach | p | TCI on TCP port 40001 is **receive only** (it never transmits; a client may tune and set the RX mode) and now opens **only with a `CONSOLE_PASSWORD` set** (the TCI protocol carries no login; web-audit M2) [wifi/tci_server.c; wifi/tci_server.h]. |
| DV Repeater Monitor | risk | LISTEN INPUT tunes to the repeater **input**. The page says "Receive only: the shift is not used to transmit" [app/dv_rpt_ui.c:154], but a PTT then **transmits on the input frequency**, since TX = RX frequency. |
| T/R sequence | P | Stock's order and timings are copied, bias last on, first off [radio.c:1714-1823]. HF relay set pulse 5 ms + command + 5 ms ≈ stock's 10 ms [radio.c:1765-1770]. Frequency changes wait while transmitting [radio.c:1976-1977]. |
| AH-705 tuner | A | Not driven. AUTO TUNE gated. Behaviour with an AH-705 attached under Open705 is unknown. Keep it disconnected. |
| Fault while transmitting | **A** | `tx_off()` runs only from `tx_poll()`. The watchdog (OSTM1) is fed by the remote task, and its recovery restarts BOOT.BIN **without turning TX off**. No code in `rtos/` or `boot/` touches TRAS, the bias or the drive [rtos/watchdog.c:1-12]. If the radio task hangs, or the abort/recover path runs while transmitting, the carrier and PA bias may stay on until power-off. |
| Spectral checks | p | 5 ms raised-cosine ramps in every mode [dsp/tx.c:56, 160-170]. **The IF's mirror was checked only on V/UHF.** On HF, "USB" could come out as LSB [dsp/tx.c:7-11]. |

Today's V/UHF DV bench test is reasonably safe: 10 % drive (about 1 W)
from calibration, into a dummy load, short transmissions. Everything that
makes it safe is a default or the operator's care. No code prevents a
mistake.

---

## 3. Gaps and risks, ranked

The ranking weighs likelihood × harm (to the radio, the load or the rules).

> **Status in ShackBox (2026-12-17, firmware/ beta2-next):** this list is
> the audit of Open705 as it stood on 2026-12-15. Since then ShackBox has
> added, host-tested and checked on the bench into a dummy load
> (December 2026):
> - **SET > Function > Transmit**, OFF until turned on, then remembered
>   (`tx_enable_remember`, 2026-12-26); `tx_guard_may_key`
>   refuses every source with "transmit is off" before any other check,
>   and turning it OFF cuts a transmission (`tx_poll`).
> - **SET > Function > Max TX Power**, default **100 %** on a new
>   install from 2026-12-24 (`TX_GUARD_MAX_POWER_DEFAULT`; 1 % in earlier
>   betas), under the build's own `TX_GUARD_POWER_MAX_PCT` (100 % in this
>   release, 10 % before): a hard ceiling. `tx_guard_power`
>   clamps the RF POWER percentage to it and `tx_guard_drive_target`
>   clamps the drive DAC value to the ceiling's drive, also for a drive
>   set by hand; the DAC is written only from these (or 0).
> - The console's raw writes (`mw`, `dsp w/dac/...`, `tx ...`) ask
>   `tx_guard_raw_ok`; `go`, `md` and `tx on` are USB only.
> - Wi-Fi (2026-12-22): with no `CONSOLE_PASSWORD`, the web page's data and
>   port 7050 are closed (`web_guard_open`).
> - Also: the band-plan hold, SWR fold-back and latch, the time-out timer,
>   the PTT lock, the test-FPGA refusal.
> The audit `firmware/tools/test_tx_paths.py` (3394 checks) checks that
> every keying path goes through tx_guard; `test_tx_enable` (590) and
> `test_tx_guard` (1924) test its answers. Item 2's power ceiling and
> console gating are therefore addressed in code (the other items are not
> re-judged here); the bench checks of section 4 still apply.

1. **No out-of-band TX inhibit** (rules; others' safety). A PTT while tuned
   to the airband scan, a marine or public-safety channel, 406 MHz, AM
   broadcast or any non-amateur HF frequency transmits there. The DV
   Repeater Monitor makes one case routine: a repeater input is legal, but
   the same path will key anywhere the receiver is. On HF below 1.8 MHz the
   LPF is the 160 m one, so harmonics of a sub-MW carrier also go out
   unfiltered. Likely, illegal, possibly dangerous (aviation, EPIRB).
2. **No hard power ceiling; raw drive/bias by console, including over Wi-Fi
   without a password** (radio; rules; Open705 on 2026-12-15: ShackBox now
   has the ceiling and the expert-mode gate, top of this page). `tx drive FF` or `tx bias FF FF`
   from a typo, a script or a LAN client can overdrive the PA or push bias
   into thermal runaway, with no temperature cut-off behind it.
3. **No SWR or temperature cut-off** (radio). Once HF or higher power
   arrives, an open feedline, a wrong antenna port, a tuner mid-tune or a
   broken coax gives full reflection with nothing acting. Stock at least
   has the thermal two-step. Open705 has none.
4. **No supply-voltage limiter, and Vd misread on DC** (radio, battery). At
   100 % on the 7.4 V pack Open705 asks for the 10 W drive point, which
   stock never does on battery. Higher PA current, deep battery sag (and
   transmit continuing below stock's cut-off), and the PA run in a regime
   Icom avoided.
5. **No TX-off on hang or recover** (radio, rules). A stuck carrier at any
   power until someone pulls the supply.
6. **Ungated PTT: mic and BT headset live from boot, 3 min time-out, no PTT
   lock** (rules). An accidental key-up anywhere (1) and for up to 180 s.
7. **SSB without limiter; HF sideband orientation unverified** (rules:
   spurious and out-of-band emissions). Splatter from ALC overshoot. The
   wrong sideband near a band edge puts energy outside it.
8. **Drive DAC jumps instead of ramping** (radio: overshoot of the analog
   ALC at key-up) [INF]. Small at 1 W, unknown at 10 W.
9. **RF POWER display not wired, default 100 %** (operator error: wiring it
   up later silently gives 10 W).
10. **AH-705 and external gear:** no TX Delay (built since: top) and no tuner handshake
    (external amp hot-switching; tuner relays arcing). Low likelihood until
    someone connects one.

---

## 4. Safeguards to build first

Each item is meant to be one commit. Put the decision logic in a new
hardware-free `src/drivers/tx_guard.c/.h`, so it runs under Open705's host
tests (`tests/test_tx_guard.c`, `make test`, like `test_meters.c`).
`radio.c` then only calls it. Order matters: 4.1–4.5 come before any HF or
over-1 W test.

### 4.1 TX band plan inhibit (allow-list)

- **Logic:** `tx_guard_freq_ok(hz, mode, bw_lo, bw_hi)` returns true only if
  the whole emission (carrier + passband for the mode/filter, e.g. USB
  +300..+2700, LSB −2700..−300, FM ±8 kHz, CW ±250 Hz) is inside one US
  amateur allocation the IC-705 covers:
  - 160–10 m: 1.8–2.0, 3.5–4.0, the 60 m channels (or none: simplest),
    7.0–7.3, 10.1–10.15, 14.0–14.35, 18.068–18.168, 21.0–21.45,
    24.89–24.99, 28.0–29.7 MHz;
  - 6 m (when it becomes tunable): 50–54 MHz;
  - 2 m: 144–148 MHz;
  - 70 cm: 420–450 MHz (an operator option at 430, PART97.md Line A).
- **Hook:** `tx_poll()` refuses to key (and logs "TX refused: out of band")
  [radio.c:1904]. The same check is re-run each poll, which also catches a
  RIT/split change.
- **Host tests:** edges ±1 Hz per band, USB at 14.3499 MHz refused, LSB at
  7.0002 refused, FM at 147.995 refused, 121.5 / 156.8 / 406.025 /
  1.0 MHz refused.
- **Bench:** tune 146.52 (allowed) and 151.0 (refused) into the dummy load
  with the wattmeter. PTT must show 0 W, no TX LED, and the log line. Repeat
  at 14.200 / 14.400 once HF exists.

### 4.2 Hard power and drive ceiling

- **Logic:**
  - Clamp the drive to the EEPROM table's 100 % point of the group (never
    TUNE, never by-hand above it).
  - A compile-time `TX_POWER_MAX_PCT`, initially 10 (about 1 W), raised one
    step at a time as bench tests pass.
  - `tx drive` and `tx bias` accepted only with `tx expert on` (not saved),
    and bias clamped to calibration ± a small margin.
  - The drive slewed one step per poll, as stock does (1.1 step 8).
- **Host tests:** clamp at each group, the by-hand path clamped, the slew
  reaching its target in N steps, and never above the ceiling.
- **Bench:** dummy load and wattmeter. `tx power 100` must give the ceiling
  (about 1 W), and `tx drive FF` without expert mode must be refused. Watch
  ID on the meter.

### 4.3 SWR cut-off from the bridge

- **Logic:** each `tx_meters()` pass (about every 10 ms) computes |Γ| with
  `radio_tx_gamma()` once FORL > 20 (stock's floor):
  - SWR > 3.0 for 3 consecutive readings (about 30 ms): set the drive to
    the MIN point;
  - SWR > 5 (or Γ full): unkey, latch "HIGH SWR", and refuse TX until the
    operator clears it or the frequency changes.
  - With no SWR calibration for the group: refuse above the MIN power.
- **Host tests:** synthetic FORL/REFL sequences built from the calibration
  points: a matched load passes; 2:1 passes with a warning; a 3:1 burst
  shorter than 3 readings passes; a sustained 3:1 folds back; an open trips
  and latches; FORL ≤ 20 never trips.
- **Bench (safe high SWR):**
  - Drive at the MIN point (0.1 W or less), 144–148 MHz first.
  - (a) Dummy load; (b) a 100 Ω load, or two 50 Ω loads in parallel via a T (25 Ω, 2:1),
    for 2:1; (c) a short open stub, e.g. a 1 m open-ended coax, for an open
    at the port.
  - Keep each key-up 1–2 s; check the trip time in the log and that ID
    drops.
  - Never at more than about 0.5 W into an open.

### 4.4 Temperature two-step (stock's levels)

(Built 2026-12-26, top of this file; the bench steps now are in
docs/BETA4_RADIO_TESTS.md, "Stock's transmit protections".)

- **First step:** find the THML reading in the sub-CPU reply block. Log
  `radio_tx.sub_rx` / `sub_tx` [radio.c:1914, 1951] at power-on (cold) and
  after 2 min of key-down into the dummy load at 1 W; the byte pair that
  rises is the candidate.
- **Logic:** stock's own constants (1.3): sensor fault if ≥ 983 or ≤ 6
  means inhibit; 531 means power-down to MIN; 598 means inhibit; clear
  below 371; hysteresis as stock's table.
- **Host tests:** the level state machine on ramps up and down,
  hysteresis, sensor-fault inhibit, a stale reading (no sub-CPU update for
  2 s) treated as fault.
- **Bench:** confirm the reading moves the right way with a hair-dryer on
  the case, radio receiving only. Then 1 W FM key-down in 30 s blocks into
  the dummy load until level 1, to check the scale. Do not chase level 3 on
  purpose. A bench test forcing the reading with the console (a test hook)
  proves the action.

### 4.5 TX-off on any fault, plus a PTT lock

- **Logic:**
  - `tx_force_off()` sets bias 0, drive 0, TRAS low and SCTXS low (no
    delays, no RTOS calls), from: the watchdog's starving path before
    `rtos_recover()`, the abort/assert hooks, and power-off.
  - A radio-task heartbeat: if `tx_poll()` has not run for 200 ms while
    `radio_tx.on`, the watchdog interrupt forces off.
  - A persistent "PTT lock" setting, default **on** until the bench check
    is signed off, gating mic and BT PTT.
- **Host tests:** the heartbeat timeout logic, and the PTT-lock gate in
  `tx_guard_may_key()`.
- **Bench:** start `tx on 10` at 1 W, then trigger the console's test abort
  (or stop feeding): power must drop to 0 within 200 ms on the wattmeter.
  With PTT lock on, the mic PTT gives nothing.

### 4.6 Supply-voltage limiter (stock's curve)

(Built 2026-12-26 from VDL, top of this file.)

- **Logic:**
  - Read the four thresholds from EEPROM `0x3FE33/34/8D/8E` with stock's
    conversion (1.2), apply the same curve and hysteresis, and add a hard
    "battery means 5 W max" rule.
  - First find a Vd source that reads 13.8 V correctly (the sub-CPU VIN, or
    the BQ25713's VSYS/VBUS ADC that `charger.c` already reads). Fix the Vd
    meter in the same series.
- **Host tests:** the curve at each region, the ±20-count hysteresis, and
  0 below the lowest threshold.
- **Bench:** an adjustable supply into the dummy load at 1 W. Sweep 13.8 to
  11.5 V and check the ceiling changes where the stock radio's does (compare
  against stock on the same supply). Also on the battery.

### 4.7 Configurable time-out

- **Logic:** stock's choices (3/5/10/20/30 min, OFF not offered while in
  test), default 3 min for voice and 30 s for console/automated modes.
  Re-keying refused for 2 s after a time-out. Shown in the log and on
  screen.
- **Host tests:** the timer logic.
- **Bench:** a 3-minute key-down into the dummy load at 1 W (also feeds 4.4).

### 4.8 SSB limiter and HF sideband check

- **Logic:** in `dsp/tx.c`, a peak limiter or clipper before the Weaver
  stage, so |z| ≤ PEAK (0.03 FS, the linear region).
- **Host test:** in the SHARC test harness, or a C port of the stage on the
  host: a two-tone at +20 dB never exceeds PEAK.
- **Bench:**
  - At 14.2 MHz USB and 1 W into a dummy load, through an attenuator into
    the SDR: a 1 kHz tone must appear at +1 kHz.
  - Two-tone IMD3 must be ≥ 25 dB down; the 3rd harmonic is checked against
    97.307 (≤ −43 dBc above 30 MHz at this power).

### 4.9 RF POWER wiring (when it is done)

- **Logic:** `radio_tx_power` comes from `s.rf_power`, clamped by 4.2. The
  default becomes 10 %, not 100 %. The screen shows the effective (clamped)
  power. (ShackBox, 2026-12-24: Max TX Power starts at 100 % by Bruce's
  decision; the ceiling in force still clamps RF POWER.)

### 4.10 Console safety

- **Logic:**
  - `tx on` refused over the network or web unless `CONSOLE_PASSWORD` is
    set. (ShackBox: `tx on` is USB only, and with no `CONSOLE_PASSWORD`
    the network console and the web page's data are closed.)
    set. On the web, the browser logs in once (POST /login) and is then
    authorised by an HttpOnly session cookie, so the password never
    travels in a URL or the log (web-audit M1); `p=` is still accepted for
    command-line tools.
  - `tx on`, `tx drive`, `tx bias` and `dsp w 7E...` also need
    `tx expert on`.
- **Host test:** the permission table.

### General bench procedure for each step

1. 50 Ω dummy load rated ≥ 10 W, through an inline wattmeter that covers
   the band, then a 30–40 dB attenuator to the SDR for the spectrum.
2. Start at the MIN drive point, and on 2 m first (V/UHF transmit is the
   proven path).
3. Short key-ups (1–2 s) until the guard under test is shown to act, then
   longer.
4. For every test, record the log line, Po, ID and the SWR the radio reads
   against the wattmeter.
5. Never run high SWR above about 0.5 W, and never into an antenna until
   4.1–4.5 have passed.
6. The AH-705 stays disconnected until a tuner handshake exists.

---

## 5. What could not be confirmed

- Stock's SHARC program was not analysed. (Where G+0x29E, Vd, and G+0x2A0,
  temperature, are filled was open until 2026-12-26: 1.2, 1.3.)
- How many degrees THML's counts are, and how warm the PA gets in use.
- Whether the hardware folds power back on high REFL. This needs the
  service manual's PA/APC schematic or a careful measurement: at 0.5 W,
  dummy load vs an open stub, compare FORL and ALCL.
- Stock's TX band table and its check, the TX Delay and TOT code paths, the
  over-voltage action, and the tuner handshake.
- The meaning of the 0/105/124 value at G+0x32D, of band-record type 6, and
  of flag `0x2038003D` (the 0.5 W cap).

Public sources used:

- [IC-705 Basic Manual, Max TX Power / Time-Out Timer / PTT Lock (manualslib p.57)](https://www.manualslib.com/manual/1875929/Icom-Ic-705.html?page=57)
- [IC-705 manual, protection function (manualshive)](https://manualshive.com/en/manual/icom/ic-705/612188?page=67)
- [IC-705 Basic Manual, troubleshooting (manualslib p.80)](https://www.manualslib.com/manual/1875929/Icom-Ic-705.html?page=80)
- [Icom America IC-705 specifications](https://icomamerica.com/lineup/products/IC-705/)
- [M1GEO: IC-705 RF power vs DC input voltage](https://www.george-smart.co.uk/?p=18652)

The decoded image and disassembly used for this audit are in WSL `/tmp`
(tmpfs). They are gone after WSL restarts and were not copied anywhere
else.
