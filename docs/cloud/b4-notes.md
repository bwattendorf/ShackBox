# cloud/b4-notes — release-notes draft for v0.6.0-beta.4

Branch: `cloud/b4-notes`, from `origin/beta4`. No radio in this session.

## What this branch does

Drafts the beta.4 release notes from the `beta4` git history since the
`v0.6.0-beta.3` tag. One new file, no code or firmware change:

- `docs/release/v0.6.0-beta.4.md` — clearly marked **DRAFT, not released**.

It follows the shape of `docs/release/v0.6.0-beta.3.md` (read-this-first,
what's new, known issues, how-tested, report-a-bug). Grouped by app/area.

## How it was built

- `git log --no-merges v0.6.0-beta.3..beta4` (85 commits counted incl.
  merges; the no-merge list was read in full).
- Confirmed the card apps on `beta4` against `firmware/build.py` APPS and
  `firmware/src/apps/`: beta.3 had 7 app dirs
  (cwskim, freedv, hamclock, js8, wefax, xara + kit/rxkit/weak), beta4 adds
  navtex, acars, fox, sat, hell, pocsag, ais, dpmr, sstv, morse, rtty, psk,
  olivia, ardop, winlink, wlgw, weather, template.
- Read `docs/cloud/BETA4_APPS.md`, `docs/APP_PLATFORM.md`,
  `docs/BETA4_RADIO_TESTS.md`, `docs/NEW_APPS_PLAN.md`, the beta.3 notes and
  `site/card/VERSION.txt` (still `0.6.0-beta.3`).

## Honest status

- **DONE:** the draft file, with every open result left as "TO FILL IN"
  rather than invented, and no transmit feature claimed to work.
- **Deliberately NOT claimed:** NETS, AWARDS, PROP, MESSAGES, MAP, ROUTE,
  CUBESAT, PACKET, P25 TRUNK, DX CLUSTER — these are on their own
  `cloud/b4-*` branches and are **not** merged into `beta4`, so the draft
  lists them as not in beta.4.
- **NOT tested:** this is a docs-only branch; no build, no host tests, no
  simulator and no radio were run (nothing in the firmware changed). The
  release notes' "How this release was tested" section is left for the
  maintainer to fill from the one final beta.4 build.
- **For the maintainer:** fill in every "TO FILL IN" from that final build;
  do not reuse beta.3's figures. Bump `site/card/VERSION.txt` to
  `0.6.0-beta.4` and sign the online-update manifest as part of the release
  step (beta.4 is meant to be the first signed update).

## To publish

This is a draft only. The maintainer reviews it, fills the test results,
and moves it through the normal release process; this session opens no PR
and publishes nothing.
