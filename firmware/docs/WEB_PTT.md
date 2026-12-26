# Web PTT: the PTT key on the radio's web page

The radio's web page (`http://<radio>/`, the network console's page) can
show a **PTT** key under AUDIO. Held down, it asks the radio to transmit;
let go, it stops. It is OFF by default and nothing about it goes round the
transmit safeguards.

The page's top bar also links the radio's other web pages, each in a new
tab: **HamClock** (`/hamclock`, docs/HAMCLOCK_WEB.md), **Keyboard** (`/kbd`,
docs/WEB_KEYBOARD.md), **Hotspot** (`/hotspot`, docs/HOTSPOT.md) and **BBS**
(`/bbs`, docs/BBS.md). `tools/test_web_links.py` checks that every page the
radio serves is linked there and named in a document.

## What has to be true for it to key

1. **SET > Function > Transmit** is ON (OFF until the operator turns it
   on; tx_guard refuses every source while it is OFF, this one included),
   and the radio has been touched since it started.
2. **SET > Function > Web PTT** was turned ON on the radio since it
   started. It is OFF by default and at every start, whatever byte 399 says
   (Bruce, 2026-12-26: a remote source is started by hand each time).
3. The console password is set (`CONSOLE_PASSWORD` in `WIFI.TXT`). With no
   password the whole web page is closed (since 2026-12-22,
   `web_guard_open`): the page says only "No console password is set, so
   this page is closed...", every data request is `403`, and the gate has
   no key, so every login is refused.
4. The page logs in to the gate (shackbox-modes `crates/webptt`): the radio
   gives a random salt and a challenge; the page answers with
   HMAC-SHA256 under a key made from the password and the salt (the radio
   keeps that key, not the password); then every command (keep-alive,
   PTT on, PTT off, log out) carries a rising counter and a MAC, so a
   captured command cannot be replayed or forged.
5. **The bench lock is open.** `GEN_TX_BENCH_WEBPTT` is 0 in
   `app/gen_tx.h` until Bruce's bench check below has passed; until then
   only the USB console's `gen_tx unlock webptt` (not saved, not from
   Wi-Fi or Bluetooth) opens it for the bench. Shut, the page shows
   "PTT locked", every login and command is refused (`"err":-20`) and
   nothing is asked; shut while keyed (`gen_tx lock webptt`), the
   transmission stops.
6. Every keying is `radio_tx_ask(30, TXG_SRC_WEB)`, so `radio.c tx_poll`
   asks `tx_guard_may_key` like every other source: the power ceiling
   (SET > Function > Max TX Power, 100 % by default), the band plan, the SWR
   trip, the time-out timer and the PA protection all hold.

## When it stops

- The page lets go (PTT off), or its keep-alives (every 250 ms) stop for
  800 ms: the page closed, the network lost, the browser hidden. The
  transmission ends within 1 s of the last keep-alive (Bruce, 2026-12-20).
- The radio's own PTT is pressed, or any key, the screen or a dial on the
  radio is touched (Bruce, 2026-12-20): stopped within 0.1 s (the gui
  task's watch, from tx_guard's touch count); the page must let go and
  press again.
- 30 s after PTT on, whatever the page does (the gate's limit, and
  tx_guard's 31 s for this source); press again to go on.
- Web PTT turned OFF, the console password changed, the web server stopped
  or the Wi-Fi module lost: stopped at once, and the page must log in again.
- The Wi-Fi task stops serving for 0.8 s (a stuck network call): the gui task
  (every 100 ms) stops the transmission within 1 s (`web_ptt_watch`), and nothing is asked again
  until the page lets go and presses again.

## Held as automatic

`TXG_SRC_WEB` is a source of its own after the operator's own (mic, Bluetooth,
console), so tx_guard treats it as automatic (docs/TX_WATCHDOG.md): nobody
touching the radio itself for the watchdog's minutes (10 by default) refuses
it, and so do 10 key-ups in a row without a touch on the radio, or 60 in an
hour. That is on purpose for now: the operator is expected to be near the
radio. Changing it is Bruce's call after bench tests.

## Limits, said plainly

- **The audio is the radio's own microphone.** Nothing is sent from the
  browser: the page cannot talk through the radio. shackbox-modes has a
  web microphone library (`sbx_webmic_*`, docs/WEB_MIC_DV.md there) for
  digital voice, but the firmware has no transmit path for it yet (its
  header is not in src/include and nothing feeds a DV encoder from it), so
  web PTT keys with the radio's own microphone in every mode.
- **Nothing is encrypted.** The page is plain HTTP. The page logs in once
  (POST /login) and is then authorised by its session cookie, so the
  password is no longer in the request URLs (web-audit M1); but on plain
  HTTP anyone on the same Wi-Fi who sees the login, or the cookie, can act
  as the page. The PTT gate's own key is derived from the password the
  operator types (kept in the browser, never sent in a URL) and the salt;
  it stops replays and forged commands, not an eavesdropper with the
  password.
  Anyone on the Wi-Fi can also end a session by asking for a new challenge
  (that only ever unkeys).
- **Random salt and challenges** come from the Wi-Fi module's true random
  number generator (TI SimpleLink `SL_NETUTIL_TRUE_RANDOM`). If it gives
  none, web PTT stays unavailable (no weaker fallback).
- Not tested on a radio or on the bench. The gate's crypto is tested in
  shackbox-modes against published vectors; the firmware's glue in
  `src/tests/test_web_ptt.c` (with a stand-in gate) and the transmit-path
  audit in `tools/test_tx_paths.py`.

## Bench check before GEN_TX_BENCH_WEBPTT goes to 1 (Bruce, dummy load, 1 %)

Nothing here goes on the air until every line below has passed on the
bench. Set up as for the other transmit bench checks (docs/TX_STATUS.md,
"Bench checks"): a 50-ohm dummy load rated for full power, an inline
wattmeter, the SDR on a sampler through enough attenuation for the SDR,
the USB console open (`log`), **Max TX Power 1 %**, never an antenna. FM
on a 2 m or 70 cm simplex frequency first (then SSB on HF only after
HF_TX_SSB.md's checks). Note what was read on each line.

0. Locked (a fresh start, no `gen_tx unlock webptt`): the page shows
   "PTT locked"; `POST /ptt/hello` answers `{"on":0,"lk":1}`; nothing
   keys. Then `gen_tx unlock webptt` on the USB console (and check the
   same word from the Wi-Fi console is refused).
1. Web PTT OFF: the page shows no PTT key; `POST /ptt/hello` answers
   `{"on":0}`.
2. Web PTT ON, no console password: the page says it is closed; no key,
   and `POST /ptt/hello` is `403`.
3. Web PTT ON, password set, Transmit OFF: the key shows; holding it gives
   the "transmit is off" note on the radio and no RF.
4. Transmit ON, 1 %, dummy load: holding it keys (TX LED on the page),
   letting go unkeys at once.
5. Close the browser tab while holding: unkeys within 1 s.
6. Pull the Wi-Fi (turn the access point off) while holding: unkeys within
   1 s.
7. Hold the page's PTT, then press the radio's own PTT (and, a second
   time, touch any key): the web transmission stops at once and does not
   come back until the page's key is let go and pressed again.
8. Hold past 30 s: unkeys at 30 s; a new press keys again.
9. Leave the radio untouched 10 minutes: the page's PTT is refused ("no
   operator: touch a key") until a key on the radio is touched.
10. While keyed: the radio's screen shows the "WEB PTT" bubble; it goes
    when the transmission ends.
11. Power: the wattmeter reads no more than the 1 % point (about 0.1 W)
    with RF POWER at 100 %.
12. Deviation and spectrum (FM, speaking into the radio's own microphone
    at a normal level): deviation within the band's FM limit (about
    +/-5 kHz peak, as the radio's own PTT gives), no spurs or splatter on
    the SDR beyond what the radio's own PTT gives on the same frequency;
    compare the two side by side.
13. Only after 0-12 pass: Bruce sets `GEN_TX_BENCH_WEBPTT` to 1 in
    app/gen_tx.h (one line, its own commit, naming this check), and the
    first on-air use is at low power with the operator at the radio.
