# Wi-Fi web server security review (READ-ONLY audit)

Scope: `firmware/src/wifi/` (the radio's HTTP server on port 80, the raw
console on port 7050, and the TCI server on port 40001) and the console
code they reach (`firmware/src/remote/`). Review only; no code was changed.
Nothing here was run on a radio. Branch: `cloud/web-audit`.

Date: 2026-12-22. Reviewer: cloud session (Claude), high effort.

## How the server is reached

`netcon_poll()` (`netcon.c:333`) runs three listeners in the Wi-Fi task:
the raw console (port 7050, `netcon.c`), the HTTP page server (port 80,
`web.c`), and the TCI server (port 40001, `tci_server.c`, only when
`TCI=ON` in WIFI.TXT). The HTTP `/type` and `/stream` endpoints are a
browser-facing front end onto the **same command console** that the USB
cable and port 7050 drive (`web.c:308-315` register `web_links` as
`remote_link`s; the console command table is `console.c:42-66`). So the
web "console" tab has the full command set, including `md`, `mw`, `go`,
`tx`, `dsp`, `fpga`, `bt`, `gps`. `/ui` is a separate control parser
(`ui_remote_input`, `ui_cmd.c:192`) that injects touch/key/dial events, i.e.
full remote operation of the screen and buttons.

The one shared secret is `CONSOLE_PASSWORD` (WIFI.TXT). It gates the raw
console (`netcon.c`), every HTTP endpoint except the bare pages
(`web.c:authorised()`), and it is the key material the Web PTT is derived
from. **It is optional.** When it is unset, everything below that says
"requires the password" is open to any client on the Wi-Fi LAN.

Severity key: **HIGH** = secret disclosure or remote crash reachable on the
LAN; **MEDIUM** = real weakness with meaningful preconditions; **LOW** =
defence-in-depth / hardening. A "verified good" section follows the
findings.

---

## HIGH

### H1. `md` (console memory read) is not refused over the network: discloses the Wi-Fi/console passwords from RAM, and can crash the radio

*Fixed 2026-12-22 (6271ce21f): `md` is USB console only.*

`firmware/src/remote/debug.c:47` (`cmd_md`), header comment `debug.c:1-11`.

`cmd_md ADDR [COUNT] [8|16|32]` reads arbitrary memory and prints it, with
**no address check and no link check**. The file's own header
(`debug.c:6-11`) says only `mw` (write) and `go` (call) are restricted to
the USB console; `cmd_mw` gates on `tx_guard_raw_ok(remote_local())`
(`debug.c:78`) and `cmd_go` on `remote_local()` (`debug.c:100`). `cmd_md`
gates on nothing. There is no central per-command network filter
(`remote/guard.c` only covers `boot`/`restart`/`go` while transmitting), so
`md` runs unchanged on the Wi-Fi console (`/type`) and on port 7050.

Why it matters:

- The Wi-Fi WPA key and the console password are held in plain text in RAM:
  `cfg.pass` / `cfg.console_pass` (`wifi.c:48,50`), the web copy
  `password[]` (`web.c:210`), the Web-PTT-derived `key[]` (`web_ptt.c:18`).
  A few `md` reads of those statics disclose both passwords and any other
  secret in RAM. Note this **defeats the WIFI.TXT protection in `cmd_get`**
  (`transfer.c:737` refuses to send WIFI.TXT over the network) — the same
  secrets are read straight out of RAM instead.
- `md` of a peripheral register that is not present "can stop the bus and
  with it this program" (`debug.c:7-8`). So `md` of a bad address is a
  remote hang/crash — reachable over the network, and a likely trigger for
  the lockup class of bugs already tracked in CLAUDE.md.

Exposure: any LAN client when no `CONSOLE_PASSWORD` is set; any
console-authenticated client otherwise (where learning the *Wi-Fi WPA key*,
distinct from the console password, is still an escalation, plus the
crash-by-bad-address DoS).

Suggested fix: gate `cmd_md` to the USB console like `go`
(`if (!remote_local()) refuse;`), or at minimum refuse `md` over the
network unless `net_password` is set **and** restrict it to a RAM/flash
address allowlist that excludes the credential statics and unmapped
peripheral space. The crash-on-bad-address risk argues for USB-only
regardless.

### H2. With no `CONSOLE_PASSWORD`, the whole radio is remote-controllable, unauthenticated, from the LAN

*Fixed 2026-12-22 (3cb523c03): with no `CONSOLE_PASSWORD` the pages say
only that they are closed, every data request is `403` and port 7050
sends the client away (`web_guard_open`).*

`web.c:authorised()` (`web.c:770-785`): `if (!password[0]) return 1;`.
`netcon.c:198-204`: a port-7050 client with no password set is given the
console immediately (`client_ready()`).

When `CONSOLE_PASSWORD` is unset, any device on the same Wi-Fi reaches,
with no authentication:

- `/ui` — inject touch/key/dial (`web.c:1247-1256` → `ui_remote_input`,
  `ui_cmd.c:192-224`): full operation of the screen, so menus and settings
  can be driven remotely, including navigating SET > Function to toggle
  **Transmit** and **Max TX Power**.
- `/type` + `/stream` — the full command console incl. `md` (see H1),
  `tx`, `dsp`, `fpga`, `fm`, `bt`, `gps` (`web.c:1208-1256`,
  `console.c:42-66`).
- `/screen`, `/audio` — live screen and receive audio
  (`web.c:1221-1243`).
- Port 7050 — the same console over raw TCP (`netcon.c`).

Actual RF keying stays behind `tx_guard` (Transmit OFF by default, 1 % cap,
SWR trip, watchdog) and the Web PTT / FPGA bench locks, so this is not
"anyone can transmit" — but it is "anyone on the LAN can read the screen and
audio, change any setting, and run console debug commands," which on an open
or shared network (RV parks, hotspots) is a large surface.

Suggested fix: make the risk explicit and hard to miss. Options, cheapest
first: (a) on-screen warning + release-note guidance when Wi-Fi is ON with
no `CONSOLE_PASSWORD`; (b) default the web UI to the read-only panes
(screen mirror / audio) and require a password before `/ui` and `/type` do
anything; (c) first-run wizard prompts for a password when enabling Wi-Fi
(ties to the planned setup wizard). This is partly a documentation/UX
decision for Bruce; flagging, not prescribing.

---

## MEDIUM

### M1. The password travels in clear in the URL query string

`web.c:84-86` (design note), `authorised()` reads `p=` via `param()`
(`web.c:738,780`). GET endpoints carry the password in the query string:
`/stream?p=`, `/screen?...&p=`, `/audio?...&p=`, `/hamclock/feed.json?p=`,
`/bbs.json?p=`, etc. Query-string secrets end up in browser history, in
`Referer` leakage, and in any logging intermediary; `EventSource`/`<img>`
URLs that embed `p=` are especially sticky. Port 7050 sends it in clear
too (`netcon.c:17`).

The transport is plain HTTP, so there is no wire confidentiality regardless;
the extra harm here is the *persistence* of the secret in URLs. Suggested
fix: carry the password in a header or an HttpOnly cookie set once, not in
every URL; at minimum document the exposure. (Low-to-medium because the
LAN-plaintext nature is already acknowledged.)

### M2. TCI (port 40001) lets any LAN client retune the receiver with no authentication

`tci.c:357-371`: `vfo:0,0,HZ` calls `ops->tune(v)` and `modulation:0,NAME`
calls `ops->mode(name)` — the radio's VFO frequency and mode are changed
from the network with no password. TCI has no password mechanism at all
(by design, `tci.h:1-8`, WIFI.TXT comment `wifi.c:800`). It is receive-only:
`trx:0,true`, `tune`, `drive`, CW and binary TX-audio frames are refused
(`tci.c:373-380,408`, and a binary frame closes the socket, `tci.c:480-482`),
so it cannot key and does not bypass `tx_guard`.

Precondition: `TCI=ON` in WIFI.TXT (off by default). Still, enabling it
hands unauthenticated rig-tuning to the whole LAN. Suggested fix: document
this clearly where TCI is enabled; consider whether tuning should be
gated or whether TCI should be bindable/limited. Severity medium because it
is opt-in and receive-only, but it is a genuine "change settings without a
session" path.

---

## LOW / hardening

### L1. Cross-origin check passes when both Origin and Sec-Fetch-Site are absent

`web_guard_same_origin()` (`web_guard.c:109-140`) returns 1 if neither
`Origin` nor `Sec-Fetch-Site` is present. A non-browser client (or a very
old browser) thus clears the cross-origin gate for non-page paths. The
dangerous endpoints are still protected by the per-session token
(`browser_of()`, `web.c:1054-1067`, required for `/ui`,`/type`,`/screen`,
`/audio`) and by the HMAC for `/ptt`, and JSON reads carry no CORS header so
a real cross-origin browser read is blocked anyway. So this is
defence-in-depth only. Suggested fix: for state-changing POSTs, require a
positive same-origin signal (an `Origin` or `Sec-Fetch-Site` that is
present and matches) rather than treating "absent" as same-origin.

### L2. Missing Host header passes the DNS-rebinding check

`web_guard_host_ok()` returns 1 when `host` is NULL (`web_guard.c:64`). A
request with no `Host` clears the rebinding guard; for non-page paths
same-origin is still required, and the pages are public, so impact is
informational. Suggested fix: treat a missing Host as not-ok for non-page
paths.

### L3. A wrong password briefly stalls every web client

`pass_failed_at` (`web.c:214-215,777-782`) is a single global: after any
wrong `p=`, `authorised()` rejects **all** requests for `PASS_PAUSE_MS`
(1 s). A LAN attacker spamming wrong passwords can keep a legitimate user's
web session stalled. The port-7050 path uses a per-connection 1 s delay
(`netcon.c:221`), which is fine. Minor. Suggested fix: throttle per client
IP rather than globally, or cap the stall.

---

## Verified good (no change needed)

- **Web PTT auth is sound.** Challenge/response is HMAC-SHA256 over a
  TRNG challenge; commands carry a strictly-increasing counter checked
  *after* a constant-time MAC check, so replay and forgery are blocked
  (`crates/webptt/src/lib.rs:228-255`, counter at `:238`); five wrong
  logins lock logins out (`:220-221`); SHA-256/HMAC are correct and the
  compare is constant-time (`crates/webptt/src/sha256.rs:118-142`). The
  gate keys **only if a console password is set** (`web_ptt.c:79`), is
  bench-locked by default (`gen_tx_locked(GEN_TX_WEBPTT)`,
  `web_ptt.c:134,176`), keys solely through `tx_guard`
  (`radio_tx_ask(..., TXG_SRC_WEB)`, `web_ptt.c:182`), and a watchdog cuts
  TX on any radio-side touch or a lost heartbeat (`web_ptt.c:198-217`).
  The key is derived from the password with a random salt and the password
  itself is never stored in key form (`web_ptt.c:79-80`,
  `webptt/src/lib.rs:89-95`).
- **Password compare is constant-time** (no early exit; length folded in):
  `web_guard_secret_eq()` (`web_guard.c:142-154`), used by both the web and
  port-7050 paths.
- **Request/body size limits are enforced and buffers are bounded.**
  `REQ_MAX` 1024 with a `[REQ_MAX+1]` buffer and bounded recv
  (`web.c:1268-1307`); `Content-Length` parsing is capped at `HC_UP_MAX`
  during parse (`web.c:1288-1290`) and re-checked (`web.c:983,1299`); the
  solar upload streams into a heap buffer sized to a `<=HC_UP_MAX` body
  (`web.c:960-1016`); `WEB_KBD_PUT_MAX` bounds keyboard POSTs
  (`web.c:1176`, `web_kbd.c:47`); `fill_events` (`web.c:588-629`),
  `fill_audio` (`web.c:633-654`) and `encode_tile` (`web.c:514-546`) all
  stay within `OUT_MAX`/`TILE_CODED`. No overflow found.
- **TCI parsing is bounds-safe.** The WebSocket key is required to be
  exactly 24 chars before the 25-byte copy (`tci.c:266-273`); frame length
  is capped at `MAX_FRAME` 512 with an `in_len` check before unmasking
  (`tci.c:452-466`); the receive copy is clamped to the incoming length
  (`tci.c:508-512`); client audio defaults make `c->channels` always 1..2,
  so `samples % channels` cannot divide by zero (`tci.c:490-502,327`).
- **No path traversal.** Every HTTP path is matched against a fixed set
  (`web.c:serve()` 1125-1261); the only card-file reads use a fixed name
  (WORLD.MAP, `hc_map_reply`) or a validated enum (`hc_solar_kind`,
  `web.c:978`). The console `get` is the only by-name file read, and over
  the network it is restricted to the log files and **refuses WIFI.TXT**
  (`transfer.c:737`, `console.c:51-53`).
- **Secrets are kept out of logs and responses.** Wi-Fi/console passwords
  are registered with `log_secret()` so they are scrubbed from LOG.TXT
  (`wifi.c:616-617,773-775`); SSID is masked in logs
  (`wifi.c:105,761-763`); WIFI.TXT is never sent over the network
  (`transfer.c:737`); the web keyboard renders password fields as stars and
  its keys are never logged (`web_kbd.c:106-113`, `web.c:65,1171-1173`).
  WIFI.TXT itself stores the passwords in clear on the SD card
  (`wifi.c:802-805`) — inherent to the config-file design, read with a card
  reader.
- **Dangerous console writes are already network-gated.** `put`/`rm`/`load`
  need `CONSOLE_PASSWORD` set (`net_write_refused`, `transfer.c:339-355`);
  `mw` needs USB or Transmit-ON via `tx_guard_raw_ok` (`debug.c:78`); `go`
  is USB-only (`debug.c:100`); console `tx`/`dsp`/`fpga` keying passes
  `remote_local()` into `tx_guard` (`dsp_cmd.c:653,702,725,746`), so RF
  keying stays behind the master gate. (`md` is the gap — see H1.)
- **Cross-protocol CSRF onto the console is blocked.** A browser POST aimed
  at port 7050 is detected and closed (`web_guard_http_line`,
  `netcon.c:253-256`), and HTTP control endpoints require the per-session
  token the SSE stream hands out, which a cross-origin page cannot read.
- **DNS-rebinding guard present**: Host is restricted to IPv4 literals,
  single-label names, and home TLDs (`web_guard_host_ok`,
  `web_guard.c:60-98`), rejecting public attacker domains.

## Top recommendation

Fix **H1** (gate `md` over the network) — it is a concrete
secret-disclosure-and-crash bug with a one-line-style fix, and it quietly
undoes the care already taken to keep WIFI.TXT and the passwords off the
network. Then decide on **H2** (make a console password the expected
default, or ship the web UI read-only until one is set), since it sets the
blast radius for everything else.

## Not covered / out of scope here

UDP surfaces (`udp_psk.c` PSKReporter — outbound, OFF by default;
`udp_peer.c`, `udp_bcast.c`) were only skimmed; a follow-up could audit
their inbound parsing. `tcp_client.c`/`tcp_stream.c` (outbound client
sockets for Winlink/HamClock fetches) were not reviewed. The `sbx_webptt_*`
crate's own test suite was not re-run here.
