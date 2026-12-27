# ShackBox against its two sister projects (for v1.0.0-rc.2)

Written 2026-12-27 on branch `cloud/rc2-sister-projects`, from
`cloud/b4-rc-next` (58972668). Nothing here has been tried on a radio.

- **A** = [va3bpf/Open705](https://github.com/va3bpf/Open705), VA3BPF's
  original and our base. Read: `main` and `develop`, all changes since
  2026-12-18, releases v0.6.0, v0.7.0 and v0.8.0, the open issues, and the
  closed issues from #60 up (older closed issues were not read).
- **B** = [Sebradio/Open705](https://github.com/Sebradio/Open705), F4JGF's
  fork of A. Read: `main` (its `develop` adds nothing), all commits since it
  left A (`74555c3`, 2026-12-18), and `docs/`, which is its web page. The
  live web page itself could not be opened from here; the same files in
  `docs/` were read instead.

None of their programs or `.BIN` files were run. Sizes marked "est." are
estimates from the source; nothing was built to measure them.

## The short version

1. **A card from Open705 is misread by ShackBox.** Both use a file called
   `SETTINGS.BIN` with the same mark and version number, but the bytes mean
   different things after byte 129. From B's 316-byte file, its "FM tone"
   setting is read as our "band plan" choice (Japan, US or UK). A repeater
   offset is read as a DMR ID. TAKE (fix 1).
2. **Open705 0.8.0's `MEMORY.CSV` has our file name and other columns.** We
   skip every line, and the next save writes over the file. The user's
   memories are gone from the list. TAKE (fix 2).
3. **On 13.8 V the battery charges as slowly as on a PC's USB port.** B found
   the unused row for external power in the charger's table. TAKE (fix 3).
4. **B's work on the deaf receiver has three ideas ours lacks**: it pulses the
   antenna relays in small groups, sets up the front end's converters again
   after the relays, and checks a few seconds later that the receiver is not
   deaf. That is start-up order: written out below, not built.
5. **A lowered the digital voice microphone by 12 dB (#80), and we did not.**
   ShackBox's DMR, YSF, P25, NXDN and M17 are probably too loud on the air.
   That is transmit: the exact change and the bench test are below, not built.

## Licences

| Part | What its files say | Can we use it |
|---|---|---|
| A, all files used here | MIT, "Copyright (c) 2026 The Open705 authors"; no other line in the files named below | Yes, with the notice and credit |
| B, its own changes to A's files (`charger.c`, `settings.c`, `voc_cmd.c`, `radio.c`, `transfer.c`) | MIT, as A | Yes, with credit to F4JGF (Sebradio) |
| B `src/modes/tetra/**` (OpenACELP codec, demodulator, follow, protocol layers) | GPL-3.0-or-later in the files | **No** |
| B `src/modes/tetra.c`, `tetra.h` | No licence line, but built around the GPL files | **No** |
| B `src/modes/vdl2.c` | No licence line. Its constant names (`TRLEN`, `HDRFECLEN`, `LFSR_IV`, `RS_K`) are the ones known from dumpvdl2, a GPL-3 program | **No**: origin not stated |
| B `src/modes/acars.c` | No licence line. Its names and values (`MFLTOVER` 8, `PLLG`, `PLLC`) are the ones known from acarsdec, a GPL-2 program | **No**: origin not stated |
| B `src/modes/pocsag.c`, `aprs.c` | No licence line, origin not stated | **No**; and we have our own |
| B `src/wifi/meshcore.c` | No licence line; its comments say the command codes come from MeshCore's own `MyMesh.cpp` | **Not taken.** MeshCore is believed to be MIT, but B does not say so and it could not be checked from here |
| B `src/wifi/dvgw.c` | No licence line; B's `src/modes/dmr.c` work cites OpenDMR (free, non-commercial) | **Not taken**; we have our own hotspot |
| B `docs/firmware/**` (ready-made `.BIN`, Heltec images, `hook.bin`) | None stated | **Not used, not run** |

For `vdl2.c` and `acars.c` only the first 40 lines were read, to look for a
licence; the rest was not opened. The names above are a strong hint, not proof.

## The table

"Have it" names our file, or "no". File names of ours are under
`firmware/src/` unless they say otherwise.

### Start-up, receiver, power

| What it is | Where | Do we have it | Whose is better, and why | Licence | Size, RAM | Risk | Decision |
|---|---|---|---|---|---|---|---|
| Settings file told apart from an Open705 one | A and B `src/rtos/settings.h` | no (`rtos/settings.c` reads both as ours) | Neither checks. Ours must, as people move from Open705 to ShackBox | our own code | est. under 0.5 KB, no RAM | Low | **TAKE 1** |
| Charger on external power: 2.8 A input limit, 192 mA charge | B `c5a0466`, `drivers/charger.c` | no: row 5 of our table is never used | B: with the DC jack and a PC's USB both in, ours charges at 64 mA | MIT | est. 50 bytes, no RAM | Low; receive side only | **TAKE 3** |
| Battery % held during a transmission | B `0abd120`, `drivers/charger.c` | no: the % falls while keyed | B's idea, but our transmit check uses the same number, so ours must hold only the number on the screen | MIT | est. 0.2 KB, 8 bytes | Low | **TAKE 4** |
| Sub-CPU reset at every start | B `67327de8` | yes, `drivers/sublink.c` `sub_reset()` | Same idea. Ours sets up the V/UHF oscillator again if the reset comes late | MIT | - | - | SKIP |
| Front end set up again after the outputs | B `93003860`, `cd05afdd` | yes, `drivers/radio.c` `radio_init()`, the second `rf_init()` | Ours was found and checked on a radio (2026-12-25). B goes further, see section 1 | MIT | est. 0.3 KB | Start-up order | **IDEA ONLY** |
| Relays pulsed in groups; converters set up again after them and at a band change | B `cd05afdd`, `drivers/rf.c`, `radio.c` | no | B, on paper; needs a radio | MIT | est. 0.3 KB | Start-up order | **IDEA ONLY** |
| Deaf receiver found and cured 0.7 s and 2.5 s after the start | B `0f0bcc1f`, `cd05afdd` | no | B's goal is good. Its test (S-meter under a fixed value) can also be true on a quiet band | MIT | est. 0.3 KB | Start-up order | **IDEA ONLY** |
| Sub-CPU frequency cleared at switch-off | B `93003860`, `drivers/lcd.c` | no | Not needed so far: our reset at the start clears it | MIT | est. 40 bytes | Start-up order | IDEA ONLY (same item) |
| Band scope mirrored on Icom's FPGA | B `683f8c5`, `dsp/scope.c` | no: ours is as A's | Not known. A's notes say only that the main receiver's signal is mirrored there. ShackBox uses Open705's FPGA by default, so few users can see it | MIT | 1 line | Wrong sign if B is wrong | **IDEA ONLY**: a one-minute radio check, section 8 |
| Audio codec AK4951 chosen at the start | A #60 | yes, `dsp/` codec detect | Same code | MIT | - | - | SKIP (have it) |
| P.AMP on or off on V/UHF | B `fabb0fd`, `drivers/radio.c` | **no**: `preamp_of()` keeps it fixed on from 74.8 MHz up | B, if its bits are right. Its code names the places in stock 1.40 they were read from (byte 0 of the 24-bit word: bit 4 VHF, bit 3 UHF) | MIT | est. 0.2 KB | The transmit front-end frame is built from the same bytes | **IDEA ONLY**: check on a radio first |
| Longer time-out for card writes (2 and 3 s) | B `9b76617`, `drivers/sd.c` | our own: 1.5 s a wait | Ours: chosen so that a bad card cannot stall the radio | MIT | - | - | SKIP |

### Voice, memories and the main screen

| What it is | Where | Do we have it | Whose is better, and why | Licence | Size, RAM | Risk | Decision |
|---|---|---|---|---|---|---|---|
| Open705 0.8.0's `MEMORY.CSV` read | A #76 `src/app/memory.c` | no: every line refused, later written over | - | our own code for the format | est. 1.5 KB; heap only while reading | Medium: a user's file | **TAKE 2** |
| 100 groups of 100 memories, VFO/MEMO/GROUP popup | A #76 | partly: 100 channels `app/memory.c`, code plugs of up to 100,000 entries `app/cp_*.c` | Ours for repeaters and digital voice (shift, tone, talk group); A's groups are simpler for plain channels | MIT | est. 10 KB, 40 KB heap | Medium: file format | SKIP |
| VFO A/B, A=B | A #76 | no separate VFO B; `drivers/txfreq.h` keeps a second frequency for SPLIT | A: a real second VFO with its own mode | MIT | est. 3 KB | Medium: menus, settings | **IDEA ONLY** |
| SPLIT | A #76 | yes, `drivers/txfreq.c`, bench checked | Ours is stricter: no split across bands, limits checked on the transmit frequency. A allows other bands and modes | MIT | - | Transmit | SKIP |
| RIT moves only the receiver | A #76 | yes, `txfreq.c` | Same | MIT | - | - | SKIP |
| Digital voice microphone 12 dB lower | A #80 `src/dsp/armlink.c` | **no** | A: measured against FM, after a user's report | MIT | 1 line | Transmit audio | **IDEA ONLY**: exact change in section 4 |
| Transmit I and Q paired right | A #77 `fpga/rtl/sport_in.sv` | yes, our own way: the "fixed2" FPGA (`fpga/rtl/sport_in.sv`) | Same fault cured. Ours is the pinned file, bench checked | MIT | - | FPGA | SKIP |
| MIT start-up files for the DSP program | A #78 | yes, our own: `dsp/rt/` | Same result; ours was written separately | MIT | - | - | SKIP |
| Stock-style keys, call line, no leading zeros | A #74 | mostly: `ui/freq.c` shows no leading zeros; our own themes | Taste. Ours has themes | MIT | - | Our look must stay | SKIP |
| FreeDV 700D/700E/1600 | A #71 | yes, card app `apps/freedv/` | Ours keeps it out of the main program | MIT + codec2 (LGPL) | - | - | SKIP (have it) |
| Bluetooth page asks once; typed frequency (F-INP) | A #68, #57 | yes | Same code | MIT | - | - | SKIP |
| ALC, COMP, filter width and PBT | A #33, #39, #45, #47 | yes; our filters kept by decision | Decided 2026-12-18 | MIT | - | Transmit | SKIP |
| CW keyer, WFM stereo, battery on the status bar | A #49, #51 | yes | Same code | MIT | - | - | SKIP |
| FM CTCSS transmit and receive | B `9dbbfce` | yes, `crates/tonesq`, `app/tone_ui.c`; DCS too | Ours: DCS, tone scan, tests | MIT | - | Transmit | SKIP |
| Repeater shift per band | B `9dbbfce`, `c5a0466` | yes, `drivers/duplex.h`, auto repeater | Ours | MIT | - | Transmit | SKIP |
| Zones and channels in `MEMORY.BIN` | B `d61549f` | yes: code plug zones, `app/cp_card.c` | Ours: larger, imports more formats | MIT | - | - | SKIP |
| Clicks at a frequency change and in the scan removed | B `c5a0466` | yes, our own: squelch ramp `dsp/sqramp.h` | Same goal; no complaint about ours | MIT | - | - | SKIP |
| Scope colours, waterfall speed, line or filled | B `9dbbfce` | partly: themes, 3D view, scale | Taste | MIT | est. 2 KB | Our look must stay | SKIP |
| Analog S-meter like a Kenwood TS-990S | B `fabb0fd` | no | We do not copy another maker's look | MIT | - | Trade dress | SKIP |
| MULTI dial through VFO/MEM | B `9dbbfce` | our own MULTI menu | Ours stays | MIT | - | - | SKIP |

### Digital modes

| What it is | Where | Do we have it | Whose is better, and why | Licence | Size, RAM | Risk | Decision |
|---|---|---|---|---|---|---|---|
| DMR through a repeater: wake-up, timeslot sync, 30 ms on, 30 ms off | B `a354756f`, `b8685b1e` | no: we transmit DMR direct only; receive takes the slot from the repeater | B has it, we do not. See section 2 | MIT, but it cites OpenDMR | est. 4 KB ARM, 0.5 KB DSP | Transmit | **IDEA ONLY** |
| The last call removed at a mode change | B `5202a94b`, `app/voc_cmd.c`, `drivers/call_rx.c` | no: it stays up to 1.5 s and can be logged under the new mode | B's idea | MIT | est. 0.2 KB | Low | **TAKE 5** |
| POCSAG: 2-bit correction, wider sync, peak and trough slicer | B `5202a94b` | yes, `crates/pocsag`: 2-bit correction, characters stay in step | Ours: tests, fewer false pages. B accepts more wrong bits in the sync word | not stated | - | - | SKIP |
| VDL2 speed-up, 138 % to 8.5 % of the processor | B `5202a94b` | no VDL2 | Not usable | not stated | - | Licence | SKIP |
| ACARS channel filter 8.5 kHz and AGC | B `5202a94b` | yes, `crates/acars`, from the AM audio | Ours: its own code, tested on a real recording | not stated | - | - | SKIP |
| APRS band-pass and tone balance | B `5202a94b` | yes, `crates/aprs`: gain set for each tone | Same goal | not stated | - | - | SKIP |
| APRS receive and transmit, map | B `662f7c0` | yes, `crates/aprs`, `app/aprs_*.c` | Ours: messages, digipeater, street map | not stated | - | - | SKIP |
| TETRA voice receive | B `d66e4be` | no | GPL codec | GPL-3.0+ | est. 60 KB+ | Licence | SKIP; section 5 |
| VDL2 receive | B `9b76617` | no | Useful, but only from published documents | not stated | est. 20 KB + a wider signal path | Medium | **IDEA ONLY** |
| MeshCore through a Heltec board | B `9b76617`, `21164a0`, `b6ad7af` | no | New to us | not stated | est. 15 KB, 8 KB | Medium | **IDEA ONLY** |
| Wi-Fi digital voice gateway | B `6fd8782`, `f253252` | yes, `app/hs_*.c`, `app/nt*.c` | Ours: RF relay, cross-mode, checked limits. B ships passwords and addresses in the code | not stated | - | - | SKIP |
| DMR "basic privacy" keys | B `c5a0466` | no | We never decode private calls | - | - | Rules | SKIP |
| SWR graph | B `3838e46` | yes, `app/swr_ui.c`, `sweep_tx.c` | Ours: impedance crate, CW ID, limits | MIT | - | Transmit | SKIP |
| Wi-Fi control for PC programs (TCI) | A #41 | yes, receive only | Same code | MIT | - | - | SKIP |

### PC side

| What it is | Where | Do we have it | Whose is better, and why | Licence | Size, RAM | Risk | Decision |
|---|---|---|---|---|---|---|---|
| Large files over USB in 128 KB pieces | B `a051c38`, `remote/transfer.c` | ours: up to 1 MB pieces | B: the radio answers USB between short card writes, about 0.1 s apart. Ours can be silent for a second or so | MIT | 0 | Low | **TAKE 6** |
| `get` a file over USB | B `d61549f` | yes, `remote/transfer.c` | Ours refuses private files | MIT | - | - | SKIP |
| Memory editor over USB in the browser | B `docs/app.js` | partly: `site/tools/codeplug.html` makes files | B: one click reads and writes the radio | MIT | web only | Medium | **IDEA ONLY** |
| Map loader | B `docs/app.js` | yes, our own: `web/mapmake.html`, drawn maps from an OpenStreetMap file | Ours: whole states, zoom, no tile servers. B copies tiles in bulk, which the OpenStreetMap tile rules forbid | MIT | - | Terms of use | SKIP |
| SD card installer in the browser | B `docs/installer.js` | yes, `site/install/` | Ours: knows each Icom package by its SHA-256, 1.41 and Japanese radios | MIT | - | - | SKIP |
| ... it copies the old card first | B `docs/installer.js` | no: our guide only asks for it | B | MIT | web only | Low | **IDEA ONLY** |
| Japanese and 1.41 packages accepted | A #83 `hook/make_dat.py` | yes for J 1.40 and E 1.41; **J 1.41 is not in our list** | A accepts any whose parts check out. Ours asks for a known file | MIT | - | Boot hook: hands off | IDEA ONLY; section 4 |
| Web flasher, TETRA monitor, Heltec flashing | B `docs/` | our own USB tools | Not needed | not stated | - | - | SKIP |

## 1. The deaf receiver, step by step

What each does from power-on to the first signal:

| Step | B (after `cd05afdd`) | ShackBox | Covered? |
|---|---|---|---|
| Reset the sub-CPU | 10 ms low, 30 ms after | 10 ms low, 10 ms after | yes |
| Supplies | A4, A3, A1 with 15 ms between | all on early in `main`; the DSP start waits for them and for the flash chip | yes, our own way |
| Order | outputs, reference, front-end pins, front end, then DSP words | DSP words, pins, front end, outputs, reference, calibration, V/UHF oscillator, **then the front end again** | yes: the second `rf_init()` is our fix of 2026-12-25, seen to work on a radio |
| V/UHF oscillator | sent again at +0.7 s; a 1 MHz step held 150 ms makes it calibrate | set up after 100 ms, and again if a sub-CPU reset lands later (`sub_lmx_again()`) | yes, for a late reset. Not for a lock lost for another reason |
| Relays | pulsed in groups 15 ms apart | `rf_init()` ends with frame `02 55 55`: **every coil at once** | **no** |
| Converters (DAC 1 and 2) | set up (codes 9, 12, 15) **after** the relays | set up **before** the relays, inside `rf_init()` | **no** |
| Band change | converters set up again each time | only the values are sent | **no** |
| DSP's own converter | standby, then active, 20 ms | not done after a warm restart | **no** |
| Sub-CPU registers 11 and 12 | written at the start | written only when transmit changes (`sub_tx_sent` starts at 0) | **no**; we rely on the reset to leave them at receive (not checked) |
| After the start | at +0.7 s sent again; at +2.5 s the S-meter is looked at and the DSP loaded again | nothing | **no** |

**Is there a case ours does not cover?** Yes, one that matters. B says the
supply dips when all relay coils fire together, and that this can leave the
converters switched off: about 56 dB deaf on every band. In ShackBox the relay
pulse is the last thing `rf_init()` does, both times. If the dip happens on the
second pass, nothing puts it right until the next start. Bruce's radio came
back with our order, so it may never happen there; another radio, a weak pack
or a cold day could differ. B's cause is its author's explanation; it was not
measured with a scope as far as the commits say.

### Proposed change (NOT built: start-up order, needs the radio)

In `drivers/rf.c`, `rf_init()`:

1. Replace the single `02 55 55` pulse (30 ms) by B's three, 15 ms each:
   `00 00 55` (reset coils of low-pass filters 0 to 3), `00 55 00` (filters 4
   to 6 and transmit/receive), `02 00 00` (the HF to V/UHF relay), then
   `00 00 00` for 10 ms.
2. Move the three set-up codes for DAC 1 and DAC 2 (`8 = 00`, `11 = FF`,
   `14 = FF` in our numbering) into a function `rf_dac_setup()`. Call it where
   it is now, and once more after the last relay group, then send the eight
   zero values of each converter again.

In `drivers/radio.c`, `front_end()`: when `switch_relays()` moved a relay, call
`rf_dac_setup()` before the converter values are sent. Not when transmitting.

Later, as its own change: 2.5 s after the start, if the S-meter has been at
its lowest for the whole time on a band with no attenuator, write one line to
the log. Only when that line has been seen on a deaf radio should anything
be sent again by itself.

**Radio test:** (1) battery out for 10 s, short press, no USB: note the S-meter
on 7.074, 14.074, 145 MHz and a NOAA channel. (2) Ten such starts. (3) Ten
warm restarts. (4) The same with a nearly empty pack. (5) Change bands
14, 145, 433, 7 MHz ten times. Every reading within 6 dB of the first. The
relay groups must also be checked against the transmit low-pass filters:
key 1 s into the dummy load on 160, 40, 20 and 10 m at 1 % and compare FORL.

## 2. DMR through a repeater

**B** has three settings (direct, repeater, repeater with wake-up). The radio
sends a wake-up burst (the "BS outbound activation" of ETSI TS 102 361-2), up
to three times; waits for the repeater's signal; reads the slot clock from its
CACH; then transmits 30 ms on, 30 ms off, in its own slot. The DSP switches the
carrier with a 1.5 ms ramp. The second commit starts about 93 ms early to make
up for delays inside the radio.

**ShackBox** receives both slots of a repeater, picks slot and colour code, and
knows the slot from the CACH (`modes/dmr.c`). It transmits direct mode only: a
continuous signal. A code plug channel for a repeater says that its slot cannot be set.
So a ShackBox user **cannot talk through a DMR repeater**. B can, on paper.

Not taken: it is transmit from end to end, and `b8685b1e` says it follows
OpenDMR, whose licence is not MIT. It can be written from ETSI TS 102 361-1
(TDMA frame, CACH, burst shape) and 361-2 (activation).

**The change, when wanted:** (a) `modes/dmr.c`: a wake-up burst builder and a
slot clock from the CACH, both testable on a PC; (b) `dsp/armlink.c` and
`dsp/tx.c`: one reserved sample value meaning "carrier off", with a 1.5 ms
raised-cosine ramp; (c) `drivers/radio.c`: a new state "waiting for the
repeater", which ends without keying after three tries; every burst still asks
`tx_guard`, and one over counts as one transmission for the time-out timer.
**Bench test** (Bruce, dummy load, 1 %): with a tinySA in zero span, carrier on
27.5 ms and off at least 50 dB down for the other slot; slot timing within
0.1 ms of a second radio's repeater signal; Transmit OFF in the middle of an
over stops it; no repeater heard: at most three short bursts, then nothing.
Then one test over the air on a repeater whose owner agrees.

## 3. The decoder speed-up (`5202a94b`)

Most of it is VDL2, from 138 % of the processor to 8.5 %. We cannot use that
code. What it teaches: filter and lower the sample rate first, then do the
costly work only on symbols, and skip it when there is no signal.

For the modes we have, there is nothing to gain: our decoders are small
fixed-point libraries that run in their own task, and none was reported slow.
The useful part is the other half of the commit: at a mode change B empties
the buffers, stops the monitors and **ends the call on the screen**. We empty
the buffers but leave the call up to 1.5 s (`ALIVE_MS`). TAKE 5.

## 4. A's changes one by one

| A | What | ShackBox |
|---|---|---|
| #74 | Stock's keys and call line, no leading zeros | **Our own way.** No leading zeros already; our themes |
| #76 | Memories, VFO A/B, SPLIT | **SPLIT: our own way**, bench checked. **Memories: our own way**, 100 channels plus code plugs. **VFO A/B: we miss it** (idea). **Its file breaks ours** (TAKE 2) |
| #77 | Transmit I/Q pairing in the FPGA | **Our own way**: "fixed2" (sha256 `32ef3025...`), pinned and bench checked |
| #78 | MIT start-up files for the DSP | **Our own way**: `dsp/rt/`, written separately |
| #80 | Digital voice microphone 12 dB lower | **We miss it**, see below |
| #83 | Japanese packages in the hook tool | **Our own way**, by known file. J 1.40 yes. **J 1.41: no.** A user in A's #82 reports 705J141.dat works on a real radio |

### #80, the exact change (NOT built: microphone level)

`firmware/src/dsp/armlink.c`, in `link_tx()`:

```c
#define DV_MIC 0.25f                    /* -12 dB: level with FM (Open705 #80) */
...
  if (dec_put(&d_mic, mic * (DV_MIC * 32768.0f), &v))   /* was: mic * 32768.0f */
```

It changes D-STAR, DMR, YSF, P25, NXDN, M17 and FreeDV on the air. Network
Terminal and the voice memories take the microphone elsewhere (`app/nt.c`,
`app/vmem.c`) and would stay 12 dB louder: check them by ear at the same time.
**Bench test:** same voice, same distance, MIC GAIN as used for FM. Record
DMR, YSF, D-STAR and M17 with a second radio, before and after. After: as loud
as FM, no harsh or clipped speech, D-STAR not too quiet. The deviation must not
change: it does not depend on the microphone.

### #83

The hook tool is not to be changed here. To support J 1.41, the size and
SHA-256 of `705J141.dat` go into `AUX_OMITTED_PACKAGES` (`firmware/hook/
make_dat.py`), `shackbox_setup.py` and `site/install/js/ic705.js`. Someone with
their own copy has to read those numbers.

## 5. MeshCore, VDL2 and TETRA (report only)

**MeshCore.** A Heltec V3 board (LoRa) runs MeshCore's companion firmware. B
adds a Wi-Fi version of it; the radio connects over TCP port 5000 and shows
messages, channels, nearby nodes and a map. The IC-705 itself never sends LoRa.
Useful in an RV, and nothing is keyed. For ShackBox: write a small library from
MeshCore's published companion protocol, after its licence is read at the
source; the user flashes the board with MeshCore's own tools; OFF by default;
a row in `docs/SERVICES.md`. Messages leave by the Heltec, in an unlicensed
band, under that board's rules.

**VDL2.** Aircraft data at 31.5 kbit/s (D8PSK) on 136 MHz. Our audio path is too
narrow, so the DSP must hand over a wider signal first; the same path would
serve 9600 baud packet and AIS. Only from ICAO Annex 10 / Doc 9776 and ETSI
EN 301 841. Receive only. The legal notes in `firmware/docs/ACARS.md` apply.

**TETRA.** B's receiver cannot be used: GPL. ETSI publishes the air interface
(EN 300 392-2, EN 300 396) and the voice codec (EN 300 395-2). The codec's
reference program has ETSI's own terms, which must be read before anyone opens
it, and the method may be patented in places. So a codec with a fitting licence
is what is missing, and none was found. Clear traffic only, never encrypted.
It is already in the ideas list under "More digital voice modes". No change.

## 6. B's web page

- **Memory editor.** Zones, channels, tones, shift, DMR fields, changes to many
  at once, CSV in and out (CHIRP too), JSON. The best part is that one click
  reads the memories from the radio over USB and one writes them back. Ours
  (`site/tools/codeplug.html`) knows more formats and far more entries, but the
  user carries the file. Idea kept: read and write over USB. B splits CSV
  lines at every comma, so a comma in a quoted name breaks a line; ours does
  not.
- **Map loader.** Pictures from map servers (Carto, IGN, OpenTopoMap, OSM and
  others), up to 1,500 of them, into one `MAP.BIN`. OpenStreetMap's tile rules
  forbid bulk downloads for offline use. Ours makes drawn maps from an extract
  the user downloads. Ours is better for us; nothing taken.
- **SD installer.** In the browser, from the user's own Icom file, as ours. It
  first offers to save the old card as a zip or folder. Ours asks for a backup
  in the guide but does not make one. Idea kept.

## 7. Problems users report in A's issues

| Issue | Problem | Does ShackBox have it? |
|---|---|---|
| #67 | No speaker sound on radios with the AK4951 codec | No: the fix (#60) is in |
| #63 | A Japanese radio cannot transmit on 146-148 and 440-450 MHz | It would be the same: the radio's sub-CPU refuses. Our Japanese band plan refuses it too. Correct as it is |
| #82 | Japanese packages refused | J 1.40 is accepted, **J 1.41 is not** (section 4) |
| #80 (from a user's report on 0.6.0) | DMR, YSF, P25, NXDN "much too sensitive" | **Yes, very likely** (section 4) |
| #32 | WFM stereo and RDS missing | Stereo is in. RDS needs Open705's FPGA, our default |
| #66 | Start from the card without changing the bootstrap | Not possible; the same answer as A's |
| #15, #73 | An external SDR; richer spectrum to a PC | Not possible or very limited: the radio's USB is slow and a device only |
| #30 | The IC-9700 | Not planned; `docs/PORTING.md` covers other radios |
| #70 | JS8 | We have it (receive; transmit bench-locked) |
| not an issue there | A user going from Open705 to ShackBox loses settings and memories | **Yes**: TAKE 1 and 2 |

## 8. The band scope on Icom's FPGA: a one-minute check

SET > Function > FPGA: Stock, restart. Tune 5 kHz below a strong FM broadcast
or NOAA station with the scope in CENTER mode. The station must show to the
**right** of the middle. If it shows on the left, B is right, and the change is
one line in `firmware/src/dsp/scope.c`: the sign of `sq` where the samples are
stored, turned when `rx_ours` is 0. Then go back to Open705's FPGA.

## What was built

Six items, one commit each, on `cloud/rc2-sister-projects`. For each, the test
was run with the fix taken out, to see it fail.

| # | Item | Commit | Test that fails without it |
|---|---|---|---|
| 1 | Open705's settings file told apart from ours: call, IDs and keyer come across, Transmit stays OFF | `22545d2a`, `c13789f3` | `test_settings`: 172 of 33,605 |
| 2 | Open705 0.8.0's `MEMORY.CSV` read, and kept as `MEMORY.705` | `80a406b1` | `test_memory`: 21 of 196 |
| 3 | Charger: external DC gives 2.8 A in and 192 mA into the battery | `fa9abfc4` | `test_charger`: 6 of 137 |
| 4 | Battery % on the screen stays while transmitting | `8e17f730` | `test_charger`: 1 of 145 |
| 5 | A mode change ends the digital voice call being received | `3f035f5a` | `test_call_path`: 3 of 53; `test_call_left`: 2 of 4 |
| 6 | Big files over USB go to the card 128 KB at a time | `8f768d2f` | `test_transfer`: 2 of 3,649 |

Known limits:

- An Open705 0.8.0 settings file with no call sign and no FM tone ever set
  looks the same as an old one of ours, and is still read as ours.
- Item 1 does not carry over COMP: it changes transmit audio.
- Item 2 reads the first 100 channels. Group names are not used. After the
  first change to a memory, the rest are only in `MEMORY.705`.
- Item 3: that stock's sixth row of limits is meant for the DC jack is F4JGF's
  reading, and fits stock's table; it was not seen in stock's code.

The eleven IDEA ONLY items are in `docs/IDEAS.md`, `CLAUDE.md` and on the
site's workbench list as Planned.

### Tests run (2026-12-27, on a PC)

- Firmware host tests, the full list of `make test` run side by side:
  491 programs, 0 failures left. Seven code plug, hotspot and digital voice
  tests first failed to compile because the side-by-side runner passed a path
  wrongly; run again, all seven passed.
- Rust, `cargo test --workspace --release`: 3,990 passed, 0 failed, 51
  ignored. No Rust code was changed.
- Site and tools tests: 38 programs, 37 passed. `test_site_real.mjs` needs a
  real Icom package and a release zip: not run.
- `cargo clippy`: 2 notes in `crates/shackbox-ffi/src/tq8_if.rs`, and
  `cargo fmt --check` is not clean. Both were so before this branch.
- ARM build of APP.BIN with GCC 13.2 (not the pinned compiler): it links, with
  964,700 bytes of RAM free (966,588 before this branch). The build's stack
  check stops with this compiler, with or without this branch, as it looks for
  functions this compiler merged. Run by hand on both builds, every task it
  could measure uses the same stack as before.
- Not run: the pinned compiler's build, the DSP build (no DSP file changed),
  the card apps' ARM build, the screen simulator, and anything on a radio.

### Radio checks

1. **Charger.** DC 13.8 V and a PC's USB both in, battery not full: the battery
   page shows the DC sign and about 192 mA into the battery, not 64. Pull DC:
   back to the USB limits within a second or two.
2. **Battery %.** On battery, dummy load, key 10 s: the % on the screen stays,
   and the low-battery refusal still works with a nearly empty pack.
3. **Mode change.** In the middle of a D-STAR or DMR call, change the mode: the
   call leaves the screen at once, and the log shows it once, in its own mode.
4. **Big file.** `put` an APP.BIN over USB: it ends with "ok", and the radio
   starts with it.
5. **From Open705** (a spare card with Open705's settings and memory
   files): the call, IDs and first 100 memories are there,
   Transmit is OFF, and `MEMORY.705` appears after the first change.

Everything: PC-tested, radio check pending.
