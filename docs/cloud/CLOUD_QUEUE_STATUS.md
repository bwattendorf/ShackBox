# Cloud queue status — for the laptop (ShackBox Claude Code)

Status note only. NOT a work branch; do not "claim"/merge this branch.
Written from the chat session 2026-12-22 (~12:00 ET). All tasks below are
one-shot cloud sessions, library-only unless noted, due Tue 2026-12-22
18:00 ET, told to cut back rather than push half-working code.

## Fired today from chat (review / merge these as they land)
Batch A (safe, library): update-ram, two-old-test-fails, beacon-settings,
  p25-trunk-2 (redo of the STALE cloud/p25-trunk, which died 12-18).
Batch B: hotspot-xmode, hotspot-nets, skim-alert, battery-left, q65.
Batch C: region-plans, contest-more, sstv-more, ax25-v22, wspr-ft8-rx.
Batch D: qsl-match, bug-bundle (tools/ python, not crates), route-rpt,
  cw-matched, tone-enc.
Batch E: heard-map.
Batch F (firmware/ ALLOWED for the task only): rx800-build (800 MHz RX
  option, cellular 824-849/869-894 hard-blocked in tuning code + tx_guard),
  hamclock-app (app loader + crates/hamclock + crates/lookups).
Batch G: rx-groups, ids-pick, dx-cluster.

## Merge-order caveats (built on UNMERGED bases — merge base first)
- region-plans  -> based on cloud/civ-safety (shares crates/civ/src/bandplan.rs)
- tone-enc      -> based on cloud/tone-sq (round-trips its decoders)
- skim-alert, qsl-match -> may carry cloud/awards (crates/awards); dedupe
- hamclock-app  -> may carry cloud/lookups and/or cloud/hamclock-web
- rx800-build + hamclock-app EDIT firmware/ -> coordinate with the local
  SHARC / FreeDV / memory-fix work before merging.

## NOT created — duplicates of existing branches / master
tone-sq (exists), sat-pass (=cloud/sat, merged), presets (=cloud/presets),
fuzz (=cloud/fuzz-parsers), wx-fetch (=cloud/weather), call-lookup
(=cloud/lookups), aprs-map (=crates/aprs radar/map/json on master),
tx-eq (=cloud/presets crates/eq).

## Held for the laptop's call (touch firmware or overlap)
- fw-host-tests, lang-check: touch firmware/src/tests and the string
  tables -> held until the local firmware work settles.
- contest-cab, manual-shots: overlap contest-more/crates/contest and
  cloud/sim-all-pages -> only the new slices worth doing.
