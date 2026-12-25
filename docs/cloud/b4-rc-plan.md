# cloud/b4-rc-plan: the beta.4 release-candidate bench plan

A cloud session with **no radio**, on branch `cloud/b4-rc-plan` from
`origin/cloud/b4-integration`. **Documents only — no code was changed.**
Nothing here has run on a radio.

## What it does

Adds one document, `docs/BETA4_RC_TESTS.md`: a single bench plan for one
person at the radio to decide whether the beta.4 integration build is a
release candidate. It gathers the "not tried on a radio" notes and bench
lists that were scattered across the docs into one ordered run, with the
repeats removed, and points to the detailed docs for the long procedures
rather than copying them (the 1700-line `docs/BENCH_TINYSA.md` especially).

Shape, as asked:

- Sessions of about 20 minutes, most important first; each step has what to
  do, what should be seen or heard, and a box to tick.
- **Part A is receive only, all of it before Part B keys anything.** Its
  first session (A1) is the cold-start gate: POWER off, wait 10 s, POWER
  on, check 2 m / 70 cm / HF receive, the start screen and the dials,
  repeated three times — the lockup/cold-start history makes this the gate.
- **Part B is transmit, into a dummy load or the attenuator only, never an
  open port**, Transmit OFF again at the end of every session, and every
  key-up written out with band, mode, power and seconds for the owner's
  yes.
- Each step is marked must-pass (blocks the RC) or can-wait (a follow-up
  finding). A "what blocks the RC / what can wait" summary and a
  "what is needed on the bench, by session" table close the doc.

## Sources gathered (read-only)

`docs/BETA4_RADIO_TESTS.md`, `docs/BENCH_RC.md`, `docs/BENCH_TINYSA.md`,
`docs/BENCH_BRIEF.md`, `docs/TX_READINESS.md`, `docs/TX_SAFETY.md`,
`docs/RELEASE_CHECKLIST.md`, `firmware/docs/TX_WATCHDOG.md`,
`docs/LOGGING_DESIGN.md`, CLAUDE.md, and the beta.4 cloud reports
`docs/cloud/b4-nets.md`, `b4-awards.md`, `b4-prop.md`, `b4-messages.md`,
`b4-map.md`, `b4-cubesat.md`, `b4-battery.md`, `b4-wizard.md`, `b4-dxc.md`,
`b4-p25trunk.md`, `b4-packet.md`, `b4-webmic.md`. The app list came from
`firmware/build.py` and `firmware/src/apps/`, and the merged beta.4 items
from `git log origin/beta4..HEAD`.

## Files

- `docs/BETA4_RC_TESTS.md` — new, the plan.
- `docs/cloud/b4-rc-plan.md` — this report.

No source file, test, build file, setting, safety value or site file was
touched. No `tx_guard`, SWR trip, PA protection, power cap, band plan,
watchdog, `RAM_MARGIN` or stack margin was changed; the plan adds **no way
to transmit** (every key-up it lists goes through the existing guarded
path, Transmit ON and the documented unlocks, exactly as the other bench
docs do). No GPL/LGPL/AGPL source was read. No real person's data: the
operator's own call W1BAW appears as it does in the existing bench docs
(CLAUDE.md allows it); made-up stations use K1ABC.

## Tests

- **None were run, and none apply:** this branch changes only two Markdown
  files and no code, so the workspace build and host suites
  (`cargo test`, `make -C firmware/src test`, `python3 firmware/build.py`,
  `test_tx_paths`, `test_stack_depth`, the simulator all-pages test) have
  nothing to exercise that this change could affect. They were therefore
  **not run**. `test_tx_paths` in particular is unchanged by a docs-only
  diff; the plan touches no transmit code.
- The new file was eyeballed for structure; it adds no link that a site
  doc test checks (it is not in `docs/IDEAS.md` and is not referenced by
  `tools/site_test/test_ideas.mjs`).

## What is not done

- Nothing on a radio — this is a plan for the radio session, not a run of
  it. Every expected result in it is from the code and the PC tests, not a
  measurement.
- The plan does not add `docs/BETA4_RC_TESTS.md` to the site workbench or
  to `docs/IDEAS.md`, and opens no issue; those are the owner's calls.
- It does not change the release-checklist blockers or claim any of them
  solved; it only lists which are bench work (and in which session) and
  which are not.

## Branch

`cloud/b4-rc-plan`, from `origin/cloud/b4-integration`. Pushed to
`cloud/b4-rc-plan` only. Last commit: reported with the push.
