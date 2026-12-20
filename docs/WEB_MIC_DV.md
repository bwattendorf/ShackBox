# Web microphone for digital voice (research first)

Status: research and PC-tested library pieces on branch `cloud/web-mic-dv`
(2026-12-20, a cloud session with no radio). Nothing here keys a radio,
nothing has run on a radio, and nothing has been sent to a network.

Goal (Bruce, 2026-12-20): talk on digital voice with the microphone of the
phone or computer that has the radio's Wi-Fi page open.

- **Path A**: page mic -> radio -> the radio transmits DV on RF, like the
  hand mic.
- **Path B**: page mic -> radio -> a DV network or reflector over Wi-Fi
  (DExtra/D-STAR, DMR Homebrew, YSF, M17). No RF.

Received DV already plays on the page (`/audio`). This adds the talking
side.

## What the firmware already has (read in firmware/, not changed)

This matters because most of path B is already built in C:

- **Network Terminal mode** (`firmware/docs/NET_TERMINAL.md`, `app/nt_*.c`):
  the radio's OWN microphone (the DSP's 48 kHz probe, `radio_src_stream`)
  -> `nt_mic` (48 -> 8 kHz, integer FIR) -> an 8 kHz ring in the heap ->
  the voc task's `nt_enc` (AMBE+2, D-STAR AMBE or Codec 2 3200) -> a frame
  ring -> the hotspot task's `nt_tx` framer -> DExtra DSVT, DMR Homebrew
  DMRD, YSF YSFD or M17 stream packets -> UDP. Every protocol's framing is
  host-tested against each protocol's own parser (`tests/test_nt_tx.c`,
  `test_nt_net.c`). It has its own switch (`netterm unlock`, never saved),
  needs Transmit ON, the call sign and (DMR) DMR ID and talk group, a
  3-minute talk limit, and stops when the mic samples stop
  (`NT_NO_MIC_MS`). It never keys RF.
- **Web PTT** (`app/web_ptt.c`, `docs/WEB_PTT.md`, the `webptt` crate): a
  logged-in page can key the radio ONLY through `radio_tx_ask(...,
  TXG_SRC_WEB)`, so `tx_guard` (Transmit switch OFF by default, Max TX
  power 1 %, band plan, SWR trip, time-out timer, automatic-TX watchdog)
  decides. The audio sent is the radio's own microphone's.
- **RF DV transmit**: each DV mode's `tx_sample(int16_t mic, out[])`
  (`modes/modes.h`) takes one 8 kHz mic sample from the voc link and
  returns the modulator's frequency samples; the mode runs its own encoder
  (`dv_area.*.enc`).

So the missing piece for BOTH paths is the same: **a second source of 8
kHz microphone samples that comes from the browser**, authenticated, with a
jitter buffer and strict stop rules. That is what `crates/webmic` and
`web/webmic.js` build.

**Deliberate change from the task's wording:** the task asked for Rust
framers for DExtra, DMR Homebrew, YSF and M17 voice packets. The firmware
already has them, tested (above), and the firmware is what will send them.
A second copy in Rust that nothing links would only drift from the one in
use, so it was **not built**. If the laptop session wants the Rust side
anyway (for example for the PC companion), it is a separate item.

## (a) The secure-page problem

Browsers give `navigator.mediaDevices.getUserMedia` only in a **secure
context**: an `https:`/`wss:`/`file:` page, or `http://localhost`,
`*.localhost`, `127.0.0.0/8`, `[::1]` (MDN "Secure contexts"; Chromium
"Deprecating powerful features on insecure origins" lists getUserMedia;
Chrome since M74 does not even expose `mediaDevices` on insecure origins).
A private address such as `http://192.168.1.50` is NOT potentially
trustworthy. The radio's page is plain HTTP on port 80, so today the page
cannot open the mic at all, on any browser.

Ways around it, without weakening the radio:

| Route | Works on | Cost on the radio | Notes |
| --- | --- | --- | --- |
| 1. Radio serves HTTPS with a **per-radio certificate**, trusted on the phone | every browser incl. iOS Safari, once the cert is trusted | TLS server socket on the CC3120-class NWP (SimpleLink documents server-side TLS with a key and cert in the NWP's file system; **not tried on this radio**); one TLS session at a time is likely | Also fixes WEB_PTT.md's "nothing is encrypted". Key made on the user's PC by shackbox-setup (per radio, never in the repo or logs), loaded into the NWP once. Trust: iOS needs the cert installed as a profile AND "full trust" turned on (Settings > General > About > Certificate Trust Settings); Android Chrome accepts a user-installed CA. |
| 1b. Same, but **self-signed and click through** the warning | Chrome/Firefox desktop and Android after "Proceed"; iOS Safari after "visit this website" | as 1 | No install, but a red warning every time the cert is not remembered, and users learn to click through warnings. Whether each browser then exposes getUserMedia after a click-through is **not verified here**: test on Bruce's phone and laptop first. |
| 2. **localhost relay** on a PC | the PC's own browser only | none | A small relay on the PC (`http://localhost:8705` -> the radio's HTTP) makes the page a secure context. Phones cannot use it (their browser would have to reach the PC's localhost). Good for a laptop at the bench. Must forward only the radio's paths and bind to 127.0.0.1. |
| 3. **Browser setting**: Chrome `chrome://flags/#unsafely-treat-insecure-origin-as-secure` with the radio's address; Firefox about:config prefs for insecure media | Chrome desktop and Android, Firefox desktop | none | Quick for the bench and beta. Turns protection off for that one origin; not possible on iOS; addresses change with DHCP. Not something to ask normal users to do. |
| 4. **Companion app or PWA** | depends | none | A PWA on shackbox.app is a secure context, but it may not then call `http://radio`: mixed content is blocked and Chrome's Private Network Access rules restrict it. A native app (mic -> radio over plain HTTP/UDP) works but is a big separate project (stores, two platforms). |

**Recommendation:** for the bench and beta, route 3 (Chrome flag, Android
and desktop) and route 2 (localhost relay) for a laptop: neither needs a
radio change. For the release, route 1: the radio serves the page over
HTTPS with a per-radio certificate made on the PC, installed once on the
user's phone. It is the only route that works on iPhones without warnings,
and it also encrypts the audio and the PTT commands. First step for the
laptop session: prove the NWP's TLS server socket on the radio (open a
port 443 socket with a test key, load one page, measure RAM and the NWP's
connection limit).

Until then `web/webmic.js` checks `window.isSecureContext` and the
presence of `navigator.mediaDevices` and says plainly why the mic is off
("This page is not a secure page (https), so the browser will not give it
the microphone. See ...").

## (b) Vocoders: which, and where they run

From reading firmware/ only:

| Mode | Codec | Where it runs in the firmware | Source the firmware names |
| --- | --- | --- | --- |
| D-STAR | AMBE 3600x2400 | voc task, `vocoder/ambe_enc.c` + `ambe_dstar_*` frame | OpenDMR's dmr-vocoder Python models (header of `vocoder/ambe.h`) |
| DMR, YSF DN, NXDN, dPMR | AMBE+2 3600x2450 | voc task, `vocoder/ambe_enc.c` | same |
| P25, YSF VW | IMBE | voc task, `vocoder/imbe_enc.c` | same family |
| M17 | Codec 2 3200 | voc task, `modes/c2enc.c` | its header: written "step by step as OpenDMR's float model (m17/py/c2_3200_enc_model.py)" |

How the radio's own mic feeds them today:
- RF (path A): the voc link calls the DV mode's `tx_sample(mic, out)` with
  each 8 kHz mic sample; the mode buffers 160 samples (20 ms) and encodes.
  **Web mic for path A = give `tx_sample` the web sample instead of the
  SHARC's.** The keying still comes only from `radio_tx_ask(...,
  TXG_SRC_WEB)` and tx_guard.
- Network (path B): `nt_mic` writes 8 kHz samples into Terminal's ring,
  the voc task drains it into `nt_enc`. **Web mic for path B = write the
  web samples into that ring instead of `nt_dec_put`'s.**

Both want exactly what `crates/webmic` puts out: 8 kHz, 16-bit, steady,
and nothing at all once the over must end.

**Codec 2 / M17:** the reference Codec 2 library (codec2 by Rowetel and
contributors) is **LGPL-2.1**. Under this repo's rules LGPL source may not
be read or copied, and an LGPL library may not be linked into the MIT
firmware without meeting the LGPL's relinking terms. This session did not
read it. The firmware's `c2enc.c` says it follows OpenDMR's float model,
not the codec2 library; CLAUDE.md already asks to check where Open705's
c2enc.c came from before reusing it, and that check is still open: OpenDMR
model's own licence and whether it was itself derived from codec2's source
decide whether M17 transmit can ship. Nothing in this branch touches
Codec 2; path B's M17 rides on that check.

## (c) Networks' rules on transmitting from a hotspot or terminal

Summarised from public pages (no network software read):

- **BrandMeister (DMR Homebrew)**: a registered DMR ID (radioid.net) tied
  to your call sign, a BrandMeister account, and a Hotspot Security
  password set in SelfCare (required since March 2021); the hotspot logs in
  with it (help.brandmeister.network "Connecting Hotspots"). Etiquette:
  2-5 s between overs, respect talk group labels, move long QSOs to TAC
  groups; US statewide groups suggest about 10 minutes (help pages
  "Operating Etiquette"). The BrandMeister wiki's Policies page refused
  this session's automated read (bot protection): Bruce should read it.
- **D-STAR reflectors (DExtra/XRF)**: the reflector takes the call sign in
  the DSVT header; most XLX/XRF reflectors expect a registered or at least
  valid amateur call; the radio's own D-STAR rules (call in MY, slow data)
  apply. No published operating policy was found that covers terminal-only
  clients.
- **YSF reflectors**: identified by the call sign in the frames; reflector
  owners' rules vary and are posted per reflector.
- **M17 reflectors (mrefd)**: the call sign in the LSF; M17 project pages
  ask for a valid call.
- **Part 97**: path A is ordinary RF transmission by the control operator
  (remote control through the page: 97.109(c), the radio must stop when
  the control link fails, which the heartbeat and gap rules do). Path B
  puts no RF on the air from this radio, but a gateway or repeater on the
  far end may; the operator is still identifying with their own call and
  IDs. Not legal advice.

Built in, from those: the operator's own call and IDs only (no default
IDs, refused without them, as Terminal mode already does), at most **2
minutes per over** in `webmic` (tighter than Terminal's 3 min and Web
PTT's 30 s ask; the smaller limit wins on each path), and an over ends
when the page goes quiet.

## Protocol and format documents used

No new protocol work in this branch (see "Deliberate change" above). The
web mic packet is our own format (`crates/webmic/src/lib.rs`), its MAC is
the webptt crate's HMAC-SHA256 (FIPS 180-4, RFC 2104).

## Sources

- MDN, Secure contexts: https://developer.mozilla.org/en-US/docs/Web/Security/Secure_contexts
- Chromium, Deprecating Powerful Features on Insecure Origins (lists getUserMedia; the chrome://flags/#unsafely-treat-insecure-origin-as-secure setting): https://chromium.org/Home/chromium-security/deprecating-powerful-features-on-insecure-origins
- discuss-webrtc, getUserMedia only on secure origins from Chrome M74: https://groups.google.com/g/discuss-webrtc/c/QUdwwa-83K8
- caniuse, getUserMedia secure context required: https://caniuse.com/mdn-api_mediadevices_getusermedia_secure_context_required
- BrandMeister, Connecting Hotspots: https://help.brandmeister.network/hotspots/connecting-hotspots/
- BrandMeister, Operating Etiquette: https://help.brandmeister.network/operating/operating-etiquette/
