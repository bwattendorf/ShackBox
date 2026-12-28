# 4 m (70 MHz): receive, the UK plan, and the bench check

Bruce's decision, 2026-12-20: open 4 m by country. Branch
`tx-region-plans`. Nothing here has been on the air or on the bench.

## What is open

- **Receive**: 70 MHz is inside what the receiver covers (band record 24,
  60-74.8 MHz, the HF path; `radio_can_tune`). There is no "70" key on
  the band popup: the stock screen's 4 x 4 grid is full (15 band keys and
  the return key). Reach it with the band popup's F-INP (`70.2` then MHz),
  or the dial; GENE remembers it like any frequency outside the keys.
- **Transmit**: 4 m (70.000-70.500 MHz) is in the **UK plan only**
  (`tx region uk`; Ofcom's Full licence, Schedule 1 Table C: 70.0-70.5 MHz,
  secondary, 160 W PEP; ShackBox's 10 W full power is far under it). It is not a US amateur band (54-72 MHz is TV
  channels 2-4 in the US), so never in the US or the narrowest plan; it is
  not common to the CEPT countries (ERC Report 25 has it only as a national
  application, 69.9-70.5 MHz), so not in Europe's common plan (per-country
  European plans, wider, are a later idea); Japan has no 4 m.
- **Locked**: the stock IC-705 never transmits on 70 MHz on a US radio,
  its 70 MHz power table on Bruce's radio is stock's default (00 00 1e 3f
  66 93 d7 d7, not adjusted at the factory: drivers/radio.c CAL_POWER), its
  Po and SWR calibration there are defaults too, and its transmit filters
  were not shown to suit 70 MHz. So until the bench check passes,
  `TX_GUARD_4M_CHECKED` is 0 and every keying on 4 m is refused,
  `TXG_BENCH_4M`: "4 m: not bench-checked yet" (the UK plan), or "outside
  the amateur band" (every other plan). Setting it 1 (after the check, a
  recompile) opens 4 m in the UK plan only.

## The switch (2026-12-28, #138)

Bruce's decision: 4 m for the countries that have it, OFF by default. SET >
Function > 4 m Transmit is in the UK's and Europe's plans (Europe's as a
national application: ERC Report 25, 69.9-70.5 MHz), turned on by hand on the
radio past a warning, and holds for the plan it was turned on in: changing
the plan from any link never opens 4 m. The US has no 4 m: 47 CFR 97.301(a)
goes from 50-54 to 144-148 MHz (read 2026-12-28, amended last 2026-01-14).
While `TX_GUARD_4M_CHECKED` is 0 the row only says that the bench check is
missing. `tests/test_tx_4m.c` tests it as it will be after the check.
While locked the compiler leaves `m4_yes` (menu_ui.c) out of the program; at
1 the build asks for it in `tools/stack_calls.txt`, on `on_ask`'s line, as
`m630_yes` is.

## The bench path: `tx bench4m on`

The one way 4 m keys while it is locked, for the dummy-load check. It
lets a US radio key 70.000-70.500 MHz ONLY as a check started on purpose
from the USB console:

- USB console only (refused from Wi-Fi, Bluetooth, the web page);
- Transmit (SET > Function) must be OFF when it is given; turn it ON
  afterwards for the check;
- never saved: off at every start; `tx bench4m off` (any link) ends it;
- logged ("4 m bench check ON/OFF") and noted on the screen;
- while it is on, the ceiling is 1 % of RF POWER on every band (whatever
  Max TX Power says), and on 4 m only the operator's own keying (the
  console's `tx on`, the PTTs, the KEY jack): no automatic source;
- refused on a J radio;
- everything else still holds: Transmit, the region hold, PTT Lock, the
  SWR fold-back (3:1) and trip (5:1, task and interrupt), the heartbeat,
  the time-out timer, `tx on`'s 30 s.

## The bench procedure (Bruce, into a dummy load)

Needs: a 50-ohm dummy load rated for at least 10 W on the antenna
connector; a second receiver (or SDR) with its own small antenna near the
load, never connected to the radio's output (there is no attenuator on the
bench yet).

1. SET > Function > Transmit OFF; Max TX Power 1 %.
2. USB console: `tx bench4m on`. Check `tx guard`: ceiling 1 %, bench on.
3. Tune 70.200 MHz (F-INP `70.2` MHz), CW (a carrier).
4. SET > Function > Transmit ON.
5. `tx on 2`: a 2 s carrier. Then `tx st`: FORL and REFL (and their max),
   the SWR line. Expect very little: at 1 % the 70 MHz table's drive is
   its MIN point, 0x00, on this radio.
6. During a second `tx on 2`, on the second receiver: the fundamental at
   70.200 MHz (its level), and the 2nd harmonic at 140.400 MHz (140-141
   MHz for the band); also 210.6 MHz (3rd) if it can tune there. Note
   both levels.
7. The SWR trip is always armed (5:1 latches, 3:1 folds back; `tx guard`
   shows "latched no" before each carrier). Stop at once (`tx off`, then
   Transmit OFF) if REFL is high (SWR over
   2:1 on `tx st`), the SWR trip latches ("high SWR (latched)"), the
   meter or the radio does anything unexpected, or the 2nd harmonic is
   not far below the fundamental.
8. `tx bench4m off`; Transmit OFF. Record FORL, REFL, SWR and the levels
   here.

Only after the readings are reviewed (Bruce's decision): set
`TX_GUARD_4M_CHECKED` 1 in drivers/tx_guard.h. A US radio still never
transmits on 4 m outside the bench path; only a radio on the UK or the
European plan does, and only with its switch ON.
Raising the bench path above 1 % is a separate decision (a recompile of
`TX_GUARD_4M_BENCH_PCT`), since the 1 % point here is the table's MIN.

## Tests

tests/test_tx_guard.c `four_metres`: 4 m refused in the US, narrowest,
EU and Japan plans always; refused in the UK plan while locked
(TXG_BENCH_4M); 69.999999 / 70.000 / 70.500 / 70.500001 MHz; the bench
path only from the USB console with Transmit OFF, only the operator's own
sources, at most 1 %, never on a J radio, off at restart.
