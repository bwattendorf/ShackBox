# The ATU-10 antenna tuner: research, plan and bench steps

Branch `cloud/rc2-atu10` for v1.0.0-rc.2, 2026-12-27. **PC-tested, radio
check pending. Nothing here can key the radio**: the TUNE page is behind a
bench lock that is LOCKED, and the change to the transmit safeguards is
only written down (section 6), not made.

The AH-705 is another tuner with another link: docs/TUNER_AH705_RESEARCH.md.

## 1. The short answer

- **For rc.2: no control cable (way A).** The radio sends a steady carrier of
  about 2 W; the ATU-10 starts by its own button, or by itself when the SWR
  is bad and has changed. The radio watches the SWR and lets go when it has
  settled.
- **The cable for the IC-705's [TUNER] jack: not known. Do not make or plug
  one in for ShackBox.** ShackBox has never traced which pins of the radio's
  processors reach that jack, so it can neither pull nor read a line there,
  whatever the cable.
- **Today the radio would stop the tune itself.** A tune starts with a bad
  SWR on purpose; above 5:1 the SWR trip is off in 10 to 20 ms, above 3:1 the
  power drops to about 0.1 W for the rest of that transmission. Section 6 is
  the change that would be needed. It is for the safety review.

## 2. Sources

| Source | What was read |
|---|---|
| [Dfinitski/ATU-10-10W-QRP-antenna-tuner](https://github.com/Dfinitski/ATU-10-10W-QRP-antenna-tuner), commit d675bcef, Unlicense | README, firmware 1.6 (`Firmware/ATU-10_FW_16/main.c`, `main.h`, `pic_init.c`), the board's Gerber files (rev 1.4, 2021-06-25) and its parts list |
| [DL8UG/ATU-10_NG](https://github.com/DL8UG/ATU-10_NG), commit f7da8d8a, version 1.2.0, Beerware | the manual (README), `docs/COMPARISON.md`, the external-control and tuning code |
| VK3PE's build document (carnut.info, linked from the first) | **not read**: the host could not be reached from this session. Its schematic would settle section 4's open points |
| IC-705 [TUNER] jack: JK3AZL's AH-4 article in English (ve3ips.wordpress.com), KC2WI's page on Icom's tuner control, Icom's basic manual, users' reports on the ATU-10 | **search summaries only**, the pages could not be opened. Used as hints, marked so |
| ShackBox: `drivers/tx_guard.[ch]`, `drivers/radio.c`, docs/TX_SAFETY.md, firmware/docs/TX_WATCHDOG.md, firmware/docs/ANTENNA_SWEEP.md | read |

No code was copied; the times and limits below are facts. "Measured" means
measured by that project, not by us.

## 3. What the tuner needs

| | Firmware 1.6 (original) | NG 1.2.0 |
|---|---|---|
| Least power to tune | 1.0 W (setting 4) | 1.0 W near the match; 0.1 W is enough while the SWR is 1.5 or more |
| Most power to start | 15 W (setting 5) | 15 W; overload from about 14 to 22 W |
| Advised | not said | 2 to 5 W |
| Carrier | steady | steady; short carriers with pauses under about 5 s work too |
| A first tune | about 1.5 s on average, 3.2 s in hard cases (NG's simulation) | 4 to 7 s, rarely up to 15 s |
| A band used before | no memory of it found | 2 to 3 s |
| No carrier | waits, long software limits | gives up after 10 s: NO POWER, TOO LOW or TOO HIGH |
| Carrier lost during a tune | reads it as SWR 0, "good enough", and stops where it is | after about 5 s NO POWER; keeps the best so far, goes on if asked again within 60 s |
| Stops at SWR | 1.20 | 1.05 |
| By its button | hold 1/4 s | hold 1/4 s |
| By itself | SWR over 1.20 **and** changed by more than 0.3 since its last tune, 1 to 15 W; looked at every 0.3 s | the same, steady for 0.2 s; not in bypass, not within 3 s of a tune, not again after a stop at the same SWR |
| Switched off (30 min unused) | only its button wakes it, RF does not | the same |

The facts given with the task hold: 1 W or more, 15 W or less, a steady
carrier, its button or by itself after a change.

What follows from it:

- **2 W is the lowest sensible start.** 1 W sits exactly on the limit, and a
  reading a little low means no tune. The setting offers 1, 2 and 3 W.
- **Never cut the carrier early.** Firmware 1.6 takes a lost carrier for a
  finished tune and leaves its relays wherever they are. So the radio waits
  until the SWR has been steady for 1.5 s, and after any early end the page
  says the tuner may be left on a poor setting: tune again.
- **19 s at most**, and 20 s in the safeguards behind it. That covers NG's rare
  15 s and the time to press the tuner's button.
- **No start is normal.** The SWR may be under 1.2 already or not have changed
  by 0.3, or the tuner is in bypass or switched off. The page then says to
  hold the tuner's button.
- NG's simulation found that firmware 1.6 can wait for minutes in hard cases:
  a strong mismatch makes 5 W read as more than 15 W. Low power helps; the
  19 s limit ends it in any case.

## 4. The control jack

### On the ATU-10 (from its firmware and Gerbers)

| Line | Who pulls it | Meaning |
|---|---|---|
| Start (RD1, the firmware's `Start`) | the radio, low | low 20 to 90 ms, then released: bypass. Low 200 ms or more while Key is free: tune |
| Key (RD2, `Key_in` and `Key_out`: one pin, read and pulled) | the tuner, low | low during the whole tune: "radio, send your carrier" |

- Both pins are open drain. The board has a resistor from each to the
  tuner's own supply (3.3 V regulator; printed `47k` or `4.7k`, the point
  cannot be read), 1 kOhm in series to the jack, 0.1 uF and a clamp to the
  supply. So they rest at about 3.3 V and are pulled to ground.
- The tuner's jack is a 3.5 mm stereo jack (PJ-342). Its sleeve is ground.
  Of the two other contacts, the one nearer the opening goes to Start, the
  deeper one to Key.
- In a jack of this kind the deeper contact is usually the plug's TIP. That
  would make tip Key, ring Start. **This is inferred, not proven**, and
  Bruce's tuner may be a clone or another board revision.
- FW 1.1's notes call it "the Icom protocol", working both ways: the
  tuner's button makes the radio send, the radio's tuner key makes it tune.

### On the IC-705

- Search summaries say that the jack is 3.5 mm with three contacts, "[KEY],
  [START], and [GND] assigned from the tip" for an AH-4, and that users join
  it to the ATU-10 with a plain stereo lead. We read neither page. It agrees
  with the inference above, but two hints do not make a wiring.
- **Not known:** which pin of which processor drives or reads each contact;
  the voltages and pull-ups there; what stock puts on the jack for the AH-705,
  whose link is a data link; whether that is safe for a 3.3 V input.
  docs/TX_SAFETY.md 1.10 has it as OPEN; VA3BPF's IO_MAP and BOARD name no
  such line.
- A summary about older Icoms mentions a higher bus voltage and 12 V on their
  tuner sockets. Another reason to measure before joining anything.

**The cable answer: none for rc.2.** A plain stereo lead may well be right
with stock firmware; we cannot confirm it, and with ShackBox it would do
nothing. Leave the jack empty for these tests.

## 5. Two ways

| | A: no cable | B: control cable |
|---|---|---|
| What the operator does | TUNE on the radio; hold the tuner's button if it does not start | TUNE on the radio |
| Needs | the carrier, SWR readings | the same, and the jack traced, two port pins driven and read |
| Knows the tuner is done | by the SWR standing still | by the Key line let go |
| New risks | none beyond the carrier | a wrong voltage on either side; a stuck Key line that asks for a carrier |
| Works with | any tuner that tunes on a carrier | tuners with Icom's Start and Key |

**Recommended: A for rc.2.** B later, after the jack has been measured with
stock firmware. Even then the Key line must never key the radio by itself:
it may only shorten or end a tune the operator started.

## 6. Our own protections during a tune

### Today

| Protection | What it does during a tune | Needs a change |
|---|---|---|
| Transmit switch, touch since power-on | as for all | no |
| SWR over 5:1 | off in 10 ms by the interrupt (20 ms if REFL is at full scale), or on 2 passes of the radio loop; latched until PTT is let go and it is cleared | **yes**: most tunes start there, or pass through it while the relays move |
| SWR over 3:1 | after 3 passes (about 30 ms) the drive goes to MIN, about 0.1 W, **for the rest of the transmission** | **yes**: under firmware 1.6's 1 W, and under NG's near the match |
| Reflected power (`tx_guard_protect`) | over 1 W the drive steps down, over 2 W it is halved; it climbs again under 0.7 W | no, it stays, and is what limits the PA's stress here |
| PA current | over 2.6 A folds back, over 3.2 A for 3 polls ends it | no |
| Power ceiling | the lowest of RF POWER, Max TX Power, the battery's 50 %, the supply's | one more, lower one: the tune power, 3 W at most |
| Key-down time | time-out timer 3 min, `radio_tx_ask` 30 s, each source its own | its own: 20 s |
| Heat | 531 counts MIN, 598 off, stale reading MIN then off | no |
| Supply | too low, too high or not read: refused or cut | no |
| Band plan | at key-up and at every poll | no |

One thing to measure: into a total mismatch (open or short) the reflected
power's limit holds the drive so that forward is about 0.7 to 1 W. That may
be just under what firmware 1.6 wants, and it would wait. It is a limit we
keep, not one to raise.

### The change proposed for the safety review

**Applied 2026-12-30, still LOCKED** (`TUNER_BENCH_OPEN` 0), after Bruce's yes:
high SWR must not cut the carrier during a tune, 3 W and 20 s at most, the
reflected power's, the current's and the heat's limits kept. As the diff below
but without its touch check (the page itself asks for a press on the panel),
an hour's 20 tunes with 10 s between, and the carrier in
`app/tuner_run.c`. If the page stops talking the carrier is let go in half a
second; a PTT press ends a tune and never takes its carrier over. Held by
test_tx_guard, test_tuner_run and tools/test_tx_paths.py. Left: the careful
safety review, then the bench (attenuator, then a mismatch, then a tuner).

The proposal as it was: in a scratch copy it compiled, and a small test there passed
(1,012 checks: refused without an open tune, with Transmit OFF or over 30 %;
10:1 does not trip during the tune; REFL at full scale still does in 20 ms;
one key-up a tune; the microphone's trip as before). The existing tests of
`tx_guard`, `tx_paths` then fail in 9 places (6 and 3), because they list
every source and every use of the ceiling. Those lists must be extended by
hand, line by line, in the review. That is their purpose.

In words: a source of its own, `TXG_SRC_TUNE`. It can key once per tune, only
after `tx_guard_tune_begin()`, which wants a touch in the last second. During
that one key-up, 20 s at most and 3 W at most, SWR **alone** neither folds
back nor trips. Everything else stays as it is, for the tune too. For every
other source nothing changes.

```diff
--- a/firmware/src/drivers/tx_guard.h
+++ b/firmware/src/drivers/tx_guard.h
@@ enum tx_guard_src
     TXG_SRC_JS8,
+    TXG_SRC_TUNE,       /* the antenna tuner's carrier (app/tuner.h): inside a tune only */
     TXG_SRC_N
@@ after the sweep
+#define TX_GUARD_TUNE_MAX_PCT 30        /* 3 W */
+int tx_guard_tune_begin(int pct);       /* a touch in the last second; one key-up */
+void tx_guard_tune_end(void);
+int tx_guard_tune_keyed(void);
--- a/firmware/src/drivers/tx_guard.c
+++ b/firmware/src/drivers/tx_guard.c
@@ int tx_guard_ceiling_now(void)
     int m = tx_guard_ceiling(), h = tx_guard_hotspot_power_of(hotspot_pct);
 
+    if (tx_guard_tune_keyed())
+        return m > tn.pct ? tn.pct : m;                 /* lower only */
     return tx_guard_keyed_src() == TXG_SRC_HOTSPOT && m > h ? h : m;
@@ tx_guard_rules[]                        key_s tries /hour gap_s
+    [TXG_SRC_TUNE]   = {  20,  3, 20,  10 },
@@ by the sweep's state
+static volatile struct { int open, pct; } tn;
@@ int tx_guard_may_key(int src, uint32_t hz, int mode, int digital)
-        int own = sweep_src(src) ? sweep_check(src) : auto_check(src, hz, mode);
+        int own = sweep_src(src) ? sweep_check(src)
+                  : src == TXG_SRC_TUNE && !tn.open ? TXG_LOCKED : auto_check(src, hz, mode);
@@ void tx_guard_keyed(int on)
+    if (!on && st.keyed && au.keyed_src == TXG_SRC_TUNE)
+        tn.open = 0;                    /* one key-up a tune */
     st.keyed = on != 0;
@@ int tx_guard_swr(int gamma, int forl)   (after "no calibration" and "too little")
+    if (tx_guard_tune_keyed()) {
+        st.hi_fold = st.hi_trip = 0;
+        return TXG_SWR_OK;
+    }
     st.hi_fold = gamma > tx_guard_gamma_of(TX_GUARD_FOLD_SWR10) ? st.hi_fold + 1 : 0;
@@ int tx_guard_swr_fast_at(int gamma, int forl, int full)
-    over = gamma > tx_guard_gamma_of(TX_GUARD_TRIP_SWR10);
+    over = !tx_guard_tune_keyed() && gamma > tx_guard_gamma_of(TX_GUARD_TRIP_SWR10);
@@ new
+int tx_guard_tune_begin(int pct)
+{
+    int why = !tx_enabled ? TXG_TX_OFF
+              : tn.open || sw.open || st.keyed || pct < 1 || pct > TX_GUARD_TUNE_MAX_PCT ? TXG_LOCKED
+              : !tx_guard_touched_within(1000) ? TXG_NO_OPERATOR : TXG_OK;
+
+    if (why != TXG_OK) {
+        note_set("Tune refused:", tx_guard_why_text(why));
+        return why;
+    }
+    tn.pct = pct;
+    tn.open = 1;
+    return TXG_OK;
+}
+
+void tx_guard_tune_end(void)
+{
+    if (!st.keyed)
+        tn.open = 0;                    /* keyed: its key-up's end closes it */
+}
+
+int tx_guard_tune_keyed(void)
+{
+    return st.keyed && tn.open && au.keyed_src == TXG_SRC_TUNE;
+}
--- a/firmware/src/drivers/radio.c
+++ b/firmware/src/drivers/radio.c
@@ static int tx_poll(void)                (a steady carrier: CW or CW-R only)
-        } else if (want > 0 && !radio_tx.on && asked_src == TXG_SRC_SWEEP && !by_ptt &&
+        } else if (want > 0 && !radio_tx.on && (asked_src == TXG_SRC_SWEEP || asked_src == TXG_SRC_TUNE) && !by_ptt &&
```

(`tn` must stand above `tx_guard_ceiling_now`; shortened here.)

Questions for the review:

1. Is 20 s at up to 3 W into any mismatch acceptable, with only the reflected
   power, current, heat and REFL's full scale holding it?
2. May RF POWER below the tune power lower the tune? As proposed, yes: nothing
   ever raises power, and the page says what is set.
3. A tune sends no callsign. The sweep does. Should the tune, too?
4. The hour's 20 and the 10 s rest: enough, or too many?

### Rules the code already follows

Only by the operator's own press on the panel; only with Transmit ON; only in
the band plan, and not above 54 MHz (our assumption: the sources give no
range, and it is built as an HF tuner); at most 19 s; never by itself on a frequency
change; never from USB, Wi-Fi or Bluetooth (a touch the console makes is not
an operator's). Any key, any touch, the PTT, a changed frequency or mode, and
leaving the page all end it.

## 7. What is built

- `app/tuner.c`, `tuner.h`: the sequence, as pure functions. No radio call.
- `app/tuner_ui.c`: MENU > TOOLS > TUNER, a test and setup page (2027-01-01,
  PC-tested, radio check pending; docs/TUNERS.md "The page"). TEST: an SWR
  bar and a power bar, live whenever the radio transmits, whoever keyed it,
  with BEFORE, AFTER, BEST and TIME LEFT; it reads the meters and keys
  nothing (`tuner_seen_poll`, `tuner_bar_pos` and `tuner_zone` in
  `app/tuner.c`, pure). SETUP: TUNER (OFF, ATU-10 and the others of
  docs/TUNERS.md) and POWER (1, 2, 3 W). TUNE is drawn locked ("TX LOCKED").
- The two settings, bytes 930 and 931 (firmware/docs/SETTINGS_MAP.md): OFF and
  2 W by default.
- `TUNER_BENCH_OPEN` is 0. A press on TUNE says why it does not send.
  Even at 1 this build could not send: nothing takes the machine's "carrier
  wanted" to the transmitter. `tools/test_tx_paths.py` checks both.

| State | Means | Leaves by |
|---|---|---|
| idle | nothing asked | TUNE |
| asked | carrier asked for | on the air; refused (0.7 s); stopped |
| carrier | on the air, SWR read | settled, no power, timeout, stopped, cut |
| settled | SWR steady 1.5 s, let go | off: done |
| done | SWR before and after | TUNE |
| no power | under 0.9 W on our meter (the tuner wants 1 W), or no SWR reading, for 1 s | TUNE |
| timeout | 10 s with no change (the tuner did not start), or 19 s in all | TUNE |
| stopped | the operator | TUNE |
| cut | the radio's own protection ended it, or it did not let go | TUNE |
| refused | tuner OFF, locked, Transmit OFF, out of band ... | TUNE |

## 8. Bench plan for Bruce

Not before the safety review has passed and a bench build with the lock open
exists. Steps 1 to 3 are possible today: nothing in them needs the new code.

**You need:** 13.8 V supply; a 50 ohm dummy load rated 10 W or more on HF; a
power and SWR meter that reads 1 to 5 W; known mismatches, non-inductive and
rated 5 W or more: 100 ohm (2:1), 150 ohm (3:1), 250 ohm (5:1), 500 ohm
(10:1); short coax; the ATU-10, charged.

**Safety, every time**

1. Be at the bench for every key-up. Never leave it unattended, never start one
   from another room or over USB or Wi-Fi.
2. No antenna until step 8. Never an open connector: a load or a mismatch
   is on before Transmit goes ON.
3. Leave the [TUNER] jack empty.
4. Never cable the tinySA or the SDR to the radio or the tuner without the
   attenuator, its loss measured first.
5. Start with Transmit OFF. Check frequency and band: 14.100 MHz is only an
   example; use a clear frequency in your own plan, as for on-air use, even into
   a load.
6. Set RF POWER to 20 % and Max TX Power to 30 % for all of this, so a mistake
   is 3 W at most.
7. Change a cable or load only with Transmit OFF.
8. Do not touch resistors, connectors or the tuner's inside while sending. RF
   burns; a mismatch holds high voltage at low power.
9. Rest at least 30 s between key-ups. Feel the resistors only with Transmit
   OFF; stop if one is too hot to hold, or anything smells.
10. Know the stops before you start: any key or touch; then Transmit OFF; then
    the DC plug **and** the battery.
11. Stop the whole test if the radio does not go to receive at once, if power
    goes over 3 W, or if a protection acts where it should not. Save the log
    (`log all`) first.
12. Transmit OFF at the end, and look that it says so. It is remembered over a
    power-off.

**Steps**

| | Do | Expect | Write down |
|---|---|---|---|
| 1 | No RF. ATU-10 on; note its firmware and board text | a version | both |
| 2 | No RF. MENU > TOOLS > TUNER; set ATU-10, 2 W; press TUNE | "locked", nothing on the meter | a photo |
| 3 | Radio, meter, dummy load; no tuner. CW, 2 W, key 2 s | about 2 W, SWR near 1.1 on both | radio's Po and SWR against the meter |
| 4 | Bench build. Same, no tuner: TUNE | carrier, "SWR is good already", off in about 2 s | time on the air, power |
| 5 | Same: TUNE, then stop it by a key, a touch, the PTT, Transmit OFF, EXIT, one each | off at once each time | each result's words |
| 6 | Radio, meter, ATU-10, 100 ohm. TUNE; hold the tuner's button if it does not start in 3 s | tunes; SWR after under 1.5 | before, after, seconds; by itself or by button |
| 7 | The same with 150, 250, then 500 ohm, 14 MHz first, then 3.6, 7.1, 21.1, 28.1 | tunes, or timeout in 19 s; never over 3 W | the same, and whether power dips under 1 W |
| 8 | Only if 1 to 7 passed: your antenna, a clear frequency you listened on first; give your call | as 6 | the same |
| 9 | Microphone or CW key, no tune, 250 to 500 ohm, 2 W | **the trip as before: off over 5:1, folded over 3:1** | that it did |
| 10 | Tuner switched off, 100 ohm, TUNE | timeout after 10 s, "tuner did not start" | time |

Step 9 matters most: it shows that the change did not weaken anything for
other transmissions.

**For way B later, no RF, stock firmware:** with a meter only, measure the
IC-705's [TUNER] contacts to ground (at rest, and with the tuner menu on
AH-705), and the ATU-10's jack the same way with a plug in: which contact is
Start and which is Key. Join nothing until both lists are written down.
