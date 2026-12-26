# Cloud session: docs vs the beta.4 release candidate (branch `cloud/b4-rc-docs`)

Base: `origin/cloud/b4-rc` (the beta.4 release candidate), HEAD
`4c73ddaa`. No radio in this session: every "not on a radio" note below is
a fact of this session, not a measurement.

The job: check that what the docs and the site tell people is true for the
release candidate's code, correct what changed, keep status words honest,
and rebuild and test the generated manual page. Publish nothing.

## 1. The authoritative lists (from the code)

Read from the code, not the docs:

- `firmware/src/app/menu_nav.c` — `menu_digi_modes` has **61** DIGITAL
  modes; `menu_digi_tiles` places them on **7** tile pages of 10
  (`MENU_DIGI_PAGES 7`, `MENU_DIGI_N 61`, `MENU_TILES 10` in `menu_nav.h`).
  Every one of the 61 is placed on a tile — **no mode is a dead key**.
- `firmware/src/app/app_tiles.c` — **40** of the pages are card apps
  (`\IC-705\APPS\NAME.BIN`).
- `firmware/build.py` `APPS` — the same 40 `.BIN` files are in the app
  build list (plus `TEMPLATE.BIN`, built but not on the card).

The 7 DIGITAL tile pages, as the code lays them out:

| Page | Tiles (code order) |
|---|---|
| 1 Decoders | FT8, CW, RTTY, PSK, OLIVIA, WSPR, HELL, SSTV, NAVTEX, ACARS |
| 2 Data and links | APRS, AIS, POCSAG, BBS, ARDOP, WINLINK, WL GW, PC TX, XARA, HOME |
| 3 Maps and field | CLOCK, SAT, POTA, SCOUT, FOX, HAMCLOCK, CONTEST, FIELD DAY, EMERGENCY, WEATHER |
| 4 Tools | KEYER (CW MEM), MORSE, VOICE MEM, DMM, APPS, PRESETS, WWV, CODE PLUG |
| 5 More decoders | JS8, JT9, CW SKIM, WEFAX, CUBESAT, PACKET, DSC, SELCAL, NWR SAME, ALE |
| 6 Digital voice | FREEDV, dPMR, DR, RPT DIR, P25 TRUNK |
| 7 Planning and awards | MAP, ROUTE, PROP, DX CLUSTER, AWARDS, MESSAGES, NETS, BEACONS |

SET has 19 groups (`MENU_SET_N 19`).

## 2. What was wrong, and the fix

The release candidate has merged many cloud app branches (`git log
--merges`: `b4-cloud2` "64 card apps", and the merges of `cloud/b4-nets`,
`b4-awards`, `b4-prop`, `b4-messages`, `b4-map`, `b4-route`, `b4-cubesat`,
`b4-dxc`, `b4-p25trunk`, `b4-packet`, `b4-battery`, `b4-wizard`,
`b4-webmic`, plus the SELCAL/ALE/NWR-SAME/DSC/BEACONS/WWV apps). The docs
and the site had not caught up.

### `docs/release/v0.6.0-beta.4.md` (DRAFT)
- Said NETS, AWARDS, PROP, MESSAGES, MAP, ROUTE, CUBESAT, PACKET, P25 TRUNK
  and DX CLUSTER were being built on their own branches and are **"not in
  beta.4"**. On the RC they **are** merged. **Corrected** that paragraph to
  say they are now card apps in the RC, PC-tested only, not on a radio.
- The "Pages now shipping as card apps" table listed ~17 apps. **Added**
  the rest that merged (DSC, SELCAL, NWR SAME, ALE, BEACONS, WWV, CUBESAT,
  PACKET, P25 TRUNK, NETS, AWARDS, PROP, MESSAGES, MAP, ROUTE, DX CLUSTER),
  each marked receive-only / display-only and PC-tested-only.
- Did **not** touch the "TO FILL IN" test results — no radio, no build run
  here; those are real results nobody has measured.

### `docs/MANUAL.md`
- The MENU 2 > DIGITAL tile table was stale and had **merge-duplicated
  rows** (five "5 More decoders" rows, two "6 Digital voice" rows) and was
  missing WWV, CODE PLUG (page 4), DSC/SELCAL/NWR SAME/ALE (page 5),
  P25 TRUNK (page 6) and BEACONS (page 7). **Replaced** it with the 7 rows
  above, from the code.
- The lead-in said "**six** pages of tiles"; the code has **seven**. Fixed.
- The "Coming card apps (beta.4 work in progress)" section said each app
  "**is not yet merged into a release**". On the RC they **are** merged.
  **Reframed**: each is now a card app in the beta.4 RC (tile, icon, in the
  build's app list), still PC-tested only and not tried on a radio. Every
  per-app "PC-tested only; not on a radio" line was kept word for word.
- Added one plain line that **DMR is the open standard used by MOTOTRBO**,
  and that ShackBox is not a Motorola product (task point 3). The manual
  already stated correctly that the hotspot links **D-STAR, DMR, YSF and
  M17** networks and that **P25 and NXDN networks are not built** — left as
  is.

### `site/apps/index.html`
- Listed only **24** card apps. **Added the 16 missing ones** (DSC, SELCAL,
  NWR SAME, ALE, CUBESAT, PACKET, WWV, P25 TRUNK, MAP, ROUTE, PROP,
  DX CLUSTER, AWARDS, MESSAGES, NETS, BEACONS), each with an icon from the
  page's existing sprite and an RX-only chip, in the right section (a new
  "Planning, nets and awards" section for the eight planning apps). The
  page now lists exactly the 40 card apps in `app_tiles.c`.

### `README.md`
- The "Digital modes" card-app paragraph named only the beta.3 seven and
  the first seventeen beta.4 apps and said "the first seventeen". **Updated**
  to list all the card apps the RC adds and to say, honestly, that as
  beta.4 card apps none has run on a radio yet.

### `docs/QUICK_START.md`
- Section 7 said "**six pages**"; the Tools/More-decoders/Digital-voice
  lists were short and the whole **Planning and awards** page was missing;
  the card-app list was incomplete. **Fixed** to the 7 pages and the full
  tile and card-app lists, with the honest "none has run on a radio yet".

### `docs/WHATS_NEW_BETA4.md` (new)
- Written for a ham, most useful first, with a **Known limits** section
  (task point 4). It states plainly: almost nothing has run on a radio;
  the receive apps have not decoded a real signal; **Transmit is OFF at
  power-on and every transmit feature — APRS beacon/digipeater, keyboard
  modes, hotspot — is bench-locked and not tried on the air**; **there is
  no general logbook and no log sending (LoTW/Club Log) — AWARDS and POTA
  only write an ADIF file to upload from a PC**; the joinable networks are
  D-STAR/DMR/YSF/M17 and **NXDN/P25 networks are coming**; Max TX Power
  starts at 100 % and power is not calibrated; most radios start on the
  Narrowest band plan.

## 3. Things checked and left as they were (already honest)

- **APRS transmit**: the manual already marks BEACON and TIMER "locked
  until their bench check"; the digipeater is under the automatic-control
  note. Left as is; called out as coming in WHATS_NEW.
- **Networks joinable now**: the manual's Digital-voice-modes and DV GW
  sections already say D-STAR/DMR/YSF/M17 link and P25/NXDN are not built.
- **Licences, rights notices and safety warnings**: not touched. The
  OpenDMR / codec2 / vocoder non-commercial notices, the "not from Icom",
  the transmit-OFF and dummy-load warnings and the EEPROM-privacy lines
  were all preserved.
- **MANUAL version header** still says it covers v0.6.0-beta.0 with "work
  toward beta.4 ... described as it is built." I left the baseline framing:
  it is internally consistent and labels all beta.4 work as PC-tested /
  not-on-a-radio, which is honest. A maintainer may want to retitle it to
  beta.4 at release; that is a judgement call, not a correctness fix, and
  is noted here rather than done.
- **Section 6 of QUICK_START** does not list the `\IC-705\APPS\` folder in
  its tree; section 7 explains it. Minor; left as is.

## 4. Tests

Run on this branch's working tree (node 22, python 3.13):

| Test | Result |
|---|---|
| `tools/site_test/test_site.mjs` | 203 checks, 0 failed |
| `tools/site_test/test_ideas.mjs` | 1256 checks, 0 failed |
| `tools/site_test/test_make_app.mjs` | 39 passed, 0 failed |
| `tools/site_test/test_release_json.mjs` | 50 checks, 0 failed |
| `tools/site_test/test_services.mjs` | 106 passed, 0 failed |
| `tools/site_test/test_contact_form.mjs` | 20 checks, 0 failed |
| `tools/test_manual_render.py` | 10 tests, OK |
| `python3 tools/manual_render.py --check` | exit 0 (page up to date) |

The generated manual page was rebuilt: `python3 tools/manual_render.py`
wrote `build/site/manual/index.html` (250,285 bytes) from the edited
`docs/MANUAL.md`, and the same bytes were copied into the live
`site/manual/index.html` (identical; the chrome from the bundled template
and the site page match).

### Not run, and why
- **`tools/site_test/test_site_real.mjs`** — needs a real release zip and a
  real Icom `.dat` package as arguments; this session has neither (and must
  not fetch Icom code). It printed its usage and did nothing. A check that
  did not run is **not a pass**.
- **No ARM firmware build, no radio, no simulator run, no Rust/C host
  tests.** This was a docs/site session on the RC; the code was read, not
  built. `python3 firmware/build.py`, `cargo test`, `make -C firmware/src
  test`, `test_tx_paths`, `test_stack_depth` and the simulator all-pages /
  all-apps tests were **not run here** — they belong to the code sessions.
- Nothing was transmitted, no network service was contacted, no licence,
  safety or band-plan code was touched.
