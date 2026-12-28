# ShackBox and Open705's FPGA

2026-12-17. For Bruce.

**The FPGA design is VA3BPF's.** It is Open705's (MIT licence): `fpga/`,
explained in [PLAN.md](PLAN.md), [PINS.md](PINS.md) and
[TOOLS.md](TOOLS.md). ShackBox does not fork it and does not edit it:
it pulls his FPGA builds in as they come. Our `fpga/` was identical to
Open705's develop branch on 2026-12-17.

This page says three things:

1. how he learned the board (he never read Icom's FPGA);
2. how ShackBox stays compatible with his builds;
3. ideas we could suggest to him, with what each would cost. They are
   ideas for him, not work of ours. **Nothing has been sent to him;
   Bruce decides whether and what.**

## 1. How the board was learned (and what was never done)

Short answer: **nobody read or decompiled Icom's FPGA.** Stock's bitstream
is loaded onto the chip as a sealed file, and that is all that is ever
done with it. PLAN.md's first paragraph says so ("Stock's bitstream is
never read or reused"), and the design was written from nothing.

What VA3BPF used instead, in the order it happened:

1. **The service manual's schematics.** The manual's PDF holds the
   drawings as lines and words, not as pictures. A script
   (`fpga/tools/sm/trace.py`) followed every wire from each of the FPGA's
   256 balls and wrote down the net it lands on. Each named net was then
   checked by eye on enlarged crops. That gave `fpga/pins.csv`: 94 power
   balls, 87 marked unused, 48 wired to a named net.
2. **27 balls the manual hides.** The manual draws the receive ADC and
   the transmit DAC as empty boxes. The chips were read off the board
   photo and a close-up of the real board: an AD9266 (ADC) and an AD9706
   (DAC). Their **datasheets** say how many lines each has and how they
   behave.
3. **A design that only listens** (`listen.sv`). It drives nothing but
   one line to answer the ARM. It counts the edges on the 27 hidden pins.
   That showed a 64.512 MHz clock on two pins, eight busy data lines (the
   ADC) and twelve silent ones (the DAC's inputs). An input cannot hurt
   anything, so this was safe to load.
4. **Test patterns.** A design that sends known numbers (a counter, the
   ID `4C5305`, a 1 kHz tone) to the SHARC, to prove the path to it bit
   for bit.
5. **The radio's own behaviour.** The order of the ADC's bits came from
   trying all orders on captured samples and keeping the one whose
   spectrum was clean (real stations, the band filter's shape). The DAC's
   bit order came from toggling one line at a time into a dummy load and
   reading the radio's own forward-power meter. Stock's FPGA on the same
   signal was the reference for levels: "ours reads −33.0 dBFS, stock's
   −32.8".
6. **The firmware around it.** The ARM and SHARC programs were already
   understood (they are ours now), so what they send the FPGA, and
   expect back, was known from their side.

So the knowledge is of the **board and the chips round the FPGA**, not of
Icom's design inside it. Open-source SDR designs under the GPL
(openHPSDR) were read for ideas only; no code was copied (PLAN.md,
"Risks"). ShackBox keeps the same rule for its own code.

## 2. How ShackBox stays compatible

Three things, all in the repository and all checked by the firmware's
tests (`python3 build.py --test`).

### One thin layer: `src/drivers/fpga_link.c`

Everything ShackBox's ARM program knows about his design is in one small
module, `src/drivers/fpga_link.h` and `.c`:

| What | Where it comes from in his design |
|---|---|
| The `1A` word: "Open705's FPGA runs", sent to our SHARC program so it reads his sample formats | `src/dsp/main.c`, his `rx_scope.sv` |
| The `00` word's bit 23, "transmit": his transmitter runs while it is set | `trx.sv` |
| The scope's words: `16`/`17` centre (25 bits of Hz as the ADC sees it), `18` decimation and gain, `19` span | `scope_set.sv`, `fpga/model/scope.py` |
| The scope's numbers: the ADC sees 0 to 32.256 MHz; from 25 MHz up a station is at 25 162 000 Hz plus its part below 1 MHz | `rx_scope.sv`, PLAN.md step 11 |
| The marks of his test designs' streams (`fpga read`, `fpga check`, `fpga snap`) | `listen.sv`, `patterns.sv`, `adc_snap.sv` |
| The flag "his FPGA runs" (`radio_fpga_ours`) | set at the start and by the console's `fpga sharc` / `fpga stock` |

The module only makes words; the radio's driver sends them. Two tests
hold the line:

- `src/tests/test_fpga_link.c` checks **every word it makes, bit for
  bit**, against values written out by hand, and every span the screen
  can ask for.
- `tools/test_fpga_link.py` reads all the ARM sources and **fails if any
  other file spells one of those words or numbers**.

So when a build of his changes a word, `fpga_link.c` and its test change,
and nothing else does.

What is deliberately not in it:

- **The SHARC program** (`src/dsp`) is the other end of the same words
  and of his sample streams. It has its own tests. If his formats
  change, `src/dsp/main.c`, `scope.c` and `wfm.c` change with
  `fpga_link.c`.
- **Which file is loaded** (`FPGATEST.BIN`, SET > Function > FPGA):
  `src/app/fpga_choice.c` and `dsp_files.c`, with the name in
  `src/fs/sd_paths.h`. They decide and hold no FPGA word.
- **Loading a bitstream** into the chip (`src/drivers/dsp.c`,
  `fpga_test.c`): the same for any design, Icom's too.
- **Transmit's refusal on his FPGA** stays `tx_guard`'s, untouched.

### Each release names the FPGA build it was tested with

A ShackBox release is pinned to one FPGA build of his that ran **on the
radio** with that release's firmware. The release notes name it: his
commit, and the SHA-256 of the `FPGATEST.BIN` that was tested. Stock's
FPGA stays the default and the fallback in every release; his is the
operator's choice in SET > Function > FPGA.

### The pin check: `tools/check_fpga_pins.py`

A pin driven against another chip's output can damage the board. Before
we pin a release to a new build of his, this tool compares his sources
with what we last took (`tools/fpga_pins_baseline.json`): every ball of
the pin table, every port of every design and its direction, the lines
that let go of shared pins, and the Quartus pin assignments with the
weak pull-up rule for unused pins.

**A difference is not a fault in his design.** He changes pins when the
board calls for it. It is a line for a person to read against PINS.md
before that build goes on a radio. Then `--update` writes the new
baseline, in a commit that says who looked. The tool runs with the
firmware's tests, so a new build with other pins stops them until
someone has.

### Running his testbenches here

His simulations can be run on a PC with no room for Quartus or for the
OSS CAD Suite TOOLS.md describes. Only two tools are needed:

| Tool | Version | How | Size |
|---|---|---|---|
| Verilator | 5.054 | built from its source release (`github.com/verilator/verilator`, tag `v5.054`) into `/usr/local`, the build tree deleted afterwards | 26 MB installed; the build tree peaked at 676 MB |
| cocotb | 2.1.0 | `python3 -m pip install --user cocotb` (Ubuntu 26.04 wants `--break-system-packages` with it) | about 20 MB in `~/.local` |

cocotb 2.1 refuses a Verilator older than 5.036, and Ubuntu's own
packages are older (26.04 has 5.032). Then:

```
cd fpga/sim && PATH=$HOME/.local/bin:$PATH make
```

runs his lint and his testbenches, unchanged. On 2026-12-17 all of them
passed here (the results are in the hand-over report of that day). This
is worth doing on each new build of his before we use it: it costs
half an hour of computer time and nothing else.

### Trying a new build of his on the radio, receive only

Building the file needs Quartus Prime Lite 25.1 for Linux with the
Cyclone 10 LP device files (TOOLS.md, "Getting Quartus": two downloads
by hand, about 2 GB, several times that installed), on a disk with room.
`fpga/build.py` names the WSL distribution `Ubuntu-22.04` (its `DISTRO`
line); on a PC where it is called something else, that is the one word
to tell it.

1. `python3 tools/check_fpga_pins.py` on the sources the file was built
   from. Read every line it reports.
2. `fpga/sim`'s `make`, as above.
3. If we built it: `build.py` must say "pins checked against pins.csv",
   the ADC's clock above 64.512 MHz at the slow corner, no "TIMING NOT
   MET", and the file under 512 KiB.
4. `python tools\ic705_update.py <file>=FPGATEST.BIN` puts it on the
   card over USB.
5. **Never press PTT during these tests.** Transmit is refused on his
   FPGA anyway until it is allowed on the screen (SET > Function > TX on
   Test FPGA): do not allow it. A dummy load for the very first start of
   a new build costs nothing; then the antenna, for listening.
6. On the console: `fpga try`, then `fpga sharc`. Or SET > Function >
   FPGA: Open705 (test), and restart.
7. Listen: WWV on 5 or 10 MHz, a broadcast FM station (RDS too), the
   band scope at a narrow span and at a wide one, below and above
   25 MHz. Compare with the build the last release was pinned to, on
   the same station.
8. `fpga stock` goes back to Icom's FPGA at once. Switching off and on
   does too, unless SET > Function > FPGA says Open705 (test); and if
   his FPGA does not start, stock's is loaded by itself.

Transmit on a new build is a separate matter with its own checks
(PLAN.md, steps 10 to 13: a dummy load, the spectrum, the power). A
rebuilt bitstream is a new placement of the whole chip, the transmitter
included.

## 3. What is left on the chip

For judging the ideas below. The 10CL025 with his `trx` design (PLAN.md,
step 12):

The 10CL025 with Open705's `trx` design (PLAN.md, step 12):

| Resource | Used | Total | Left |
|---|---|---|---|
| Logic elements | 9 721 | 24 624 | 14 903 (60 %) |
| Block RAM | 444 kbit (73 %) | about 608 kbit (66 blocks of 9 kbit) | about 164 kbit, 18 blocks |
| Multipliers (9-bit elements) | 56 | 132 | 76 (38 of 18 x 18) |
| ADC clock, slow corner | closes at 67.5 MHz | needs 64.512 MHz | 4.6 % |

Logic and multipliers are plentiful. **Block RAM and timing are what
run out first.** Where the RAM goes now (worked out from the sources; the
fit report has the exact numbers):

Logic and multipliers are plentiful. **Block RAM and timing are what
run out first.** Where the RAM goes now (worked out from the sources; the
fit report has the exact numbers):


| User | RAM |
|---|---|
| The band scope's sample buffer (`scope_burst.sv`, 4096 x 48 bits) | 197 kbit |
| Three cosine tables of 4096 x 18 bits, one in each mixer (`ddc_mix.sv` twice, `tx_mix.sv`) | 3 x 74 = 221 kbit |
| The three filters' delay lines and taps (`fir.sv`) | about 26 kbit |

All figures for the ideas below are **estimates** from the sources and
from his measured steps (the first receiver cost 2 554 logic elements,
82 kbit and 20 multiplier elements). Quartus gives the real ones.

## 4. Ideas we could suggest to VA3BPF

Not work of ours: his design, his decision. Listed smallest first. All
are receive only and need no new pin.

| Idea | Logic | Block RAM | Mult. | Our side (SHARC, ARM) | Risk |
|---|---|---|---|---|---|
| ID and version word | about 40 | 0 | 0 | small | lowest |
| Second receiver / 96 kHz wide I/Q | about 2 000 | 82 kbit (30 with smaller tables) | 16 to 20 | large | medium |
| Gapless band scope (FFT in the FPGA) | 2 500 to 4 000 | none net (reuses the scope's) | 8 to 12 | medium | medium to high |
| WFM stereo and RDS | none | | | all of it, ours already | low |
| Narrow CW / peak filter | none | | | all of it, ours | low |

### ID and version word

**Why we would ask.** Today nothing tells the firmware which build of
his is running: it knows only that it loaded `FPGATEST.BIN`. His test
design `patterns.sv` sends an ID (`4C5305`), but the radio design `trx`
sends none. With a version word, ShackBox could show "Open705 FPGA,
step 12" in SET > Function, and refuse or warn when the build on the
card is not the one the release was tested with. That would make the
pinning of section 2 something the radio checks by itself.

**One way that costs nothing.** The band scope's line is idle 97 % of
the time and sends `80000000` then. The low byte of those words is
already ignored by the SHARC program, stock's and ours. A version could
ride there, four bytes over four idle frames. About 40 logic elements,
no RAM, no new line, and an old SHARC program does not notice. This was
sketched in simulation on 2026-12-17 to see that it works, and then put
aside: it is his design to change, in whatever form he prefers.

**Our side.** A reader in the SHARC's scope code, one debug word to ask
it, one line in the menu. Small.

### Second receiver, and the 96 kHz wide I/Q stream

One block serves both, so they are one item.

**Purpose.**
- A sub receiver: a second frequency heard at once (dual watch, a DX
  station and its pile-up, a beacon while you operate).
- A wide stream for decoders: a CW skimmer over a whole CW band segment,
  several ACARS channels, VDL2, 9600 packet, POCSAG.

**What is possible.** The ADC sees 0 to 32 MHz all the time, but the
front end's band filter comes first. The second receiver can tune
anywhere **inside the passband of the filter the main receiver has
chosen**: 40 m: 6 to 8 MHz; 10 MHz: 6 to 17 MHz; 15 m: 15 to 25 MHz
(PINS.md). From 25 MHz up, within the front end's IF, which is still to
be measured (PLAN.md, step 11, "Open").

**How.** A third `ddc_mix`, two `cic`, one `fir`: the first receiver
again. About 2 000 logic elements, 16 to 20 multiplier elements, 82 kbit
with today's cosine table, or about 30 kbit with a quarter-wave one
("Smaller things" below). Its frequency comes in
a new word on RSPI3, as the scope's centre does (`scope_set.sv`).

**Where the samples go.** SPORT4A is full (the main I/Q). SPORT4B
carries the WFM composite, which is only wanted in WFM. Outside WFM it
can carry the second receiver. One line holds 3.072 Mbit/s:
- sub receiver: 48 kHz, 24-bit I and Q (flat to 18 kHz), or
- wide: **96 kHz, 16-bit I and Q** (flat to about 40 kHz). 192 kHz does
  not fit one line at a useful word length.

**Worth knowing first.** One ACARS, VDL2, POCSAG or 9600 packet channel
fits in the 48 kHz I/Q the main receiver already sends (36 kHz of it
flat). Those decoders need no FPGA work at all, only SHARC and ARM work.
The wide stream is for several channels at once and for the skimmer.

**SHARC and ARM.** The larger part of the work: a second demodulator or
a pass-through to the ARM (the link to the ARM carries 48 kHz I/Q today;
96 kHz needs its second channel), mixing two audios, a sub-VFO on the
screen. The SHARC's spare time must be measured first (`DB000021`).

**Risk.** Medium. Receive only, no new pin. A new use of SPORT4B: the
SHARC must be told by a new word before the format changes, and the
FPGA must power up in today's format.

**Tests.** The first receiver's testbenches, run on the second: a tone
through the whole chain, level to 0.01 %. Then on the radio: the same
station on both receivers, same level; a HackRF carrier moved across the
band filter.

### Gapless band scope

**Purpose.** Today the scope takes 1 024 samples every 33 ms. At narrow
spans (to 144 kHz) those cover all of the time. At wide spans they do
not: at ±500 kHz the scope sees 1 ms of every 33, three percent. Short
signals are missed and the trace is noisy.

**How.** The FFT moves into the FPGA: every sample goes into a
1 024-point transform, and the FPGA keeps the average and the peak of
each bin over the 33 ms. The SHARC gets 1 024 finished bins, not raw
samples. 2 500 to 4 000 logic elements, 8 to 12 multiplier elements. The
RAM comes from the present scope buffer (197 kbit, four times a burst).

**What you would see.** A smoother trace at wide spans (30 transforms
averaged, not one), and pulses and short transmissions that the present
scope steps over.

**Risk.** Medium to high: the largest new block, a new format on SPORT3A
(switched by a new word; the old format at power-up), and it must close
timing at the ADC's clock.

**Tests.** A numpy model, bit for bit; `tb_adc.sv` with a carrier and
with a 1 ms burst that today's scope misses.

### WFM stereo and RDS

Most of this is already there. Open705's step 11 sends the whole WFM
composite at 192 kHz to the SHARC, and RDS already works from it
(`src/dsp/rds.c`, the ARM's `modes/rds.c`). Stereo is the 19 kHz pilot,
a 38 kHz demodulator and two filters, all on that same composite: **SHARC
work, no FPGA change.** Only if the SHARC has no time left would it move
into the FPGA (about 1 200 logic elements, 55 kbit, 8 multiplier
elements).

### Narrow CW / peak filter

Not recommended in the FPGA. What leaves the FPGA is 24-bit I/Q at
48 kHz; the SHARC filters it in floating point with no loss, and a filter
there can be changed in a minute. The FPGA would add nothing you can
hear. The one case for it is a second, narrow path running beside the
main one (for a CW decoder that keeps listening while you tune): that is
the second receiver above.

### Smaller things worth a mention

- **Quarter-wave cosine tables.** The three 4096 x 18-bit tables hold a
  whole turn each. The table is exactly symmetric (checked on
  `nco_cos.hex`), so a quarter would do, with about 100 logic elements
  more. That frees about 110 kbit of the scarce RAM, and it is what
  makes room for a second receiver. It touches the transmit mixer's
  table as well, so it is his call and needs his transmit checks.
- **ADC overload and peak level.** A counter of the ADC's clipped
  samples and the largest sample in each 33 ms, sent in spare bits.
  About 100 logic elements. It would let the screen show "ADC OVF" and
  set the attenuator by measurement.
- **Noise blanker before the narrow filters.** Ignition and power-line
  pulses are a few microseconds long at the antenna. After the narrow
  filter they are milliseconds long and cannot be cut out cleanly.
  Blanking at 192 kHz or 768 kHz, before the last filter, removes them
  while they are short, and only the FPGA can do that. A short delay
  line, a level detector, a gate: about 400 logic elements, 5 kbit. It
  sits in the main receive path, so with it off the output must be bit
  for bit as before.
