# ISB transmit: what it would take

RC1 job 20 research (branch `cloud/rc1-20-research`, 2026-12-26). No code.
Facts from ShackBox's own firmware and library docs. Nothing here keys a
radio; ISB transmit, if built, is a new transmit path for the laptop +
Bruce and goes through `tx_guard`.

## The short answer

ISB (independent sideband) transmit is **feasible but not small, and it is
off-limits to a cloud session** because it keys the radio. It needs two
things ShackBox does not have on the transmit side today:

1. **Two independent audio sources** at once (one for the upper sideband,
   one for the lower), each with its own level and its own microphone/line
   choice; and
2. the library modulator that already exists (`crates/sideband`'s
   `Tx` in `Mode::Isb`, each side at half level) wired into the firmware's
   SSB/IQ transmit path, with `tx_guard` counting the emission **both sides**
   of the carrier (≈2× SSB's bandwidth), exactly as DSB-SC transmit already
   does for one audio source.

ISB receive is **built and shipping** (a choice inside SSB on the QUICK
menu, `firmware/docs/DSB_ISB.md`); ISB transmit is **deliberately refused
today** — every keying in LSB/USB is blocked while ISB is chosen
(`TXG_RX_ONLY`, "mode is receive only (ISB)"). This document is the plan to
turn that refusal into a transmitter, for a future laptop session.

## Where ISB transmit already stands

- **Library (done, PC-tested):** `crates/sideband` (`docs/cloud/dsb-isb.md`)
  has `Tx` with `Mode::Isb` — two audio channels, each at half level so the
  sum stays in range; ISB transmit then receive gives each channel back at
  −6.02 dB with crosstalk −114 dB or better; 99 % occupied bandwidth 5408 Hz
  (≈2.2× a 2455 Hz USB signal). It "computes samples and keys nothing" and
  says so in its own docs: any use sits behind the transmit switch, the
  power cap, the SWR trip and the watchdog, and is bench-checked first.
- **Firmware receive (shipping):** `firmware/docs/DSB_ISB.md`. ISB is a
  choice inside SSB; the SHARC demodulates with `src/dsp/isb.c` (SSB's
  Weaver demodulator twice, one per side); the ARM only sends the 22-word
  codes (`31` both, `32` upper, `33` lower).
- **Firmware transmit (refused):** `firmware/docs/DSB_ISB.md`, "ISB: not
  offered." While ISB is chosen every keying is refused (`TXG_RX_ONLY`); the
  SHARC's transmitter makes nothing in the ISB mode codes (`src/dsp/tx.c`
  `default:`). The doc states plainly: "ISB transmit would need two audio
  sources and its own bench test."
- **DSB-SC transmit (shipping, the near relative):** `firmware/docs/DSB_ISB.md`
  "Transmit". DSB already transmits one audio source as two equal sidebands
  of a suppressed carrier (mode code `0x30`, USB's modulator, real part as I
  with Q = 0), with `tx_guard` counting the emission ±3 kHz both sides and
  refusing data modes ("DSB: voice only"). ISB transmit is DSB's transmit
  plus a second, independent audio channel and the full Weaver modulator for
  each side instead of a single real IF.

So the modulator maths is done and tested; what is missing is the firmware
transmit plumbing for **two sources at once** and the `tx_guard` emission
accounting, plus a bench test.

## What ISB transmit needs (the plan, not built)

1. **Two audio sources.** SSB/DSB transmit take one source (`tx_frame()`:
   the microphone, the USB codec or the ARM's sound, chosen by the 7B word,
   `firmware/docs/SHARC_RX.md` "Transmit monitor" describes that source).
   ISB needs two at once, with a choice of what feeds each side (mic + a line
   or USB input; or two tones for the bench; or, at the limit, both from one
   mic, which is just DSB and pointless). This is the real new work: the
   firmware's transmit audio path, the mic/codec routing and the levels are
   all single-source today. **This belongs on the laptop** (it touches the
   DSP transmit chain and the codec setup).
2. **The modulator on the SHARC.** Add ISB transmit mode codes to
   `src/dsp/tx.c`: run `crates/sideband`'s ISB `Tx` (two Weaver modulators
   sharing one oscillator, each side at half level), summed to the transmit
   IF. The receive side already has `isb.c`; the transmit side is its
   mirror. Measure the SHARC's spare cycles (`dsp st`, `DB000021`) —
   transmit ISB is roughly DSB's cost plus a second Weaver chain.
3. **`tx_guard` emission accounting.** Like DSB's `tx_guard_set_dsb`: the
   emission is counted **both sides** of the carrier (ISB occupies ~300 Hz
   to ~3 kHz on each side, so about −3 kHz…+3 kHz), refused within that of a
   band edge on every band, on HF as for SSB and on 6 m and up where USB
   alone would go. Data modes refused in ISB (as DSB does): the two sides
   carry independent audio, not a data waveform. Everything else — the
   Transmit switch, Max TX Power, the SWR trip, the watchdog, the region
   plans — unchanged. **Do not touch `tx_guard.c`'s existing rules**; add ISB
   the way DSB was added, with `tools/test_tx_paths.py` passing with its
   meaning unchanged.
4. **Turn off the refusal.** Today `TXG_RX_ONLY` blocks ISB keying. That
   stays until all of the above is built and bench-checked; then ISB keying
   is allowed under the new emission rule, still bench-locked
   (a `GEN_TX_BENCH_…` flag) until Bruce's bench check.

## What it is good for, and the honest caveats

- **Use.** ISB is used by some utility and broadcast feeders to carry two
  programmes on one carrier; a few amateurs experiment with it. It is a
  niche transmit mode. The strong case is symmetry with the shipping ISB
  receive, and the stereo/two-source audio work would also help DSB and any
  future dual-audio feature.
- **Bandwidth.** ISB occupies about **twice** an SSB signal (measured
  ~5.4 kHz vs ~2.45 kHz, `docs/cloud/dsb-isb.md`). On a crowded band that is
  antisocial; the `tx_guard` band-edge rule already keeps the whole emission
  inside the band, but courtesy is the operator's.
- **The test FPGA's sideband question does not apply the same way.** DSB's
  transmit IF is real (I only, Q = 0), so the opposite-sideband issue does
  not touch it (`DSB_ISB.md` "Transmit"). ISB's IF is complex (two real
  sidebands placed by the Weaver modulator), so the transmit IF's spectrum
  inversion and the FPGA's I/Q pairing **do** matter — the same check the
  release FPGA (`32ef3025…`) already passed for SSB/DV applies, and ISB must
  be re-checked on the bench (a tone in one side, look for its image in the
  other).

## The bench check this would need (laptop + Bruce, when built)

Modelled on DSB's (`firmware/docs/DSB_ISB.md` "Bench check"): 1 % (or the
agreed power), dummy load, the tinySA through the 50 dB attenuator, RBW
200 Hz. A tone into the upper side only: one line at carrier +tone, the
lower side at least ~30–40 dB down, the carrier at least 40 dB down; then a
different tone into each side at once, both present, crosstalk low; then
speech into each side, the −26 dB width ~5.4 kHz; nothing beyond the band
edges above −40 dBc. SWR trip, watchdog and the Transmit switch all exercised.

## Recommendation

Leave ISB **receive-only in rc.1** (as it ships). ISB transmit is a good
beta.4 item **once the two-source transmit audio path exists** — which is
itself worth building for the stereo/dual-audio work — and it is a laptop +
Bruce job because it keys the radio and changes the DSP transmit chain. The
library and the `tx_guard` pattern (from DSB) are both ready, so the design
risk is low; the work is firmware plumbing and a bench test, not new theory.

## Sources

- ShackBox: `firmware/docs/DSB_ISB.md` (ISB receive shipping, ISB transmit
  refused, DSB-SC transmit as the pattern, `tx_guard_set_dsb`),
  `docs/cloud/dsb-isb.md` (`crates/sideband` ISB `Tx`, the measured
  numbers), `firmware/docs/SHARC_RX.md` (the single transmit audio source,
  the 7B word), `src/dsp/tx.c`, `src/dsp/isb.c`,
  `drivers/tx_guard.h`/`tx_guard.c`, `tools/test_tx_paths.py`.
