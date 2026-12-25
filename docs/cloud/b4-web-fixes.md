# Web security fixes: login backoff and page token (beta4)

Cloud session, branch `cloud/b4-web-fixes` from `origin/beta4`, 2026-12-25.
Fixes **findings 2 and 3** of `docs/cloud/b4-review-web.md` (that report was
read on `origin/cloud/b4-review-web`; nothing else from it was changed).
Not run on a radio.

Out of scope and untouched, as the rules require: `tx_guard`, the power
cap, the SWR trip, the PA protection, the band plan, the watchdog, the
memory/stack margins, and anything that could transmit. No new way to
transmit was added (`test_tx_paths` still passes).

## Finding 2 (Low): login brute-force throttle was global and mild

Before: one wrong console password set a single global `pass_failed_at` and
refused the next password check for a flat `PASS_PAUSE_MS` (1 s), with no
escalation.

Now: a wrong password starts a **growing wait** (backoff). The wait is
`WEB_THROTTLE_BASE_MS` (1 s) doubling with each consecutive wrong guess —
1 s, 2 s, 4 s, 8 s … — capped at `WEB_THROTTLE_MAX_MS` (60 s), and reset to
nothing by a correct password. The logic is a small pure module in
`web_guard.c` (`web_throttle_wait/allow/fail/ok`, state in
`struct web_throttle`), so it is host-tested.

**It never locks out a browser that is already logged in.** `authorised()`
checks the session cookie (`web_sess_ok`) *before* the throttle, and the
throttle governs only password checks, so a browser with a live `sbxauth`
cookie is never delayed, however hard an attacker hammers `/login` or `?p=`.
This is exactly what finding 2 asked for.

The throttle is still **global, not per-client** (matching the review's
"at minimum" option, not its stronger per-IP option): so an attacker
hammering wrong passwords can slow a *new, not-yet-logged-in* login. That is
why the real defence is a strong console password — now stated in the
manual (see below). Per-IP tracking was left for a later change; it would
need per-connection failure state that the current server does not keep.

Wiring in `web.c`: `authorised()` and `serve_login()` now call
`web_throttle_allow` before a password check, `web_throttle_fail` on a wrong
one, and `web_throttle_ok` on a right one. The old `pass_failed_at` global
and `PASS_PAUSE_MS` macro are gone.

## Finding 3 (Low): per-browser page token was 31 bits with a predictable fallback

Before: the token (`/screen`, `/audio`, `/type`, `/ui` carry it as `t=`)
was 4 TRNG bytes **with the top bit masked** (31 bits), and if the NWP's
TRNG failed it fell back to `sessions * 2654435761u ^ now_ms()`, which is
guessable.

Now:

- **All 32 random bits are used** — `web_token_from()` (in `web_guard.c`,
  host-tested) builds the token from the 4 bytes little-endian with no
  masking; a would-be 0 becomes 1 so the token is never 0.
- **No token is issued if the TRNG fails.** `browser_take()` draws the
  random bytes *first* and returns `-1` on failure, before touching any
  browser state, so no stream is set up with a guessable proof and no
  existing browser is disturbed. The `/stream` handler answers
  `500 Internal Server Error` in that case. The predictable fallback is
  gone entirely.

### Transport changed to hex (needed to actually deliver 32 bits)

While fixing this I found that the token round-trips through
`parse_number(t, 10, …)`, which **caps base-10 input at 9 digits (< 10^9)**.
So a decimal `t=` can never carry a full 32-bit value — the old 31-bit
token already exceeded 9 digits for about half of its range, so those
tokens would have failed `browser_of` (a latent round-trip bug), and simply
"using all 32 bits" in decimal would have made that worse.

So the token is now carried in **hex**: the `hello` event emits it with
`%x`, `browser_of` parses `t` with base 16 (8 hex digits = exactly 32
bits, which is `parse_number`'s base-16 cap), and the page keeps the token
string unchanged (`tok=a[1]` instead of `tok=+a[1]` in `web_page.html`) and
echoes it back in `?t=`. The full round-trip (server `%x` → page → server
base-16 parse → compare) was checked losslessly for all 32-bit values in a
simulation (200k random + edge cases, 0 failures). This is the only way
"the page token uses ALL its random bits" is true end to end.

## Manual

`docs/MANUAL.md` "Console password" now stresses that the console password
is the **whole lock** on the web pages and must be long and unguessable,
describes the growing backoff as a backstop (not a substitute), and notes
that a logged-in browser is never slowed by someone else's wrong guesses.
`firmware/docs/WEB_LOGIN.md` describes the backoff and the logged-in-first
ordering.

## Files

- `firmware/src/wifi/web_guard.h` — `struct web_throttle`, the throttle
  constants and function declarations, and `web_token_from()`.
- `firmware/src/wifi/web_guard.c` — the four throttle functions and
  `web_token_from()` (pure, host-tested).
- `firmware/src/wifi/web.c` — `pass_throttle` state; `authorised()` and
  `serve_login()` use the throttle; `browser_take()` draws randomness first,
  returns `-1` on TRNG failure, and uses all 32 token bits; `/stream`
  answers 500 on failure; `hello` emits the token as `%x`; `browser_of()`
  parses `t` as hex. Old `pass_failed_at`/`PASS_PAUSE_MS` removed; comments
  updated.
- `firmware/src/wifi/web_page.html` — the token is kept as the hex string.
- `firmware/src/tests/test_web_guard.c` — `test_throttle()` and
  `test_token()` (added before the code; failed to build without it).
- `docs/MANUAL.md`, `firmware/docs/WEB_LOGIN.md` — text above.

No new settings bytes, no new card files, no kit calls.

## Tests

Run in this session (host, gcc 13.3):

- `test_web_guard` **112 checks, 0 failed** (was 88; +24 in `test_throttle`
  and `test_token`). Confirmed failing-first: the test did not build before
  the new functions existed.
- `test_web_sess` 35/0, `test_web_ptt` 611/0, `test_web_kbd` 92/0
  (the other web modules, unchanged behaviour).
- `test_tx_paths` **52203/0** — no transmit path added or changed.
- `test_web_gz` 32/0, `test_web_names` 18/0, `test_web_links` 14/0,
  `test_web_ptt_login` (node) 16/0 — the page still packs and its
  login/PTT flow is unchanged.
- Hex round-trip simulation (node): 200007 checks, 0 failed.
- The full `make -C firmware/src test` suite: every test of a module this
  change touches passed. The only failures in the full run were
  environmental and pre-existing, unrelated to this change: ~75 tests that
  need `mkfs.vfat` (not installed in this cloud box) to build a card image,
  two that "did not build" for want of the `shackbox-modes` host lib, and
  `test_meter_draw`/`test_layout_mem` needing a tool not present here.

## NOT tested (no radio, no ARM toolchain here)

- The **ARM build** (`python3 firmware/build.py`) did not run —
  `arm-none-eabi-gcc` is not in this environment. `web.c` is only compiled
  in the ARM/simulator build, not in the host tests, so it was reviewed by
  hand and by the host-tested helpers it calls; it must be built on a
  machine with the toolchain before the radio test.
- `test_stack_depth` needs the ARM ELF, so it did not run (no stack change
  is expected: the throttle adds 8 bytes of static state, the token path
  adds none).
- The simulator all-pages test did not run (needs the sim build).
- `cargo` workspace tests / clippy / fmt were not run: no Rust crate was
  changed by this fix, so they are unaffected.

## To test on the radio

1. Build on a machine with `arm-none-eabi-gcc`; run `test_stack_depth` and
   the simulator all-pages test there.
2. Set a `CONSOLE_PASSWORD` in `WIFI.TXT`, join Wi-Fi, open the web page in
   a browser: the screen mirror (`/screen`), typing (`/type`) and audio
   (`/audio`) must work — this exercises the new hex token end to end.
3. Type a wrong password several times: each wrong guess should make the
   next wait longer (≈1, 2, 4 s …); a correct one clears it. While an
   attacker hammers wrong passwords from another browser, the first,
   logged-in browser must keep working with no delay.
4. (If the TRNG can be made to fail on the bench) `/stream` should answer
   500 and issue no token, rather than a guessable one.
