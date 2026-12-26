# Job 02 — Missing mode settings (cloud/rc1-02-mode-settings)

Branch `cloud/rc1-02-mode-settings` from `cloud/b4-rc-next`, job 02 of
`docs/cloud/RC1_JOBS.md`: go through `firmware/docs/SETTINGS_DIGITAL.md`
line by line against the code, correct what is stale, and build what is
really missing (FT8 even/odd and retries, WSPR offset, D-STAR code
squelch, the P25 talk group filter, PSK125, and the others found).

Nothing here ran on a radio (the cloud has no ARM toolchain and no radio);
all checks are the host tests, counts below.

## What is built

All the new on/off-radio mode settings share job 02's four settings bytes
(976..979, `pad_j02` replaced in `firmware/src/rtos/settings.h`,
`firmware/docs/SETTINGS_MAP.md`) through a new module `app/mode_cfg.c`,
built exactly like `dig_cfg2`: **0 is every field's default**, an
out-of-range byte reads as the default, and `mode_cfg_write` touches only
976..979 (a test checks every other byte, Transmit, Max TX Power and Web
PTT among them, is left as it was).

| Setting | Byte | Set by | Read by | Default |
|---|---|---|---|---|
| FT8 CQ slot (auto / even / odd) | 976 `ft8_slot` | `ft8 slot auto\|even\|odd`; FT8 page open | `ft8_tx` begin() | auto |
| FT8 CQ tries (1..5, fewer only) | 977 `ft8_cq_tries` | `ft8 tries N`; FT8 page open | `ft8_tx` begin() | 5 |
| WSPR TX offset (1400..1600 Hz) | 978 `wspr_off` | `wspr offset HZ`; WSPR page open | `wspr_tx` start() | 1500 Hz |
| (reserved) | 979 `pad_j02r` | — | — | 0 |

- **FT8 CQ slot** shapes only a CQ the operator starts: EVEN keys the even
  cycles (:00, :30 …), ODD the odd, AUTO the next slot to come, as it was.
  Answering always takes the turn opposite the station answered
  (unchanged). PSK125 is not involved.
- **FT8 CQ tries** replaces the fixed `CQ_TIMES` (5) with a stored count
  that can only go **down** from 5, so it is never above tx_guard's own
  FT8 try limit. The "CQ N times, no answer" note shows the real count.
- **WSPR TX offset** replaces the fixed `WSPR_TX_HZ_DEF` in `start()`;
  clamped to WSPR's 200 Hz window.
- **PSK125** (receive) — the firmware's own PSK decoder (`app/psk_dec.c`, a
  C port) gains the 125-baud path (`PSK_DEC_125`); the PSK page's MODE key
  cycles PSK31 → PSK63 → PSK125 and labels it (`PSK_PSK125`, English and
  Japanese). No new settings byte: PSK's existing byte 649 is widened
  (stored 1 = PSK31, 2 = PSK63, 3 = PSK125; 0 = default PSK31). Files
  written before this still read PSK31/63 right.

## Safety

No transmit path, lock, watchdog, SWR, protection, band plan or default
was changed. `drivers/tx_guard.*` and `drivers/radio.c` are untouched;
`tools/test_tx_paths.py` is unchanged in meaning.

The FT8 and WSPR settings only shape a transmission the operator starts by
hand on the page, through the transmit paths that already exist
(`gen_tx` / `tx_guard`), both of which are still bench-locked
(`GEN_TX_BENCH_FT8`, `_FT4`, `_JT65`, `_WSPR`). They feed settings into
`ft8_tx` / `wspr_tx`, which are not in job 02's forbidden list, but because
they touch the transmit path **this branch asks for the separate transmit
safety review** named in RC1_JOBS.md's transmit rule. The FT8 tries can
only lower the count, so it can never ask for more than tx_guard allows.
PSK125 is receive only.

## Not built (assessed, out of this cloud job's safe/testable scope)

- **D-STAR numeric code squelch** ("D-STAR code squelch"): only callsign
  squelch (CSQL) and OFF exist today (`app/dv_set.c`, `DV_DSQL_OFF`,
  `DV_DSQL_CSQL`; byte `dv_dsql`). A numeric digital-code squelch is a DV
  **voice-receive** feature (the voice settings pass, `cloud/settings-voice2`
  territory): it needs the DV receiver to carry the code and compare it,
  and a radio to verify. Left for the laptop/voice pass; the hook is
  `dv_set.c`'s DSQL enum and `dv_rx_cfg`.
- **P25 RX talk-group filter**: a conventional-channel P25 RX TG filter
  overlaps the voice pass and job 19 (the P25 TRUNK card app,
  `app/p25_trunk.c`, already has an allow/deny list). It needs the DV P25
  receiver to report the TG and compare, and a radio. Left for the
  voice pass / job 19.

Both would also want more than one of job 02's four bytes (a P25 TGID is
16-bit); the right home is each receiver's own settings, not this line.

## Documentation

- `firmware/docs/SETTINGS_DIGITAL.md`: the FT8, WSPR and PSK rows corrected
  to match the code; the "Remaining for the laptop" list updated; a new
  "Job 02" section records the pass and what was left.
- `firmware/docs/SETTINGS_MAP.md`: bytes 976..979 named.
- `docs/MANUAL.md`: PSK page and feature table now say PSK31/63/125.
- `docs/IDEAS.md`: the settings-pass "most-used first" list marks FT8
  slot/tries, WSPR offset and PSK125 as built (job 02).

## Tests (host; counts are from this branch)

Run with `gcc` and the Makefile's `TEST_CFLAGS` (no ARM toolchain here;
`mkfs.vfat`/`mtools` installed for the FAT-backed `test_settings`). Each
new behaviour has a check that fails before the change.

| Test | Result | Covers |
|---|---|---|
| `test_mode_cfg` (new) | 3317 checks, 0 failed | layout, defaults, round trips, refusals (never clamped), tries never above 5, every damaged byte in range, no other byte touched, load/store |
| `test_settings` (`test_job_block`) | 24053, 0 | the 976..979 fields at their offsets; the jobs' block still reads 0 from older files, Transmit OFF |
| `test_ft8_tx` | 308, 0 (was 282) | CQ slot even/odd/auto parity, tries 1..5 capped at `CQ_TIMES`, give-up after the chosen count |
| `test_wspr_tx` | 328, 0 | offset setter clamped to 1400..1600; `start()` hands the chosen offset to the transmitter |
| `test_psk_dec` | 474, 0 | PSK125 (125 baud) decodes every character; mode 2 is valid, 3 is still none |
| `test_dig_cfg` | 908766, 0 | byte 649 round-trips 31/63/125 (1/2/3); old bytes 1/2 still read PSK31/63 |
| `test_psk_run` | 21, 0 | the PSK page's decoder wiring still builds and runs |
| `test_lang` | 14444, 0 | the string tables (PSK_PSK125 added, English and Japanese) |
| `test_console` | 55, 0 | the command table with the new `ft8` / `wspr` help |
| `make sim SDL=0` | built, 0 errors, 0 warnings | `ft8_ui.c`, `wspr_ui.c`, `psk_ui.c`, `mode_cfg.c` compile under LVGL |

Build-tooling changes: `Makefile` adds `mode_cfg` to `TESTS`, and
`app/mode_cfg.c` to `TEST_SRC_ft8_tx` and `TEST_SRC_wspr_tx`.

## What the merge needs (laptop + radio)

1. The ARM build of APP.BIN (RAM margin and stack depth — the new module is
   tiny, four bytes of settings and a few ints; no buffer on a stack).
2. The screen self-test / the sim scripts walking the FT8, WSPR and PSK
   pages with saved choices.
3. On the radio (receive and bench):
   - PSK page: MODE cycles PSK31 → PSK63 → PSK125; feed a PSK125 signal and
     read text.
   - FT8 page: set the CQ slot and tries, restart (warm and cold), check the
     page opens as left; `ft8` on the USB console shows slot/tries.
   - WSPR page: set the offset, restart, check it is kept; `wspr` shows it.
   - FT8 CQ and WSPR TX are **transmit** and stay for the bench with Bruce
     (dummy load): check the CQ keys only its chosen even/odd slots and
     stops after the chosen number of tries, and that WSPR's tones sit at
     the chosen offset. Part of the transmit safety review above.
4. The separate transmit safety review of the FT8/WSPR setting paths.
