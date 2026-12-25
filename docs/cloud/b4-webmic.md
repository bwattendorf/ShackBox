# cloud/b4-webmic — Web microphone transport (item 14, issue #70)

Branch: `cloud/b4-webmic` (from `origin/beta4`). Built by a cloud session
with **no radio**; nothing here has run on a radio, nothing has keyed a
transmitter, nothing has reached a network. Author/committer:
`local <local@localhost>`.

Last commit: the HEAD of `cloud/b4-webmic` (three commits: the feature,
the build registration, and this doc + the manual section).

## What this item is

The web microphone: the phone or computer that has the radio's web page
open captures **its own** microphone and sends it to the radio, so you can
talk through the radio from across the room (voice or a digital-voice
mode) instead of using the radio's hand microphone. It rides entirely on
the existing **Web PTT** (`app/web_ptt.c`, `docs/WEB_PTT.md`): the same
Transmit and Web PTT switches, the same console password and login, the
same bench lock. The library and page pieces already existed on beta4
(`crates/webmic`, `crates/webptt`, `web/webmic.js`, `web/webmic.html`);
this branch builds the **firmware transport** that was missing and wires
it to the web server.

## What was built here

- **`firmware/src/app/web_mic.c` / `.h`** — the glue between the web
  server and shackbox-modes' web microphone (`shackbox_webmic.h`). It
  `web_mic_init`s the stream, `web_mic_push`es each packet (counting
  accepted/refused, logging a refusal at most once a second, never the
  audio), and offers `web_mic_pull` / `web_mic_state` / `web_mic_level`
  for a future transmit audio path and a status line. **It only buffers.
  It never keys and never calls `radio_tx_ask` or `gen_tx`** — it links no
  transmit code at all.
- **`firmware/src/wifi/web.c`** — `POST /mic`: session-authenticated (the
  same login as every other page request), the body capped at
  `WEB_MIC_POST_MAX` (one 200 ms packet; larger is 413), streamed in like
  the HamClock solar-file upload (a mic packet is larger than `REQ_MAX`),
  then handed to `web_mic_push`. The answer is JSON (`{"n":..,"st":..,
  "pk":..}`, `err` on a refusal) so the page can show the level bar. A new
  `up_kind` field on the connection and a `mic_buf` (one at a time, guarded
  by `mic_user`, freed in `conn_close`) parallel the solar upload. The
  stream is started over at the web server's start (`web_mic_init`).
- **`firmware/src/include/shackbox_webmic.h`** — the FFI header, a copy of
  `crates/shackbox-ffi/include/shackbox_webmic.h` (as the firmware keeps
  its own copy of `shackbox_webptt.h`).
- **`firmware/src/tests/test_web_mic.c`** — the glue's host test.
- **`firmware/src/sim/fake_modes.c`** — fake `sbx_webmic_*` for the
  simulator (which globs `app/*.c` and so now compiles `app/web_mic.c`);
  the sim has no web page, so every push is refused.
- **`web/webmic.html`** — the stale "endpoint not built yet" note
  replaced: `/mic` now takes packets, but the audio is not yet routed to
  the transmitter, and the browser gives the mic only on an https page.
- **`docs/MANUAL.md`** — a "Web microphone" section after "Web PTT".
- **Makefile** — `APP_SRC += app/web_mic.c`, `TESTS += web_mic`.

No new settings byte, no new menu tile, no new page number, no card app,
no new on-radio string: this is a web-server feature with no radio UI, so
there is no English/Japanese string to add (the web pages are English, as
all the others are). The existing Web PTT status covers the keyed state.

## The honest finding: browsers refuse the microphone on the radio's page

Browsers give a page the microphone (`getUserMedia`) **only in a secure
context** — https, or `http://localhost`. The radio's web server is plain
http on a LAN address, so **`getUserMedia` is unavailable there and the
TALK button cannot capture anything.** This is the same reason the web
page carries its own SHA-256 in JavaScript (plain http has no
`crypto.subtle`). `web/webmic.js` detects this and shows the reason; the
button stays disabled.

So the web microphone "really works" only where the browser is given the
mic:
- the radio's **own https server** with a per-radio certificate installed
  on the phone (the NWP's TLS server socket; **not in this release** and
  not proven on a radio); or
- a **localhost relay** on a computer, or Chrome's
  "treat-as-secure-origin" setting, for the bench.

What this branch built — the firmware transport, the gate coupling, the
one-talker rule, the buffer — works regardless and is tested. The capture
on the page works wherever the browser allows the mic. The two only meet
on an https page, which is a later step.

## EVERY path that can key the transmitter, and its guard

The web microphone **adds no key-up path**. It is a *source* of audio that
is only ever drained while the existing Web PTT holds the key. The table
is the Web PTT's paths (unchanged) plus where the mic sits:

| Path that can key | Guarded by | Test |
|---|---|---|
| Web PTT (`app/web_ptt.c`) asks `radio_tx_ask(TXG_SRC_WEB)` | SET > Function > **Transmit** (OFF by default, checked in the transmit code), **Max TX Power** cap, band plan, SWR trip, time-out timer, `tx_guard_rules[TXG_SRC_WEB]` key-down limit, the automatic-transmit **watchdog** (no touch on the radio → refused), and the **`GEN_TX_BENCH_WEBPTT` bench lock** (login refused while locked) | `firmware/src/tests/test_web_ptt.c` (611 checks: keys only with everything on; stops on heartbeat loss, radio touch, stale Wi-Fi, config change; bench lock; tx_guard holds Transmit OFF / ceiling / key-down / watchdog) |
| **Web microphone (`app/web_mic.c`, this branch)** | **No key-up at all.** It never calls `radio_tx_ask`/`gen_tx` (links no transmit code). It only fills a buffer, and `sbx_webmic_push`/`pull` refuse unless the Web PTT gate reports a logged-in page **holding PTT now** (so the key was already allowed by the row above). A packet with no session, a forged signature, or a replay is refused; an over ends at once on PTT drop, a 300 ms audio gap, a forgery, a lost stream, the 2-minute ceiling, or the page's last packet | `firmware/src/tests/test_web_mic.c` (no page holding PTT → every push refused and counted, nothing keyed; held → taken in, replay/forgery refused), and `crates/shackbox-ffi/c/test_webmic.c` (the real gate↔webmic coupling: no session → refused, PTT off → refused, lost heartbeat and forgery end the over, replay refused) |
| The whole firmware (static audit) | `radio.c` `tx_on()` is the only key-up, called once after `tx_guard_may_key()==TXG_OK`; nothing else keys | `tools/test_tx_paths.py` (**52291 checks, 0 failed** on this branch — confirms no new key-up path was added) |

Safety rules and their tests:

- **Nothing new transmits.** `tools/test_tx_paths.py` passes unchanged
  (52291/0): the only key-up is still `radio.c`'s, reached only through
  `radio_tx_ask`, and `web_mic.c` is not among the askers.
- **One user.** Each packet is signed with the logged-in Web PTT session's
  key and challenge; another session's packet, a forgery, or a replay is
  refused (`test_web_mic.c`, `c/test_webmic.c`, `crates/webmic` tests).
- **Drops when the sound stops / page closes / link stalls.** The over
  ends on a 300 ms audio gap or a PTT drop (`web_mic_init` default gap
  300 ms; the gate's own heartbeat drops PTT at 800 ms); the Web PTT key
  itself drops on heartbeat loss, a radio touch, or a stale Wi-Fi task
  (`test_web_ptt.c`). The future audio path must stop on
  `web_mic_state() >= WEB_MIC_ENDED` — stated in `web_mic.h`'s safety
  contract.
- **Bench-locked.** The Web PTT bench lock (`GEN_TX_BENCH_WEBPTT`, 0)
  refuses the page's login, so no mic over can even start on a shipped
  build.
- **No audio in the log.** `web_mic.c` logs only a throttled "refused"
  line; `web.c`'s `/mic` logs nothing of the body.
- **`tx_guard`, the SWR trip, PA protection, the power cap, the band plan,
  the watchdog, `RAM_MARGIN` and the stack margins were not touched.**

## Tests that ran here (all pass)

- `cargo test -p webmic -p webptt --release`: webmic 1 + 12 = **13**,
  webptt **9**; **0 failed**.
- `node --test web/test/webmic.test.js`: **1** suite, 0 fail.
- Firmware host tests, built and run individually (the full `make test`
  did not finish in this environment's time limit — see below):
  `test_web_mic` **29/0**, `test_web_ptt` **611/0**, `web_guard` **88/0**,
  `web_sess` **35/0**, `web_enc` **25/0**, `guard` **42/0**.
- `tools/test_tx_paths.py`: **52291 / 0**.
- `tools/test_stack_depth.py`: **105 / 0**.
- Headless simulator build (`make -f sim/sim.mk sim SDL=0`): **0 errors**;
  `build/sim/shackbox-sim` produced (so `app/web_mic.c` and the
  `fake_modes.c` fakes compile and link cleanly on the host path).
- `tools/test_sim_all_pages.py`: **1150 / 0** (no page regressed).
- `cargo fmt --check` (workspace): clean.
- `gcc -fsyntax-only` on `wifi/web.c` (sim preamble + the in-repo
  SimpleLink/FreeRTOS headers): **0 errors** — my `web.c` additions type-
  check. `app/web_mic.c` also `-fsyntax-only` clean under host and sim
  flags.

## Checks that did NOT run here (not a pass)

- **`python3 firmware/build.py` (the full ARM build) and the per-app
  `stack_depth.py` ELF checks: NOT RUN.** There is no
  `arm-none-eabi-gcc`/`gcc-arm-none-eabi` in this environment (apt has no
  such package). The ARM link, the APP.BIN size/RAM/stack figures, and the
  real-radio behaviour are therefore unverified. `web_mic.c` adds a little
  static RAM (the modes jitter buffer is ~6.5 KB `.bss`, already counted
  in `shackbox_webmic.h`) and `web.c` adds a `WEB_MIC_POST_MAX`
  (~3.2 KB) static `mic_buf`; measure these on the ARM build before the
  release, against `RAM_MARGIN` (not touched).
- **`cargo test --workspace --release` and `cargo clippy --workspace --
  -D warnings`: did not complete** — compiling `shackbox-ffi` (it pulls in
  every mode crate) exceeded the time budget here. I changed **no Rust**,
  so these are as on `origin/beta4`; the webmic/webptt subset above passed,
  and `webmic_if.rs` is in the `shackbox-ffi` `abi_guard` no-float list
  (unchanged).
- **`make -C crates/shackbox-ffi/c test`** (the FFI↔gate C coupling,
  including the real `sbx_webmic_push`/`pull`): **not run here** — it needs
  the modes host staticlib built, which exceeded the compile budget. It is
  existing, unchanged code (`c/test_webmic.c`) and should be run in CI.
- **The full `make -C firmware/src test`**: did not finish in the shell's
  time limit (it rebuilds ~260 host-test binaries from scratch). The
  web/safety tests above were built and run individually and pass. Two
  unrelated tests need tools absent here (`settings` needs `mkfs.vfat`),
  which is environmental, not from this change.

## What is NOT done (the radio steps)

1. **Route the buffered audio to the transmitter.** Nothing in the shipped
   firmware calls `web_mic_pull` into a transmit path, so **no browser
   audio is transmitted yet.** A radio session must, honouring the safety
   contract in `web_mic.h`:
   - **Path A (RF):** while `web_ptt_keyed()`, feed the DV/voice mode's
     `tx_sample` from `web_mic_pull` instead of the SHARC microphone (the
     radio mic muted), and stop on `web_mic_state() >= WEB_MIC_ENDED`.
     This is deep voc-task / SHARC audio-path work; do it with Bruce.
   - **Path B (network, no RF):** fill Network Terminal's 8 kHz ring from
     `web_mic_pull` (its own unlock and rules).
2. **Serve a page that uses `/mic` over https.** The radio does not embed
   `web/webmic.html` yet (it would cost APP.BIN flash and cannot key
   anyway). Prove the NWP's TLS server on the radio, make a per-radio cert
   in `shackbox-setup`, install it once on the phone, then either serve
   `webmic.html` or fold a mic TALK into the main page.
3. **Bench check with Bruce** (dummy load, the SDR not cabled): a web over
   on FM/D-STAR/DMR decoded by a second radio; the page closed or Wi-Fi
   lost mid-over stops within 300 ms; Transmit OFF mid-over stops it; the
   far-end level and delay. Path B on a reflector with the radio never
   keying.

## Steps to test on the radio (when the above are built)

1. Build the firmware with the ARM toolchain; confirm `test_tx_paths`,
   `test_stack_depth` and the APP.BIN RAM/stack margins still pass.
2. Set `CONSOLE_PASSWORD` in `WIFI.TXT`, turn SET > Function > Transmit ON
   and Web PTT ON, and unlock the bench: USB console `gen_tx unlock
   webptt`.
3. From a computer, open the https/localhost mic page, log in, hold TALK
   while speaking. Confirm the `/mic` answers show samples taken and a
   moving level; the USB console shows the web over and tx_guard's
   decision.
4. With a dummy load and a second radio decoding, confirm the far end
   hears the browser audio (path A), and that closing the page / dropping
   Wi-Fi / Transmit OFF each stop the transmission within ~300 ms.
5. On the plain-http radio page, confirm the TALK button stays disabled
   with the "not a secure page" reason (the honest limitation).
