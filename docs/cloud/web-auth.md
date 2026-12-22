# cloud/web-auth — web login cookie (M1) and TCI password (M2)

Branch `cloud/web-auth`. Scope: `firmware/src/wifi` and its tests (plus the
one `tools/test_tx_paths.py` assertion that encodes a `wifi/web.c`
invariant, and the docs the task named). Nothing transmits; `tx_guard` is
untouched and not bypassed.

Note: the task pointed at `docs/cloud/web-audit.md` for items M1–L3, but no
such file exists in the repo (checked the tree and git history). M1 and M2
were fully specified in the task itself and are done. The audit's "L1–L3
if small" could not be done: without the audit there was nothing to read
for L1–L3, and I did not invent items. See "Not done" below.

## What was built

### M1 — the console password no longer travels in a URL

Before: every web page sent the console password as `p=PW` in the query of
each request (`/stream?p=`, `/screen?…&p=`, `/bbs.json?p=`, …), so it
landed in browser history, intermediary logs and the page source.

Now a browser logs in once and is then authorised by a session cookie:

- `web_guard_cookie()` (`wifi/web_guard.c`) — reads one named value from a
  `Cookie` header (whole-name match, value to the next `;` or line end,
  oversize refused).
- `wifi/web_sess.c` / `web_sess.h` — a pure session table: a token from 16
  NWP-random bytes per login, found again from the `sbxauth` cookie and
  checked against an 8-hour life, token compared in constant time; a few
  live at once (new takes a free slot or the oldest); `web_sess_reset()`
  drops all (password change, module stop).
- `wifi/web.c` — **POST `/login`** takes the password in the request body
  (never a URL), verifies it constant-time with the existing slow-down on a
  wrong try, and on a match sets
  `Set-Cookie: sbxauth=<32 hex>; Max-Age=28800; Path=/; HttpOnly; SameSite=Strict`.
  `authorised()` now accepts a live cookie first, else `p=` (kept so
  command-line tools still work; the pages never send it). Changing the
  console password drops every session. The password, cookie and token are
  never logged.
- The five pages (`web_page.html`, `kbd_page.html`, `hamclock_page.html`,
  `bbs_page.html`, `hotspot_page.html`) log in with POST `/login` (a stored
  password tried quietly, else a prompt) and carry the cookie on every
  later request; no page URL contains the password. The main page keeps the
  typed password in `sessionStorage` only to derive the web-PTT HMAC key
  (never in a URL).

Details: `firmware/docs/WEB_LOGIN.md`.

### M2 — TCI (port 40001) had no login

The TCI protocol carries no login of its own, so with no `CONSOLE_PASSWORD`
anyone on the network could tune the radio and listen. `tci_server_config()`
now takes `have_pass` and keeps TCI closed unless `TCI=ON`, the console is
on, **and** a console password is set (`wifi/tci_server.c`, wired in
`wifi/wifi.c`). TCI stays receive-only. This keeps ordinary TCI clients
working (nothing injected into the stream) while closing the
unauthenticated exposure.

### Docs

`docs/TX_SAFETY.md` (Console reach row rewritten, new TCI reach row, §4.10
note), `firmware/docs/WEB_PTT.md`, `HAMCLOCK_WEB.md`, `WEB_KEYBOARD.md`
updated to the cookie login, and new `firmware/docs/WEB_LOGIN.md`.

## What was tested

Host tests (run here, `gcc`):

- `test_web_guard` — **85 checks, 0 failed** (adds `web_guard_cookie`:
  whole-name match, prefix/suffix traps, value end at `;`/line end, empty
  value, missing, null, oversize refusal).
- `test_web_sess` — **35 checks, 0 failed** (make a token; find it from the
  cookie with other pairs present; wrong/short token rejected; 8-hour
  expiry boundary; reset; too-small buffer; oldest-evicted-when-full).
- `test_tci_server` — **41 checks, 0 failed** (adds M2 gate: no password →
  never listens and accepts no client; password set → listens; password
  removed → closed).
- `tools/test_tx_paths.py` — **37649 checks, 0 failed** (the `/ptt/`-after-
  password-gate invariant still asserted, updated to `authorised(q, cookie)`).
- `tools/test_web_gz.py` — 32 checks, 0 failed (pages still pack/fit);
  `tools/test_web_links.py` 14, `tools/test_log_secrets.py` 17 — 0 failed.

ARM build (fetched arm-none-eabi-gcc 14.2.1 for this session): `wifi/web.c`,
`web_sess.c`, `web_guard.c`, `tci_server.c`, `wifi.c`, `netcon.c` all
compile with the real firmware `CFLAGS`, **no errors, no warnings**. (The
build caught one real bug before commit: `header()` used before its
declaration in `hc_upload_begin`, now forward-declared.)

The rest of the full host suite was run: the only failures are pre-existing
and environmental, not from this work — `test_fat`, `test_transfer`,
`test_replay` need `mkfs.vfat` (not installed in this cloud container),
`test_meter_draw`/`test_layout_mem` stop on a sanitizer/LVGL dependency,
and `test_update` needs the `UPDATE=1` build. Each fails identically on a
clean `origin/master` worktree here. None touches a file this branch changes.

## What was NOT tested / not done

- **No radio and no SimpleLink in this cloud session**, so the pages served
  in a real browser and the full login/cookie round trip on the radio were
  not exercised. The page JS was reviewed against the unchanged control
  flow but not run (no server to serve it). The laptop should: set a
  `CONSOLE_PASSWORD`, open each page, confirm login works and that no
  request URL carries the password (browser dev-tools / the radio log),
  confirm an expired/rejected cookie re-prompts, and confirm TCI is refused
  with no password set and works once one is.
- **No full `APP.BIN` link / stack-depth check** here (only the touched
  objects were compiled). `tools/test_stack_depth.py` should run on the
  laptop build: `serve_login` adds a small frame (`more[128]`, `tok[33]`,
  `rnd[16]`, `pass[64]`) and `web_config` a `was[64]`, all in the Wi-Fi
  task — expected tiny, but confirm.
- **L1–L3 not done**: the referenced `docs/cloud/web-audit.md` is not in the
  repo, so there was nothing to read for the smaller items. If the audit is
  added, L1–L3 are a follow-up.
- **Plain HTTP is still unencrypted** (out of scope for M1/M2): the cookie
  keeps the password out of URLs and logs, but an eavesdropper on the same
  network who sees the login POST or the cookie can still act as the page.
  HTTPS on the radio is separate, larger work.

## Commits

1. `web_guard`: parse a named cookie from a Cookie header
2. `web_sess`: login sessions for the web page, by cookie token
3. `web`: POST /login sets a session cookie; cookie or p= authorises
4. web pages: log in with POST /login, authorise by cookie, drop p=
5. `test_tx_paths`: follow the authorised() signature change
6. `tci`: open the TCI server only with a console password set
7. docs: web login cookie (M1) and TCI password (M2)
