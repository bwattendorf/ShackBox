# Control dashboard (web page)

Branch `cloud/dashboard`, off `bench-1223`. A browser control dashboard for
ShackBox over Wi-Fi, built only on the radio's **existing** web/console
protocol (firmware/src/wifi/web.c). PC-testable; nothing in firmware/,
site/ or CLAUDE.md was changed, and nothing keys the radio.

This is the "Full control dashboard over Wi-Fi and USB" idea on the
workbench list (the Wi-Fi half). Our own layout and code; no other product
copied.

## Files

- `web/dashboard.html` — the page. One `<style>` block (no external CSS),
  one `<script src="dashboard.js">` (no inline script, no CDN). It carries a
  `Content-Security-Policy` meta of `script-src 'self'` (and `connect-src
  'self'`), so it runs under the same no-inline-script rule as the radio's
  own pages.
- `web/dashboard.js` — the client. Its pure parsing/formatting is exported
  for the Node test; the DOM and network wiring runs only in a browser.
- `web/test/dashboard_mock.js` — a small stand-in for the radio's web
  console (the four endpoints and the exact "smeter" line), for the test.
- `web/test/dashboard.test.js` — `node web/test/dashboard.test.js`.

## How it talks to the radio

The page is meant to be served from the radio's own web server (same
origin), like `web_page.html`. It uses only endpoints that already exist in
firmware/src/wifi/web.c, so no firmware change is needed:

- `POST /login` — the console password; the cookie authorises the rest.
- `GET /stream` — an `EventSource`. `event: hello` gives the browser id and
  token; `event: led` gives the front-panel LEDs `RX TX CHARGE STEREO`; the
  plain `data:` events are the console's text output (un-escaped on the
  page, as web.c escapes `%` and control bytes).
- `POST /type?s=B&t=T` — a console command (the page sends `smeter`).
- `POST /ui?s=B&t=T` — a control line: `dial NAME N` or `key NAME`
  (app/ui_cmd.c `ui_remote_input`).

### Where the shown values come from

All of frequency, mode, band, S-meter, preamp, passband and FPGA come from
the **one line** the `smeter` console command prints (app/ui_cmd.c
`cmd_smeter`):

```
field 079, S 5, -12 dB over S9; band 3, preamp 1, 14074000 Hz; mode 1, passband 2400 Hz, stock's FPGA
```

The page runs `smeter` about every 0.7 s and parses that line. Mode numbers
map to names with the firmware's `mode_names[]` order (drivers/radio.h); the
band name is worked out from the frequency with the band-key ranges
(app/radio_ui.c `keys[]`).

The **TX state** is read only from the `led` event (bit 1). There are no
transmit controls on the page — it shows whether the radio is transmitting,
and nothing more.

## What the page shows and does

- Frequency (big), mode, band, passband, FPGA.
- S-meter: a bar and the S value + dB over S9.
- TX / RX / CHARGE / STEREO state lamps (state only).
- Signal scope: a strip chart of the S-meter (dB over S9) over time — see
  the note below.
- Tuning: MAIN dial − / + with a 1 / 10 / 100-step choice; MULTI, PBT and
  AF/SQL dial − / +. These send `dial NAME N`, which is real.
- Keys: the radio's hardware keys as buttons (MENU, FUNCTION, M.SCOPE,
  QUICK, EXIT, AUTO TUNE, SPEECH, SCAN, CALL, VOX, RIT/ΔTX, XFC, MPAD),
  each `key NAME` (drivers/keys.c names; `_` for a space).
- A small console view of the raw output.

## Tested

`node web/test/dashboard.test.js` (PASS):

- The pure functions against the exact `smeter` line and `led` event text:
  field/S/dB/band/preamp/Hz/mode/passband/FPGA; the "no S-meter (receiver
  not up)" case; the latest line winning; mode names; band-from-frequency;
  the dot-grouped frequency format; LED parsing (incl. rejects); the console
  un-escaping; the S-meter scale (clamped) and S-label; the scope ring.
- The whole client protocol against the mock radio: log in, open the event
  stream, read `hello`, read the first `led`, run `smeter` and parse the
  reply off the stream, turn MAIN and watch the frequency move, press a key
  and see it arrive, and watch the TX LED's state change.

Also checked in headless Chromium (not committed): the page loads under its
CSP with no console errors, connects to the mock, shows the frequency/mode/
band/TX state, highlights the current band, builds the key buttons, and
MAIN + moves the mock's frequency.

## Not done / limitations (for the laptop or a later firmware task)

- **Band-jump buttons.** The existing Wi-Fi console has no set-frequency or
  set-band command; on the radio, band selection is a touch on the (layout-
  dependent) MHz digits that opens the BAND popup. So the dashboard's band
  row is **read-only** (it shows and highlights the current band). To make
  real band buttons, a firmware task could add a small console command such
  as `band <name>` / `freq <Hz>` (or expose the BAND-popup F-INP over the
  console); the page would then send it the same way it sends `dial`/`key`.
  Until then, use MAIN tuning or the radio's BAND popup.
- **The scope is signal-strength over time, not the band spectrum.** The
  real band scope is only in the radio's screen pixels (the `/screen` tile
  mirror), not available as structured data over the existing protocol. The
  dashboard plots the S-meter (dB over S9) it already reads, as a strip
  chart. A true spectrum scope on this page would need either the tile
  mirror decoded here (the format is in web.c `encode_tile`) or a firmware
  endpoint that streams scope levels — both are future work.
- **Serving / origin.** The page assumes same-origin with the radio (how
  `web_page.html` is served). Served from `site/` it would be cross-origin
  to the radio, which the server's `guarded()` checks and the SameSite login
  cookie would block; a firmware task would embed it like the other radio
  pages, or it is served behind a same-origin proxy. Not changed here.
- **USB / Web Serial** (the "and USB" half of the idea) is not built; this
  branch is the Wi-Fi web page only.

## Provenance

No third-party source or spec was read or copied. The protocol was learned
by reading ShackBox's own firmware (firmware/src/wifi, app/ui_cmd.c,
drivers/keys.c, drivers/radio.h) read-only. No vendor names, no GPL/LGPL/
AGPL code. No real call signs or personal data (none are used).

## cloud-rest (2026-12-24)

The console command is built: "band NAME|FREQ" (app/band_cmd.c,
tests/test_band_cmd.c) tunes a band key or a frequency, refused while
transmitting, never Transmit or the power; every console link needs its
password or login. The dashboard's band row is buttons sending it
(web/test/dashboard.test.js passes). Not on a radio.
