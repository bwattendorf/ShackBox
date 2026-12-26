# Cloud queue status

## beta.4, the release candidate (kept up to date by the laptop)

Checked against GitHub 2026-12-25, about 06:05 ET on 2026-12-26. "Based on" comes from
Bruce's list; for every branch on GitHub it was checked in Git.
Status: **in RC** = merged in `cloud/b4-rc`; **in RC-next** = merged in
`cloud/b4-rc-next` only; **pushed** = finished, with a report, not merged;
**report-only** = a review, nothing to merge but its report; **started** =
the branch exists, no report yet; **not on GitHub** = no branch yet.

| Branch | Based on | Status |
|---|---|---|
| `b4-rc` | `b4-merge-2` + `b4-laptop` + the finished branches | the first release candidate (4c73ddaa); kept as it is for the cloud jobs testing it. Its full test: 19.2 million checks, 12 failed (4 tests), all fixed in RC-next |
| `b4-rc-next` | `b4-rc` + `b4-log-base` | **the release candidate now** (f2c184a7): every transmit feature open, 100 %; the online update and the first half of the logging work, with the needed marks, are in; new: the hotspot in AUTO with three networks, P25 reflector sound, a password for each server. Builds for the radio with 41 apps; full test 43,052,652 checks, 0 failed. The radio on the bench runs the version before these (9b18f202), receive proven after a real power-on. Not proven yet: transmit at full power, the hotspot with a real handheld and network, the online update on a radio |
| `b4-laptop` | `beta4` | in RC |
| `b4-log-base` | `b4-integration` + the three log libraries | in RC-next |
| `b4-log-core` | `beta4` | in RC-next |
| `b4-log-rules` | `beta4` | in RC-next |
| `b4-log-tq8` | `beta4` | in RC-next |
| `b4-log-awards-fix` | `b4-rc-next` | in RC-next |
| `b4-log-store` | `b4-log-base` | in RC-next. Until `b4-log-app` lands, AWARDS and "worked before" do not see contacts logged by the card apps (**must be fixed before the release**) |
| `b4-log-cert` | `b4-log-base`, then `b4-rc-next` | running: the store policy pushed (393c4fb3), then the certificate store and the LOG SEND screens; not merged |
| `b4-log-entry` | `b4-rc-next` | merged up to 29c2e6f3. Step 1 of the second half (the time of the press) (fee507dd) is in RC-next. **Continuing** (12-26): steps 2 to 6, the LOG keys in the card apps, JS8 too |
| `b4-log-app` | `b4-rc-next` | merged up to 8c82b3cd (the LOG app opens and lists; AWARDS and the station page read the one logbook). **Continuing**: search is in RC-next (9876a96b; FIND now starts from any band and mode, a fault fixed on the laptop); left: correct, delete, export, import, backup |
| `b4-log-needed` | `b4-rc-next` | in RC-next, repaired on the laptop (one lock for the store, large logs, contacts logged while the marks are on, repeater and hotspot calls). Country, zone and state marks and confirmations from LOG.STA are in too, not tried on a radio; nothing more for the cloud here |
| `b4-log-upload` | `b4-rc-next` | hold until `b4-log-cert` is merged |

The four logging jobs above are merged one at a time (planned: entry, app, needed, cert; the order may change with who finishes first). After each merge: page numbers, tiles, icons, app list and language files are checked for collisions, then a radio build.

| `b4-merge-2` | `b4-integration` | in RC |
| `b4-lang-size` | `b4-integration` | in RC |
| `b4-app-exit` | `b4-integration` | in RC |
| `b4-upgrade` | `b4-integration` | in RC |
| `b4-soak` | `b4-integration` | in RC |
| `b4-rc-plan` | `b4-integration` | in RC |
| `b4-review-update` | `b4-integration` | report-only; in RC |
| `b4-ui-deep` | `b4-integration` | in RC-next; no UI faults found (107 pages, 8025 inputs) |
| `b4-update-fix` | `b4-integration` | in RC-next with a second fix round and its safety reviews passed. **No update is signed until the 7 radio points in `update-radio.md` pass** |
| `b4-review-digi` | `b4-aprs-tx` | report-only; findings fixed by `b4-digi-fix` |
| `b4-review-roots` | `b4-wifi-roots` | report-only; findings fixed by `b4-roots-fix` |
| `b4-digi-fix` | `b4-aprs-tx` | in RC-next |
| `b4-roots-fix` | `b4-wifi-roots` | in RC-next (OFF by default) |
| `b4-rc-test` | `b4-rc` | in RC-next; **gate passed** (computers only, no radio) |
| `b4-rc-txreview` | `b4-rc` | in RC-next; **gate passed**: nothing Critical, High or Medium |
| `b4-review-fixes` | `b4-rc` | report-only, done: merge both fix branches |
| `b4-net-nxdn-p25` | `b4-rc` | in RC-next. P25 and NXDN reflectors: caller IDs only, no sound and no talk (no permitted description of the voice part) |
| `b4-net-voice` | `b4-rc` | in RC-next, with its room handling fixed and the page linked into the radio's program |
| `b4-rc-docs` | `b4-rc` | in RC-next, corrected: the transmit features ship open |
| `b4-dv-lab` | `b4-rc-next` | in RC-next: the hotspot chain works against a private test network on a PC, all six networks |
| `b4-mmdvm-modem` | `b4-rc-next` | pushed; **not going into the release**: Bruce wants the radio to be the hotspot itself, not a modem for a Raspberry Pi |
| `b4-hotspot-auto` | `b4-rc-next` + `b4-dv-lab` | finished; wired into the radio on the laptop (settings, LINKS page, task; full test clean). In RC-next (f2c184a7) after two independent transmit reviews, their faults fixed; not tried on a radio or a real network yet. Being added on the laptop: encrypted DMR calls blocked, the JS8 dictionary from the card |

On the laptop, finished but not merged: faster DMR/YSF/NXDN to D-STAR voice conversion (waits
for its timing on the radio); the time from the radio's clock chip; P25 reflector sound. NXDN
reflector sound waits for a recording by Bruce.

For every job that continues: merge `cloud/b4-rc-next` (f2c184a7 or later) first. It has a fix in
`app/qso_resolve.c`: the last part of a log was not read before.

Standing notes:

1. `crates/awards` and `crates/dxcluster` are edited only by
   `b4-log-awards-fix`. Check every other branch for changes there before
   each merge: `git diff --name-only cloud/b4-rc-next...cloud/BRANCH --
   crates/awards crates/dxcluster`. None at this check.
2. `b4-rc-test` tests the older `b4-rc` tree. Compare its awards findings
   with `b4-log-awards-fix` before fixing anything twice.
3. The release candidate is not called good until the reports of
   `b4-rc-test` and `b4-rc-txreview` are read and anything serious is fixed.
4. Every feature goes into this release; after that, bug fixes only
   (Bruce, 2026-12-25). Nothing merges to `master` or `beta4` by itself.
5. No update is signed before the online update passes its points on the radio.
6. Logging: `b4-log-base` is already merged in `b4-rc-next`. Finished logging
   branches land there, `b4-log-store` before its four dependents. The
   `test_lang_card` failure exists on `b4-log-base` only.

---

# Older notes (2026-12-22)


Written from the chat session (not the laptop). Snapshot: 2026-12-22 ~14:45 ET.
These are the cloud/* tasks fired today from chat, plus the merge-order caveats
and the things I was unsure of. Read this before merging the new branches.

## Fired 2026-12-22 ~13:56 ET (batch A, 7 tasks)

- cloud/ram-find        — free >=8 KB static RAM (lend-on-open). firmware/.
- cloud/test-fixes      — fix 3 broken test tools (test_update.c -DUPD_NO_LIB,
                          sim link since 7faf19e49, test_dsp_boot.py L332). tests/sim/tools.
- cloud/settings-bytes  — reconcile the byte-864 collisions; one byte map + an
                          overlap test. settings.h comments / SETTINGS_MAP.md / one test.
- cloud/web-auth        — web-audit M1 (console pw out of URL -> POST + cookie),
                          M2 (TCI 40001 auth). firmware/src/wifi.
- cloud/my-call         — one callsign; DV follows My Station until edited. firmware/.
- cloud/p25-phase2      — RX-only P25 Phase 2 framing (no vocoder, no decrypt). library.
- cloud/riscon-research — is RISCON Phase 1/2, in-band, encrypted. docs only.

## Fired 2026-12-22 ~14:42 ET (batch B, 6 tasks)

- cloud/ram-rec          — lend rec.c staging buffers (~65 KB) from heap, free on every
                           exit path (the specific change ram-find identified). firmware/.
- cloud/tinysa-tool      — tools/tinysa_log.py for the bench (harmonics/sideband dBc,
                           overload guard). tools/ + docs. **DEADLINE: tomorrow evening**
                           (Bruce's bench session).
- cloud/p25-trunk-follow — P25 Phase 1 trunk FOLLOW loop in the scanner (park/grant/
                           IDEN_UP/tune/return), all tunes via radio_can_tune. firmware/.
- cloud/small-fixes      — 5 small bugs, one commit each (KEY SPEED range, FPGATEST.BIN
                           recheck, tx-on clamp message, `bt found` name, KEYER double-tap).
- cloud/heard-fetch      — wire crates/heardmap into the Wi-Fi fetch path + CLOCK layer. firmware/.
- cloud/release-notes-refresh — bring v0.6.0-beta.0 notes / README / launch in line
                           with master. docs/site text only.

## DEPENDENCIES — merge these in order

1. cloud/p25-trunk-2 (crates/p25 TSBK decode) BEFORE cloud/p25-trunk-follow (the scanner
   follow loop builds on it). p25-trunk-follow was told to branch from cloud/p25-trunk-2
   if crates/p25 isn't on master yet — check its doc for which base it used.
2. cloud/heard-map (crates/heardmap parser) BEFORE cloud/heard-fetch (which wires it in).
   heard-fetch was told to branch from cloud/heard-map if the crate isn't on master.
3. cloud/ram-find (the audit/finding) BEFORE cloud/ram-rec (the actual buffer lending).
   ram-rec has the buffer names embedded so it can run now, but land it after ram-find.

## SETTINGS BYTES — single source of truth

- cloud/settings-bytes is the AUTHORITY for the byte map. Several branches claim byte 864
  (sharc-rx 864..869, hs-transcode 864 XCODE, freedv-app 864 fdv_mode, rx800-build 864).
- cloud/my-call also takes a new settings byte for its "own call" flag. Let settings-bytes'
  final map decide my-call's number, not the other way round.
- Proposed merge order from settings-bytes: sharc-rx, hs-transcode, rx800, freedv — follow
  its doc, and run its overlap test after each merge.

## SHARED Wi-Fi HTTPS FETCH PATH — watch for collision

- cloud/weather, cloud/propagation, cloud/pskreporter and cloud/heard-fetch all use the
  same WEATHER-style HTTPS fetch plumbing. Keep it ONE thin shared layer; expect a conflict
  in the Wi-Fi task at the int16 merge if two of them each added their own copy. heard-fetch
  was told to build behind a stub if no shared path exists yet and say so.

## FIRMWARE/ BRANCHES = SERIAL MERGE

These all touch firmware/ and must merge one at a time with CI between:
ram-find, web-auth, my-call, settings-bytes (batch A) + ram-rec, p25-trunk-follow,
small-fixes, heard-fetch (batch B). settings-bytes and release-notes-refresh are
low-conflict (comments/docs). riscon-research, p25-phase2, tinysa-tool are library/docs/tools
(no firmware/ scanner collision).

## THINGS I WAS UNSURE OF (for you to confirm on the laptop)

- Whether crates/p25 (from p25-trunk-2) and crates/heardmap (from heard-map) are already on
  master. I could not confirm master's state from chat. The two dependent tasks self-detect
  and branch from the crate branch if needed — verify in their docs/cloud/*.md which base
  they chose before merging.
- p25-trunk-follow (Phase 1) and p25-phase2 (Phase 2) are different phases, both RX-only —
  not duplicates. RISCON research should tell you which phase RI actually uses before leaning
  on either.
- tinysa-tool has the tomorrow-evening deadline for the bench; it's the one to check first.

## Update ~14:52 ET — one duplicate caught, one narrowed task fired

- A "cloud/hs-networks-research" task (research + build hotspot network framing for
  P25 / NXDN / YSF-FCS / D-STAR DPlus+DCS) was proposed but NOT fired: it duplicates
  cloud/hotspot-nets, which already built crates/hsnet (commit 2026-12-22 12:15) with
  exactly those formats + link state machine, 33 unit + 4 integration tests passing.
  **crates/hsnet on branch cloud/hotspot-nets is the build of record for these networks.**
- Instead fired cloud/hs-provenance (DOCS ONLY, run 14:52 ET): a provenance/licence
  audit of the formats already in crates/hsnet — for each network, cite the public
  non-GPL source (URL, date, licence) and confirm it could have been built without
  reading GPL source (Pi-Star/WPSD/the Gateways/OpenSpot are off-limits); flag any
  format that can't be backed by a clean public source for Bruce to review. Plus the
  open question: does P25's standardized network side (TIA-102.BAHA ISSI/CSSI) have a
  usable public description, or is the hobby P25-reflector UDP format the only one.
  It does NOT touch crates/hsnet or any code — docs/HS_NETWORKS.md + PROVENANCE.md only.
- Net: 14 cloud tasks fired today total. hs-provenance's output tells you whether to
  trust crates/hsnet's formats as clean before merging cloud/hotspot-nets.

## Update ~14:55 ET — cloud/dv-directory fired (15th task)

- cloud/dv-directory: a browsable DV-network directory (DVDIR.BIN) + picker for MENU > DV GW
  and DR mode LINK + PC tool tools/dvdir_fetch.py. Library + PC tool first; firmware picker/
  pages/web only if time (told to stub, not push half-working firmware).
- NOT a duplicate of cloud/ids-pick: ids-pick is the per-CONTACT picker over IDS.BIN (who you
  talk to, DMR/P25 IDs <-> callsigns); dv-directory is the NETWORK/SERVER directory (which
  master/reflector/module to link). Different card files. dv-directory was told NOT to build a
  second talk-group picker over IDS.BIN — keep the TG-name UI in one place.
- Consistency with cloud/hotspot-nets: firmware links DExtra only for D-STAR, so DPlus REF and
  DCS are greyed out "not supported yet" in the directory.
- Shares the Wi-Fi HTTPS fetch path with weather/propagation/pskreporter/heard-fetch (on-radio
  refresh, OFF by default) — same thin-shared-layer caveat.

## Update ~15:11 ET — 3 more (18 total today); dv-directory re-sent but already running

- cloud/lib-ram-diet (URGENT, may block release): the ARM static lib (.bss+.data of
  libshackbox_modes) grew ~23 KB on today's master and pushed firmware below the 32768-byte
  free floor. This is the LIBRARY side; cloud/ram-find + cloud/ram-rec are the firmware side
  (rec.c ~65 KB). All three must land to clear the floor. lib-ram-diet CHANGES CRATE C
  SIGNATURES (adds *_in caller-lent forms) — its doc will list which firmware callers the
  laptop must move. Merge lib-ram-diet and move those callers before trusting the RAM line.
- cloud/scanner-fixes: (a) AUTO sticks on "AUTO DV" on analog FM (NOAA 162.550) because
  dstar_stats.syncs counts on FM voice/noise — require a real D-STAR sync before "found",
  check the same false-found risk on the other AUTO modes; (b) SCANNER page bottom-line overlap.
- cloud/nightly-checks: firmware/tools/ui_checks_new.py — extra receive-only UI self-test
  checks for pages added since 12-20 (MONITOR/TPF "not yet", SCANNER/AUTO, call-sign follow,
  web-login notes, 800 MHz OFF row, hotspot SETUP). Test says a forbidden command (tx/go/md/
  fpga/put/restart) in the file fails the build.
- NOTE: cloud/dv-directory appeared again in this batch but was already fired at 14:55 and is
  running — not re-fired.

## Update ~18:14 ET — merged the safe docs/tools to master (from chat)

- MERGED TO MASTER (a33d9c39), build-safe, no firmware code touched:
  - cloud/riscon-research  -> docs/RISCON.md
  - cloud/nightly-checks   -> firmware/tools/ui_checks_new.py (+test), firmware/docs/NIGHTLY.md
  Don't re-merge these two.
- NOT merged — each conflicts ONLY on a shared docs file the laptop also edited for v0.6.0-beta.0
  (trivial union-resolve on the laptop; the code/tool files themselves are clean):
  - cloud/hs-provenance        conflict: docs/PROVENANCE.md
  - cloud/release-notes-refresh conflict: README.md
  - cloud/tinysa-tool           conflict: docs/PROVENANCE.md, docs/BENCH_TINYSA.md
    (tools/tinysa_log.py + test are new/clean; needed for tomorrow's bench)
- ALL firmware branches still for the laptop, in dependency order (RAM trio together:
  lib-ram-diet moves crate C signatures -> move the firmware callers; settings-bytes owns
  the 864+ numbering before my-call/others), with the ARM build + host tests after each.
