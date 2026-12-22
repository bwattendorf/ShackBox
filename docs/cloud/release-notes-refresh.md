# cloud/release-notes-refresh: public text vs master

Branch `cloud/release-notes-refresh`, 2026-12-22. Scope: `docs/` and
`site/` **text only** (no firmware, no code). The job was to bring
`docs/release/v0.6.0-beta.0.md`, `README.md` and `docs/launch/*` in line
with master on seven points, and to check every link in those files loads.

Checked against master at commit `d91ff2e` (HEAD == origin/master at the
time of this run).

## What I changed

All in `README.md` and `docs/launch/README.md`, verified against master's
own code and docs (`firmware/docs/TX_STATUS.md`, `firmware/docs/MENUS.md`,
`firmware/src/app/menu_nav.c`, `firmware/docs/install.md`,
`firmware/tools/ic705_update.py`).

1. **Transmit band plans (region plans) — the big one.** README described
   this as **COMING** and said *"every export (E) radio gets the US plan
   today, also in Europe and the UK"*. Master has it built: a US radio
   starts on the US plan, a Japanese radio on Japan's (locked), and **every
   other radio starts on the Narrowest plan** (the part common to the US,
   UK and EU allocations) because European/UK destination codes are not read
   yet. A touch on the radio only narrows the plan; widening it (or a
   sideways change) is the USB console's `tx region us|uk|eu|jp` alone, and
   only with Transmit OFF; the choice is saved (byte 313). Updated four
   passages: the feature-table row (`SET > Function > TX Band Plan`), the
   Transmit-safety "Band-plan allow-list" row, the "New in December 2026"
   row (COMING → PC-TESTED, in the test build), and the "Europe and UK"
   known-issue bullet. Also softened the safety note that called the band
   plan "a programmer's reading of the US rules" to name all five plans.
   Marked PC-TESTED (in the test build), not "on radio" — the narrow/widen
   flow is host-tested; I found no record of it being confirmed on a radio.

2. **PC update tool `--password` and the web/7050 password.** The README
   "Updating over Wi-Fi" bullet only said *"Set `CONSOLE_PASSWORD=` in
   `WIFI.TXT` if others share the network."* Per master
   (`firmware/tools/ic705_update.py`, `firmware/docs/install.md`), sending
   files over Wi-Fi **requires** `CONSOLE_PASSWORD` set (without one the
   radio refuses `put`/`rm`/`load` on the network) and the tool needs
   `--password` (or `IC705_CONSOLE_PASSWORD`). Added that, and noted the web
   page (port 80) and the port-7050 console ask for the same password.

3. **Launch "Checks" section** (`docs/launch/README.md`): re-dated to
   2026-12-22 and recorded today's link results (below). Noted the
   beta-bug template file is confirmed present on master and that
   va3bpf/Open705 is the well-known public upstream.

The launch post bodies (`x.md`, `facebook.md`, `linkedin.md`) already
follow "only features that ran on a radio are called working" and already
say "Transmit starts OFF (1% cap)" / "transmit coming", so I left them
unchanged.

## Link checks (2026-12-22, `curl -L` through the session proxy)

In `README.md` and `docs/launch/*`:

| Link | Result |
|---|---|
| https://shackbox.app | 200 |
| https://shackbox.app/install/ | 200 |
| https://github.com/bwattendorf/ShackBox | 200 |
| https://github.com/bwattendorf/ShackBox/blob/master/docs/BACKUP.md | 200 |
| https://github.com/bwattendorf/ShackBox/blob/master/docs/INSTALL.md | 200 |
| https://buymeacoffee.com/bwattendorf | 200 |
| https://github.com/bwattendorf/ShackBox/issues/new?template=beta-bug.yml | 403 from the proxy when not signed in (normal for an issue form; needs a GitHub sign-in). Template file `.github/ISSUE_TEMPLATE/beta-bug.yml` confirmed present on master. **Bruce: open it signed in to confirm it renders.** |
| https://github.com/va3bpf/Open705 | 403 from the proxy (this session has no GitHub access to that repo), not from GitHub. Well-known public upstream. **Bruce: confirm in a browser.** |

## Things I was NOT sure of — for Bruce

**Three of the seven points the task listed do not match master's code as I
read it.** I did not write those claims into the public text, because a
false safety/privacy statement in a launch is worse than none. Please
reconcile each (likely by changing the firmware default, which this
docs-only branch cannot touch, or by telling me the docs should say X):

1. **"Transmit OFF at every power-on whatever was saved" — master
   PERSISTS a saved ON.** `tx_enable_load()` loads `s->tx_enable` from the
   saved settings, the menu toggle calls `settings_set()` to save it, and
   `firmware/src/tests/test_settings.c` explicitly asserts that "Transmit
   ON, 25 %" saved then reloaded after a restart comes back **ON**. So a
   user who turns Transmit ON and saves keeps it ON across power cycles.
   Only **PTT Lock** is forced OFF at every start. The README already (and
   correctly) says Transmit is "OFF after a fresh install and a settings
   reset" — I left that accurate wording and did **not** add "off at every
   power-on". If you want transmit forced OFF at every boot, that is a
   firmware change.

2. **"`md` USB-only" — master's `md` is NOT USB-gated.** In
   `firmware/src/remote/debug.c`, `cmd_md` (memory read) has no
   `remote_local()` check and is in the shared `common[]` command table, so
   it runs on the network console (TCP 7050) too — behind the console
   password, but not USB-only. Only `mw` (memory write), `go` and `load`
   are gated to USB (`tx_guard_raw_ok(remote_local())` etc.). I found no
   doc that currently claims `md` is USB-only, so nothing to correct; but
   if the intent is that `md` be USB-only, that is a firmware change, not a
   docs change.

3. **"PSKReporter OFF by default" — master's code defaults it ON.**
   `firmware/src/app/pskrep.c` `pskrep_on_of(saved)` returns `saved == 0`,
   and a fresh settings file reads byte 861 as 0, i.e. **ON**;
   `firmware/src/app/pskrep.h` and `firmware/docs/SETTINGS_MAP.md` both say
   "ON by default (Bruce)". For a public beta that means the radio sends
   your call + 4-char grid to a public internet map unless you turn it off.
   The README/site still say PSKReporter is OFF by default and "not yet in a
   build" — both now stale. I did **not** change them to "ON by default",
   because (a) it contradicts the task's stated intent, and (b) you may
   prefer to flip the firmware default to OFF before launch. **Please
   decide: firmware default OFF (then the docs are already right), or I
   update the docs to say ON.**

**Other notes**

- **`docs/release/v0.6.0-beta.0.md` does not exist** (no `docs/release/`
  directory; the only version strings are "0.6.0-beta3" in
  `docs/UPDATE_MANIFEST.md` and "0.6.0" in `docs/RELEASE_KEY.md`). I did not
  fabricate a release-notes file, because it would have to state the three
  contested defaults above. Once those are settled, I can create it.

- **Stale in `site/` and the manual (left alone, flagging only):**
  `site/index.html` still shows version strings like "0.5.0-beta.2" and a
  workbench "Fixing" item saying ShackBox uses the US limits on every
  non-Japanese radio (now narrowest by default); `site/manual/index.html`
  (labelled "test build int14") describes the old two-plan TX Band Plan
  (US/Japan only) and PTT Lock "ON at every power-up" (now OFF at every
  start). The manual is explicitly an older-build doc. Aligning the whole
  site/manual is bigger than this refresh and tangles with the workbench
  "radio-tested before Added" rule, so I left it for a dedicated pass.

- The site workbench entry for the region-plan fix should only move to
  "Added" once the narrow/widen flow is confirmed on a radio (per the
  CLAUDE.md rule); I did not move it.
