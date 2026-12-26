# rc1-05: PSKReporter for the other modes, and the DV lists on the radio

Job 05 of `docs/cloud/RC1_JOBS.md`, on branch `cloud/rc1-05-pskrep-lists`
(from `cloud/b4-rc-next`). A cloud session: host tests and `cargo test`
only, no ARM build, no radio. Commits as `local <local@localhost>`.

Two parts, both receive/report only — nothing here keys the radio, touches
`tx_guard`, the band plans or any lock.

## Part A — PSKReporter for JT9 and the free-text modes

The library (`crates/pskreport`, `shackbox_pskreport.h`) already encodes
every mode's datagrams and keeps PSKReporter's rules. What was missing was
the firmware glue to turn the other decoders' output into spots. The
reporter was wired only for FT8/FT4/JT65 (`pskrep_ft8`) and WSPR
(`pskrep_wspr`).

Added in `firmware/src/app/pskrep.{c,h}`:

- **`pskrep_jt9(p, text, freq_hz, mono_s, unix_now, slot_s)`** — JT9's
  messages are WSJT-X's, the same shape as FT8's, so it reuses
  `ft8_sender` and `ft8_msg_grid`: the sender's call and its 4-char grid
  (when the message carries one), reported as `SBX_PSK_REP_JT9`.
- **`pskrep_text(p, text, freq_hz, mode, mono_s, unix_s)`** — the free-text
  modes (PSK31/63/125, RTTY, Olivia, CW). The sender's call is taken
  **only where the text makes it certain**, so a garbled ragchew never
  spots a wrong call:
  - the call right after the **last** `DE` (so `W2XYZ DE W1ABC` → `W1ABC`,
    the sender, not the called), or
  - a **`CQ <call>`** opening (a plain `CQ DX` / `CQ POTA` qualifier
    skipped, as on the air).
  - Anything else — a ragchew, a part of a call, no anchor — is not
    reported. **No grid is ever taken from free text** (its certainty is
    too low). `mode` is an `SBX_PSK_REP_*` value; `unix_s` is the moment
    heard (a continuous mode has no slot).
- **`pskrep_text_call(text, call, size)`** — the certainty rule on its own,
  exposed for the host test.

Both reject our own call heard back and a `<...>` hashed call, and the
library drops a dial of 0 or an unknown time, exactly as the FT8 path.

### What is NOT done (Part A), and why

`pskrep_run.c` (the once-a-second loop in APP.BIN's dsp task) is **not**
wired to these decoders. It still pulls only FT8 and WSPR. Reasons:

- **JT9** ships in RC1 as a card app (`APPS\JT9.BIN`), so its decodes are
  not in APP.BIN's buffers. Feeding `pskrep_jt9` needs the app-kit bridge
  (beta.4 work), or the JT9 app reporting through the kit.
- **PSK/RTTY/Olivia/CW** decode into a page's text for the screen, not into
  a since-sequence spot buffer the dsp task can poll; several are card apps
  too. Wiring means, on the laptop, calling `pskrep_text` from each
  decoder's decoded-line callback with the mode, the signal frequency
  (dial + audio offset) and the time, **never** from instant replay, voice
  memories or recorded audio, and never while transmitting (the same rule
  the existing hooks keep).

So this branch delivers the tested glue; the laptop connects the decoders
and radio-tests a real session (test port `pskreporter.info:14739` first,
then the real server with Bruce's OK), as PSKReporter item (6)/(7) in
`docs/IDEAS.md` already lays out.

### Part A tests

`firmware/src/tests/test_pskrep.c`:

- `text_extract()` — the certainty rule: 9 lines that give a certain call
  (DE-anchored, CQ-anchored, lower-case, `/P`, last-DE-wins) and 12 that do
  not (ragchew, bare `DE`, `CQ CQ CQ`, `CQ DX`, a hashed word, no-digit,
  no-letter, too short, too long, empty, a call that would not fit the
  buffer). Runs with or without the PC library.
- `other_modes()` (with the library) — `pskrep_jt9` and `pskrep_text`
  queue, and a built datagram carries the three calls, JT9's grid, and the
  mode names `JT9`/`PSK31`/`RTTY`; the called station (not the sender) and
  a no-time decode are not in it.

Results: **504 checks, 0 failed** with the library
(`target/release/libshackbox_modes.a`), **339, 0 failed** without it
(the extractor still runs). Before the change the test did not build
(the new functions did not exist), so every new check fails first.

## Part B — the DV network lists refreshed on the radio (DVRef)

Today `DVDIR.BIN` is built on a PC by `tools/dvdir_fetch.py` and is
read-only on the radio. That tool already fetches DVRef's lists with the
6-hour limit, the cache, the CC BY 4.0 credit and the call+contact; its
header even says "the radio uses the same format for its optional on-radio
Wi-Fi refresh." The radio side of the planning was missing.

Added `crates/dvdir/src/refresh.rs` (`no_std`, no alloc, no panics):

- The five DVRef lists (`List::Ysf/Dmr/M17/P25/Nxdn`) with their v2 API
  paths (`ysf/reflectors/`, `dmr/networks/`, `mrefd/reflectors/`,
  `p25/reflectors/`, `nxdn/reflectors/`), directory `Kind`s and short
  names, plus the constants `API_BASE`, `USER_AGENT`, `MIN_REFETCH_S`
  (21 600 s), `CREDIT`, `ATTRIBUTION`.
- `Planner`: which enabled list is due now (`next_due`), how long until a
  list may be fetched again (`due_in`), `record_try` (called on every
  attempt, so a **failed** fetch also waits its six hours — DVRef counts
  the request, not the result), and `all_enabled_tried` (the set is ready
  to rebuild `DVDIR.BIN` from). A backward clock (a power-off) makes a list
  due rather than stuck.

No network code: the firmware owns the Wi-Fi socket and the SD card, and
the fetched bytes go back through `crate::parse` + `crate::Builder`, as the
PC tool does. CC BY 4.0, credited; only the operator's call and contact, as
they typed them, are sent, and only to DVRef.

Settings (job 05's four bytes, `pad_j05`, 988..991) in
`firmware/src/app/dvref_cfg.h` (header-only integer decode, so the radio
and the test read it the same way):

- **byte 988** — the DVRef auto-refresh master. ON only for `DVREF_AUTO_ON`
  (0xB4); 0 (the default, every older file, a reset) and any other value
  OFF. A new outbound service ships OFF (`docs/SERVICES.md`).
- **byte 989** — a bit per list (0 YSF … 4 NXDN), high bits ignored; 0 =
  none (safe even with the master ON).
- **990..991** — reserved, 0.

### What is NOT done (Part B), and why

- The **Wi-Fi HTTPS fetch** of each due list and the **rebuild of
  `DVDIR.BIN`** on the card — the radio/laptop step (needs the module and
  its TLS; `#108`'s root certificates for a checked link).
- The **SET row** that turns the refresh on and picks the lists, and its
  words (`firmware/tools/lang.py`, English + Japanese) — the laptop adds
  it when it wires the fetch (no new screen words are added on this
  branch).
- `DVDIR.BIN`'s `FLAG_DVREF` bit and the on-screen credit already exist in
  `crates/dvdir`; the radio must set/show them after a refresh.

### Part B tests

- `crates/dvdir/tests/refresh.rs` — 7 tests: paths/kinds/names, due-now
  until tried then the six-hour wait, a failed try still waiting, a
  backward clock, the five-list rotation and `all_enabled_tried`, and
  disabling a list. `cargo test -p dvdir`: **44 tests, 0 failed** (7 new);
  `cargo clippy -p dvdir` clean; `cargo fmt -p dvdir --check` clean.
- `firmware/src/tests/test_dvref_cfg.c` — the byte decode: master OFF by
  default and on a damaged byte, ON only for the sentinel; the list bits
  with the high bits dropped. **267 checks, 0 failed.** New `TESTS +=
  dvref_cfg` in `firmware/src/Makefile` (test-only, no `APP_SRC` change).

## What the merge needs (laptop + radio)

1. Build the ARM firmware and run the full host tests and the screen
   self-test (this branch could not build ARM). `test_settings`
   (`test_job_block`) could not run in the cloud — it needs `mkfs.vfat`,
   not installed; `pad_j05` keeps its 0 default and `test_dvref_cfg`
   covers the byte meaning.
2. **Part A:** call `pskrep_jt9` / `pskrep_text` from the decoders (JT9 app
   via the kit; the free-text pages' decoded-line callbacks), with the mode,
   the signal frequency and the time; never from replay/recorded audio or
   while transmitting. Then a radio test to the PSKReporter test port, and
   (Bruce's OK) the real server: a PSK or JT9 reception shows on the map
   with the right mode and band.
3. **Part B:** the Wi-Fi HTTPS fetch driven by `dvdir::refresh::Planner`,
   the `DVDIR.BIN` rebuild, the SET row + its lang strings, and a radio
   test once `#108`'s certificates land (a checked link, as the Winlink
   key already requires).
4. No `docs/SERVICES.md` / `site/services/` change was needed: PSKReporter
   (answered yes) and DVRef (CC BY 4.0, 6-hour limit, OFF) are already
   listed. `node tools/site_test/test_services.mjs` passes (112).

Note: `node tools/site_test/test_ideas.mjs` reports 2 failures on
`cloud/b4-rc-next` already (the `stocks-transmit-protections…` and
`call-alert…` index lines), unrelated to this branch and unchanged by it
(stashing this branch's doc edits leaves the same 2); this branch's
`docs/IDEAS.md` edits keep the index in step (no heading added or
renamed).

## Files

- `firmware/src/app/pskrep.h`, `firmware/src/app/pskrep.c`
- `firmware/src/tests/test_pskrep.c`
- `crates/dvdir/src/refresh.rs`, `crates/dvdir/src/lib.rs`
- `crates/dvdir/tests/refresh.rs`
- `firmware/src/app/dvref_cfg.h`, `firmware/src/tests/test_dvref_cfg.c`
- `firmware/src/Makefile` (the one `dvref_cfg` test line)
- `firmware/docs/SETTINGS_MAP.md`, `docs/MANUAL.md`, `docs/IDEAS.md`
