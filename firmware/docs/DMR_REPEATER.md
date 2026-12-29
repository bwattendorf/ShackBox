# DMR through a repeater

Status: **started, not usable.** The radio still refuses DMR on a repeater
channel (#166). That refusal stays until every step below is done.

Sources: ETSI TS 102 361-1 V2.5.1 and TS 102 361-2 V2.4.1 (2017-10), the text
only. No other project's repeater code was read.

## Steps

1. **DONE, PC-tested, not called by the radio:** `src/modes/dmr_rpt.c`: the
   wake-up burst (BS_Dwn_Act), the slot clock from the CACH, and whether we
   may send. Test: `test_dmr_rpt`.
2. The carrier off between our bursts: the ARM marks the samples outside the
   burst, the SHARC ramps (`dsp/armlink.c`, `dsp/tx.c`). The mask is 361-1
   figure 10.3: 27.5 ms on, 1.5 ms ramps, at most -57 dBm outside.
3. The delays, measured on the bench: antenna to `dmr_rpt_burst()`, and sample
   written to antenna. `dmr_rpt_slot()` gives the time at the antenna; both
   delays must be taken off.
4. `drivers/radio.c`: receive, wake-up, receive, send, in one key-up; every
   burst asks `tx_guard`; one over counts as one for the time-out timer.
5. Screen: REPEATER on or off, timeslot, the reason for a refusal.
6. Transmit review, then the bench, then one over on a repeater whose owner
   agreed.

## Chosen

- "Polite to all": a slot in use, another colour code or a signal that is not
  DMR is never sent over, and no wake-up is sent over it either.
- Two wake-ups at most (N_Wakeup, the suggested value), 360 ms after each.
- While we send, the clock is held: the radio cannot hear the repeater then.

## Open

- What the wake-up's BS address must be. The standard gives no value and says
  a repeater may check it. To be tried with the repeater's owner.
- How long the clock may be held: the radio's clock error times the over's
  length must stay well inside the 1 ms the standard allows for everything.

## Bench (dummy load, 1 %, Bruce at the radio)

- tinySA in zero span through the 50 dB / 50 W attenuator: on 27.5 ms, off in
  the other slot, the ramps inside the mask.
- Transmit OFF or PTT up in the middle of an over: RF ends at once.
- No repeater: two short bursts, then nothing.
- The slot's place against a real repeater signal, received only.
