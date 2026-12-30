# fixed3: transmit review (2026-12-29)

fixed3 is fixed2 with one file changed, `rtl/fp_freq.sv`: the receiver of the
frequency word from the sub-CPU (ShackBox issue #162). The transmitter has its
own copy of it. **Result: no fault found in the change. Not yet transmitted on
a radio: the bench list below comes first.**

## What the fault does in transmit

The sub-CPU sends its word again at every key-up and unkey, even when it has
not changed (SUBCPU.md 5.2). With fixed2, or VA3BPF's original, a spike on
FP_CLK or FP_STB during such a word puts the transmitter on a wrong frequency
for that transmission. In simulation with spikes and noise on the lines, 60
key-ups moved fixed2's step 487 times and fixed3's never
(`key_up_words_never_move_the_transmitter`). That is a stress test, not how
often it happens on a radio: there, retuning in receive went wrong about 1 time
in 130 on VHF and 1 in 540 on 70 cm.

## What was checked

| Question | Answer |
|---|---|
| Can a good word be refused? | No. It is refused if its top 6 bits are not 0; the highest word is 25 162 000 + 999 999 Hz (plus an RIT offset we do not use), under 2^26 |
| Where is the transmitter after a refused word? | Where it was. At a key-up on the receive frequency that is the right frequency |
| And with split, duplex, dTX or RIT? | The word goes out once at the retune and again at the key-up. Only if both were refused would it send on the receive frequency |
| Is the strobe long enough? | Yes: 0.1 ms or more, 93 ns needed. A clock half is 250 ns |
| Does the same word again disturb a transmission? | No: the step does not change for a clock |
| Anything else changed? | No: the pins are fixed2's, and the timing is met (worst 0.635 ns, fixed2 0.649) |

What stays possible: a spike longer than 93 ns within a word (one more bit). In
receive, 0 wrong of 2,451 retunes. The ARM can not read the FPGA's frequency
back, so it can not refuse a key-up for it.

## Bench, before a release (dummy load, 1 %, Transmit ON by the operator)

1. FORL and the frequency on 160, 40, 20, 10, 2 m and 70 cm, fixed2 then fixed3:
   the same.
2. 50 short key-ups on 146.520 and 50 on 432.100, a second receiver listening:
   the carrier there every time.
3. Split on 2 m: the transmit frequency each time, the receiver back after it.
4. 1 % first, then 10 % and 50 % for a few seconds each on 2 m: the radio's own
   RF on the lines is the one thing a simulation can not show.
