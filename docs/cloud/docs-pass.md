# cloud/docs-pass: user docs for the December changes

Branch `cloud/docs-pass` (cloud session, 2026-12-20, scheduled run). Docs
only: README.md, docs/INSTALL.md, docs/MANUAL.md and one line in
docs/TX_HOOKS.md. Nothing in firmware/, site/, CLAUDE.md or any Rust or C
file was touched. Not merged.

## Where the facts came from

Only what is on GitHub: master (d6e77146), whose `firmware/` holds the
overnight-merge build of 2026-12-20 (UI self-test 215 passed, 0 failed, 1
skipped on the radio, per its merge commit), the cloud/* branches and
CLAUDE.md. **int17 and int18 (the laptop's newer builds, int17 on the
radio 2026-12-20 night) are not on GitHub**, so anything that exists only
there could not be seen. Items Bruce described that are not in master's
`firmware/` are written up as **COMING**, never as present.

Labels added to the README's status table: **BETA** (ran on a radio,
lightly tested) and **COMING** (not in a loadable build, or not run on a
radio). The existing ON RADIO / PC-TESTED labels stay.

## Each item

| Item | Label used | Evidence |
|---|---|---|
| Holiday Morse greeting (24-25 Dec, local date, speaker only) | COMING | Library only: `sbx_cw_sidetone_*` (crates/cw sidetone, PC-tested, docs/cloud/xmas-morse.md). No firmware caller in master `firmware/src` (grep for sidetone/holiday/christmas finds only the header). |
| Transmit band plans by country; unknown radios get the narrowest | COMING | `crates/civ/src/bandplan.rs` has the five stock plans (PC-tested). Master firmware `app/radio_region.c`: E radio = US plan, J = Japan (locked), unknown/mismatch = every keying held. CLAUDE.md Fix (HIGH) still open. |
| 4 m (70 MHz), UK plan only, locked | COMING | Master `drivers/tx_guard.c` refuses 4 m ("no US allocation"). Only the civ table knows 4 m. |
| PRESETS page | COMING | Library only (`crates/presets`, docs/PRESETS.md says no page yet). |
| WEATHER page | COMING | Library only (`crates/weather`, docs/cloud/weather.md). `cloud/weather-fetch` has no commits beyond master. |
| Web PTT (OFF, password, 30 s) | COMING (in the test build, not tried on a radio) | Master `app/web_ptt.h`: OFF unless saved byte is ON, needs CONSOLE_PASSWORD, 1.5 s heartbeat, 30 s max key-down, through tx_guard (TXG_SRC_WEB 31 s). No record of it keying on a radio. CLAUDE.md Fix: the Wi-Fi task calls float code without an FPU context (fix in int18), so the docs say leave it OFF. |
| PSKReporter spotting (4-character grid) | COMING | Library only (`crates/pskreport`, OFF by default). No firmware code. |
| KEYER 6-48 WPM | BETA (SEND keyed on the radio), 6-48 for SEND COMING | KEY SPEED 6..48 in master `app/radio_ui.c`; `drivers/cw_key.h` still CW_KEY_WPM_MAX 40, so SEND is refused above 40. KEYER M1 SEND keyed 13.4 s into the dummy load at 1 % on int16.3 (CLAUDE.md, 2026-12-19). |
| FPGA choice | ON RADIO (receive) | Master `rtos/settings.h` FPGA_CHOICE_DEFAULT 1 (Open705's when FPGATEST.BIN is present; saved Stock stays Stock); overnight-merge ran on the radio on Open705's FPGA; FT8/NOAA/S-meter receive checks on both FPGAs (CLAUDE.md 12-19). Transmit on it: refused by default; CLAUDE.md Fix (sideband pairing) says keep it refused. |
| Known issue: plug USB in after switching on | Known issues in README, INSTALL, MANUAL | CLAUDE.md Fix (HIGH), 2026-12-20, with Bruce's workaround. |

Also corrected while there (transmit facts the docs had wrong):

- **PTT Lock**: OFF at every start since the 2026-12-19 builds (master
  `drivers/tx_guard.c` line ~1249); the docs said ON at every power-up.
  The MANUAL keeps "ON in int14" because it covers int14.
- **Transmit switch and Max TX Power** were marked "not yet tried on a
  radio". CLAUDE.md records bench runs (2026-12-19, dummy load, 1 %):
  refused while OFF, cut 7 ms after OFF, `tx power 50` did not raise the
  output. Now BETA, with "spectrum, deviation and spurs not measured".
- Known issues lists also name the KEYER refusal-message bug and the FM
  S-meter reading high on V/UHF (both CLAUDE.md Fix items).

## Differences between Bruce's description and the code (for Bruce)

1. **KEYER 6-48 WPM**: only KEY SPEED is 6..48. The KEYER's SEND
   (`cw_key`) accepts 5..40, so 41..48 is refused. The docs say "SEND up
   to 40 WPM for now". (If int17/int18 fixed it, update the docs then.)
2. **PSKReporter, 4-character grid only**: the library takes 4 **or** 6
   characters (`crates/pskreport/src/grid.rs`). The docs say "planned: 4
   characters only".
3. **Band plans by country, narrowest for unknown radios**: master gives
   every E radio the US plan, and an unknown region **holds all transmit**
   (not "narrowest plan"). Docs describe today's behaviour and mark the
   rest coming, with a "keep to your own licence" warning for Europe/UK.
4. **4 m, UK plan only**: refused everywhere in master. CLAUDE.md
   (civ-safety item 7) still says "Bruce decides if wanted"; this task
   says UK plan only, locked. Docs mark it coming.
5. **Holiday greeting on Dec 24-25 by local date**: the library's own doc
   plans a SET > Display > Start-up Morse setting with the greeting at
   every start, not a date rule. No firmware either way. Docs describe
   Bruce's version as coming and say "a setting to turn it off is
   planned" without naming the menu.
6. **PRESETS and WEATHER pages**: libraries only; no page in master.
7. **FPGA default**: master now defaults to Open705's FPGA when
   FPGATEST.BIN is on the card, while CLAUDE.md says the release pins
   VA3BPF's original build and transmit on it stays refused. The docs say
   "transmit on Stock" everywhere.
8. **Web PTT 30 s limit**: matches the code (WEB_PTT_MAX_KEY_MS 30000).
   Not tried on a radio, and the FPU Fix item is open, so it is COMING,
   with "leave it OFF".

## Links

- Checker (scratch script, not committed): every Markdown link, image and
  `href`/`src` in README.md, docs/*.md and docs/cloud/*.md; relative
  paths must exist, `#anchors` must match a heading (GitHub slug rules) in
  the target file. Tested on a made-up file with a bad anchor and a
  missing file (both caught). Result: **all relative links and anchors
  resolve**, including every one added in this pass. Nothing to fix.
- External links (104, curl through the sandbox proxy): 59 answered 200.
  Not checkable from here: every github.com page (the proxy answers 403;
  `gh api` is limited to this session's repositories), including
  `github.com/va3bpf/Open705` and the beta bug report form
  (`.github/ISSUE_TEMPLATE/beta-bug.yml` exists in this repo, so that one
  should be fine); manualslib.com, manualowl, manualmachine, fccid.io,
  winlink.org, wsjt.sourceforge.io, audioholics, siliconexpert (403 to a
  script); youtube (429); community.apache-labs.com, pd5dj.nl,
  gh.r-mj.com (connection failed). None of these were added in this pass;
  they sit in research docs and docs/cloud. Check them from a browser.
- `git push` notes the repository moved from `bwattendorf/shackbox` to
  `bwattendorf/ShackBox` (same repository, case only).

## Checks that ran

- The link checker above.
- No Rust or C was touched, so `cargo test` was not run.

## Left to do

- When int17/int18 reach master, recheck each COMING row (holiday
  greeting, KEYER 48 WPM, band plans, 4 m, PRESETS, WEATHER, PSKReporter,
  Web PTT FPU fix) and move it to BETA or ON RADIO only after it runs on a
  radio.
- The MANUAL still describes int14 page by page; a full rewrite for the
  newer builds was not done (only the rows and sections above).
- site/ was not touched (workbench entries are the laptop's job).
- docs/FEATURES.md, BACKUP.md and the other guides had nothing on these
  items and were left as they are.
