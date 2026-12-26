# HF transmit: CW keying, SSB transmit audio, RTTY

**Status: built and host-tested only. Nothing here has been run on a radio
or on the air.** Every piece is behind the existing transmit safety
(`drivers/tx_guard.h`, `docs/TX_WATCHDOG.md`, shackbox-modes
`docs/TX_SAFETY.md`):

- **SET > Function > Transmit** is OFF until the operator turns it on
  (then kept as left; each feature below still needs a touch after every
  start); while it is OFF nothing below keys (each entry point refuses
  first, and the radio task refuses and cuts again).
- **Max TX Power** is 100 % by default (a saved value is kept); the drive
  DAC never goes above its point on the radio's calibrated table, whatever
  the mode.
- The SWR fold-back (3:1) and trip (5:1, latched), the PA protection, the
  time-out timer, each source's key-down limit, the heartbeat watchdog and
  the automatic-transmit watchdog all hold.

The bench checks at the end must pass, at 1 % into a dummy load, before
any of this goes near an antenna.

## 1. CW keyed per element

Before this, CW and CW-R sent a steady carrier for as long as the
transmitter was keyed: nothing turned it on and off per element.

### How it works

```
 cw_key_send(text, wpm, mode)            any task (a page, kmem_send)
   Transmit OFF? -> TXG_TX_OFF, nothing queued or asked
   not CW / CW-R? -> TXG_NO_MODE
   the text into the library's keyer (idle: nobody else is using it),
   radio_tx_ask(30, TXG_SRC_CW)
 radio.c tx_poll (radio task, every ~10 ms)
   takes the text with the request (keyed or refused: never later;
   anyone else's request first drops it)
   tx_guard_may_key(TXG_SRC_CW ...)     every check, as for any source
   71C00000 (the SHARC's CW gate on), tx_on()
   each poll: sbx_cw_tick() up to now + 60 ms, the key line as runs:
     71 0K dddd   (K key down, dddd ms)  -> the SHARC's queue
   held while sbx_cw_ptt() (text going, hang 200 ms) and the last
   element has played; a key down > 1.5 s cuts it
   tx_off(), then 71800000 (gate off: CW is a steady carrier again)
 dsp/cwkey.c + dsp/tx.c (SHARC, every 48 kHz sample)
   the queue played at 48 samples a ms; empty = key UP
   the carrier on and off with the 5 ms raised-cosine ramp (RAMP_N)
```

- **Timing** is the keyer's to the sample: the radio task runs in bursts,
  but the SHARC plays the runs at 48 samples a ms. Host-measured
  (`tests/test_cw_key.c`), "PARIS PARIS" at 5, 10, 13, 18, 20, 25, 30, 35
  and 40 WPM, and with the radio task's polls up to 40 ms late: every mark
  1 or 3 units and every gap 1, 3 or 7 units within the keyer's 1 ms, 28
  marks, no underrun.
- **Semi break-in**: the transmitter (T/R, the PA's bias) is held by the
  keyer's PTT line (text going out, then the library's 200 ms of hang)
  and until the last element has played and ramped down. The carrier
  follows the key alone.
- **Ramp**: the same 5 ms raised cosine as every mode, on each element's
  edges (host: within 1e-4 of 0.5 - 0.5 cos(pi n / 240)).
- **Level**: CW's own (`FM_LEVEL`, 0.25 of full scale, into the radio's
  ALC as before); the power is the drive DAC's, held under Max TX Power.
- **Stuck key**, three ways: the ARM cuts a key-down longer than 1.5 s (no
  element is that long: a 5 WPM dash is 720 ms) and ends the transmission;
  the SHARC cuts one on its own count and drops later runs until the next
  gate word; and if the ARM stops sending, the SHARC's queue runs dry within
  60 ms and the key goes up (then the heartbeat watchdog takes the
  transmitter off). `TXG_SRC_CW`'s key-down limit (60 s) ends any CW
  transmission.
- **Not changed**: the mic PTT and console `tx on` in CW still give a steady
  carrier (the gate is off for them), for power measurements.

### What starts it

`cw_key_send()` is the one entry point; in int14 the keyer memories'
`kmem_send()` (MENU > DIGITAL > KEYER's SEND) calls it, after its own
Transmit OFF check, and nothing else does (tools/test_tx_paths.py). int13 has 3.5 KB of RAM above the 32 KB floor and this piece
takes 3.5 KB of it (the library's keyer 2.3 KB), so a console command
(`tx cw WPM WORD`, about 220 bytes, USB only) did not fit. The keyer memories'
`kmem_send()` calls `cw_key_send(text, KEY SPEED, radio.mode)` in place of
the `tx_guard_feature("CW keyer")` refusal it had; no console command keys CW.

### Words and readings for the bench

| Word | Meaning |
|---|---|
| `71C00000` | gate on: CW keyed by the queue (sent by radio.c before key-up) |
| `71800000` | gate off: CW steady again (after key-down) |
| `710Kdddd` | a run: K = 1 key down, dddd ms |
| `DB000073` | status: underruns (bits 7..0), overflows (15..8), stuck keys cut (23..16), `+ 0x40000000`; all 0 on a good run |

### Left out, and why

- **A CW page and the paddle/straight-key jack**: no page sends CW on this
  branch (the keyer memories' page is on `keyer-mem-page`); the KEY jack's
  input is not decoded yet (which pin, and its levels, must be found on the
  board).
- **Full break-in (QSK)**: the T/R relays' timing on HF is stock's 10 ms
  sequence; switching per element needs bench measurement of the relays.
  Checked again 2026-12-23 (#122): VA3BPF's docs (docs/ic705/DSP.md) show
  the HF path switched by latching relays pulsed through 74HC4094 on the
  PA unit, and stock's key-up (docs/TX_SAFETY.md 1.9) takes about 35 ms
  with a ~10 ms set-coil pulse; nothing shows a solid-state T/R switch. So
  full break-in stays not offered: only semi break-in (BK-IN with its
  delay) keys CW from the paddle.
- **TXG_SRC_CW's watchdog rules** are the ones already in `tx_guard_rules`
  (60 s key-down, 5 sends without an operator touch, 12 an hour, 60 s
  between key-ups). They suit a beacon or memory; for a keyboard contact the
  60 s gap is long. Bruce decides whether operator-started CW gets its own
  source.

## Bench checklist (every piece)

Set-up, every time:

1. 50-ohm dummy load rated 10 W or more on the antenna jack, through an
   inline wattmeter that covers HF.
2. The SDR through **50 dB of attenuation** in total (a tap or coupler and
   pads), so its front end is never overloaded; check its level on a known
   carrier first.
3. SET > Function > **Max TX Power 1 %**; Transmit ON only for the test,
   OFF again after.
4. Short key-ups (a few seconds); the log (`log`) open on the USB console.
5. First check that 1 % gives a low, steady output on the wattmeter (some
   radios have a minimum power floor); stop if it does not.

### CW (`cw-key`)

- [ ] 7.030 MHz CW, 20 WPM, "PARIS" from a keyer memory (MENU >
      DIGITAL > KEYER, SEND): the SDR's waterfall shows
      clean elements; count them (14 marks).
- [ ] Element lengths on the SDR's audio or IQ recording: a dot 60 ms at
      20 WPM, within a ms or two.
- [ ] **Keying clicks**: the SDR's spectrum at 10 Hz RBW around the
      carrier while keying: the sidebands should fall off quickly (5 ms
      raised cosine: about 200 Hz -6 dB bandwidth at 20 WPM, nothing
      above the noise a few hundred Hz out). Compare a steady carrier
      (mic PTT in CW) with the keyed one.
- [ ] Repeat at 5 and 40 WPM.
- [ ] `dsp w DB000073` after each send, then the status: must read
      `40000000` (no underrun, overflow or stuck key).
- [ ] Semi break-in: the transmitter (the TX LED, the wattmeter's needle
      drop) holds between words and lets go about 0.2 s after the last
      element; no relay chatter between elements.
- [ ] The RF while the key is up is the dummy load's floor (no carrier
      leaking between elements).
- [ ] Transmit OFF: the send refused, "transmit is off" on the screen,
      nothing on the wattmeter.
- [ ] Harmonics on the SDR (2nd, 3rd) at 14.060 and 21.090 MHz: below
      the fundamental by the FCC's 43 dB (97.307) at least.
