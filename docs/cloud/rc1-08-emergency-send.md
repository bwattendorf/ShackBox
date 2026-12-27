# RC1 job 08 — Emergency: forms over packet and the APRS beacon (built closed)

Branch `cloud/rc1-08-emergency-send` from `cloud/b4-rc-next`.

Job 08 (docs/cloud/RC1_JOBS.md): *"Forms over packet and the APRS beacon on
the EMERGENCY page. The page's own moves wait for Bruce's yes: build them
closed and say what is asked."*

## The constraint that shaped this

`tools/test_tx_paths.py` holds the EMERGENCY files (`app/emg.c`, `emg.h`,
`emg_card.c`, `emg_card.h`, `emg_ui.c`, `emg_ui.h`) to **no transmit word
at all**, no keying, no setting change, and `radio_request()` exactly twice
in `emg_ui.c`. RC1's rules keep transmit out of a cloud job and say a
transmit feature "starts by the operator's own act … because it gets a
separate safety review." CLAUDE.md: *"The EMERGENCY page and the SWR sweep
wait for Bruce's own yes (safety)."*

So the EMERGENCY page is **not wired to transmit** on this branch. The
forms-over-packet and APRS-beacon logic is built and tested in a **separate,
closed, unwired** module, ready for the page to reach once Bruce approves
and the safety review is done.

## What is built

New: `firmware/src/app/emg_send.c` + `app/emg_send.h`, pure C (no FreeRTOS,
LVGL or FFI), host-tested. The master gate `EMG_SEND_ENABLED` is **0**. The
module keys nothing, asks for no transmit, and calls no transmit path
(`aprs_tx`, `pkt_link`, `gen_tx`, `tx_guard`); it only makes the text that
*would* be sent.

- `emg_send_enabled()` — the closed gate (returns 0).
- `emg_prec_word()` / `emg_prec_next()` — the four NTS/APRS precedences
  ROUTINE / WELFARE / PRIORITY / EMERGENCY (0 the safe default).
- `emg_beacon_comment(prec, message, out, cap)` — an APRS beacon comment
  `"<PRECEDENCE> <message>"`, sanitised to an APRS comment's rules (1..36
  printable ASCII, never `|` or `~`), spaces folded, no leading/trailing
  space, clamped to `EMG_SEND_COMMENT_MAX` (= `DIG_CFG2_COMMENT_MAX`, 36)
  and to `cap`. The position itself is the GPS's, taken by the existing
  beacon path at send time — nothing here reads a position.
- `emg_form_lines(data, len, emit, ctx)` — a built ICS-213 / radiogram
  form (the library's `sbx_ics213_build` / radiogram text,
  `shackbox_traffic.h`) split into lines for the attended packet link:
  CR/LF stripped, non-printable bytes dropped, lines wrapped on a space
  (hard split on a long word) to `EMG_SEND_LINE` (= `pkt_link.h` `PKT_LINE`,
  80), capped at `EMG_SEND_LINES_MAX` (400, else -1). `emit` may be NULL to
  only count.
- `emg_peer_ok(call)` — a packet peer call for a CONNECT (`BASE[-SSID]`).

`tests/test_emg_send.c` `#include`s the `.c` (no `TEST_SRC`); it
static-asserts the two limits match `DIG_CFG2_COMMENT_MAX` and `PKT_LINE`.
Registered in `firmware/src/Makefile` (`TESTS += emg_send`).

No settings byte is used: the page does not yet read anything, so `pad_j08`
(bytes 1000..1003) stays reserved and 0. When the page is wired, byte 1000
is the natural home for the default beacon precedence.

## Test results (host, this cloud machine, gcc 13)

- `test_emg_send` — **79 checks, 0 failed** (the closed gate; beacon-comment
  sanitising, folding, clamping and refusals; the form line splitter
  including wrap, hard split, blank lines, trailing newline, non-printable
  drop, the line cap; the peer-call check).
- Guards that a new file could affect: `test_tx_paths` **81131/0**,
  `test_lang` **1213/0**, `test_settings_bytes` **300/0**.
- Neighbours still build and pass unchanged: `test_aprs_timer` 6113/0,
  `test_pkt_cfg` 171/0, `test_pkt_auto` 108/0, `test_dig_cfg2` 346939/0.

The whole `make test` was **not** run to green here: this machine has no
`mkfs.vfat` (the FAT/SD-card tests need it) and some tests need the
shackbox-modes host library or a built `dist/`, which the cloud does not
have. No existing source file was changed (only two new files and one
`TESTS +=` line), so no existing C test's behaviour changes; the laptop
should run the full `make test` at the merge.

## What is not done (on purpose — it is closed)

- The EMERGENCY page has **no** BEACON or FORM key and still never
  transmits. `emg_send.c` is **not** in `APP_SRC` (so it is not in APP.BIN
  and adds no RAM or stack).
- No wiring to `aprs_tx` (the beacon's comment is read from `dig_cfg2`
  today; passing `emg_beacon_comment()`'s text is a later wiring step) or
  to `pkt_link` (connect / send the form lines / bye).
- No entry screen on the EMERGENCY page for composing a form or a beacon
  message. Composing ICS-213 / radiograms already exists in the MESSAGES
  page; whether EMERGENCY composes its own or sends a saved `MSGnnnnn.TXT`
  is a wiring decision for Bruce.

## What must be seen on the radio

Nothing new transmits on this branch, so there is nothing new to key-test.
When the feature is later **opened** (see below), the bench checks are the
existing ones: the APRS beacon through `aprs_tx` (dummy load, a second
radio decoding the position and the emergency comment), and forms over
packet through `pkt_link` against a second TNC (it is bench-locked by
`GEN_TX_BENCH_BBS`), both with Transmit ON and the operator's own touch.

## What the merge needs

- Merge the two new files and the `Makefile` line; run the full `make test`
  on the laptop (with `mkfs.vfat` and the host library) to confirm the
  suite stays green.
- **Opening it is a separate, later step with Bruce's yes and the transmit
  safety review**, not part of this merge: set `EMG_SEND_ENABLED` to 1, add
  `app/emg_send.c` to `APP_SRC`, add the page's BEACON / FORM keys wired to
  the existing `aprs_tx` and `pkt_link` paths (each starting on the
  operator's touch, keeping Transmit-ON / band-plan / SWR / watchdog), and
  rewrite `tools/test_tx_paths.py`'s EMERGENCY block for the new allowed
  paths. Until then the module stays closed and harmless.
