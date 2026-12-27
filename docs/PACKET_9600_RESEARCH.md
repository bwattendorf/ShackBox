# 9600-baud packet: does the radio's receive path pass it?

RC1 job 20 research (branch `cloud/rc1-20-research`, 2026-12-26). No code.
Facts from ShackBox's own firmware docs and from published descriptions of
the 9600-baud packet mode; no GPL source was read.

## The short answer

**Receive: yes, at the symbol rate, with one caveat about channel width.**
The receive feed ShackBox already gives its digital-voice modes — the flat
FM discriminator, 24 kHz, no de-emphasis and no 3 kHz audio filter — is the
right feed for 9600-baud direct-FSK ("G3RUH / K9NG") packet. The 24 kHz
rate is comfortable (2.5 samples a bit, and the decoder takes 24 kHz and
up). What is **marginal** is the channel: ShackBox's digital receive path is
**12.5 kHz wide** (`src/dsp/armlink.c`, a low-pass at ±6.25 kHz before the
discriminator). A full-deviation 9600 signal spreads to about ±7 kHz, so the
12.5 kHz channel clips its skirts. This is the **same limit AIS already hits**
(`firmware/docs/AIS.md`, "The channel is too narrow"): strong, near stations
will decode; weak or distant ones will not. Robust 9600 copy needs a wider
channel on the digital receive path (SHARC work, see below), or the
Open705 FPGA's wide I/Q stream when it exists.

**Transmit: no path today, and out of scope for this job.** 9600 packet is
sent as **flat (pre-emphasis-free) baseband FSK into the modulator**, not as
Bell-202 AFSK audio. ShackBox's FM transmit chain applies the ordinary
voice/APRS deviation shaping; there is no flat 9600 modulation path. Any
9600 transmit would be a new transmit path and go to the laptop + Bruce for
the safety review, through `tx_guard`, bench-locked. This job builds
nothing that keys.

## What 9600 packet is (published facts)

- **Modulation.** 9600-baud amateur packet is **direct FSK**: the data,
  scrambled and filtered to a flat baseband, modulates the transmitter's
  frequency directly; the receiver taps the **discriminator** (not the
  speaker audio). This is the "9600 baud modem" described by James Miller
  G3RUH (1988, "9600 Baud Packet Radio Modem Design", and the TAPR/ARRL
  packet literature) and Steve Goode K9NG before it. The de-facto on-air
  standard is G3RUH-compatible.
- **Baseband.** NRZI data at 9600 bit/s through a self-synchronising
  scrambler (the polynomial `x^17 + x^12 + 1`), then a raised-cosine-ish
  low-pass. The occupied baseband runs from near-DC to roughly 4.8 kHz
  (half the bit rate) with energy to about 7 kHz before filtering. DC
  content is why plain audio (AFSK through the mic/speaker, AC-coupled and
  de-emphasised) cannot carry it — it must be the flat discriminator both
  ends.
- **Framing.** The same AX.25 HDLC frames as 1200-baud packet: flags
  `0x7E`, bit stuffing, FCS (ISO/IEC 3309), NRZI. ShackBox already has the
  AX.25 side (`crates/ax25`, the APRS/BBS link). Only the modem (scramble +
  symbol sync + slicer) is new.
- **Channel.** On air a 9600 signal needs about a 15–16 kHz channel
  (±3 kHz peak deviation plus the baseband). It is normally run on 25 kHz
  "wide" FM channels; it does not fit a 12.5 kHz channel cleanly.

## What ShackBox already gives a decoder (firmware facts)

From `firmware/docs/ic705/DSP.md` ("The digital modes on the ARM") and
`firmware/docs/POCSAG.md`:

- The SHARC sends the ARM **the channel's FM discriminator, 5 units a Hz,
  low-passed and decimated to 24 kHz**, one word `1D` a sample in SSIF3's
  slot 0, when a digital-mode page asks for it (`src/dsp/armlink.c`). This
  is **flat** — no FM de-emphasis, no 3 kHz audio filter — which is exactly
  what a discriminator-fed modem needs (`POCSAG.md`: "without FM's
  de-emphasis and 3 kHz audio filter, which would smear the data").
- The channel is **12.5 kHz wide** (NXDN48 uses 6.25). The rate word is
  `73 rr mm tt` (`73020602`), the ARM's choice; 24 kHz is whole samples a
  symbol across the modes.
- This feed needs ShackBox's `DSPPROG.BIN` on the card (the same program
  that serves DMR/P25/NXDN/AIS/POCSAG); with stock's program a digital page
  cannot tune.

So the plumbing a 9600 modem needs — a flat, wide-ish discriminator at a
usable rate, reached by opening a receive-only page — **already exists** and
already carries AIS (9600 GMSK) and POCSAG. A 9600-packet decoder is the
same class of work as those two: **SHARC/ARM only, no FPGA work**, confirmed
by `firmware/docs/fpga/SHACKBOX.md`: "One ACARS, VDL2, POCSAG or 9600 packet
channel fits in the 48 kHz I/Q the main receiver already sends … Those
decoders need no FPGA work at all, only SHARC and ARM work."

## The channel-width caveat, measured against AIS

`firmware/docs/AIS.md` records the limit plainly for 9600 GMSK: the
±6.25 kHz low-pass "cuts into an AIS signal (its energy reaches about
±7 kHz), so at best strong, near ships will decode. Full performance needs
DSP work: a 25 kHz channel on the digital receive path. The discriminator's
*rate* is fine." 9600-baud FSK packet is the same picture: the bits survive
at 24 kHz; the skirts are clipped at 12.5 kHz.

Three ways to a wider channel, in order of effort (none in this job):

1. **Widen the digital receive low-pass in the SHARC** for a packet/AIS
   page: change `armlink.c`'s ±6.25 kHz low-pass to ~±8 kHz (a ~16 kHz
   channel) when the page asks. Cheapest; needs the SHARC's spare cycles
   checked (`dsp st`, `DB000021`) and must not widen the voice/DV channel.
2. **The main receiver's 48 kHz I/Q** (`SHACKBOX.md`: 36 kHz of it flat) —
   already enough for one 9600 channel — demodulated on the SHARC or passed
   to the ARM. More work, and it is the route AIS/ACARS/VDL2 would share.
3. **The Open705 FPGA's wide I/Q stream** (96 kHz, 16-bit I/Q, flat to
   ~40 kHz, `SHACKBOX.md`): overkill for one channel, the route for several
   channels or a skimmer. Not built; VA3BPF owns the FPGA.

## A 9600 receive decoder: what it would take (not built here)

For a future builder, the receive-only shape, mirroring AIS and POCSAG:

- A `crates/packet9600` (or extend the AX.25/modem crate): take the flat
  24 kHz discriminator, DC-block, matched/low-pass filter, **de-scramble**
  (`x^17 + x^12 + 1`), recover symbol timing (a Gardner/early-late loop at
  9600 sym/s over 24 kHz = 2.5 samples/symbol — a short interpolating
  resampler to an integer samples-per-symbol helps), slice to NRZI bits,
  then hand the bitstream to the existing `crates/ax25` HDLC/FCS decoder.
  `no_std`, allocation-free, host tests on synthetic bursts built from the
  G3RUH description (never from GPL source).
- A firmware receive-only page like POCSAG/AIS: open it, put the radio on
  the digital receive path, show decoded AX.25 frames, EXIT restores the
  frequency/mode and re-allows transmit. Receive only — every keying
  refused while open, as POCSAG and AIS already do.
- No settings bytes needed for the decoder itself (a typed channel could be
  a card file, as the scanner does).

## What must be seen on the radio

- A real 9600-baud packet source (a TNC or a KISS modem keying a second
  radio) on a 25 kHz FM channel, into the digital receive path: does the
  12.5 kHz channel copy a strong local signal at all, and how far does it
  fall off with distance (the AIS answer suggests "strong only").
- The SHARC's spare time with a wider low-pass (`dsp st`), before widening
  the channel.
- The discriminator's polarity and scale on a real 9600 signal (the DV
  modes work at 5 units a Hz; a scrambled FSK eye may need a different
  slice level).

## Sources

- James Miller G3RUH, "9600 Baud Packet Radio Modem Design" (1988), and the
  TAPR/ARRL packet literature on the G3RUH/K9NG 9600 modem (scrambler
  `x^17 + x^12 + 1`, direct FSK, discriminator tap). Published descriptions
  only; no GPL modem source read.
- AX.25 v2.2 (HDLC framing, bit stuffing, FCS per ISO/IEC 3309) — already
  cited in `docs/PROVENANCE.md` for `crates/ax25`.
- ShackBox firmware: `firmware/docs/ic705/DSP.md` ("The digital modes on
  the ARM"), `firmware/docs/POCSAG.md`, `firmware/docs/AIS.md`,
  `firmware/docs/fpga/SHACKBOX.md`, `src/dsp/armlink.c` (the ±6.25 kHz
  low-pass, the `1D` word, the `73` rate word).
