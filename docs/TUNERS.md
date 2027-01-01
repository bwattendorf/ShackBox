# Antenna tuners

MENU > TOOLS > TUNER. **TUNE is still locked in every build**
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

## The page: TEST and SETUP

PC-tested, radio check pending (2027-01-01).

**TEST**, the upper part, reads and never keys. An SWR bar (marks 1, 1.5, 2,
3, 5, 10; green up to 1.5, amber up to 3, red above: the sequence's own
"good" and "still over 3:1") and a power bar (0 to 10 W), each with its
figure, are live whenever the radio transmits, whoever keyed it: TUNE's
carrier, or the operator's own PTT, key or another page (the page then says
TX). They are the readings that the main screen's meter and METER show
(`radio_tx_po_mw`, `radio_tx_gamma`, `radio_tx_swr_x10`). With too little
forward power (under `TX_GUARD_FORL_MIN`), or on a band with no SWR
calibration, there is no SWR figure. Receiving, the bars are dark.

Under the bars: BEFORE, AFTER, BEST and TIME LEFT. BEST is the lowest SWR of
the key-down that two readings in a row reached, with a mark on the bar. For
TUNE's carrier BEFORE and AFTER are the sequence's own; for any other
key-down they are its first reading and, once it has let go, its last. They
stay until the next key-down. TIME LEFT counts while TUNE's carrier runs.

So an antenna, or a BY HAND tuner, can be checked on the operator's own
carrier while TUNE is locked. Nothing of the safeguards is changed for that:
on one's own carrier the SWR protection holds as always (over 3:1 the drive
folds back, over 5:1 the transmitter is cut: docs/TX_SAFETY.md).

**SETUP**, the lower part: a line on how the chosen tuner is started, and
the keys TUNER (the table above) and POWER (the tune power, 1 to 3 W, for
TUNE's carrier only).

**TUNE** is drawn locked ("TX LOCKED"); a press says "TX locked: bench check
first. Nothing was sent."

To look at on the radio (none of it done yet):

- the bars and figures against METER and the main screen's meter, on the
  operator's own carrier into a dummy load and into a known mismatch;
- how fast they follow, and that a reading at key-down or at key-up is not
  taken for BEFORE, AFTER or BEST;
- the SWR figure with very little power, and on a band with no SWR
  calibration ("--" is expected);
- a press on TUNE: "TX LOCKED" on the key, "Not sent" on the page, nothing
  on a power meter;
- the colours and the scale's small figures on the real panel, in each
  theme; the Japanese texts (a machine draft) in the radio's font.

## Not possible yet: tuners worked through the [TUNER] jack

Icom AH-705 (a data link) and mAT-705Plus (its manual: started from the
radio's [TUNER] key through a control cable). Which of the radio's pins reach
that jack, and what goes over it, has not been traced: a scope on the jack
with stock firmware is needed first (docs/TUNER_AH705_RESEARCH.md). Tuners that
expect an Icom AH-4 cable are the same case, unless they also start by their
own button (then OTHER).
