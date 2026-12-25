# cloud/b4-review-webmic — safety review of cloud/b4-webmic (report only)

This branch (`cloud/b4-review-webmic`, from `origin/beta4`) changes **no
code**. It is a read-only, high-effort transmit-safety review of the web
microphone transport on `origin/cloud/b4-webmic`, done by a cloud session
with **no radio**. Author/committer: `local <local@localhost>`.

- Reviewed commit: `cloud/b4-webmic` @ `2b37ab88` (3 commits over
  `origin/beta4` @ `dade015c`; merge-base `25f87263`).
- Branch exists and has commits, so this review proceeds (it was not the
  "no commits yet, stop" case).

## What the branch actually changes (vs the merge-base)

Only web-microphone files; nothing else:

```
docs/MANUAL.md                         (+30)   manual section
docs/cloud/b4-webmic.md                (+205)  the branch's own note
firmware/src/Makefile                  (+8)    APP_SRC += app/web_mic.c; TESTS += web_mic
firmware/src/app/web_mic.c             (+72)   the glue
firmware/src/app/web_mic.h             (+92)   the glue header + safety contract
firmware/src/include/shackbox_webmic.h (+78)   FFI header (copy of the ffi crate's)
firmware/src/sim/fake_modes.c          (+42)   sim stubs (refuse everything)
firmware/src/tests/test_web_mic.c      (+211)  the glue's host test
firmware/src/wifi/web.c                (+128)  POST /mic route
web/webmic.html                        (+9)    honest "buffers only / https only" note
```

(The `docs/LOGGING_DESIGN.md -1680` that `git diff origin/beta4..` shows is
**beta4 drift**, not a change here: beta4's head `dade015c` added that file
after this branch's merge-base. The branch neither adds nor deletes it.)

**Not touched** (confirmed by file-name grep over the real diff):
`tx_guard.*`, `radio.c`, `web_ptt.*`, `settings.*`, `tools/test_tx_paths.py`,
`tools/test_stack_depth.py`, the band plan, the SWR trip, PA protection, the
watchdog, `RAM_MARGIN`, any stack margin. No Rust changed. `crates/webmic`,
`crates/webptt`, `crates/shackbox-ffi/src/webmic_if.rs` already existed on
beta4 and are unchanged by this branch (they are relied on, and reviewed
below for completeness).

## Verdict

**The web microphone adds no way to transmit.** It is a *source of audio*
that only ever fills a buffer. In the shipped firmware **nothing drains that
buffer into any transmit path** (there is no caller of `web_mic_pull` /
`sbx_webmic_pull` anywhere in `firmware/src` outside the header, the glue
and its test). Keying is still only possible through the pre-existing Web
PTT path, with every pre-existing guard intact. Independent checks
(`test_tx_paths` 52291/0, link-by-construction, grep) agree with the
branch's claim.

## Every way it can transmit, and what guards each

Two questions matter: (1) can `web_mic` itself key? (2) when the buffer is
one day wired to the encoder, what gates the key-up?

### (1) `web_mic` / the `/mic` route cannot key — verified three ways

- **By reading:** `app/web_mic.c` calls only `sbx_webmic_init/push/pull/
  state/level/counters` and `LOGW`. It never calls `radio_tx_ask`, `gen_tx`
  or `tx_on`. `wifi/web.c`'s `mic_upload_begin` / `mic_upload_done` only
  call `web_mic_push` / `web_mic_state` / `web_mic_level` and build a JSON
  reply. `webmic_if.rs` (FFI) and `crates/webmic` never key; they buffer.
- **By grep:** `grep -nE "radio_tx_ask|gen_tx|tx_on|TXG_SRC"
  firmware/src/app/web_mic.{c,h}` matches only two **comment** lines in the
  header that say it does *not* call them. No code reference.
- **By construction / link:** `web_mic.c` links no transmit object; a
  key-up from it would be a link/compile error. `test_tx_paths.py` confirms
  `radio.c`'s `tx_on()` is still the only key-up and `web_mic` is not an
  asker: **52291 checks, 0 failed** on this branch (ran it myself).

### (2) The key-up path the mic *feeds into* (unchanged Web PTT)

| Path that can key | Guarded by | Where enforced |
|---|---|---|
| Web PTT `radio_tx_ask(TXG_SRC_WEB)` | SET > Function **Transmit** (OFF at every power-on, checked in the transmit code), **Max TX Power** cap, band plan, **SWR trip**, PA protection, time-out timer, `TXG_SRC_WEB` key-down limit, the automatic-transmit **watchdog** (needs a radio touch), and the **`GEN_TX_BENCH_WEBPTT` bench lock** (login refused while locked) | `app/web_ptt.c`, `tx_guard.*`, `radio.c` — all unchanged by this branch |
| Web microphone (this branch) | **No key-up.** Only fills a buffer; the buffer feeds nothing in this build | `app/web_mic.c` |

So the mic rides entirely on Web PTT's existing checks; it neither adds a
key-up nor weakens an existing one.

## The four scenarios asked about

The behaviour is in `crates/webmic` (the `Stream` state machine) and
`crates/webptt` (the `Gate`), coupled in `webmic_if.rs`
(`gate()` → `st().set_session(g.session()); let ptt = g.ptt(now)` → passed
into every `push`/`pull`). I read all three and ran the crate tests (below),
which assert each case by name.

1. **Lost Wi-Fi / stalled link.** The Web PTT `Gate::ptt(now)` drops PTT
   when no command has arrived for the heartbeat (`heartbeat_ms`), and logs
   the page out after ~30× heartbeat. With `ptt=false`, `Stream::pull` ends
   the over at once (`EndWhy::PttDropped`, returns 0 samples) and
   `Stream::push` refuses (`NotTalking`) and ends the over. Independently,
   `web_mic_init` sets a 300 ms audio-gap limit, so a stalled packet stream
   ends the over on the gap even before the gate's heartbeat. Tests:
   `webptt::login_ptt_and_heartbeat`, `webmic::ptt_dropped_by_the_gate_
   ends_the_over_at_once`, `webmic::a_gap_longer_than_the_limit_always_
   ends_the_over`.

2. **Closed browser / audio stops.** Same two mechanisms: the page stops
   sending keep-alives (gate drops PTT) and stops sending packets (300 ms
   gap ends the over). A half-received `/mic` body on a dropped TCP
   connection is discarded in `conn_close` (`mic_user` freed), nothing is
   pushed. Test: `webmic::a_gap_longer_than_the_limit_always_ends_the_over`.

3. **Two users at once.** The gate holds **one** session. `Gate::challenge`
   calls `end()` first (drops any session), and `Gate::login` refuses if
   already logged in. A second login therefore ends the first. The mic
   binds to the live session: `set_session(g.session())` on every call, and
   a session change ends any over in progress; packets signed with the old
   session's key/challenge are then refused (`NoSession`/`Wrong`). So two
   pages cannot both talk, and one cannot inject into the other's over.
   Tests: `webptt::session_only_while_logged_in`,
   `webptt::a_new_challenge_ends_the_old_session`.

4. **Someone else on the network trying to key.** Two independent walls:
   - **HTTP:** `POST /mic` requires `guarded(...)` (Host/Origin/
     Sec-Fetch-Site same-origin) **and** `authorised(...)` (the console
     password / session cookie). With no `CONSOLE_PASSWORD` set,
     `web_guard_open()` is false and `authorised` returns 0 → **403**; the
     whole web-data interface is closed, as in beta.0. An attacker without
     the password cannot even POST a packet.
   - **Signature:** even past HTTP, every packet must carry
     `HMAC-SHA256(session-key, "SBX-MIC" | challenge | header|samples)`
     where the key is derived from the password. Forged → `Wrong` (ends the
     over); replay (seq not rising) → `OldSeq`; no session → `NoSession`.
     Tests: `webmic::forged_packets_are_refused_and_end_the_over`,
     `webmic::replayed_packets_are_refused`, and the real coupling test
     `crates/shackbox-ffi/c/test_webmic.c` ("no packet flows before login
     and PTT; the gate's lost heartbeat ends the over; a forged packet ends
     it; a replay is refused").
   The eavesdropping limit is honestly documented in `webptt`'s header: it
   does not encrypt, so audio/commands are visible on the LAN, but replay
   protection and the HMAC key (never sent) stop injection. **This is
   pre-existing Web PTT behaviour; the mic adds no new exposure and, in this
   build, nothing it carries can key.**

## OFF-at-power-on, and drop-on-stop — confirmed

- **OFF at power-on.** Not changed here, and not reachable from the mic:
  Transmit is OFF at every power-on (beta.0, `992b454d5`), the Web PTT bench
  lock (`GEN_TX_BENCH_WEBPTT`) refuses the page's login on a shipped build,
  and in this build no code routes mic audio to a transmitter at all. The
  worst case from `/mic` alone is buffered audio that is drained by nothing.
- **Transmit drops when audio stops / page closes / link stalls.** Enforced
  by the gate's heartbeat PTT-drop and the 300 ms audio-gap over-end, both
  of which set the stream to an ended/idle state so a future audio path must
  drop the key (the safety contract in `web_mic.h` states the future path
  must stop at `web_mic_state() >= WEB_MIC_ENDED`). Verified by the crate
  tests above. The *actual* key-drop-on-stop for the current, real key-up
  path is Web PTT's own, tested in `test_web_ptt.c` (unchanged).

## Smaller notes (none block safety)

- The `authorised()` helper has a line `if (!password[0]) return 1;` that
  looks like an open door, but it is unreachable: `web_guard_open(password)`
  (checked first) already returns 0 when the password is empty. Pre-existing
  code, unchanged here; worth a one-line comment or a dead-branch removal
  someday, but it does not open `/mic`.
- `mic_upload_in` uses `sl_Recv` into `mic_buf + mic_up_len` for
  `mic_up_need - mic_up_len` bytes; `mic_up_need` is capped at
  `WEB_MIC_POST_MAX` in `mic_upload_begin`, so no overflow. Good.
- The Makefile's `APP_SRC += app/web_mic.c` sits in the "Register WEBMIC"
  commit, consistent with the BETA4_APPS "shared lists in one Register
  commit" rule.

## Checks I ran here (read-only, on the reviewed branch)

- `cargo test -p webmic -p webptt --release`: **webmic 1+12 = 13, webptt 9,
  0 failed** (ran; includes every scenario above by name).
- Firmware glue host test `test_web_mic` built with host gcc and run:
  **29 checks, 0 failed**.
- `tools/test_tx_paths.py`: **52291 checks, 0 failed**.
- `tools/test_stack_depth.py`: **105 checks, 0 failed**.
- Static: full diff read; grep for key-up references and for buffer drains;
  file-name grep confirming no safety file touched.

## Checks I did NOT run (not a pass; no radio, environment limits)

- `crates/shackbox-ffi/c/test_webmic.c` (the real gate↔modes C coupling):
  **not run** — it needs the modes host staticlib, which exceeds this
  environment's compile budget. It exists on the branch, is unchanged, and
  asserts the exact scenarios above; it should run in CI.
- `python3 firmware/build.py` (the ARM build), the per-app ELF
  `stack_depth` and APP.BIN RAM/stack figures: **not run** — no
  `arm-none-eabi-gcc` here. The branch adds static RAM (modes jitter buffer
  ~6.4 KB `.bss` + `mic_buf` ~3.2 KB in `web.c`); measure against
  `RAM_MARGIN` on the ARM build before release (the branch did not touch
  `RAM_MARGIN`).
- Anything on a real radio: **nothing here has run on a radio or keyed a
  transmitter.**

## Bottom line

The web-microphone branch is a pure transport that **cannot key** and,
in the shipped build, **feeds no transmitter**. When it is one day wired to
the encoder (a later radio step, after Bruce's bench check), it rides
entirely on the unchanged Web PTT guards. Lost Wi-Fi, a closed browser, a
stalled link, a second user, and an unauthenticated LAN attacker are each
handled by the gate's heartbeat/PTT-drop, the 300 ms audio-gap over-end, the
single-session rule, and the login + same-origin + HMAC walls — all verified
by reading the code and by the tests that passed here. No safety-critical
code (tx_guard, power cap, SWR trip, PA protection, band plan, watchdog,
Transmit-OFF-at-power-on, RAM/stack margins) was changed. **No code changes
recommended for safety.**
