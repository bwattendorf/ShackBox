# Security review: web page, login, file upload, online update (beta4)

Cloud session, branch `cloud/b4-review-web`, 2026-12-25. **Report only — no
code was changed, no attack is published.** This reviews the radio's Wi-Fi
web surface and the online-update path as they stand on `beta4`.

Not run on a radio. The review is by reading the code and running the host
and crate tests below. `tx_guard`, the power cap, the SWR trip, the PA
protection, the band plan, the watchdog and the memory/stack margins were
**not** touched and were treated as out of scope (this review only looks at
whether the network surface can *reach* a transmit path, not at the guard
itself).

## What was read

- `firmware/src/wifi/web.c` (1617 lines), `web_guard.c`, `web_sess.c`,
  `web_enc.c`, `tcp_stream.c`.
- `firmware/src/app/web_ptt.c`, `lib/ui_inject.c` (the `/ui` injector).
- Online update: `firmware/src/app/update.c`, `update_cmd.c`, `upd_net.c`,
  `upd_run.c`, `update_keys.h`; the library `crates/update/`
  (`manifest.rs`, `plan.rs`, `ed25519.rs`, `sha512.rs`) and
  `crates/webptt/` (`lib.rs`, `sha256.rs`).

## Tests run in this session (all passed)

- `cargo test -p update -p webptt --release`: update crate —
  `ed25519` 8/0, `manifest` 16/0, `plan` 21/0, `memory` 2/0, `c_fixture`
  1/0; webptt `gate` 9/0.
- Firmware host tests (`make test TESTS=...`): `web_guard` 88/0,
  `web_sess` 35/0, `web_enc` 25/0, `web_ptt` 611/0, `web_kbd` 92/0
  (ASan/UBSan), `tcp_stream` 130/0, `upd_net` 193/0, `guard` 42/0,
  `test_ic705_update.py` 119/0, `test_update_keys.py` 8/0.
- **Did not run:** `test_update` (needs the PC build of `shackbox-modes`,
  `SBX_MODES_HOST_LIB`, not built here) — the planner logic it would
  exercise is covered by the `update` crate's `plan`/`manifest` tests,
  which did run. The full ARM build and simulator all-pages test were not
  run (no change was made that could affect them).

## Trust model, in one paragraph

With **no** `CONSOLE_PASSWORD` set, the whole web page is closed: every
path returns the "no password" page or 403 (`web.c` `authorised()` →
`web_guard_open()` is false). With a password set, a browser logs in once
(`POST /login`, password in the body, never a URL) and gets a 128-bit
random cookie (`sbxauth`, HttpOnly, SameSite=Strict, 8 h). Every
state-reading or state-changing request then needs that cookie (or `?p=`
for CLI use) **and**, for the per-browser endpoints, a valid browser
token. Keying the transmitter from the web needs *all* of: the password,
the HMAC web-PTT handshake, SET > Function > Transmit ON, SET > Function >
Web PTT ON, and the per-source bench lock cleared — and it still goes
through `tx_guard`. Firmware updates are accepted only if an Ed25519
signature over the manifest verifies against Bruce's built-in release key
**and** every file's SHA-256 matches the manifest. The design is sound;
the findings below are refinements, not breaks.

## Findings

| # | Severity | Area | Summary |
|---|----------|------|---------|
| 1 | Medium | Online update | Update is fetched over TLS **without** certificate verification (`TCP_STREAM_TLS_UNCHECKED`). Integrity is still protected by the signed manifest + SHA-256; the residual risk is confidentiality + a bounded downgrade/DoS. |
| 2 | Low | Login | Brute-force throttle is a single global 1 s pause, no lockout, not per-client. Relies on password strength. |
| 3 | Low | Web session | The per-browser screen/type/ui token is 31 bits and has a predictable fallback if the TRNG fails. Defence-in-depth only (password is the primary gate). |
| 4 | Info | Login | Password may be passed as `?p=` in the URL (CLI path). |
| 5 | Info | Web control | An authenticated web client has full UI control (touch/key/dial injection); the console password is the entire web access boundary. |
| 6 | Info / assurance | Update crypto | Firmware root of trust is a hand-written Ed25519/SHA-512/SHA-256. Highest consequence code on the surface; already well tested — suggest a few more negative vectors + fuzz-under-sanitizer in CI. |

No High or Critical issues were found. No memory-safety defect was found in
the C request/upload/parse paths (bounds are checked; see "What's done
right").

---

### 1. (Medium) Online-update transport does not verify the TLS certificate

`firmware/src/app/upd_net.c:201`

```
while (tcp_stream_open(UPD_NET_HOST, 443, TCP_STREAM_TLS_UNCHECKED, n->utc)) {
```

`firmware/src/wifi/tcp_stream.c:327` accepts the connection even when the
module reports the server was not verified:

```
(secure == TCP_STREAM_TLS_UNCHECKED && r == SL_ERROR_BSD_ESECSNOVERIFY)
```

and `unverified()` (`tcp_stream.c:237`) treats `ESECUNKNOWNROOTCA`,
`ESECNOCAFILE`, `ESECDATEERROR`, etc. as "connected, just not checked".
This is the known gap tracked as #108 ("root certificates on the Wi-Fi
chip"); the code logs "TLS, server NOT checked".

**Why it is only Medium, not High.** Update *integrity* does not depend on
TLS. The manifest is Ed25519-signed and verified before anything is read
(`crates/update/src/manifest.rs:163` `read()` checks the signature over the
whole body *first*), and every downloaded file's SHA-256 is checked against
the manifest before the swap (`crates/update/src/plan.rs:762`
`if !webptt::sha256::same(&h, &e.sha256) { fail_download(BadHash) }`). A
network attacker who impersonates `shackbox.app` cannot forge a manifest or
a file; the firmware simply refuses it. No secret crosses the link either:
the request is `GET <path> HTTP/1.0 / Host / User-Agent: ShackBox` only
(`upd_net.c:213`), with no password, token or call sign.

**Residual risk.**
- *Confidentiality:* a passive eavesdropper on the LAN/path learns the
  radio's channel and which version it downloads. Minor.
- *Downgrade / wrong channel:* a MITM can only replay a *genuinely signed*
  older or other-channel manifest. Both are gated: a `seq <= installed`
  offer needs the operator's "older" consent (`update.c:702`,
  `info.seq <= u.seq && !(consent & 1) → -4`), a different channel needs
  "channel" consent (`info.verdict == 3 && !(consent & 2) → -5`), and
  `min-seq` is enforced by the planner. So a silent forced downgrade is not
  possible without an operator tap.
- *Denial of update:* a MITM can suppress or stall the fetch. Inherent to
  any transport; low impact (the running firmware keeps working).

**Fix.** Finish #108: install the root CA(s) on the Wi-Fi module and switch
the update fetch to `TCP_STREAM_TLS` (verified). Keep the signed-manifest +
SHA-256 chain mandatory regardless — it is the real protection and must
never be relaxed "because TLS now verifies". Once roots are present,
refuse on a verify failure (do not fall back to unchecked). The same
unchecked-TLS note already applies to the WEATHER fetch
(`apps/weather/wx_fetch.c:114`); the weather path sends no secret either,
so it is lower stakes, but it should move to verified TLS at the same time.

### 2. (Low) Web-login brute-force throttle is global and mild

`firmware/src/wifi/web.c:232-233`, `806-815`, `834-838`. On a wrong
password (via `POST /login` or `?p=`) the server sets one global
`pass_failed_at` and refuses the *next* password check for
`PASS_PAUSE_MS` (1000 ms). There is no escalating lockout (unlike web PTT,
which locks after 5 wrong — `crates/webptt/src/lib.rs:228`), and the
throttle is not per-IP.

Impact is limited: guessing is capped at ~1/s globally, the 128-bit session
cookie is not guessable, and `web_sess_ok()` is checked *before* the
throttle so existing logged-in browsers are never delayed by an attacker
hammering passwords. The real defence is a strong console password.

**Fix.** Add a short escalating lockout after N consecutive failures (mirror
the web-PTT gate), and/or track failures per client IP so one attacker does
not slow a legitimate new login. At minimum, state in the manual that the
console password is the whole web access boundary and must be strong.

### 3. (Low) Per-browser token is 31 bits with a predictable fallback

`firmware/src/wifi/web.c:734-742`. The token carried by `/screen`,
`/audio`, `/type`, `/ui` is 4 random bytes with the top bit cleared (31
bits), and if the NWP TRNG fails it falls back to
`sessions * 2654435761u ^ now_ms()`, which is guessable.

This is defence-in-depth, not the primary gate: those endpoints are reached
only after `authorised()` (cookie or `?p=`), and with no password the whole
site is closed, so the token alone never guards anything. Still worth
tightening.

**Fix.** Use the full 32 bits (don't mask `r[3]`), and on TRNG failure fail
the stream (return 500 / drop) rather than issuing a predictable token, or
derive it from the same TRNG draw already used for the session cookie.

### 4. (Info) Password accepted in the URL query (`?p=`)

`firmware/src/wifi/web.c:808-815`, `authorised()`. For command-line tools,
a request may carry the password as `?p=`. A password in a query string can
leak through shell history, proxy logs or a `Referer`. The exposure here is
small: the radio serves plain http on the LAN, the shipped pages never use
`?p=` (they use the cookie), passwords are never logged, and the request
path is truncated at `?` before any `LOGW`. Keep `?p=` documented as a
CLI-only convenience and keep steering browsers to `POST /login` + cookie.

### 5. (Info) The authenticated web console is full remote control

`firmware/src/wifi/web.c:1324-1336` → `lib/ui_inject.c:93`
(`ui_remote_input`). `POST /ui` injects touch/key/dial events — an
authenticated web client can drive the entire UI exactly as if standing at
the radio. This is by design (the password holder *is* the operator), but it
means the single console password is the whole access-control boundary for
the web surface, and the only thing between a remote authenticated client
and the air is `SET > Function > Transmit` (OFF at every power-on), the
per-source bench locks and `tx_guard` — none of which this review changed or
re-audited. Worth stressing in the manual: set a strong password, and leave
Transmit OFF until you mean to use it.

### 6. (Info / assurance) Hand-written update crypto is the root of trust

`crates/update/src/ed25519.rs`, `sha512.rs`, `webptt/src/sha256.rs`. A
verification bug here would mean accepting forged firmware — the single
highest-consequence code on the whole network surface. It is **not** a
known defect: the design is verify-only with Bruce's offline key, checks
`S < L` (rejects `S == L` too), rejects non-canonical point encodings and
the identity key, and is covered by RFC 8032 known-answer vectors,
independent cross-implementation vectors, SHA-512 FIPS examples, bit-flip
negatives, and signed+unsigned manifest fuzzing — all passing here
(`tests/ed25519.rs`, `tests/manifest.rs`).

**Suggested hardening (assurance, not a bug):** add a non-canonical `R`
encoding vector and a small-order / identity `A` vector to
`tests/ed25519.rs`; pull in a few third-party "must reject" edge cases
(e.g. the well-known ed25519 edge-case/cofactor test set); and run the
manifest fuzzer (`fuzz_signed_mutations`, `fuzz_unsigned_garbage`) and the
C `web_kbd`/parser paths under ASan/UBSan in CI on every change to these
crates. Keep the firmware's `UPD_NKEYS >= 1` guard (no key built in →
nothing is ever accepted) and never add the test signing key to
`update_keys.h` (its secret is public; `test_update_keys.py` guards this —
it passed, 8/0).

---

## What's done right (kept here so a future change doesn't regress it)

- **Signature first, then parse.** `manifest::read` verifies the Ed25519
  signature over the exact body (`\n…\nend\n`) before any field is read;
  any unexpected byte, extra line after `end`, bad path or oversize refuses
  the whole manifest (`manifest.rs:163`, `parse`).
- **Per-file SHA-256 verified before the swap** (`plan.rs:753` `file_end`),
  size checked, over-long download aborted mid-stream
  (`plan.rs:724` `data`).
- **Strict write allow-list.** An update may replace only a fixed set of
  program/map/lang files; `NEVER_BASE` blocks `SETTINGS`, `WIFI`, `EEPROM*`,
  `IDS`, `LOG*`, `HOTSPOT`, `WINLINK`, and `.DAT` (Icom packages) are
  refused (`manifest.rs:289`, `allowed`; mirrored in C by
  `update.c:288` `upd_path_allowed`). Paths are 8.3 only, 2–3 parts, no
  `..`, no `/` inside a `*` match. A user's settings, Wi-Fi/console
  passwords, EEPROM backups and logs can never be written by an update.
- **No automatic network traffic.** `sbx_upd_init_in(..., auto_check=0)`
  (`update.c:542`); the only network check/download/install is a manual tap
  on SET > Online Update (`app/upd_ui.c:64` → `upd_run_ask`). Boot only
  runs card *recovery* (`main.c:846` `upd_run_start`), never a network
  fetch. This matches the "check only when asked" rule.
- **Redirects stay on-host.** `upd_net.c:90` `redirect_to` rejects other
  hosts, `//host`, and control chars; capped hops.
- **Transmit is off during an update** and low battery aborts it
  (`upd_run.c:79` `transmitting` also returns true when `tx_guard_enabled`;
  `battery_ok`).
- **Constant-time secret compares:** `web_guard_secret_eq`
  (`web_guard.c:147`, no early-out, length folded in) for the password and
  session token; `webptt::sha256::same` (`sha256.rs:152`) for MACs.
- **Sessions:** 128-bit tokens from the NWP TRNG, 8 h TTL enforced,
  HttpOnly + SameSite=Strict, and **reset when the password changes**
  (`web.c:1411` `web_config` → `web_sess_reset`), so a login never outlives
  its password.
- **DNS-rebinding / CSRF guard** (`web.c:1187` `guarded` → `web_guard.c`):
  `Host` must be an IP or a non-routable home name; every state-changing
  path must also be same-origin (`Origin` matches `Host`, `Sec-Fetch-Site`
  is `same-origin`/`none`). Only the static pages are reachable cross-origin,
  and they carry no authority on their own.
- **Bounds everywhere.** Request+body capped at `REQ_MAX` (1024) or 413;
  the HamClock solar upload is the only long body, capped at `HC_UP_MAX`
  (16384) with the `Content-Length` parse itself bounded
  (`web.c:1369`); `web_kbd` keys capped at `WEB_KBD_PUT_MAX`; `param()`,
  `web_guard_cookie()` and `header()` all write within their buffers. The
  `web_kbd` host test runs under ASan/UBSan and passed.
- **Web keyboard never logged** (`web.c:70,1252`), passwords never logged
  (only "a wrong web password"), only the client IP is logged.
- **Web PTT** needs the password-derived key, a per-login HMAC
  challenge/response, a strictly-rising counter (anti-replay), a heartbeat
  that drops PTT when the page goes quiet, a key-down cap, and a 5-try
  lockout — *and* SET > Transmit + SET > Web PTT on *and* the bench lock
  cleared *and* `tx_guard` (`web_ptt.c`, `webptt/src/lib.rs`). A network
  peer cannot key the radio without the console password and the operator
  having turned transmit on at the radio.

## Not covered / out of scope

- Not run on a radio; the TI SimpleLink TLS stack's own behaviour was not
  exercised.
- `tx_guard`, power cap, SWR trip, PA protection, band plan and the
  watchdog were deliberately not analysed or changed (forbidden by the
  session rules); this review only confirmed that every web path that can
  reach the air is funnelled through them.
- The pages' browser-side JavaScript was read for how it authenticates but
  not audited as a client.
- `test_update` (the C-side planner test) did not run here for want of the
  `shackbox-modes` host lib; the equivalent logic is covered by the Rust
  `plan`/`manifest` tests that did run.
- Timing side-channels were judged from the source (compares are
  constant-time by construction); not measured on hardware.

No `docs/MANUAL.md` change applies (this is an internal security report,
not a user feature). The branch carries only this report; no source was
changed.
