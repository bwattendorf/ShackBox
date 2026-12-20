# cloud/civ-safety: CI-V safety and the band-plan cross-check

Built by a cloud session on 2026-12-20 with no radio. PC-tested only;
nothing was ever sent to a radio. Not merged into master; Bruce's local
session reviews and merges. firmware/ was read, not changed: firmware
changes are proposals at the end.

Sources (docs/PROVENANCE.md): sq6emm's `UNDOCUMENTED_CIV.md` and
`FREQUENCY_RANGES.md` (MIT) and Icom's published CI-V reference. The
sq6emm GitHub repository was not reachable from this session's GitHub
access, so both documents were read through a web-page fetch that returns
a summary of the page, not the raw file. The tables below were rebuilt
from that summary: **check them once against the two files themselves**
(a 5-minute read). The service passwords in UNDOCUMENTED_CIV.md were
deliberately not copied anywhere. sq6emm's icap-sdk (GPL apps) was not
opened.

## Task A: what was built

- `crates/civ/src/guard.rs`: `RULES`, the ONE refused list. The radio
  side (`command::decode`) checks it before anything else, so no later
  match arm can ever pick up a refused frame; the answer is NG and the
  `Radio` callbacks are never called. `guard::forbidden(cmd, payload)` and
  `guard::check_bytes(frame)` let a PC tool check a frame before sending
  it; `check_bytes` also refuses anything that is not exactly one
  well-formed frame (so a forbidden frame cannot hide behind an allowed one
  in the same write).
- `tools/civ_guard.py`: the same table for the Python tools
  (`check_frame()` raises `Forbidden`); `tools/test_civ_guard.py`. A Rust
  test parses the Python file and fails if the two tables ever differ. No
  tool in the repo sends CI-V today (they all use ShackBox's own console),
  so nothing had to be wired; any future tool that writes CI-V must call
  `check_frame()` on every frame.
- ffi: `sbx_civ_forbidden(cmd, p, n)` (0, or the rule's number from 1);
  `shackbox_civ.h` lists the refusals; `c/test_civ.c` walks D0..EF.
- `Refused` gained `Service` and `Undocumented`.

### The refused list (first match wins)

| Command | Matches | Why |
|---|---|---|
| `1A D0`..`1A EF` | any data, or none | stock's undocumented service block: factory reset with no password (`D0`, `E1`), service/alignment mode (`E0`, `E2`), service and calibration writes (`E3`, `E5`, `D7`), service flag next to the region code (`D1`), and the rest. Reads in the block (`D5` region code, `D6`, `D8`) are refused too, so no one has to judge which subs are safe |
| `1A 05` + 3 or more bytes | setting writes | the transmit switch, power cap and every other setting |
| `1C 00` + data | set TX/RX | PTT keys the radio (`1C 00` alone, the status read, is allowed) |
| `1C 01` + data | tuner / TUNE | keys the radio |
| `17` | anything | CW message send |
| `28` | anything | voice memory send (also set-only and undocumented on the IC-705) |
| `22 00` | anything | DV data send |
| `16 46` + data | VOX on/off | lets audio key the radio |
| `24 00` + data | TX output power setting | |
| `24` other | anything | undocumented on the IC-705 (2-byte sub, purpose unknown) |
| `1E 03` | anything | user-set TX band edges (band limits) |

Everything not in the responder's command table is NG as before (default
deny); RF POWER writes (`14 0A`) still go to the radio, which clamps them
to the cap. Flash/EEPROM: no documented or undocumented command in the
sources is described as a flash or EEPROM write as such; the ones that
write calibration or service data are all inside `1A D0..EF`, and setting
writes are `1A 05`. Both are refused.

### Tests (all ran, all pass)

`crates/civ/tests/guard.rs` (8 tests):
- every sub D0..EF with no data, every single data byte 00..FB, and random
  data of every length up to the frame limit (4 per length): decoded as
  `Refused::Service`, answered NG, the radio never called (a spy radio
  counts calls: 0), the model unchanged, `refused` count = frames;
- the block's edges: every `1A` sub 00..FB is Service iff D0..EF, and D0
  under any other command is not;
- each rule refused by the responder without calling the radio;
- `decode` refuses exactly what `forbidden` forbids, for every command x
  every sub x five data shapes (about 320 000 frames);
- the task's list (resets, service mode, writes, PTT, tuner, CW/voice/DV
  send, VOX, power setting, band edges) all forbidden; ordinary reads and
  tuning not;
- `check_bytes`: allowed frames pass, every service sub refused, malformed
  and glued frames refused;
- the Python table equals the Rust one;
- 200 000 random frames (half of them `1A`): protected settings never
  change, never transmits, RF POWER never above the cap.

Failing first: with the `1A D0..EF` rule deleted, 5 of the 8 fail.
`python3 tools/test_civ_guard.py`: ok. `test_civ` (C): ok, 51 frames,
35 refused.

## Task B: band plan cross-check

- `crates/civ/src/bandplan.rs`: the five stock IC-705 transmit plans as Hz
  edges (no_std, `Plan::allows(lo, hi)`).
- `crates/civ/tests/bandplan.rs`: reads `firmware/src/drivers/tx_guard.c`
  as text (both `tx_guard_bands`, with both sides of
  `#if TX_GUARD_70CM_FROM_420`, and `tx_guard_bands_jp`) and prints every
  difference against each plan:
  `cargo test -p civ --release --test bandplan -- --nocapture`.
  It asserts only the safety facts: ShackBox's default US table lies
  inside stock plan 1 (USA), and its Japanese table inside plans 0 and 1.
  Both hold today.

### Stock plans (MHz, from FREQUENCY_RANGES.md)

| Plan | Region | 160 m | 80 m | 60 m | 40 m | 6 m | 4 m | 2 m | 70 cm |
|---|---|---|---|---|---|---|---|---|---|
| 0 | Europe (destination 13) | 1.800-2.000 | 3.500-4.000 | 5.255-5.405 | 7.000-7.300 | 50-54 | - | 144-146 | 430-440 |
| 1 | USA (destination 12) | 1.800-2.000 | 3.500-4.000 | 5.255-5.405 | 7.000-7.300 | 50-54 | - | 144-148 | 430-450 |
| 2 | UK / Europe with 4 m | 1.810-2.000 | 3.500-3.800 | 5.255-5.405 | 7.000-7.200 | 50-52 | 70.000-70.500 | 144-146 | 430-440 |
| 3 | UK | 1.810-1.850 | 3.500-3.800 | 5.255-5.405 | 7.000-7.200 | 50-52 | 70.150-70.250 | 144-146 | 430-440 |
| 4 | restrictive (Region 1) | 1.800-1.825 | 3.500-3.540 | - | 7.000-7.100 | 50-54 | - | 144-147 | 430-440 |

30 m to 10 m are the same in all five (10.100-10.150, 14.000-14.350,
18.068-18.168, 21.000-21.450, 24.890-24.990, 28.000-29.700). **No plan for
Japanese radios is given in the source.**

### Differences (edges inclusive; "above 146" means from 146.000001)

US table (`TXG_REGION_US`), default build (`TX_GUARD_70CM_FROM_420 0`):
- vs plan 1 USA: **ShackBox transmits nowhere stock does not.** Stock
  allows 60 m (5.255-5.405), ShackBox refuses it.
- vs plan 0 Europe: ShackBox may transmit above 146-148 and above
  440-450 where stock does not ⚠. Stock allows 60 m, ShackBox refuses.
- vs plan 2 UK/EU 4 m: ShackBox may transmit 1.800-1.810, above 3.8-4.0,
  above 7.2-7.3, above 52-54, above 146-148, above 440-450 ⚠. Stock
  allows 60 m and 70.0-70.5, ShackBox refuses.
- vs plan 3 UK: as plan 2, plus above 1.850-2.000 ⚠. Stock allows 60 m
  and 70.15-70.25, ShackBox refuses.
- vs plan 4 restrictive: above 1.825-2.0, above 3.54-4.0, above 7.1-7.3,
  above 147-148, above 440-450 ⚠. Nothing stock allows is refused.

US table with `TX_GUARD_70CM_FROM_420 1` (not the default): all of the
above, plus **420-430 MHz against every plan, including stock USA** ⚠.

Japan table (`TXG_REGION_JP`), against each plan (there is no stock J
plan to compare with):
- vs plan 0 and plan 1: ShackBox transmits nowhere stock does not. Stock
  allows the gaps between Japan's 1.9/3.5/3.8 MHz pieces, above 3.805-4.0,
  60 m, above 7.2-7.3 (plan 1 also above 146-148 and above 440-450);
  ShackBox refuses them, which is correct for Japan.
- vs plan 2: ShackBox may transmit 1.800-1.810, above 3.800-3.805,
  above 52-54 ⚠.
- vs plan 3: 1.800-1.810, above 1.850-1.875, 1.9075-1.9125, above
  3.800-3.805, above 52-54 ⚠.
- vs plan 4: above 1.825-1.875, 1.9075-1.9125, above 3.54-3.58, the
  3.599-3.805 pieces, above 7.1-7.2 ⚠; stock allows above 146-147,
  ShackBox refuses.

⚠ = ShackBox would let a radio of that plan transmit where its own stock
firmware would not. That matters because the firmware tells only E from J
(`firmware/src/app/radio_region.c`): **every E radio gets the US table,
so a European (plan 0) IC-705 running ShackBox may transmit on 146-148
and 440-450 MHz, and a UK one (plans 2/3) on more**, where stock does not.
The Japanese table is the MIC's allocation, so for a J radio it is the
right one; it only exceeds the restrictive and UK plans, which no J radio
is likely to carry (to be confirmed on a J radio's destination code).

All of this is edges only: tx_guard also keeps the whole emission inside
the band, which this comparison does not model. A plan is what stock's
hardware permits, not what a licence permits.

## Firmware changes proposed (for the laptop; Bruce decides)

1. **Intersect with the radio's own stock plan** (most important): read
   the destination / plan number (the firmware already reads the
   destination code from the sub-CPU and EEPROM for E/J in
   radio_region.c) and refuse any frequency the radio's stock plan would
   refuse, on top of tx_guard's legal table. Until the plan number can be
   read reliably, consider an explicit SET choice (US / Europe / UK / ...)
   whose default for an unknown E destination is the most restrictive.
   Needs: the mapping from destination code to plan 0..4, checked on a
   US and, ideally, a European radio. Test: each plan's edges +-1 Hz.
2. `TX_GUARD_70CM_FROM_420 1` transmits 420-430 MHz, which no stock plan
   allows: keep it off, or note it as beyond stock's own limits.
3. 60 m: stock US/EU/UK plans allow 5.255-5.405; ShackBox refuses it
   everywhere (US 60 m is five channels with power and emission rules).
   No change needed for safety; listed in case Bruce wants 60 m later.
4. 4 m (70 MHz) for UK/EU plan 2/3 radios: stock allows it, ShackBox
   refuses. Only relevant if ShackBox gets a UK/EU table.
5. firmware/src/app/civ.c already refuses `1A D0..EF` first of all
   (`civ_service_sub`, tested in firmware/src/tests). Consider also
   refusing the undocumented `24 xx` explicitly (today it is NG by default
   deny, which is enough), and using `sbx_civ_forbidden` or the same
   table in a firmware test so the C responder and `guard::RULES` cannot
   drift.

## Not done / not tested

- Nothing was sent to any radio (by design).
- The source documents were read as a page summary, not the raw files;
  recheck the table edges and the service sub list against them.
- The plan for Japanese radios is unknown (not in the source).
- The destination-code-to-plan mapping is unknown; the firmware's E/J
  detection was read, not run.

## Checks that ran (2026-12-20, all pass)

- `cargo test --workspace --release`: 266 test binaries, 1599 passed,
  0 failed, 30 ignored (other crates' real-recording tests); `abi_guard`
  included.
- `cargo clippy --workspace --all-targets -- -D warnings`: clean.
- `cargo build --release -p shackbox-ffi --target armv7a-none-eabihf`: ok.
- `make -C crates/shackbox-ffi/c test` (with a fresh clone of Open705
  develop for `modes.h`): every C test passes; `test_civ`: 51 frames,
  15 ok, 35 refused.
- `python3 tools/test_civ_guard.py`: ok.
- Not run: `cargo fmt --check` is not clean for crates/civ, but it was not
  clean on master either (63 diffs before this branch), so it was left
  alone; the firmware's own tests (firmware/ not changed).
