# cloud/tx-wording: firmware docs brought in line with the full-power release

Task (2026-12-24): the firmware docs still carried the old 1 % / 10 %
transmit-cap wording. Bring every statement of the **default** or the
**build cap** in line with docs/MANUAL.md for the v0.6.0 release:

- Transmit is **OFF at every start**, whatever was saved; Max TX Power kept.
- **Max TX Power default 100 %** (full power, the radio's 10 W) on a new
  install or a settings reset; a saved value is kept.
- The old build hold at **10 %** is gone (`TX_GUARD_POWER_MAX_PCT` 100).
- Bench steps **keep "start at 1 % into a dummy load"**: the operator sets
  1 % by hand for a first test; it is no longer the default.

Docs only. No firmware code, `site/` or `CLAUDE.md` touched. Nothing keys a
radio; tx_guard, the Transmit switch and Max TX Power are unchanged in code
(this was a wording pass). The code values were read, not edited, to keep
the audit accurate: `firmware/src/drivers/tx_guard.h` has
`TX_GUARD_POWER_MAX_PCT 100` and `TX_GUARD_MAX_POWER_DEFAULT 100`; a bad
in-memory Max TX Power word still clamps to 1 % (`tx_guard_ceiling`,
`tx_guard.c:372-385`), never the default.

## Built (edited)

Source of truth read first: `docs/MANUAL.md` (the transmit switch, Max
transmit power, and "Turning transmit on" sections). Only wording that
contradicted it was changed; no new claims invented.

- `firmware/docs/TX_4M.md` — "1 % default and the build's 10 % ceiling are
  far under [160 W PEP]" → "10 W full power is far under it". (The 4 m bench
  path's own `TX_GUARD_4M_BENCH_PCT` 1 % ceiling is a separate hard limit,
  left as is.)
- `firmware/docs/WEB_PTT.md` — "Max TX Power, 1 % by default" → "100 % by
  default". Bench-check 1 % steps kept.
- `firmware/docs/SETTINGS_DIGITAL.md` — Max TX Power default row 1 % → 100 %
  (note: raised for v0.6.0, saved value kept); WSPR reported-power default
  "20 dBm at 1 %" → "40 dBm at 100 %" (10 W = 40 dBm).
- `firmware/docs/install.md` — the Max TX Power paragraph, the risk warning,
  the "Before you go on the air" and "How to turn it on" steps, and the
  settings-recovery default all now say 100 % (full power, 10 W) default,
  1 % only for a first bench test, the 10 % hold gone. Transmit-OFF-at-every-
  start wording already present, left.
- `firmware/docs/install.zh.md` — the same changes in Chinese; also fixed a
  stale line that said Transmit "is kept on the card until you turn it off"
  (contradicted "OFF at every start") → "OFF at every start, whatever was
  saved".
- `firmware/docs/README-INSTALL.txt` — same as install.md (default 100 %,
  10 % hold gone, Transmit OFF at every start, bench 1 %).
- `firmware/docs/HF_TX.md` — "Max TX Power is 1 % by default" → "100 % by
  default (a saved value is kept)". Bench 1 % kept.
- `firmware/docs/HF_TX_SSB.md` — "Max TX Power ceiling (1 % by default)" →
  "(100 % by default)"; "At the 1 % default no RF POWER setting gets a
  bigger peak than 1 %'s" → "At the Max TX Power ceiling … than the
  ceiling's"; bench "Max TX Power 1 % (the default)" → "1 % (set for the
  bench)". Upstream's measured figures at RF POWER 10 %/40 % left (they are
  upstream data, not our cap).
- `firmware/docs/TX_STATUS.md` — the safety-stack line "Max TX Power (1 % by
  default)" → "(100 % by default)". Bench 1 % lines left.
- `firmware/docs/APPS.md` — "Max TX Power (1 % unless saved)" → "(100 %
  unless saved)".
- `firmware/docs/XARA_APP.md` — "Max TX Power (1 % unless saved)" → "(100 %
  unless saved)".
- `firmware/docs/ANTENNA_SWEEP.md` — "everything else stays at Max TX Power
  (1 % by default)" → "(100 % by default)". The sweep's own 5 % ceiling
  (min of `TX_GUARD_SWEEP_MAX_PCT` 5 and the build cap) is unchanged.
- `firmware/docs/BBS.md` — "Max TX Power (1 % by default)" → "(100 % by
  default)". Bench 1 % lines left.
- `firmware/docs/cloud/tx-audit.md` — the power-ceiling section (build cap
  10 % → 100 %, operator cap default 1 % → 100 %, static-init 100) with a
  dated note that both were raised for v0.6.0; the one "1 % cap" table cell
  and the M1 guard list → "power cap"; the L3 over-temp and M3 SWR findings
  reworded so they no longer reason from a 1 % default (they note full power
  now matters more); the I2 cold-start `max_pct` 1 → 100. The "bad word
  clamps to 1 %" mechanism is still accurate and left.
- `docs/BENCH_RC.md` — "at 1 % (the Max TX Power default)" → "(set Max TX
  Power to 1 % for the bench; it now starts at 100 %)"; the `tx guard`
  start-state expectation "1 % ceiling" → "100 % ceiling (the default; set
  1 % before any key-up)". The rest of the bench procedure stays at 1 %.
- `docs/FREEDV_RESEARCH.md` — "the transmit switch, 1 % cap, SWR trip…" →
  "the transmit switch, the Max TX Power cap, SWR trip…". FreeDV CPU/RAM
  percentages and FreeDV-GUI "legacy by default" wording untouched.

## Tested

- `grep` sweep of all 16 files for remaining `1 % (by default|unless
  saved|cap)`, `10 % (max|hold|ceiling)`, "holds every transmission to 10 %"
  and "starts at 1 %" as a default: none left (the only remaining "1 %"
  mentions are bench steps, and the only "10 %" mentions are "earlier betas
  held to 10 %; this release does not", upstream's measured figures, and
  CPU-load percentages).
- `git diff` reviewed: wording only; no firmware code, `site/` or
  `CLAUDE.md` changed.
- The two code constants were confirmed against `bench-1223`
  (`TX_GUARD_POWER_MAX_PCT 100`, `TX_GUARD_MAX_POWER_DEFAULT 100`) so the
  audit numbers match the source.

## Not done / notes

- No radio, no bench, nothing keyed (docs-only task).
- `docs/MANUAL.md` itself was already correct and was the source; not edited.
- The M1 finding in tx-audit.md keeps its original "comes back ON after a
  restart" narrative with its *Done* note (resolved by 992b454d5, Transmit
  OFF at every start); only its "1 % cap" guard-list wording was touched.
- Bench-step 1 % settings and the sweep's 5 % ceiling are intentionally
  kept; they are operator/bench choices and build limits, not the default.
