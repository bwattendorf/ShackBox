# Beta.4 release-candidate bench tests

One plan for one person at the bench with a real IC-705, to decide whether
the beta.4 integration build (`cloud/b4-integration`) is a release
candidate. It gathers every "not tried on a radio" and bench list from the
docs, the `docs/cloud/` reports and the `cloud/b4-*` branch notes into one
ordered run, with the repeats removed.

**Nothing in this build has run on a radio.** Every line here is what the
code and the PC tests say should happen; the point of the session is to
find out whether it does. Where a step needs a long, exact procedure, it
points to the detailed doc rather than repeat it:

- Start-up, the app kit and each app, receive side: `docs/BETA4_RADIO_TESTS.md`.
- Transmit, the SWR trip, the watchdog, the FPGA checks, spurs and
  deviation, full power: `docs/BENCH_RC.md` and `docs/BENCH_TINYSA.md`.
- The safety behaviour behind every transmit step: `docs/TX_SAFETY.md`,
  `firmware/docs/TX_WATCHDOG.md`, `docs/TX_READINESS.md`.
- Per-app detail and edge cases: the matching `docs/cloud/b4-*.md` report.

## How to use this plan

- It is in **sessions of about 20 minutes**, most important first. Do them
  in order; stop a session when its time is up and carry the rest over.
- Each step has **what to do**, **what should be seen or heard**, and a
  **box** to tick (`[ ]` pass, note a fail beside it).
- **Part A is receive only. Do all of Part A, and be happy with it, before
  anything in Part B keys the radio.** A build that cannot be trusted to
  receive and come back from an app is not ready to transmit.
- **Must pass** marks a step that blocks the release candidate. **Can wait**
  marks one that can be a follow-up finding without holding the RC. A step
  with neither is ordinary: a fail is a finding, ranked by how much it
  matters.
- Record each session the way `docs/BENCH_RC.md` §7 says: the build
  (`info`, APP.BIN md5), the FPGA running, the date, and one line per fail
  to the top of the Ideas list as a `Fix:` item.

## Safety (read before every session that keys — Part B)

From `docs/BENCH_TINYSA.md` "RF safety reminders" and CLAUDE.md. The short
form; read the full list before Part B.

1. **Transmit OFF is the master switch** and
   is remembered over a power-off (Bruce, 2026-12-26). Turn it ON only for the step in hand; turn it **OFF at the end of every
   session**. Check with `tx guard`: the first line reads `transmit: OFF`.
2. **Never key into an open port.** The antenna jack goes only to a 50 Ω
   dummy load, or to the measured 50 dB attenuator into the tinySA — never
   to an antenna, never to nothing. No antenna on the radio in Part B.
3. **Power.** Key-ups may run from 1 % up to 100 % (about 10 W) (Bruce,
   2026-12-24). At 100 %: 13.8 V DC supply, a load/attenuator rated for
   10 W at that band (70 cm needs a UHF-rated one), the attenuator's loss
   measured first, key-ups of 10 s at most with rests. Start a new feature
   at **1 %** and raise the power only once it behaves. **Every key-up in
   Part B is written out with its band, mode, power and seconds, and keyed
   only on the owner's yes.**
4. **tx_guard, the SWR trip, the PA fold-back, the watchdog and the band
   plan are never turned off or worked around** to make a step pass. A
   fold-back or a trip during a step is a finding, not something to defeat.
5. **Never move a cable while keyed.** Transmit OFF, wait for `tx st` to
   read `receiving`, then re-cable, then check the cabling before ON again.
6. The FPGA note: the release's own design (fixed2, by its SHA-256)
   transmits with no question. On any other `FPGATEST.BIN` every key-up is
   refused until **SET > Function > TX on Test FPGA** is confirmed on the
   screen (it resets at every start): not for on-air use.
   After every start touch the radio once: the console's `tx on` is refused
   ("no operator") until then.

---

# Part A — receive only

Transmit stays **OFF** for all of Part A (`tx guard` shows `transmit:
OFF`). Stop a session at once if any step unexpectedly keys the radio and
record it as a finding. "Back" means EXIT, then ShackBox's own screen
within about 10 s.

## Session A1 — first power-up and the basics **(must pass)**

**Need:** the RC card (APP.BIN, BOOT.BIN, DSPPROG.BIN, WORLD.MAP and the
`APPS` folder from the same build), an antenna, a known signal on 2 m,
70 cm and HF (e.g. NOAA 162.550, a local repeater, 14.074 FT8).

The first thing to prove is that the radio starts, receives and survives a
cold start — the lockup and cold-start history (CLAUDE.md) make this the
gate for everything else.

| # | Do | Expect | Box |
|---|---|---|---|
| 1 | POWER off, wait 10 s, POWER on | ShackBox starts (not stock); the start screen and splash show, then the main screen; no "debugging" screen | [ ] |
| 2 | 14.074 USB (antenna) | S-meter moves on signals; FT8 decodes in a slot or two; the scope sweeps and draws | [ ] |
| 3 | 146.52 FM and 446.0 FM | each receives; S-meter and audio behave; the scope draws | [ ] |
| 4 | Turn AF, RF/SQL (push) and the MAIN dial | volume changes, the AF/RF/SQL box shows, the frequency moves | [ ] |
| 5 | Repeat 1–4 **two more times** (three cold starts in all) | ShackBox every time; receive good every time; never stock, never frozen, never needing a battery pull | [ ] |
| 6 | `info` and `tx guard` over USB | the APP build is recorded; `transmit: OFF`, the us band plan, test FPGA refused | [ ] |

A fail here (a start into stock, a cold start with dead V/UHF or no DSP, a
dead dial) is **must-fix before the RC**: it is the class of bug that
stranded earlier builds.

## Session A2 — the app kit: start, come back, don't crash **(must pass)**

**Need:** the card as A1; no antenna needed.

The beta.4 change is that most pages are now **card apps** loaded by the
kit. The release cannot ship if starting an app and coming back is not
solid. Full detail: `docs/BETA4_RADIO_TESTS.md` §1 and §2.

| # | Do | Expect | Box |
|---|---|---|---|
| 1 | MENU > DIGITAL > NAVTEX | "Starting", then the page in about 10 s | [ ] |
| 2 | EXIT | back to DIGITAL on the page the NAVTEX tile is on; Transmit still OFF | [ ] |
| 3 | Take `NAVTEX.BIN` off the card, open its tile | the tile is dim / "not installed"; touched, it names the file to copy; EXIT works; **no dead key, no crash** | [ ] |
| 4 | MENU > DIGITAL > APPS | every app on the card, each with its own tile picture, 8 a page; MORE/MULTI reach the last | [ ] |
| 5 | Open every tile that is an app across the DIGITAL pages; EXIT each | the app opens; EXIT returns to the **section it was opened from** (e.g. FREEDV under Digital voice) | [ ] |
| 6 | In an app, turn AF, RF/SQL and MAIN; EXIT; check the dials | the knobs work in the app and keep their places after EXIT | [ ] |
| 7 | In an app, hold POWER 1 s | the radio turns off, and starts ShackBox next time | [ ] |
| 8 | SET > Display: another theme and language, then open an app | the app shows the same theme and language | [ ] |
| 9 | Start and leave an app **ten times** | ShackBox every time, nothing slower or lost, no leak | [ ] |
| 10 | USB console: `app`, `app NAVTEX 517000 USB`, `app NAVTEX 999999999`, `app XARA tx=1 power=100` | the list; NAVTEX on 517.000 USB; the bad frequency refused; XARA opens with **Transmit still OFF** and power unchanged | [ ] |

A crash to BOOT.BIN, a dead "not installed" key, or Transmit turning itself
ON through the launch block is **must-fix**.

## Session A3 — full self-test and the FPGA receive compare **(must pass)**

**Need:** the card, an antenna, the nightly self-test harness
(`C:\open705\nightly\ui_selftest.py`), and the FPGA files
(`docs/BENCH_TINYSA.md` "How to tell which FPGA is running"). Receive only.

| # | Do | Expect | Box |
|---|---|---|---|
| 1 | Run the full UI self-test (3600 s timeout) | **0 failed**; any failure retested once on its own, then a `Fix:` item | [ ] |
| 2 | On FPGA: Stock (antenna): 14.074 USB, 162.55 FM, 146.52 FM, 446.0 FM, one WFM station | each receives; note the S-meter readings as the reference | [ ] |
| 3 | Put the release's FPGA (fixed2), SET > Function > FPGA: Open705, restart | `tx guard` shows the release's design; no TEST FPGA tag; TX on Test FPGA greyed | [ ] |
| 3a | Put VA3BPF's original as FPGATEST.BIN, restart; put fixed2 back afterwards | the names say Open705 (test), the status bar shows TEST FPGA, `tx guard` says **refused** | [ ] |
| 3b | Transmit ON, power off and on | Transmit still ON; `tx on` and Web PTT refused until a touch; Web PTT OFF; nothing keys by itself in 15 min | [ ] |
| 3c | Transmit ON, 1 %, dummy load: hold the PTT while the radio starts | no RF, "held since start: let go"; let go and press again: it keys | [ ] |
| 4 | Three cold starts on the test FPGA | each: FPGA loads, SHARC runs, S-meter moves on 14.074 and 162.55, scope draws | [ ] |
| 5 | Repeat the A3.2 receive checks on the test FPGA | receives on every band; compare the numbers with Stock's | [ ] |

Self-test not at 0 failed is **must-fix** (or each failure triaged and
cleared) before the RC.

## Session A4 — moved decode apps (HF text and image) 

**Need:** an antenna and HF signals or recordings on 20 m / 40 m. Receive
only. Detail and the keys to exercise: `docs/BETA4_RADIO_TESTS.md` §3.

| # | App / Do | Expect | Box |
|---|---|---|---|
| 1 | RTTY, 14.080–14.099 USB/LSB | text; SHIFT, BAUD, REV, UOS, a waterfall touch and MULTI work and survive EXIT; `rtty` console: no lost audio, spare stack > 2000 | [ ] |
| 2 | PSK, 14.070 USB | text; the AFC holds; MODE/AFC/SQL and the carrier survive EXIT | [ ] |
| 3 | OLIVIA, 14.072 or 14.106 USB (signal or recording) | "locked" and text; MODE/CENTRE survive; FT8 decodes again after EXIT | [ ] |
| 4 | HELL, 40 m/20 m USB (Feld Hell or recording) | letters run along the strip; MODE/AUTO/SLIP/CONTRAST work and survive EXIT; `hell`: spare stack > 2000 | [ ] |
| 5 | SSTV, 14.230 USB (a picture) | it draws line by line; SAVE/AUTO SAVE write `\SHACKBOX\SSTV`; VIEW shows it; EXIT mid-save leaves a whole file | [ ] |
| 6 | Mode Labels on Scope ON, touch an RTTY/PSK/Hell label | the app opens with its tones on the signal | [ ] |
| 7 | CWSKIM, WEFAX, JT9/weak, JS8, XARA — start each | receives as in beta.3 (these now use the kit's radio calls); level and frequency shown; EXIT returns | [ ] |

## Session A5 — other receive-only decoders 

**Need:** antenna; where a step names a band, a signal there helps but is
not required to prove "opens, receives nothing, EXIT returns". Receive
only. Detail: `docs/BETA4_RADIO_TESTS.md` §3; `docs/cloud/b4-cubesat.md`,
`docs/cloud/b4-p25trunk.md`.

| # | App / Do | Expect | Box |
|---|---|---|---|
| 1 | ACARS, an airport or 131.550 AM | messages; the reader; CHAN; SAVE; EXIT returns where it was | [ ] |
| 2 | AIS, near a harbour, 161.975 FM | ships in the list and on RADAR (few: narrow channel); EXIT returns | [ ] |
| 3 | POCSAG, FM on an amateur pager channel | stays on frequency; messages come; PTT refused while open; after EXIT as before | [ ] |
| 4 | dPMR, from DIGITAL and from SET > DV Modes | both open it; EXIT goes back to the one used; a dPMR446 handheld shows a call | [ ] |
| 5 | FOX, a 2 m signal, GPS outside | strength moves with the signal; MARK/RUN/ATT/RF; a file in `\SHACKBOX\FOX`; **never keys** (hound side) | [ ] |
| 6 | SAT, elements under a week old on the card | passes match another program to a minute; TRACK follows a pass; frequency kept after EXIT | [ ] |
| 7 | CUBESAT, a 1200 bps BPSK bird (or canned) | LOCK, a sensible offset, TNC2 frames; SATS > a satellite > TUNE moves the dial; SAVE writes `\SHACKBOX\LOGS\CUBESAT.TXT`; `cubesat`: nothing ever sent | [ ] |
| 8 | P25 TRUNK, a `\SHACKBOX\CONFIG\TRUNK.CSV` for a VHF/UHF P25 Phase-1 system in range | parks on a control channel (CONTROL, NAC/site fill, TSBK climbs); a followed call shows CALL + group + voice freq and the radio tunes there and returns; encrypted shown and skipped; PTT refused while open; cellular 824–849/869–894 never tuned; EXIT returns. Decoded **voice** and Phase 2 are separate steps (the radio's P25 receiver) | [ ] |

## Session A6 — new beta.4 tools, offline (no Wi-Fi)

**Need:** GPS outside for the ones that use position; made-up card files
where noted (all with made-up calls, e.g. K1ABC). Receive/compute only;
none keys. Detail: each `docs/cloud/b4-*.md`.

| # | App / Do | Expect | Box |
|---|---|---|---|
| 1 | NETS, a `NETS.CSV` in `\SHACKBOX\CONFIG`, GPS fix | the local/UTC clock; "On now" and "Next" list the right nets at the right times; FILTER by day/band; a net's TUNE lands on it and returns on EXIT; no NETS.CSV → a plain "no list", not a crash; `nets`: nothing sent | [ ] |
| 2 | AWARDS, with an ADIF log at `\SHACKBOX\LOGS\APPLOG.ADI` | DXCC/WAS/VUCC/POTA/SOTA rows within a second or two; W/C and SLOT change the counts; DETAIL pages; SYNC > EXPORT writes `\SHACKBOX\LOGS\EXPORT.ADI` (whole file, never half); the logs stay unchanged; never keys | [ ] |
| 3 | PROP, grid from My Station or GPS | the chart, FROM/TO/SFI/Kp/PATH keys, the legend; a bad grid refused; the "now" hour framed; `prop`: nothing sent | [ ] |
| 4 | MESSAGES | New radiogram and New ICS-213 fill, CHECK, VIEW, SAVE to `\SHACKBOX\MESSAGES`; a draft survives a power cycle; a huge/odd `.TXT` gives a label, not a crash; `msg`: never keys | [ ] |
| 5 | MAP, a v2 map (`mapbake --tiles` from a real OSM extract) at `\SHACKBOX\MAPS` | the map draws with its credit; the cross at your GPS/grid; MAIN zooms, drag pans; made-up `STATIONS.CSV` dots appear; no map / corrupt map → a plain message, no crash; EXIT returns, nothing keyed | [ ] |
| 6 | ROUTE, a `ROUTE.GPX`/`ROUTE.TXT` + `REPEATER.CSV` in `\SHACKBOX\CONFIG` | the count, points and length; repeaters near the route in travel order; RANGE reloads; a row tunes the repeater (never keys); no/empty/huge file → a plain message, no crash | [ ] |
| 7 | BATTERY: SET > Battery on external power, then on the battery | external → "USB/DC x.x V", no time; battery → "~<h> h <m> m" within 20–30 s; low battery turns amber then red; the Japanese row fits | [ ] |
| 8 | SETUP WIZARD: fresh card, power up | the wizard opens: WELCOME→STATION→CLOCK→PLAN→WIFI→SD→DONE; BACK/SKIP/step count; NARROWER only narrows, never touches Transmit or power; FINISH marks it seen; SET > Setup Wizard runs it again | [ ] |

## Session A7 — Wi-Fi in an app (the first real test of Wi-Fi inside an app)

**Need:** Wi-Fi reachable (`WIFI.TXT` set by the owner), GPS outside, the
owner's own accounts where a step needs one (never typed on the laptop
console, never logged). Receive/Wi-Fi only; none keys. Network features
ship OFF; the owner turns each on. Detail: `docs/BETA4_RADIO_TESTS.md` §3,
`docs/cloud/b4-dxc.md`, `docs/cloud/b4-webmic.md`.

| # | App / Do | Expect | Box |
|---|---|---|---|
| 1 | WEATHER, Wi-Fi on in ShackBox, GPS outside | within a minute it joins and the forecast comes; `wifi` connected, `weather` answered; Wi-Fi off → it says why and shows the last data with its age | [ ] |
| 2 | WEATHER EXIT, then ShackBox's own Wi-Fi; repeat five times | ShackBox re-joins by itself each time (the module must start every time) | [ ] |
| 3 | DX CLUSTER, SETUP > SERVER a public cluster, CONNECT | it joins, sends your call **once** (confirm by capture: only the call line out); spots fill; BAND/MODE/CONTINENT filter and survive EXIT; a spot tunes the receiver (never keys); a dropped link → a plain message | [ ] |
| 4 | WINLINK, Wi-Fi on, PASS and ROUTE at the CMS, CONNECT | it joins, logs in and moves the mail (first real CMS session); messages on the card after EXIT; PASS typed again next time | [ ] |
| 5 | WL GW, your own API key, REFRESH, IMPORT, a row | the list comes or says why not; a row tunes the receiver and ShackBox returns on EXIT; nothing keys | [ ] |

## Session A8 — sidetone, settings and the small receive-side fixes

**Need:** a paddle for MORSE ECHO (optional); the card. Receive-side only.
From `docs/BENCH_RC.md` §5 and `docs/BETA4_RADIO_TESTS.md` §3.

| # | Do | Expect | Box |
|---|---|---|---|
| 1 | MORSE: GEN, ECHO (paddle), KOCH, GAME, BOOK | the sidetone in the speaker only, **even in CW with Transmit ON and BK-IN on the radio never keys** (confirm `tx guard` sees nothing); settings and the book's place kept after EXIT | [ ] |
| 2 | Holiday greeting: set the date to 12-24 (or wait), restart | "HAPPY HOLIDAYS DE W1BAW" on the speaker; start-up not slowed; silent on 12-26; never keys | [ ] |
| 3 | Start-up order | the splash shows **before** the main screen, not after | [ ] |
| 4 | Settings pages (settings-voice2 / settings-digital2) | each page opens; a changed value survives a restart | [ ] |
| 5 | KEYER (Transmit OFF): SEND | refused with the real reason "Transmit OFF (SET > Function > Transmit)"; nothing keys; one finger tap = one send | [ ] |
| 6 | FPGA choice: put `FPGATEST.BIN` over USB, then pick Open705 (test) **without** a restart | it does not say "not on the card" | [ ] |

---

# Part B — transmit (bench only)

**Do not start Part B until Part A is done and trusted.** Into a 50 Ω dummy
load, or the measured 50 dB attenuator into the tinySA — **never an open
port, never an antenna.** The owner is at the radio for **every** key-up.
Transmit **OFF** again at the end of every session.

Every key-up below is listed with its **band, mode, power and seconds**.
Key it only on the owner's yes. Default each new feature's first key-up to
**1 %**; raise the power (up to 100 %, ~10 W) only once it behaves, under
the full-power conditions in Safety §3. The exact tinySA procedure, the
pass figures (97.307, Icom's spec) and the results tables are in
`docs/BENCH_TINYSA.md`; this plan says which key-ups to do and in what
order.

## Session B1 — the safety gates **(must pass — release blockers)**

The SWR trip and the transmit watchdog are release must-pass items
(`docs/RELEASE_CHECKLIST.md`, CLAUDE.md). Stock FPGA, Max TX Power 1 %.
Full procedure and the exact log lines: `docs/BENCH_RC.md` §2–§3,
`docs/BENCH_TINYSA.md` §4–§5, `firmware/docs/TX_WATCHDOG.md`.

| # | Key-up (band / mode / power / seconds) | Load | Expect | Box |
|---|---|---|---|---|
| 1 | 14.250 FM / 1 % / 2 s (baseline) | dummy load via attenuator | keys ~2000 ms, REFL 1–2, `tx guard`: latched no, drive normal | [ ] |
| 2 | 14.250 FM / 1 % / 2 s | 2:1 resistive (two 50 Ω in parallel) | no fold-back, no trip; the SWR reads ~2.0 | [ ] |
| 3 | 14.250 FM / 1 % / one 2 s key-up | ≥300 Ω resistive (e.g. 330 Ω, ~6.6:1); an open only on the owner's word, never a short | trip: log "TX cut: SWR above 5:1 …", off well under 2000 ms; TXG_HIGH_SWR latched; keying then refused until cleared by SET > Function > TX Protection or `tx clear`; normal after | [ ] |
| 4 | 146.520 FM / 1 % / 10 s via `tx on 10`, then the console test-abort / force-off | dummy load | power gone within ~200 ms (log the ms; FORL drops) | [ ] |
| 5 | 146.520 FM / 1 % / `tx on 10`, Transmit OFF ~3 s in | dummy load | carrier gone at the switch; log "TX cut: transmit is off" | [ ] |
| 6 | 146.520 FM / 1 % / `tx on 60` | dummy load | clamped to 30 s; says "transmitting, 30 s (the most)"; off at 30 s | [ ] |
| 7 | 146.520 FM / 1 % / mic PTT held ~70 s, TOT set to 1 min (`tx tot 1`, PTT Lock OFF for this step only) | dummy load | cut at 60 s (log "time-out timer, 1 min"); refused while the PTT is held; a new press keys; restore TOT 3 min, PTT Lock ON, Transmit OFF | [ ] |

Host/simulation-only (not bench-testable in the release build; **can
wait**, stay listed as host-tested, not claimed as bench-checked): the
radio-task heartbeat watchdog, the FPGA's 1 ms watchdog, the remote-task
watchdog, a source overrunning tx_guard's own 120 s key-down cap
(`docs/BENCH_RC.md` and `docs/BENCH_TINYSA.md` §5g).

## Session B2 — carrier on each band, and the FPGA transmit check **(must pass: dummy-load transmit)**

A dummy-load transmit on the bands is a release must-pass. The FPGA
opposite-sideband check decides whether the release can pin the fixed
Open705 FPGA for transmit or must keep users on Stock. Full tables:
`docs/BENCH_TINYSA.md` §2–§3; `docs/BENCH_RC.md` §1.

| # | Key-up (band / mode / power / seconds) | FPGA | Expect | Box |
|---|---|---|---|---|
| 1 | 146.520 FM / 1 % / 3 s | Stock | keys ~3000 ms, FORL near the 12-20 reading, load cool | [ ] |
| 2 | 160 m–70 cm, FM (30 m RTTY) / 1 % / 2 s, 3 key-ups a band | Stock | FORL/REFL match the 12-20 numbers; none fails to key/unkey | [ ] |
| 3 | 14.250 FM / 1 % / 10 s, then `tx power 50` | Stock | 1 % output low and steady (≤ +23 dBm), unchanged by `tx power 50` (the cap holds) | [ ] |
| 4 | 14.200 USB, 1500 Hz tone / 1 % / 2 s | Open705 test (fixed2), (release's design: no question) | the opposite-sideband ghost 3 kHz below is **gone** (fixed2 target ≥ 50 dB down); compare with the original FPGA's 14–34 dB | [ ] |
| 5 | 160 m–70 cm band list again / 1 % / 2 s | Open705 test (fixed2) | FORL/REFL as the original's, steady; no RF unkeyed, no burst at key-up, receive not deaf after | [ ] |
| 6 | 2 m FM / 1 % / 2 s × 20 | Open705 test (fixed2) | none fails to key or to unkey | [ ] |

**Stop and put the reference FPGA back** on any RF with the radio unkeyed,
a burst at key-up, FORL/REFL higher than Stock, or deafness after a
transmit.

**Full-power confirmation (can wait for a later session):** repeat the
carrier and sideband key-ups at 25 %, 50 %, then 100 % (10 W), under the
Safety §3 conditions — 13.8 V DC, 10 W-rated load/attenuator, loss measured
first, 3–10 s key-ups with rests — watching the harmonics against 97.307
and the Po meter against the drive table (`docs/BENCH_TINYSA.md` §9). The
drive ramps from MIN over ~1.5–1.8 s, so short high-power overs read low:
note it, do not chase it.

## Session B3 — the v0.6.0 transmit features not yet bench-checked

Built for v0.6.0 and shipped ON, but not confirmed at the bench by a
decoding radio (CLAUDE.md, 2026-12-24; `docs/BENCH_TINYSA.md` §10). Stock
FPGA, 1 %, dummy load/attenuator. Each goes through tx_guard. **Can wait**
as a block (the RC can ship with them listed "to confirm this weekend"),
but a *wrong* transmit — out of band, on the wrong frequency, or not
unkeying — is a must-fix finding.

Already passed on 2026-12-24 (re-confirm only if in doubt): duplex / Auto
Repeater (10a–10d), DSB (10i), pre-emphasis width (10j), XIT/split (10k).

| # | Feature | Key-up (band / mode / power / seconds) | Need | Expect | Box |
|---|---|---|---|---|---|
| 1 | CTCSS encode (10e) | 146.520 FM / 1 % / 3 s, `tone ctcss 100.0`, `tone tone` | a radio that decodes CTCSS | the 100 Hz subtone is present and opens the decoding radio; `tone off` after | [ ] |
| 2 | DCS encode (10f) | 146.520 FM / 1 % / 3 s, `tone dcs 023`, `tone dtcs` | a DCS radio (AnyTone) | the DCS radio on 023 opens | [ ] |
| 3 | 1750 Hz burst (10g) | 146.520 FM / 1 % / mic PTT, `tone burst` while keyed | — | a 1750 Hz tone for its time; none without a key-up | [ ] |
| 4 | Tone squelch (10h) | receive only | a radio sending 100.0 / 88.5 / none | opens only on 100.0; `tone scan` reports 100.0 | [ ] |
| 5 | Busy lockout (10l) | 146.520 FM / 1 % / mic PTT | a radio keyed on it | refused while busy, keys when it stops | [ ] |
| 6 | D-STAR TX message (10m) | DV / 1 % / 3 s, a message set | a D-STAR radio listening | the message shown on the receiver | [ ] |
| 7 | VOX (10n) | 146.520 FM / 1 % / speak | the mic | keys on speech, not room noise or speaker audio; drops after VOX Delay; TOT 1 min cuts it; Transmit OFF cuts it at once | [ ] |
| 8 | SHARC load (10o) | after the above, `dsp load` | — | average under 80 %; note the peak | [ ] |

## Session B4 — bench-locked transmit paths (unlock, a second radio) **(can wait)**

All of these stay bench-locked (`GEN_TX_BENCH_*`, `hotspot unlock`, the
test FPGA allowance) and need a USB-console unlock that is never saved and
a second radio or decoder. None is a release blocker; each is a weekend /
follow-up step. Detail: `docs/BENCH_RC.md` §5 (data modes),
`docs/BENCH_TINYSA.md` §6 (hotspot, FreeDV), `docs/cloud/b4-webmic.md`,
`docs/cloud/b4-packet.md`.

| # | Path | Key-up (band / mode / power / seconds) | Need | Expect | Box |
|---|---|---|---|---|---|
| 1 | Data-mode TX refusals | Transmit OFF, then ON but locked: JS8 SEND, HELL/RTTY/PSK/OLIVIA TX, SSTV SEND | — | each refused with the reason; the radio does not key | [ ] |
| 2 | One data mode unlocked | e.g. 14.074 USB / 1 % / FT8 or the mode's own send, `gen_tx unlock NAME` | tinySA | the mode's own tones (not a plain carrier); STOP/EXIT half-way stops the transmitter at once; EXIT re-locks it | [ ] |
| 3 | Hotspot RF (6a) | DV / 1 % / short, `hotspot unlock`, RF TX ON | Wi-Fi, a DV handheld, a network link | the handheld hears the network call; Transmit OFF or `hotspot lock` mid-call unkeys at once; the TOT and the unattended limits hold | [ ] |
| 4 | FreeDV (6b) | 14.250 USB / 1 % / PTT ~5 s, `gen_tx unlock freedv` (FREEDV.BIN build) | a FreeDV decoder (PC via ≥50 dB + pad) | refusals hold; 700D/700E/1600 each key and end with the PTT; width within 3 kHz; decoded if a decoder is at hand | [ ] |
| 5 | PACKET TX | 144.390 FM / 1 % / a connected-mode QSO | a second TNC | FX.25/IL2P decode and show repaired bytes; LINKS shows a link up; PTT refused while the page is open until unlocked | [ ] |
| 6 | Web microphone | — | https page + per-radio cert | **not built to transmit yet** (`docs/cloud/b4-webmic.md`): confirm `/mic` buffers but **never keys** (Transmit OFF refuses; `test_tx_paths` stays green). Routing web audio to the transmitter is later work with the owner | [ ] |
| 7 | 4 m (UK plan only) | 70.200 FM / 1 % / 2 s, `tx region uk` (console, not saved) | — | 70.200 keys, 69.995/70.505 refused; back to `tx region us`, 70.200 refused; Bruce's radio never on the air on 4 m | [ ] |

## Session B5 — DV codec quality (no RF) **(can wait)**

No key-up: the ThumbDV / AMBE USB chip on the laptop as the reference for
ShackBox's DV voice (`docs/BENCH_TINYSA.md` §8). Compare decode, encode and
interworking for DMR and D-STAR against the 2026-12-24 baseline (D-STAR
chip→ShackBox ~0.1 dB / LSD 8; ShackBox→chip ~3–4 dB / LSD 10–12). A big
gap is a finding with a test.

| # | Do | Expect | Box |
|---|---|---|---|
| 1 | `ambe_ref.py info`, bit-order check (B) | the chip answers; a bit order gives ~0 FEC corrections | [ ] |
| 2 | Decode / encode / interworking (C–E) for DMR and D-STAR | the figures near the 2026-12-24 baseline; no robotic/garbled mixed pair | [ ] |

---

# What blocks the release candidate, and what can wait

**Must pass before it is an RC:**

- Session A1 — start-up and the basics, three cold starts, no stock, no
  freeze.
- Session A2 — apps open and come back without a crash; the launch block
  never turns Transmit ON.
- Session A3 — the full UI self-test at 0 failed (or every failure triaged
  and cleared); receive works on both FPGAs across three cold starts.
- Session B1 — the SWR trip and the transmit watchdog / force-off
  (release must-pass).
- Session B2 steps 1–3 — a clean dummy-load transmit on the bands at 1 %
  (release must-pass). The FPGA sideband result (B2.4–B2.6) decides the
  FPGA pin, so it must be *run*, but a fail there means "ship on Stock",
  not "no RC".

**Can wait (a finding or a follow-up, not a blocker):**

- Deep receive-feature checks in Sessions A4–A8 beyond "opens, receives,
  EXIT returns, no crash".
- All of Session A7 (Wi-Fi apps) — network features ship OFF.
- Session B2's full-power (25/50/100 %) confirmation and the spur /
  deviation measurements to 97.307.
- Session B3 — the v0.6.0 transmit-feature confirmations by a decoding
  radio (unless a key-up is *wrong*: out of band, wrong frequency, or will
  not unkey — those are must-fix).
- Session B4 — every bench-locked path (data-mode TX, hotspot RF, FreeDV,
  packet TX, web mic, 4 m).
- Session B5 — DV codec quality.
- The release-checklist blockers that are not bench work: the SHARC-runtime
  and OpenDMR licence words, Japanese-radio and v1.41 testing, FPGATEST.BIN
  redistribution (`docs/RELEASE_CHECKLIST.md`).

# What is needed on the bench, by session

| Session | Needs |
|---|---|
| A1 | RC card; antenna; a signal on 2 m, 70 cm and HF |
| A2 | RC card (and a spare copy without `NAVTEX.BIN` for the "not installed" test) |
| A3 | RC card; antenna; the self-test harness; the Stock / Open705-test / fixed2 FPGA files; `ic705_update.py` |
| A4 | antenna; HF text/image signals or recordings (RTTY, PSK, Olivia, Feld Hell, SSTV) |
| A5 | antenna; a P25 Phase-1 system in range + `TRUNK.CSV`; SAT elements on the card; a BPSK bird or canned frames |
| A6 | GPS outside; made-up card files (`NETS.CSV`, an ADIF log, `STATIONS.CSV`, `ROUTE.GPX`/`REPEATER.CSV`, an `.O7M` map); the battery and external power to swap |
| A7 | Wi-Fi reachable (`WIFI.TXT`); GPS; the owner's own CMS / cluster / Winlink accounts (entered on the radio only) |
| A8 | RC card; a paddle for MORSE ECHO (optional) |
| B1 | dummy load; 50 dB attenuator + tinySA; a ≥300 Ω resistive load (and a 2:1 parallel load); the mic; a stopwatch |
| B2 | dummy load; 50 dB attenuator + tinySA; the Stock, Open705-test and fixed2 FPGA files; (full power: 13.8 V DC, 10 W-rated load/attenuator) |
| B3 | dummy load/attenuator; a second radio that decodes CTCSS / DCS / tone squelch / D-STAR; the mic |
| B4 | dummy load/attenuator + tinySA; Wi-Fi and a DV handheld (hotspot); a FreeDV decoder; a second TNC (packet) |
| B5 | the ThumbDV / AMBE USB chip on the laptop; the reference speech files (not in the repo) |
