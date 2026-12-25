# Web login (firmware side)

How the radio's web pages authorise themselves to the console-backed web
server on port 80 (`src/wifi/web.c`), and why the console password no
longer travels in a URL. This closes items M1 and M2 of the web security
audit.

## The problem (M1)

Before this, every page sent the console password as a `p=PW` query
parameter on each request (`/stream?p=`, `/screen?...&p=`, `/bbs.json?p=`,
and so on). A query string lands in browser history, in any intermediary's
logs and in the page source. On plain HTTP that is an avoidable leak.

## The login flow

- **POST `/login`** — the body is the console password (trailing CR/LF
  ignored). The server compares it against `CONSOLE_PASSWORD` in constant
  time (`web_guard_secret_eq`). On a match it makes a session
  (`src/wifi/web_sess.c`) and answers `204` with

  ```
  Set-Cookie: sbxauth=<32 hex>; Max-Age=28800; Path=/; HttpOnly; SameSite=Strict
  ```

  The token is 16 bytes from the NWP's true random generator. A wrong
  password is `403` and makes the next password check wait, a wait that
  **grows with each consecutive wrong guess** (backoff: 1 s, 2 s, 4 s …
  capped at 60 s; `web_throttle` in `web_guard.c`, reset by a correct
  password). The check is global, not per-client, so the real defence is a
  strong console password. A browser that is already logged in is
  authorised by its session cookie, which is checked *before* the throttle,
  so an attacker hammering `/login` never delays or locks out a logged-in
  browser (`cloud/b4-review-web` finding 2).
  With no `CONSOLE_PASSWORD` set the web page is closed (`web_guard_open`,
  2026-12-22): `/login` answers `403`, the pages show only the "No console
  password is set" note and every data request is `403`.

- **The cookie authorises the rest.** `authorised()` accepts a request that
  carries a live `sbxauth` cookie (`web_sess_ok`): a token still within its
  8-hour life, compared in constant time. The browser sends the cookie
  automatically on every same-origin `fetch` and on the `EventSource`
  stream, so no page request needs the password in its URL.

- **`p=` still works for tools.** A command-line client (curl,
  `ic705_update.py`-style scripts) may still pass `p=PW` in the query and is
  checked the same way. The shipped pages never do.

- **Sessions are per run and per password.** They live only in RAM; a few
  exist at once (several browsers), a new one takes a free slot or the
  oldest. Changing the console password, stopping the web server, or the
  module restarting drops them all (`web_sess_reset`).

The password, the cookie value and the session token are never written to
the log.

## What the pages do

Each page (`web_page.html`, `kbd_page.html`, `hamclock_page.html`,
`bbs_page.html`, `hotspot_page.html`) tries its request first; on a `403`
it logs in — quietly with a password remembered in `sessionStorage`, else
by prompting — then retries. No page puts the password in a URL. The main
page still keeps the typed password in `sessionStorage` only to derive the
web-PTT HMAC key (`docs/WEB_PTT.md`); that never goes in a URL either.

## TCI (M2)

The TCI server on TCP port 40001 (`src/wifi/tci_server.c`) is receive-only
(a client may tune and set the receive mode; it never transmits) and the
TCI protocol carries no login of its own. So TCI now opens **only when a
`CONSOLE_PASSWORD` is set** and `TCI=ON` and the console is on; with no
password it stays closed rather than letting anyone on the network tune the
radio and listen. This keeps ordinary TCI clients working (nothing is
injected into the TCI stream).

## Limits

Plain HTTP is not encrypted. The login cookie keeps the password out of
URLs and logs, but an eavesdropper on the same network who sees the POST
body or the cookie can still act as the page. HTTPS on the radio is a
separate, larger piece of work (see the web-mic-dv notes).

## Tests

- `tests/test_web_guard.c` — `web_guard_cookie()` parsing (whole-name
  match, value end, oversize refusal).
- `tests/test_web_sess.c` — making a token, finding it from the cookie,
  the 8-hour expiry, reset, the too-small buffer, and eviction of the
  oldest when full.
- `tests/test_tci_server.c` — TCI never listens without a password, opens
  with one, and closes when the password is removed.
- `tools/test_tx_paths.py` — still checks that `/ptt/` is reached only past
  the password gate (now `authorised(q, cookie)`).

Not tested here (no radio, no SimpleLink in the cloud session): the pages
served in a real browser, and the login/cookie round trip on the radio.
