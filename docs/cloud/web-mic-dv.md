# cloud/web-mic-dv: talk DV with the web page's microphone

Built by a cloud session on 2026-12-20 with no radio, for Bruce's
request: talk digital voice with the microphone of the phone or computer
that has the radio's Wi-Fi page open, (A) on RF like the hand mic, or (B)
straight to a DV network over Wi-Fi. Research and plan:
[docs/WEB_MIC_DV.md](../WEB_MIC_DV.md). PC-tested only; nothing keys a
radio, nothing reached a network, nothing ran on a radio. Not merged; the
laptop session reviews and merges. Not reviewed by a security specialist.

## The main finding

The firmware already has nearly everything except the browser as a
microphone. Network Terminal mode (`firmware/docs/NET_TERMINAL.md`)
already encodes the radio's own mic into AMBE+2 / D-STAR AMBE / Codec 2
and frames it as DExtra, DMR Homebrew, YSF and M17 packets (tested
against each protocol's parser); Web PTT already keys RF only through
tx_guard. Both paths only need a second 8 kHz sample source. So this
branch builds that source, and **does not** build Rust copies of the
network framers the task listed: they exist in the firmware, in use and
tested, and a second copy nothing links would only drift (say so if you
want them anyway).

## What was built

- `crates/webmic` (no_std, no allocation, no floats; depends on webptt):
  - packet: "SM", version, flags (last of the over), sequence u32, sample
    index u32, n (1..1600 = 200 ms), i16 samples, 16-byte
    HMAC-SHA256(key, "SBX-MIC" | challenge | body), the key and challenge
    being the web PTT session's;
  - `Stream<N>`: gain (Q8, up to 4x) and a limiter (instant attack to
    about -2 dBFS, ~64 ms release), level meter (peak, clipped count), a
    jitter buffer of N samples with a prefill (100 ms), lost packets filled
    with silence;
  - an over ends at once and stays ended until PTT is released when: the
    gate drops PTT; no packet for the gap limit (300 ms default, 60..2000);
    a packet fails its signature; the stream skips ahead past the gap
    limit; 2 minutes (the ceiling cannot be raised); or the page's last
    packet has played. Replays (sequence not rising) and late samples are
    refused; a packet that would overfill the buffer is refused and
    changes nothing.
- `webptt`: `Gate::session()` (key and challenge, only while logged in),
  so a log out or new challenge invalidates the mic stream.
- `crates/shackbox-ffi`: `src/webmic_if.rs`, `include/shackbox_webmic.h`
  (`sbx_webmic_init/push/pull/state/level/counters/build`), in the
  abi_guard list; each push and pull asks the web PTT gate for its session
  and PTT itself, so nothing flows without a logged-in page holding PTT.
  `c/test_webmic.c`.
- `web/webmic.js`: why the mic is off (`micAvailability`, `refusalText`:
  not a secure page, no mediaDevices, refused, no mic, in use), an 8 kHz
  windowed-sinc resampler from any rate, the packet builder, a `Talker`
  (100 ms packets, sequence rising for the session, index per over, end
  flag on release), `openMic` (getUserMedia with echo cancellation, noise
  suppression, AGC; ScriptProcessor). `web/webmic.html`: password, HOLD TO
  TALK (pointer capture, releases on blur or hidden tab), level bar, the
  reason shown in plain words; uses the existing `/ptt/hello`, `/ptt/login`,
  `/ptt/cmd` and POSTs packets to `/mic` (not in the firmware yet).

## Tests that ran (all pass)

- `cargo test -p webmic --release`: 13 (round trip; prefill; a gap longer
  than the limit always ends the over, 200 random schedules with random
  settings and a wrapping clock, stays ended until release; replays and
  late copies refused; one flipped bit anywhere refused in 300 tries and
  a bad signature ends the over and empties the buffer; another key or
  challenge refused; no session refused; the buffer never grows past its
  size in 3000 random pushes, a refused push leaves it unchanged; lost
  packet filled with silence, big jump ends it; the real webptt Gate's
  heartbeat loss ends the over; the 2-minute ceiling; limiter never above
  its ceiling and the meter; every truncation refused; the shared vector).
  Five mutants of the stop rules (gap, auth, full, over limit, replay)
  each made tests fail.
- `cargo test -p webptt --release`: 10 (one new: session only while
  logged in).
- `cargo test --workspace --release`: see the last section.
- `cargo clippy --workspace --all-targets --release -- -D warnings`:
  clean.
- `cargo build --release -p shackbox-ffi --target armv7a-none-eabihf`:
  builds.
- `make -C crates/shackbox-ffi/c test` (with a clone of Open705 develop):
  all pass, including `test_webmic` (needs login and PTT; plays in order;
  replay refused; forgery and a lost heartbeat end the over).
- `node web/test/webmic.test.js`: the packet equals the vector made with
  Python's hashlib (the Rust test checks the same file); MACs differ by
  key and sample; the talker's numbering; the resampler from 48000, 44100
  and 16000 Hz keeps a 1 kHz tone within 5 % and cuts 6 kHz (which would
  alias to 2 kHz) below 3 %; the mic reasons. `node web/test/webptt.test.js`
  still passes.
- Headless Chromium (Playwright): the page served from localhost is a
  secure context and TALK is enabled; from the container's own LAN address
  it is not, TALK is disabled and the "not a secure page" reason shows;
  with Chromium's fake microphone `openMic` delivered 15960 samples in 2 s
  (8 kHz) on localhost.

## RAM (ARM build, measured with llvm-nm)

- `webmic_if::ST`: 6516 bytes static (the 3200-sample, 400 ms buffer and
  the state). It sits in .data, not .bss (its settings start non-zero), so
  APP.BIN also grows by about 6.5 KB. If RAM is short, the firmware could
  lend it heap only while the page talks (as the hotspot does).
- Code: the sbx_webmic_* functions about 0.8 KB plus webmic's about 1.5 KB.
- The page side's resampler runs in the browser.

## The recommended secure-page route (details in WEB_MIC_DV.md)

Browsers give the microphone only to https pages or localhost. Bench and
beta: Chrome's "treat this insecure origin as secure" setting for the
radio's address (Android and desktop; not iOS), or a localhost relay on
a laptop. Release: the radio serves the page over HTTPS from the NWP's
TLS server socket with a per-radio certificate made by shackbox-setup on
the PC and installed once on the phone; it works on iPhones and also
encrypts the PTT and audio. Untried on this radio.

## What the firmware still needs (laptop session; none of it done here)

1. The web endpoint: `POST /mic?p=PW` in `wifi/web.c` (binary body up to
   `SBX_WEBMIC_MAX_PACKET`), calling `sbx_webmic_push` in the Wi-Fi task,
   and serving `webmic.js`/the page piece (or folding the TALK key into
   `web_page.html`). Connection: close per packet is heavy (10 requests a
   second): measure, and consider a keep-alive or larger packets.
2. Moving samples to the voc task: the Wi-Fi task calls `sbx_webmic_pull`
   every few ms into an SPSC ring (like Terminal's 8 kHz ring), silence
   while state is 1 or 2 and nothing came, stop at 0 or >= 10.
3. Path A: while a web over is going, the voc link gives the DV mode's
   `tx_sample` the web sample instead of the SHARC's mic. The key-up stays
   `radio_tx_ask(..., TXG_SRC_WEB)` (Transmit switch, 1 % cap, band plan,
   SWR trip, TOT, automatic-TX watchdog). Mute the radio's own mic then.
4. Path B: with Terminal mode on, fill Terminal's 8 kHz ring from the web
   ring instead of `nt_dec_put`; a web over is a Terminal "PTT" (its own
   switch `netterm unlock`, Transmit ON, call/IDs, link, 3-min cap; the
   web's 2-min cap ends it first). `NT_NO_MIC_MS` already stops a talk
   when samples stop.
5. M17: no blocker. Bruce (2026-12-20): the M17 code and `c2enc.c` are
   ShackBox's own, so web-mic M17 uses them like the other modes (the
   LGPL codec2 library stays unread).
6. HTTPS on the NWP (step 1 of the recommended route) and the cert tool.
7. Bench checks (Bruce, dummy load, 1 %, SDR not cabled): web over on
   FM/D-STAR/DMR into the dummy load, decoded by a second radio; the page
   closed mid-over (stops within the gap limit); Wi-Fi dropped; Transmit
   OFF mid-over; level and clipping on the far end; delay end to end;
   path B on each network, the radio never keying.

## Not done or not tested

- Nothing on a radio, no firmware change, no real network.
- Real phones (iOS Safari, Android Chrome) were not tried: the self-signed
  click-through behaviour in WEB_MIC_DV.md is unverified.
- The page piece's network calls were not run against a server.
- AudioWorklet (ScriptProcessor is deprecated but works in current
  browsers).
- Nothing is encrypted on plain HTTP: anyone on the Wi-Fi can hear the
  mic audio going to the radio (they cannot forge or replay it).

## Workspace test run

`cargo test --workspace --release` on this branch (master b3469f4 plus
these commits): 266 test binaries, 1598 passed, 0 failed, 30 ignored.
