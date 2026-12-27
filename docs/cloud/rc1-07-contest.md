# RC1 job 07 — Contest and Field Day (cloud/rc1-07-contest)

Branch from `cloud/b4-rc-next`. The job: CW and voice keyer messages from
the contest page through the keyer that exists, bonus points, Field Day on
the web page.

PC only: no ARM build, no radio, and no LVGL in the cloud, so the screen
code (`contest_ui.c`) and the web server route are not compiled here. The
logic is host-tested; the rest is for the laptop's build and a radio.

## 1. Field Day bonus points — built and host-tested

The library and its C interface already score Field Day bonus points
(`crates/contest/src/fieldday.rs`, `sbx_fd_bonus`, `sbx_fd_score`); the
contest page never fed them in, so the claimed score left them out.

- `contest.c`/`.h`: the claims are kept in `struct contest_book`
  (`bonus[19]`, 0 = unclaimed, else the count; a plain yes/no bonus is 1),
  written to the contest journal as a new line `B|<kind>|<count>`
  (`contest_line_bonus`, the `'B'` case of `contest_apply`), and read back
  after a restart like the setup and the contacts. `contest_bonus_set/get`;
  `contest_bonus_text`/`contest_bonus_parse`/`contest_bonus_code`/`_kind`/
  `_counted` turn the claims into and out of a short-code token line for the
  editor (`EMERG 4 MEDIA YOUTH 3 ...`).
- `contest_lib.c`: on load the claims are pushed into the engine
  (`sbx_fd_bonus_clear_in` + `sbx_fd_bonus_in`), so the score
  (`sbx_fd_score_in`) and the Cabrillo CLAIMED-SCORE carry them (points x
  power multiplier + bonus).
- `contest_ui.c`: a **BONUS** key (Field Day only; the six keys are spaced
  to sit above the return icon) opens the keyboard with the current claims;
  on ENT they are parsed, the changed ones written to the journal, the lib
  reloaded, and a note shows the count and the total. NEW carries the
  claims into the kept log's successor.
- **No settings bytes** (`pad_j07` stays 0): the claims live in the journal
  file. `SETTINGS_MAP.md` says so.

## 2. CW keyer messages from the contest page — plumbing built, SEND not wired

Sending a keyer memory keys the radio. `tools/test_tx_paths.py` lets the
KEYER page alone call `kmem_send` ("the KEYER page only"), and RC1 says that
audit's meaning must not change, so the contest page's SEND key (and the
one allow-list line it needs) is a **bench-reviewed laptop change**, not a
cloud one. The plumbing it needs is in and host-tested:

- `contest.c`: `contest_keyctx()` fills the CW keyer's macro context
  (`{MYCALL} {CALL} {RST} {NR} {EXCH} {CLASS} {SECT} {GRID}`) from the
  setup, the call being worked and the radio's mode.
- `kmem.c`/`.h`: `kmem_send_note()` turns a `kmem_send` result into a plain
  note code (`KMEM_NOTE_*`), so the contest page can show the outcome
  without naming the transmit (`TXG_*`) codes the audit keeps it clear of.

The laptop, with the bench safety review, adds to `contest_ui.c` a SEND key
that calls `contest_keyctx` + `kmem_send` + `kmem_send_note` (the note
strings and the `app/contest_ui.c` line in `test_tx_paths.py`'s `kmem_send`
allow-list). Voice keyer messages wait on the voice transmit path (a laptop
item); nothing here sends voice.

## 3. Field Day on the web page — page and feed done, firmware route for the laptop

The page (`web/fieldday.*`) and its feed/log JSON (`crates/fdnet`) were
already built and node-tested. Towards the radio serving them:

- `firmware/src/include/shackbox_fdnet.h` synced with the crate header (it
  had outgrown the firmware copy: no feed API).
- `fd_net.c`/`.h`: `fd_net_feed_json()` / `fd_net_log_json()` fill the
  library's `sbx_fdnet_feed_in` from the station's own fields (the class,
  section and power the log does not hold) and the heard list, and run it
  over the shared log; `-3` off the network, `-2` a bad setup. This is the
  one call `wifi/web.c` will make. A stand-in in `sim/fake_fdnet.c` keeps
  the simulator and `test_fd_net_sim` linking without the PC library.

Left for the laptop (needs the ARM build and a radio's Wi-Fi), in
`docs/FIELDDAY_ENDPOINTS.md`:

1. Route `GET /fieldday/feed.json` and `/fieldday/log.json` in `wifi/web.c`
   (mirror the HamClock feed), calling `fd_net_feed_json`/`_log_json`.
2. **Decide where the networked station's class, section and power come
   from** — `fd_ui`/`fd_net` do not keep them; the contest page's setup
   does. A decision for Bruce.
3. Serve `fieldday.html`/`.js`/`.css` gzipped (move into `wifi/`, add the
   `web_gz.py` pack rules, the `.S`, the `extern` symbols and the
   `WEB_GZ_CHECK` entries, as `hamclock_page` has).

## Tests (ran in the cloud; counts)

- `test_contest` (PC library): **42,675 checks, 0 failed** (+76 over the
  base 42,599). New: the `B` journal line round-trips and bad ones are
  skipped; a re-claim replaces and a count of 0 unclaims; the score and the
  Cabrillo CLAIMED-SCORE include the bonus; a new log clears it; the
  token-line parser/formatter; `contest_keyctx` filling the keyer's macros
  (checked by expanding memories). Confirmed failing-first: with the engine
  push removed, 6 checks fail.
- `test_kmem`: **245 checks, 0 failed** (+14: `kmem_send_note`'s mapping).
- `test_fd_net` (PC library): **198 checks, 0 failed** (+11: the web
  feed/log JSON through the new accessor; off the network refused; a bad
  setup refused). `test_fd_net_sim`: **200, 0 failed** (the stand-in).
- `tools/test_tx_paths.py` (the transmit audit): **81,023 checks, 0
  failed** — contest files still name no transmit entry point, never tune,
  write no setting; the keyer `kmem_send` allow-list is unchanged.
- `tools/lang.py gen --check` and `test_lang.py`: 0 failed; `ja.txt` 0 lines
  skipped. `web/test/fieldday.test.js` (node): 1 pass, 0 fail.
- `cargo test -p contest -p fdnet -p kmem`: 0 failed.

Not run here (no `mkfs.vfat` on the cloud image): `test_contest_card`,
`test_settings` (both make a FAT image). I changed neither the card path
nor `settings.h`, so their invariants (`pad_j07` stays 0) hold; the laptop
runs them.

## What must be seen on a radio / what the merge needs

- Build the firmware (ARM) and run the full host suite, including
  `test_contest_card` and `test_settings`.
- The contest screen (`contest_ui.c` not compiled in the cloud): the sim
  (`tools/test_sim_all_pages.py`) and the screen self-test — the six keys
  and the BONUS key fit, the BONUS key shows only in Field Day, the editor
  opens and claims survive a restart, the score and the exported Cabrillo
  CLAIMED-SCORE include the bonus.
- The bench safety review wires the contest page's keyer SEND key (it
  transmits), with the `test_tx_paths.py` allow-list line.
- The Field Day web page's firmware route, the station-fields source
  decision, and the page's gzip embedding (above), then a radio Wi-Fi
  check.
