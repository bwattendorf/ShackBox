# Receiver power save: what it would take

RC1 job 20 research (branch `cloud/rc1-20-research`, 2026-12-26). No code.
Facts from ShackBox's own firmware docs and from the stock-firmware power
saver that `firmware/docs/ic705/DSP.md` records. Receive and power only;
nothing here touches the transmit chain or `tx_guard`.

## The short answer

- **ShackBox already has "sleep"** (branch `sleep`, in this release's tree):
  the backlight off after a timer, the ARM idling, and Wi-Fi/Bluetooth/GPS
  switched off on the battery when nothing uses them (`docs/IDEAS.md`
  "Sleep and battery saving"; SET > Function rows; settings bytes 934..938).
- **What is NOT built is the piece this research is about: duty-cycling the
  receiver** (stock's "Power Saver"), where the receiver sleeps in short
  bursts while the channel is quiet and wakes to listen. ShackBox sends
  **no** power-saver word to the SHARC today, because stock's words are only
  **partly** understood.
- **The blocker is one measurement.** `firmware/docs/ic705/DSP.md` ("The
  power saver cycle") has traced *that* stock does it, the cadence, and the
  two status bits it sets (`00` bit 7 = power saver running, `00` bit 22 =
  receiver awake, `01` bit 0 = mute) — but **not what actually powers down**
  (which analog rails / PLL / ADC the sub-CPU or the DSP gates, and how much
  current it saves). Until that is measured on a radio, ShackBox cannot copy
  it safely, and a guess could leave the receiver deaf or draw the same
  current for nothing.
- Recommendation: **keep receiver power save out of rc.1.** Ship the sleep
  that exists. Receiver power save is a beta.4 item that starts with a bench
  current measurement, not with code.

## What stock's power saver does (traced, `DSP.md`)

SET > Function > Power Saver (Auto short/medium/long, or OFF). While the
squelch is **closed** the receiver runs a sleep/wake cycle; it does not run
with the squelch open or while transmitting. From the traces in
`firmware/docs/ic705/DSP.md` "The power saver cycle" [VM]:

| Setting | first ~60 s after the last input | after that |
|---|---|---|
| Auto (short) | wake every 303 ms | the same |
| Auto (medium) | every 303 ms | every 653 ms (from ~60.5 s) |
| Auto (long) | every 303 ms | every 952 ms (from ~61 s) |

- Each wake-up stays awake ~34 ms (median), ~70 ms at most, in every
  setting. So short/medium/long differ only in the sleep gap after the
  first minute.
- The ARM's `00`/`01` words to the SHARC mark the phases:
  - `00` **bit 22** (0x400000) = **the receiver is awake**;
  - `00` **bit 7** (0x80) = **the power saver is running** (set in both
    phases, cleared when the cycle stops);
  - `00` **bit 9** (0x200) = a one-shot sent on each wake-up;
  - `01` **bit 0** = **mute**, set while asleep;
  - `01` **bit 11** = squelch open (so the cycle stops when a signal opens
    the squelch).
- The S-meter field is cleared while asleep (it falls to zero in power-saver
  sleep, same as in transmit), `DSP.md` note at `0x204987B4`.

What is **not** traced: what the asleep phase physically turns off inside
the radio (the analog front-end bias, a PLL, the ADC clock, something on the
sub-CPU) and therefore **how much current it saves**. The bits above are the
DSP-side flags; the actual power gating is elsewhere and unmeasured.

## What ShackBox has and has not (firmware facts)

- **Has (branch `sleep`, `docs/IDEAS.md`):** backlight off after
  1/2/5/10/30 min and dim after 15/30/60 s; woken by a touch, key, dial, a
  key-up or the squelch opening (the first input only waking it); never
  while transmitting; on the battery, Wi-Fi (`wifi_nap`), Bluetooth and GPS
  off while asleep when nothing uses them; the ARM idles with `WFI` in the
  FreeRTOS idle hook. Tests `tests/test_sleep.c`, `test_settings`.
- **Explicitly NOT done (`docs/IDEAS.md`, "Not done"):** "receiver power
  save (stock's DSP words are only partly known, `docs/ic705/DSP.md` 'The
  power saver cycle'; **none is in the code, so none is sent**)", a SLEEP
  key, and keeping the SHARC/FPGA from busy work while asleep.
- **A WFI caveat already learned (`docs/IDEAS.md`):** an earlier attempt to
  idle the CPU with `WFI` stopped the cycle counter `ticks()` keeps time
  with, so the transmit time-out and the log ran at ~¼ speed; it was taken
  out before beta.3 and "comes back in beta.4 with a clock that runs through
  the wait." Any receiver-duty-cycle timing must not depend on a clock that
  the sleep stops — a lesson for whoever builds this.

So ShackBox stops at the DSP boundary: it dims the screen and idles the
peripherals, but it does not yet tell the SHARC/receiver to sleep.

## The plan (not built; beta.4)

1. **Measure first (bench, receive only, battery).** On a stock radio with
   a current meter, read the receive current with Power Saver OFF and on
   Auto short/medium/long, squelch closed, on a few bands. That tells
   whether it is worth copying at all and what the target is. Then, as
   ShackBox tries words, measure again.
2. **Find what the asleep phase gates.** With the stock traces as a guide,
   watch which rails/PLL/ADC change between the awake and asleep phases
   (the one fact `DSP.md` marks as not traced). This may be a sub-CPU action
   (the sub-CPU handles power lines) as much as a DSP one.
3. **Copy the cadence safely.** A duty-cycle driven by the ARM: while the
   squelch is closed and nothing needs every sample, send the `00`/`01`
   phase words (bit 7 on, toggling bit 22 and the `01` mute) on stock's
   cadence, waking fully the moment the squelch opens. **Off during scan,
   FT8/decoders and every digital-mode page** (they need every sample),
   **off while transmitting**, off in WFM. A clock that survives the sleep
   (the beta.4 clock above) for the cadence.
4. **Never the transmit path.** This is receive and power only; `tx_guard`
   and the keying stay untouched; a transmit request wakes the receiver.
5. **Settings.** A SET > Function "Receiver Power Save" row (OFF / short /
   medium / long), its own card byte if one is free, OFF by default. (Job 20
   itself adds no settings bytes — this is the future feature's shape.)

## What must be seen on the radio

- The current drawn, receive only, battery, Power Saver OFF vs each setting,
  on 2 m FM and an HF band — before and after ShackBox sends any word.
- That a signal opening the squelch wakes the receiver within one cycle
  (~0.3 s) with no clipped first syllable, and that keys/dial/touch wake it.
- That FT8, the scanner and the DV pages are never duty-cycled (they must
  turn it off while they run).
- The S-meter behaviour (it is cleared while asleep) does not look broken to
  the operator.

## Sources

- ShackBox: `firmware/docs/ic705/DSP.md` "The power saver cycle" (the
  cadence, the `00`/`01` bits, S-meter cleared asleep; the gating not
  traced), `docs/IDEAS.md` "Sleep and battery saving" (what the `sleep`
  branch built and that receiver power save and the SHARC/FPGA idle are not
  done, and the WFI-vs-`ticks()` lesson), `app/sleep.c` / `app/sleep_run.c`.
- Icom IC-705 published manual: Power Saver (OFF / Auto short / medium /
  long) under SET > Function.
