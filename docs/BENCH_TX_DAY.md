# Transmit bench: every mode once, 1 %, into the attenuator

For the evening of 2026-12-30. The radio goes through the 50 dB / 50 W
attenuator to the tinySA. **No antenna. Max TX Power (DC) 1 %. Never the radio
straight into the tinySA.** Keep a hand near the radio's power key; `tx off` on
the console, or letting go of the PTT, ends any transmission.

A program's SEND key needs a finger on the radio, so Bruce presses and the PC
watches (`bench/txday.py`): level, width, length, SWR, and that it goes off.

## Before

1. tinySA: off, wait, on. Then `sat.py` must answer.
2. Attenuator in line, both ends tight.
3. Transmit ON, Max TX Power (DC) 1 %, DUP simplex.
4. One plain 3 s FM carrier on 145.500: about -27.5 dBm. Anything else: stop.

## The order

| Part | Modes | Longest key-up |
|---|---|---|
| A, D-STAR | voice memory in FM, voice memory in D-STAR, auto reply (needs a D-STAR call to us), picture, picture with voice, D-PRS | 24 s; pictures 2 to 3 min |
| B, the radio's own pages | FT8, FT4, JT65, WSPR, DTMF, APRS, BBS | 14 s; JT65 50 s; WSPR 111 s |
| C, card apps | PSK, RTTY, HELL, OLIVIA, SSTV, JS8, ARDOP, XARA, FREEDV | 31 s; SSTV 2 min |
| D, still locked | satellite uplink, sideband-independent (ISB) from the PC's sound, DMR through a repeater: the two wake-up bursts and the slot's timing | bursts |

## A mode passes when

- one press gives one transmission, of the length it should have;
- it is no wider at -26 dB than the script's limit, SWR below 2;
- it goes off by itself, and STOP and Transmit OFF end it at once;
- the log has no hole and no "held up".

A pass says the signal is clean. It does not say another radio can read it: that
needs a second receiver, and is noted apart for each mode.

## Opened after it

- D-STAR pictures (`DV_SEND_BENCH_PIC`) and D-PRS (`DPRS_TX_BENCHED`): when part A passes.
- DMR through a repeater (`DMR_RPT_TX_BENCHED`): only when every point of
  firmware/docs/DMR_REPEATER.md "Bench" passed. A burst in the wrong slot covers
  another person's call, so nothing less will do (#166).
