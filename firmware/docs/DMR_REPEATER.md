# DMR through a repeater

Status: **built, PC-tested, locked.** Nothing of it has been on the air or on
a radio. The radio still refuses DMR on a repeater channel (#166), and does so
until the bench below has passed (`DMR_RPT_TX_BENCHED`, `src/modes/dmr_rptx.h`).

Sources: ETSI TS 102 361-1 V2.5.1 and TS 102 361-2 V2.4.1 (2017-10), the text
only. No other project's repeater code was read.

## Steps

1. **PC-tested:** `src/modes/dmr_rpt.c`: the wake-up burst (BS_Dwn_Act), the
   slot clock from the CACH, and whether we may send. Test: `test_dmr_rpt`.
2. **PC-tested:** the carrier off between our bursts. The ARM marks each sample
   (`LINK_PLAY_ON`), the SHARC ramps in 1 ms (`dsp/tx.c`, the word
   `74 00 02 00`). From the key-up on the carrier is off until a mark says on; a
   missing sample is off. Test: `test_dv_gate`. The mask is 361-1 figure 10.3:
   27.5 ms on, ramps of at most 1.5 ms, at most -57 dBm outside.
3. **Code there, the number is an estimate:** both delays (antenna to a receive
   word, a transmit word to the antenna) are one figure, `DMR_RPTX_DELAY`, 245
   samples at 24 kHz (10.2 ms). The bench must measure it.
4. **PC-tested:** one press: listen, wake the repeater, read its slots, send
   (`modes/dmr_rptx.c`, `drivers/radio.c` `rpt_step`). `tx_guard` is asked at
   each key-up, the wake-up's too. Test: `test_dmr_rptx`, a whole over against
   a made-up repeater, looked at sample by sample.
5. **Done:** the reason for a refusal on the screen. The timeslot is SET >
   DV Modes, the colour code the channel's or the page's.
6. **Open:** the bench, then one over on a repeater whose owner agreed.

An older `DSPPROG.BIN` does not know the gated carrier. The radio asks the DSP
at each press, and refuses if it does not answer.

## Chosen

- "Polite to all": a slot in use, another colour code or a signal that is not
  DMR is never sent over, and no wake-up is sent over it either.
- Two wake-ups at most (N_Wakeup, the suggested value), 360 ms after each.
- While we send, the clock is held: the radio cannot hear the repeater then. An
  over ends at 3 minutes: at 2.5 ppm between the two clocks that is 0.45 ms.
- If the samples' clock jumps by more than 0.25 ms, not one burst more is sent.
- Busy Lockout and a channel's "color code free" rule do not apply here: the
  repeater's own signal is always there. The slot's own state decides. A
  receive-only channel, the band limits and Transmit OFF apply as ever.

## Open

- What the wake-up's BS address must be. The standard gives no value and says
  a repeater may check it. FFFFFFh ("all") is sent for now. To be tried with the repeater's owner.

## Bench (dummy load, 1 %, Bruce at the radio)

USB console: `dmrrpt` shows the state, `dmrrpt unlock` opens it until the next
restart, `dmrrpt delay N` sets the delay in samples.

1. tinySA in zero span through the 50 dB / 50 W attenuator: 27.5 ms on, off in
   the other slot, the ramps inside the mask, below -57 dBm in between.
2. Transmit OFF, or the PTT let go, in the middle of an over: RF ends at once,
   or after the terminator.
3. No repeater: two short bursts, then nothing, and "no answer".
4. The delay: the receive half and the transmit half, each against one marker,
   then `DMR_RPTX_DELAY` set to their sum.
5. The ALC and the SWR reading with bursts: the power must not climb from burst
   to burst.
6. The slot's place against a real repeater's signal, received only.
