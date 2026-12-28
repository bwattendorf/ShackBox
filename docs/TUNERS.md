# Antenna tuners

MENU > DIGITAL > TUNER. **TUNE is still locked in every build**
(`TUNER_BENCH_OPEN` 0): the change to the transmit safeguards in
docs/TUNER_ATU10.md section 6 needs its safety review and a bench check.

All of these work on one thing, a steady carrier of 1 to 3 W and the SWR the
radio reads; no control cable. **Leave the radio's [TUNER] jack empty.**

| TUNER key | Tuner | Starts | Power | Read in |
|---|---|---|---|---|
| ATU-10 | ATU-10 (N7DDC and NG firmware) | its button, or by itself | 1 W or more, 2 to 5 W advised | docs/TUNER_ATU10.md |
| T1 | Elecraft T1 | **its button first**: hold TUNE until the green light flashes, a carrier within 3 s | 0.5 W or more, 2 to 5 W advised | its owner's manual, read 2026-12-28 |
| Z-100+ | LDG Z-100Plus | its button, or by itself | 0.1 W or more | dealers' descriptions only; its manual was not found |
| OTHER | another automatic tuner that tunes on a carrier | its button, or by itself | not known: check that 1 to 3 W is enough | - |
| BY HAND | a tuner with knobs | your hand | - | - |

OTHER and Z-100+ behave as the ATU-10's. BY HAND ends when the SWR stands at
1.5 or under for 3 s, by any key or touch, or after 19 s like every tune.
None has been tried with ShackBox.

## Not possible yet: tuners worked through the [TUNER] jack

Icom AH-705 (a data link) and mAT-705Plus (its manual: started from the
radio's [TUNER] key through a control cable). Which of the radio's pins reach
that jack, and what goes over it, has not been traced: a scope on the jack
with stock firmware is needed first (docs/TUNER_AH705_RESEARCH.md). Tuners that
expect an Icom AH-4 cable are the same case, unless they also start by their
own button (then OTHER).
