# cloud/b4-net-nxdn-p25: P25 and NXDN reflector networks

Branch `cloud/b4-net-nxdn-p25`, based on `cloud/b4-rc`. Goal (asked for by
a user): the radio joins NXDN and P25 reflectors over its own Wi-Fi, as it
already does D-STAR, DMR, YSF and M17.

**Not tried on a radio** (a cloud session, no radio and no ARM toolchain
here). What ran and what did not is listed under "Tests" below.

## What it does

The IC-705's hotspot / DV GW can now **link** to a P25 reflector (UDP
41000) and an NXDN reflector (UDP 41400) over Wi-Fi, keep the link alive,
unlink cleanly, and **show who is talking** on the HEARD / RECENT list and
the call display: for P25 the talker's unit id, for NXDN the talker's id
and the talk group, with the stream's end.

It is **monitor only**, and this is a real limitation, not a stop-gap:

- **No audio.** A relayed P25/NXDN reflector frame is not decoded to voice.
  The published sources the `hsnet` crate cites (the Vexillum P25/NXDN
  references and the N6JET ports guide, see `docs/PROVENANCE.md`) describe
  the login/keep-alive/unlink packets and, from a relayed frame, the caller
  id, talk group and stream-end, but they leave the **frame body (the
  IMBE/AMBE codec words) opaque** — "belongs to the firmware". There is no
  firmware helper that turns a P25/NXDN *network* frame into audio either
  (unlike `hs_ysf_rx`/`hs_dmr_rx` for YSF/DMR). So the codeword positions
  would have to be guessed, and the rules say guess nothing. The call is
  shown but not played.
- **No RF relay** and **no transmit.** The RF-side hooks are skipped for
  these networks, `hs_net_mode` returns -1 for them so `hs_route_rf` /
  `hs_route_net` refuse the relay (`HSW_NO_NET`), and `tx_guard` is
  untouched. `test_tx_paths` stays as strict (64632 checks, 0 failed).
- **No Network Terminal talk.** Step 3 of the task (talk on the radio's own
  mic to the network) is **not built for P25/NXDN**, by the same reason:
  the reflector frame past the header is not described by a public source,
  so there is nothing to put the encoded voice into. `nt_core.c` already
  returned `NTW_NO_FORMAT` ("no published network format") for P25 and
  NXDN, so a PTT on such a link is refused; this is documented in the
  manual. (The IMBE encoder for P25 and the AMBE+2 encoder for NXDN do
  exist in the firmware's vocoder, so the *encoder* is not the blocker —
  the missing piece is the reflector wire format, which is what is not
  published.) Nothing was guessed.

Everything is **OFF by default** (the hotspot links only on LINK, and the
network defaults to DExtra). No server list is shipped: the operator types
the SERVER and PORT in DV GW SETUP, and for NXDN a talk group (the TG
field). No reflector was contacted; the tests use made-up servers and
canned datagrams. P25 and NXDN reflectors use no password.

## Screens

DV GW SETUP's NET key now cycles DExtra → DMR → YSF → M17 → **P25** →
**NXDN** → DExtra. Simulator pictures of the SETUP page with NET = P25 and
NET = NXDN were taken (480×272): the rows (NET, SERVER, PORT, …, TG) fit
and all keys are on the screen; SERVER shows "(none)", PORT "(its own)"
(the protocol's default port when none is typed), and TG "(none)" until
set. English and Japanese: the network names "P25"/"NXDN" are literals in
`hs_set.c` exactly as the existing "DMR"/"YSF"/"M17"/"DExtra" are (not in
the language files), so no language-file change was needed and both
languages show the same short labels.

## Files

New:

- `crates/shackbox-ffi/src/hsnet_if.rs` — the C interface: `sbx_p25_*` and
  `sbx_nxdn_*` wrapping `hsnet::p25::Session` / `hsnet::nxdn::Session`
  (start, want, step, on_packet, state, why, counters). Framing and link
  state only. Rust tests.
- `firmware/src/include/shackbox_hsnet.h` — the C header for the above.
- `firmware/src/app/p25net.{c,h}`, `firmware/src/app/nxdnnet.{c,h}` — thin
  C link shims over the ffi (configure, step, in, close, state, why,
  polls), restarting the session only when the callsign (or NXDN talk
  group) changes.
- `firmware/src/tests/test_p25net.c`, `test_nxdnnet.c` — host C tests.
- `firmware/src/sim/fake_hsnet.c` — simulator stand-in for the sessions.
- `docs/cloud/b4-net-nxdn-p25.md` — this note.

Changed:

- `firmware/src/app/hs_net.c` — P25/NXDN in the network dispatch
  (configure, step, datagram, close, link, polls, where) and a
  monitor-only receive (`mon_in`) that shows the talker without decoding
  audio; RF hooks skipped for these networks.
- `firmware/src/app/hs_core.{c,h}` — `HSN_P25`/`HSN_NXDN` (numbered after
  `HSN_N`, which stays the RF-relay-capable count), `hs_net_name`;
  `hs_net_mode` left returning -1 for them (no RF relay).
- `firmware/src/app/hs_set.c` — the NET cycle, `hs_set_net_name` and
  `net_of` reach P25/NXDN.
- `firmware/src/app/hs_core.c` — `hs_net_mode`/`hs_net_name` updated.
- `firmware/src/Makefile` — `APP_SRC` gets the two modules; the test list
  gets `p25net`/`nxdnnet` with their `TEST_SRC` lines (one "Register"
  commit).
- `firmware/src/tests/test_hs_set.c` — the NET-cycle test follows the two
  new stops (coverage of the old stops unchanged).
- `crates/shackbox-ffi/Cargo.toml`, `src/lib.rs` — the `hsnet` dependency
  and the new module.
- `docs/SERVICES.md`, `site/services/index.html` — two rows (P25 and NXDN
  reflectors; OFF, Courtesy, monitor only).
- `docs/MANUAL.md` — DV GW and Network Terminal sections.

`docs/PROVENANCE.md` already records the P25/NXDN reflector packet layouts
and ports (from the `hsnet` crate's authors); no new external source was
read, so it needed no change.

## Kit calls / settings added

- **Kit calls:** none. The app platform kit was not changed; this is a
  base-radio hotspot feature (DV GW), wired through `hs_net.c` like the
  existing DMR/YSF/M17 networks.
- **New C symbols:** `sbx_p25_*` / `sbx_nxdn_*` (listed in
  `shackbox_hsnet.h`) and the `p25net_*` / `nxdnnet_*` shims.
- **New settings bytes:** none. P25/NXDN reuse the existing hotspot
  settings — `hsx_net` (new enum values, appended so old files keep their
  meaning), `hsx_host`, `hsx_port`, and `hsx_tg` for the NXDN talk group.
  `HSN_N` is unchanged, so an older settings file loads with the net it
  had (DExtra when it was DExtra).

## Tests

Ran here (all passed):

- `cargo test -p hsnet --release` — 4 passed (the crate was already there;
  unchanged by this branch).
- `cargo test -p shackbox-ffi --release hsnet_if` — 5 passed (the new ffi
  tests: full P25 and NXDN link round trips, a too-small step buffer
  refused, a bad/null callsign refused without wiping a good session,
  junk/null never panic).
- `cargo clippy -p shackbox-ffi --release -- -D warnings` — clean.
- `cargo fmt -p shackbox-ffi -- --check` — clean (an unrelated pre-existing
  fmt drift in `ale_if.rs` was left untouched; it is not this branch's).
- Host C tests, built against the host `shackbox-modes` library:
  `test_p25net` 24/0, `test_nxdnnet` 23/0. The hotspot tests my changes
  touch: `test_hs_core` 216/0, `test_nt_core` 361/0, `test_hs_set` 244/0,
  `test_dvdir_pick` 193/0, `test_hotspot_json` 4209/0.
- `python3 firmware/tools/test_tx_paths.py` — 64632/0 (no transmit path
  added or changed).
- `node tools/site_test/test_services.mjs` — 112/0 (SERVICES.md and the
  site page match).
- The screen **simulator built** (`make -C firmware/src sim`): the whole
  app, including the changed `hs_net.c`/`hs_set.c`/`hs_core.c` and the new
  `p25net.c`/`nxdnnet.c`, compiled and the `shackbox-sim` binary linked.
  The SETUP page was opened and NET cycled to P25 and NXDN for the
  screenshots.

Did NOT run here (so NOT a pass):

- **The ARM build** (`python3 firmware/build.py`): no `arm-none-eabi-gcc`
  in this environment. The app compiles for the host (the simulator links),
  but the ARM build, its RAM margin and `test_stack_depth` were not run.
- **The full `make -C firmware/src test`**: too slow to finish in one go
  here after the `hs_core.h` change rebuilt many objects; the tests my
  change affects were built and run individually instead (above).
- **The simulator all-pages test** (`tools/test_sim_all_pages.py`): not
  run to completion; the SETUP screenshots were taken by a short script
  instead. (A pre-existing, unrelated `CWSKIM-fit` label-fit target fails
  to link in this environment — `stn_touch`/`kit_station` — which is not
  this branch's code.)
- Nothing was tried against a real reflector.

## To test on the radio

1. Build for ARM (`python3 firmware/build.py`), load, check `make test`,
   `test_stack_depth` and `test_sim_all_pages` on a machine with the ARM
   toolchain first.
2. Set SET > My Station's call. MENU 2 > DV GW > SETUP: NET = P25, type a
   P25 reflector's SERVER (and PORT if not the default 41000). Return,
   LINK ON. Confirm the link reaches "linked", the keep-alive count rises,
   and a call on that reflector shows the talker's unit id on HEARD /
   RECENT (no audio is expected). LINK OFF sends the unlink.
3. NET = NXDN: type the SERVER, PORT (default 41400) and a TG. LINK ON.
   Confirm it links, and a call for that talk group shows the talker and
   the TG (again, no audio). A call for another talk group is ignored.
4. Switch NET between P25/NXDN and DMR/YSF/M17/DExtra and back; confirm the
   old link is dropped (unlink sent) and the new one forms, and that P25/
   NXDN never key the radio and never relay to RF.
5. On a P25 or NXDN link, press PTT with TERM on: it must be refused with
   "no published network format"; nothing keys.
