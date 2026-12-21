# cloud/lookups: online call lookups (library side)

Built by a cloud session on 2026-12-20 with no radio and no network
access to the services (no request was ever sent, no credentials used).
PC-tested only. Not merged into master; the local session reviews and
merges, and does the firmware side. Item: "Hotspot on HamClock ...
Online lookups" (Bruce OK'd QRZ, HamQTH, RadioID.net and aprs.fi within
their terms).

The firmware already has `firmware/src/app/hs_lookup.c` (read only, not
changed): the hotspot's place-only lookups (lat/lon from QRZ, HamQTH and
aprs.fi; DMR ID to call and first name from RadioID), a gate and a
backoff. This crate is the full version for the rest of ShackBox (any
decoder's heard stations, the CLOCK/HamClock page, the log): the whole
callsign record, aprs.fi weather, sessions with their error words, a
card cache record, a heard-only rule, daily caps, secret handling and
redaction. When the firmware moves to it, hs_lookup can become a thin
wrapper or go.

## What was built

- `crates/lookups` (no_std, no allocation, no floating point, nothing
  panics on any input; JSON walking reuses `crates/hamclock`'s `jscan`
  and `num`):
  - `qrz`: login path (`username`, `password`, `agent=ShackBox`), lookup
    path (`s`, `callsign`), `Session` (key, count, subscription end,
    Message and Error for the operator, BadLogin / SessionExpired /
    NotFound / Service from the error text), `parse_call` (call, name
    from `name_fmt` / `nickname` / `fname` + `name`, town, state,
    country (`land` first), grid, lat/lon, DXCC, CQ and ITU zones).
  - `hamqth`: login and search paths (`prg=ShackBox`), session id
    (renew 5 minutes before the hour), search record (same fields).
  - `radioid`: ID and call paths, the JSON users list, the bulk CSV rows
    (columns found by header name, RFC 4180 quoting).
  - `aprsfi`: `loc` and `wx` paths for ONE station, `parse_loc`
    (position, times, course, speed, altitude, symbol, comment),
    `parse_wx` (temperature, pressure, humidity, wind, gust, rain 1 h /
    24 h / since midnight, luminosity, each "not sent" when absent),
    failure words, the credit line.
  - `record`: the record kept (no street address, e-mail, birth year,
    pictures, licence dates: they are never read out of an answer).
  - `secret`: `Secret<N>` (Debug/Display `***`, wiped on drop and clear,
    full-length compare), `Login` (Debug shows the user, never the
    password).
  - `url`: path writer (percent-encoding; any error wipes the whole
    buffer, so no half-built secret is left), `redact` (each service's
    secret parameters replaced by `***`; a secret is never copied even
    into a buffer that is too small).
  - `cache`: 192-byte card record with CRC-32 (call, source, fetch time,
    the fields), freshness (30 days; aprs.fi 15 minutes), `find` and
    `slot_for` over a file of fixed slots (same call reused, else an
    empty/damaged slot, else the oldest).
  - `policy`: the rules (below) as one state machine.
- `crates/shackbox-ffi`: `src/lookup_if.rs`, `include/shackbox_lookup.h`
  (`sbx_lookup_host/name/user_agent/aprsfi_credit`, `_login_path`,
  `_call_path`, `_wx_path`, `_id_path`, `_redact`, `_parse_session`,
  `_parse_call`, `_parse_aprs_loc`, `_parse_aprs_wx`, `_csv_header`,
  `_csv_row`, `_cache_pack/unpack/fresh/find/slot`, `_reset`,
  `_configure`, `_heard_call`, `_heard_id`, `_check`,
  `_decision_text`, `_sent`, `_done`), `c/test_lookup.c` (in the
  Makefile). Integers and pointers only; `abi_guard` lists the new file
  and header.
- docs/PROVENANCE.md rows for each service's documentation.

## The rules (crates/lookups/src/policy.rs)

1. Every service OFF at start; it may run only when the operator turns
   it on AND (QRZ, HamQTH, aprs.fi) has entered credentials. RadioID's
   user lookup needs no account, so it only needs turning on.
2. HTTPS only: without TLS the answer is NO_TLS and nothing is built
   for sending (QRZ, HamQTH and aprs.fi requests carry a secret; RadioID
   goes over HTTPS too).
3. Only stations actually heard: a decoder reports each call (or DMR ID)
   it hears; a lookup is allowed only within 10 minutes of hearing it.
   One station a request (aprs.fi could take 20; ShackBox asks one).
4. Not again while the card cache holds a fresh answer from that service.
5. Per service: one request every 10 s, at most 500 a UTC day (RadioID
   200), and after a failure a wait of 30 s doubling to 1 h; any answer
   (even "not found" or a refused login) ends the backoff.
6. Secrets: never logged, shown or written to the cache; paths logged
   only through `redact`; parsed session keys are handed only to the
   caller's buffer.
7. User-Agent `ShackBox/0.1 (+https://github.com/bwattendorf/ShackBox)`:
   the program, its version and its public home page as aprs.fi asks; no
   call sign, name or e-mail. QRZ's `agent` and HamQTH's `prg` are
   `ShackBox`.

## Each service's terms (as read on 2026-12-20)

- **QRZ.com XML data** (spec 1.12, qrz.com/XML/specifications.1.12.html;
  the current spec page refused automated reading, HTTP 403): the
  user's own QRZ login; full records need a QRZ XML subscription
  (non-subscribers get part of the record: `SubExp` says
  "non-subscriber"); reuse the session key until it expires, log in
  again only when needed (logins are slow); a key is for one user and
  may end when the IP address changes; show `Error` and `Message` to
  the user; `agent` names the program and version, and QRZ asks
  developers to register agent names by e-mail (Bruce's call: not done);
  ignore unknown elements. No request rate is published; QRZ counts
  lookups per 24 h (`Count`). Not read: QRZ's subscription terms of
  service page (it was not reachable either).
- **HamQTH** (hamqth.com/developers.php): free; callbook XML needs a
  registered HamQTH user; session id good for one hour; `prg` is the
  program name without spaces; HTTPS recommended (HTTP kept for old
  programs); the callbook is described as having no limitation (DX
  cluster data no more than every 10 s, not used here); HamQTH asks
  developers to show its banner, tell others or donate.
- **RadioID.net**: its API page could not be read (a browser check);
  nothing about terms or limits could be confirmed. A 2026-06-15 notice
  (BrandMeister news) says RadioID verifies IDs yearly from 2026-07-01.
  Whether its API now needs a key is unknown. Treat as unverified: read
  radioid.net/api and its terms before turning RadioID on.
- **aprs.fi** (aprs.fi/page/api): HTTPS only (plain HTTP stopped
  2026-05-01); free, public applications only; each user applies for
  their own API key; User-Agent with the program's name, version and
  home page link; request data only when the user actively needs it,
  never preload, pre-cache or collect for archives; caching encouraged;
  credit aprs.fi as the source with a visible link; time out within a
  few seconds and back off exponentially after repeated failures; limits
  are per key and unpublished (ask for more if needed); the API must add
  value, not clone aprs.fi; the service may end at any time.

## What the firmware must do

- Settings (masked on screen, never logged, never in the repo): per
  service ON/OFF (default OFF), QRZ user + password, HamQTH user +
  password, aprs.fi API key. Make the rules' state in lent memory
  (`sbx_lookup_work_size` / `_work_init` / `_work_done`, branch lib-lent:
  before it a 1 024-byte static); every rules call is an `*_in` on it.
  Call `sbx_lookup_configure_in` at start and
  on every change.
- TLS: the radio's HTTP client has none today (hs_lookup.h); the
  winlink branch's TLS is the planned source (int16). Until then pass
  `have_tls = 0`: every lookup is refused, as in hs_lookup.
- Feed heard stations from every decoder (FT8/FT4/WSPR/APRS/DV/CW
  skimmer...) with `sbx_lookup_heard_call_in` / `_heard_id_in`.
- Per lookup: read the cache file (\SHACKBOX\CONFIG\, e.g. LOOKUP.BIN,
  fixed slots, `sbx_lookup_cache_find`), `sbx_lookup_check_in`; on GO
  build the path, `sbx_lookup_sent_in`, GET over HTTPS with the User-Agent,
  time out within ~5 s, `sbx_lookup_done_in(answered)`, parse, write the
  record to `sbx_lookup_cache_slot`'s slot. On SBX_LOOKUP_E_SESSION
  log in again once (`_login_path`, `_parse_session`), keep the key in
  RAM only. Show QRZ's and aprs.fi's words (`msg`, description) to the
  operator; show `sbx_lookup_aprsfi_credit()` with aprs.fi data.
- Log only `sbx_lookup_redact`'s copy of a path, if anything.
- Decide (Bruce) whether to register "ShackBox" as a QRZ agent name, and
  check RadioID's current API and terms before enabling it.

## Tests that ran (2026-12-20, WSL Ubuntu, Rust 1.97)

- `cargo test -p lookups` (debug and `--release -j1`): 54 passed, 0
  failed (paths and redaction, every service's answers including every
  prefix of each fixture, secrets never in Debug output, the cache
  record with every flipped byte refused, the rules: off/no login/no
  TLS/not heard/fresh/gap/backoff 30..3600 s/daily cap).
- `cargo clippy -p lookups --all-targets`: clean (no allow attributes).
- `cargo build -p lookups --release --target armv7a-none-eabihf`: builds.
- NOT RUN (the laptop ran out of memory; the merge step runs them):
  `cargo test -p shackbox-ffi` (the `lookup_if` unit tests and
  `abi_guard` with the new file and header), clippy of shackbox-ffi,
  the ARM build of shackbox-ffi, and `make test_lookup` (the C host
  test, about 100 checks). An earlier clippy run of shackbox-ffi found
  one warning in `lookup_if`'s test code, fixed since; that fix has not
  been re-checked.

## Not done

- Nothing was sent to any service: every fixture is hand-written from
  the published documentation; the readers are UNTESTED against real
  answers. QRZ's current spec and RadioID's API page could not be read
  (see above); their shapes must be checked before use.
- No HTTP/TLS code (by design: the firmware fetches).
- No firmware wiring, settings pages or card file (firmware/ not touched).
- HamQTH's v2 API (it recommends v2 for new programs; v1 still works)
  and its bio / recent-activity / DXCC calls; QRZ's bio and DXCC calls.
- aprs.fi messages (`what=msg`): not needed for lookups.
- No second on-card DMR ID table: the firmware's IDS.BIN already is one.
