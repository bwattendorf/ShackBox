# cloud/b4-manual: bring docs/MANUAL.md up to date for beta.4

Branch `cloud/b4-manual`, from `origin/beta4`. A docs-only cloud session, no
radio. It adds operator-manual coverage of the beta.4 card-app work. No code,
no test, no safety behaviour and no shared list was changed; only
`docs/MANUAL.md` and this status note.

Author/committer: `local <local@localhost>`.

## What it does

Two things in `docs/MANUAL.md`, inside chapter 5 (the menus, page by page),
right after the CWSKIM/WEFAX/JT9 card-app section:

1. **"Card apps in beta.4 (overview)"** — a short intro to the beta.4
   card-app model (every page is a file `APPS\NAME.BIN`, its own icon and
   section, a missing file dims the tile, the rest of ShackBox pauses while
   one is open, Transmit is OFF on return), then a table of the **24 card
   apps already on `beta4`** (from `firmware/build.py` `APPS`). Each row is
   one line: what the app is, and whether it can key the radio. Every row is
   marked **Receive only**, **Receive / Wi-Fi only**, **never keys**, or
   **Receive; transmit bench only (locked)**. The intro states plainly that,
   as card apps, they are all **radio check pending** in this form, and that
   **every transmit feature is bench-locked and has not been tried on the
   air** in this release. The detailed per-page sections already in the
   manual are left as they are; the table points to them.

2. **"Coming card apps (beta.4 work in progress)"** — one short,
   plain-language section for each **finished** `cloud/b4-*` branch whose
   work is not yet merged into `beta4`. Each says what the app does, that it
   is **receive only** (or compose/measure/display only), and that it is
   **PC-tested only and has not been tried on a radio**. Covered:

   - Card apps: **NETS** (`cloud/b4-nets`), **AWARDS** (`cloud/b4-awards`),
     **PROP** (`cloud/b4-prop`), **MESSAGES** (`cloud/b4-messages`), **MAP**
     (`cloud/b4-map`), **ROUTE** (`cloud/b4-route`), **CUBESAT**
     (`cloud/b4-cubesat`), **DX CLUSTER** (`cloud/b4-dxc`), **P25 TRUNK**
     (`cloud/b4-p25trunk`), **PACKET** (`cloud/b4-packet`).
   - Not card apps, but part of the same work: **Battery time left**
     (`cloud/b4-battery`, SET > Battery), **Setup wizard, extended**
     (`cloud/b4-wizard`, SET > Setup Wizard), **Web microphone**
     (`cloud/b4-webmic`, a web-server feature).

Also one sentence added to the manual's intro, pointing at the two new
sections and repeating that beta.4 material is PC-tested only, not on a
radio.

Each "coming" section describes **only what is actually built** on its
branch, from that branch's own `docs/cloud/*.md` status note. Where a branch
says a piece is not finished, the manual says so too: PACKET's 9600 path
decodes nothing yet and its transmitting terminal is not built; P25 TRUNK
does not route decoded voice and does not follow Phase 2; MAP does not wire
live APRS stations (it reads STATIONS.CSV) and its screen was not even built
in the cloud; the Web microphone accepts audio but nothing transmits it and
browsers refuse the mic on the radio's plain-http page.

## Sources

Read, as data, on each branch: `docs/cloud/BETA4_APPS.md`,
`firmware/build.py` `APPS` (the authoritative card-app list on `beta4`), the
existing `docs/MANUAL.md` on `beta4`, and each finished branch's status note
(`docs/cloud/b4-nets.md`, `b4-awards.md`, `b4-prop.md`, `b4-messages.md`,
`b4-map.md`, `b4-route.md`, `b4-cubesat.md`, `b4-battery.md`, `b4-wizard.md`,
`b4-dxc.md`, `b4-p25trunk.md`, `b4-packet.md`, `b4-webmic.md`). No GPL/LGPL
source, no Icom file, image or manual was read.

## Tested

- The two new anchor links in the intro were checked by hand against
  GitHub's heading-to-anchor rule:
  `#### Card apps in beta.4 (overview)` →
  `#card-apps-in-beta4-overview`, and
  `#### Coming card apps (beta.4 work in progress)` →
  `#coming-card-apps-beta4-work-in-progress`. Both match the links written.
- The new table is 24 data rows + header, all with the same column count;
  read by eye for alignment.
- The names and per-app receive/transmit wording in the overview table were
  taken from the manual's own existing per-page sections (e.g. RTTY
  "transmit: bench only", SSTV/HELL "sending is locked", OLIVIA/JS8/ARDOP
  "TX locked") and from `firmware/build.py` `APPS`, not invented.

## NOT tested / not done

- **Nothing ran on a radio** (docs-only session, no radio).
- **No automated doc gate was run.** The repository's `tools/site_test/*`
  checks cover the website's idea list, not `docs/MANUAL.md`; there is no
  manual-specific test to run, and no firmware/Rust/tooling was touched, so
  no build or `make test` applies to this change. A reviewer should still
  eyeball the two new sections on GitHub's Markdown render for table and
  anchor correctness.
- The manual's **detailed per-page sections were not rewritten** for the
  card-app model; they already carry their own status, and the new overview
  summarises and points to them. If beta.4 later changes a page's behaviour,
  that page's own section must be updated — this branch did not touch them.
- The **per-app figures** (RAM, stack, exact test counts) from the branch
  status notes were **left in those notes**, not copied into the operator
  manual, which is plain-language for operators.

## Left out on purpose

- **APRS beacon / SmartBeacon / digipeater** (`cloud/b4-aprs-tx`) is **not**
  documented here. That branch is **not finished**: it has a single commit
  (SmartBeacon only, not the full beacon/digipeater item), no
  `docs/cloud/*` status note, and it is a transmit feature that touches
  `app/aprs_tx.c` and `tools/test_tx_paths.py`. Per the task, an unfinished
  branch is left out and noted here. The APRS page's existing BEACON/TIMER
  entry in the manual (transmit bench only, locked) is unchanged.
- No other `cloud/b4-*` branch was merged into `beta4` at the time of
  writing, so the "Coming card apps" section marks every one as not yet in a
  release.

## Branch

`cloud/b4-manual`, from `origin/beta4`. Commits authored and committed as
`local <local@localhost>`. Last commit: the branch tip (reported with the
push). No PR, no release, nothing posted.
