# cloud/settings-bytes — one byte map for SETTINGS.BIN and an overlap test

Branch `cloud/settings-bytes`. No new settings field and no behaviour
change: this is documentation plus one test, so the several branches that
each want to append a field at the first free byte (864) have one agreed
plan and a check that catches a clash.

## What was built

- **`firmware/docs/SETTINGS_MAP.md` — a "Forward plan: bytes 864 and up"
  section.** The struct ends at byte 863; 864 is the first free byte. The
  section gives the agreed allocation and merge order for the in-flight
  branches, each renumbered to its slot in this order (so the ones already
  pushed need no edit until they merge, and no branch ever takes a byte
  below 864, so older/shorter files keep reading the new bytes as 0):
  1. **sharc-rx** (first, keeps 864..869): `864` WFM de-emphasis,
     `865`/`866`/`867` NB level/depth/width, `868` NR level, `869` MULTI
     monitor level.
  2. **hs-transcode**: `870` XCODE (its branch has it at 864 → 870).
  3. **rx800** (`cloud/rx800-build`, pushed): `871` `rx800_on` (its branch
     has it at 864 → 871).
  4. **freedv**: `872` `fdv_mode` (its branch has it at 864 → 872).

  Then pad `873..875`; final size **876** (version stays 3, a longer
  layout). The section also adds a **distinctive-ON-value** note: because a
  cross-branch card can carry a different field at a byte, anything that
  enables transmit or out-of-band receive must use a distinctive ON value
  (e.g. `0x5A`) rather than `1`. `rx800_on` (opens 470..900 MHz receive) is
  the one that needs it — change `RX800_ON = 1` to `0x5A` at the merge; its
  branch writes byte 864 = 1, which the merged build reads as sharc-rx's
  WFM de-emphasis (benign) while `rx800_on` at 871 reads 0 (off) from every
  current file. XCODE, `fdv_mode` and the sharc-rx audio bytes do not key
  or open out-of-band receive, so a plain `1`/index is fine for them.

- **`firmware/src/rtos/settings.h` — a comment** after the last field
  (`pad862`) naming byte 864 as the frontier and pointing at the Forward
  plan. No field was added; `sizeof(struct settings)` is unchanged at 864
  (checked with gcc `offsetof`/`sizeof`).

- **`firmware/tools/test_settings_bytes.py` — the one new test** (wired
  into `src/Makefile`'s `test` target after `test_sd_paths`). It reads
  `struct settings` out of `settings.h` and lays it out the way the C
  compiler does (natural alignment: 1/2/4 for `uint8_t`/`uint16_t`/
  `uint32_t`, struct padded to 4), then checks:
  - every field's **documented byte** (the `>=3`-digit number at the head
    of its own comment — `640`, `byte 412`, `729..759`, trailing; `613:`,
    `760:`, `764..775:`, strict `NNN:`/range leading; 1–2-digit tokens are
    values and skipped) equals the offset the layout gives it, so two
    fields cannot both claim one byte without one disagreeing with where it
    really lies;
  - field offsets strictly increase (no field at or before the one before);
  - `SETTINGS_MAP.md`'s "`<N>` bytes of data" equals the computed size, and
    its table ranges start at 0, don't overlap, run on without a gap, end
    at size − 1, and each range's first byte is a real field offset.
  It also feeds itself three bad inputs (a field documented at the wrong
  byte, a map with two ranges over the same bytes, a map with the wrong
  size) and checks each is caught.

## The actual branch situation (2026-12-22)

The task named `origin/sharc-rx`, `hs-transcode` and `freedv-app`, but only
`cloud/rx800-build` is pushed to origin and touches `settings.h` (it adds
`rx800_on` at 864 with `pad865[3]`). `cloud/qsl-match` also diffs
`settings.h`, but it is on an **old base** (its diff removes bytes 728..863)
and adds no field at 864, so it is not a 864 claimant — it just needs a
rebase. sharc-rx, hs-transcode and freedv-app are described by Bruce but
not on origin here, so their field names in the plan are provisional; the
plan fixes their final bytes and merge order for when they land. No
branch's code was renumbered (as instructed) — the plan records the target
and the laptop renumbers at each merge.

## What was tested (host, this container)

- `tools/test_settings_bytes.py`: **142 checks, 0 failed** (exit 0), run
  from both `firmware/` and `firmware/src/` (the Makefile's cwd).
- End-to-end negative proof: a crafted `settings.h` with two fields both
  documented at byte 864 **fails** (the second is reported "documented at
  864 but lies at 865", and the map size mismatch is caught), exit 1.
- `gcc` `offsetof`/`sizeof` cross-check: the Python layout parser matches
  the compiler exactly (`sizeof` 864; `tx_region` 313, `fpga_choice` 348,
  `hsx_net` 464, `startup_cw` 728, `ft8_off` 776, `pskrep` 861, and more).
- Regression: `test_settings` (C host test) **8053 checks, 0 failed** after
  the comment change (needed `dosfstools`/`mtools` installed in-container);
  `test_tx_paths` (parses `settings.h`) **37571 checks, 0 failed**.

## What was NOT done

- Not built for ARM and not run on a radio (host and doc only; nothing to
  run on a radio here).
- The in-flight branches were not edited or merged (plan only, as asked).
  `rx800_on`'s ON value is still `1` on `cloud/rx800-build`; the 0x5A change
  is a recommendation in the plan for the laptop to apply at the merge.
- The full `make -C firmware/src test` suite was not run end to end (it
  builds every host test and the modes host library); the settings-related
  tests above were built and run individually.
