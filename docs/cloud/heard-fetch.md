# heard-fetch: wiring "who heard my call" into the firmware

**Since rc1-04 (2026-12-26) the fetch is built** and runs in the remote task, not
the Wi-Fi task: [rc1-04-call-lookup.md](rc1-04-call-lookup.md). The rest of this
page is the first step's own record.

Branch `cloud/heard-fetch`, based on `cloud/heard-map` (master did not yet
have `crates/heardmap`, so this branch is built on the branch that added
it; the parser crate is not rebuilt here, only wired in).

`crates/heardmap` (`sbx_heard_*`, `include/shackbox_heard.h`) builds the
query ShackBox sends to wspr.live and PSKReporter and parses the answer
into map spots, with **no network code** and **only our own call** in the
query. This branch wires that into the firmware: a fetch planner driven
from the Wi-Fi task, an enable row OFF by default, a shared HTTPS-GET text
layer, the card cache's format, and a layer on the CLOCK world map.

Nothing here transmits or keys the radio (`tx_guard` is never touched): it
reads, over Wi-Fi, who already heard our own call. OFF by default.

## What was built

### Pure glue, host tested (`firmware/src/app/heard.c`, `heard.h`)

- `heard_on_of` — the SET > Function enable byte (`settings.heard`, byte
  **864**, offset verified). OFF by default: a reset and every older file
  (864 bytes or shorter) read OFF; a damaged byte never turns it on.
- The **fetch planner** (`heard_plan_*`): which source is due to query,
  paced to each site's limit (WSPR 60 s, PSKReporter's 5-minute floor),
  gated on ON + Wi-Fi + call + locator + a known time, alternating the two
  sources. It holds only the times queries were sent, so it never calls the
  library or opens a socket — `heard_run.c` reads the intervals
  (`sbx_heard_*_min_interval_s`) and builds the query.
- The card **cache format** `\SHACKBOX\CONFIG\HEARD.BIN` (`heard_cache_*`):
  magic `SBHEARD1`, a 32-byte header (version, the record size, our
  position, the "as of" time, the count), the library's `#[repr(C)]` spot
  records copied raw (little endian, as the radio and this PC are), then a
  CRC-32 (zlib's). Any single-byte change, wrong length, wrong record size,
  a count larger than the bytes hold, or a bad CRC is refused whole.
- The **drawing data** (`heard_draw_prep`, `heard_fade`): a spot to a pixel
  on the world map (via `world_map.c`'s projection) and the line from our
  position, newest first, with the same kind of age fade `world_st.h` uses
  (full to 30 min, down to a dim floor by 2 h, gone after).

### Shared HTTPS-GET text layer (`app/https_get.c`, `https_get.h`)

A thin layer every Wi-Fi fetch can share (weather, propagation, this), so
each does not spell its own HTTP: `https_get_build` (the GET request line
and headers — Host without `:443`, the port otherwise, `User-Agent:
ShackBox` and nothing personal, an optional `Accept`, `Connection: close`;
a control character refused), and reading the answer's status (via
`http_req_status`), body start and `Content-Length` (case-insensitive,
clamped, no overflow). **No socket or TLS here** — the Wi-Fi task opens the
connection (`wifi/tcp_stream.h`, secure) and moves the bytes. Kept thin and
shared so the weather/propagation/PSKReporter work does not collide with it
at the int16 merge.

### The firmware driver (`app/heard_run.c`, `heard_run.h`)

Driven from the **Wi-Fi task** (`wifi/wifi.c`, once a second): reads the
enable byte, our call (`ft8_call`), our locator (GPS, else the settings),
Wi-Fi and the time; runs the planner; builds a due query with the library's
target and `https_get_build`, paces it, and hands it to the HTTPS fetch. It
keeps the receiving stations the CLOCK map draws
(`heard_run_feed`/`heard_run_snapshot` under a brief critical section) and
a console line (`heard`). OFF by default; nothing transmits.

### UI

- **SET > Function > Heard Map** (`menu_ui.c`, `F_HEARD` after PSKReporter):
  greyed "not yet" while the fetch is a stub (`HEARD_FETCH_WIRED` 0 in
  `heard.h`: the row cannot be turned ON and a saved ON acts as OFF,
  `heard_active`); once wired, a normal toggle: ON draws the stations on
  the CLOCK map, OFF (the default) does not. The note says receive only, nothing transmits. Strings in
  `ui/lang/en.txt`, tables regenerated with `tools/lang.py gen`.
- **CLOCK map layer** (`world_ui.c`): a thin line from our position to each
  receiving station, then its marker (a pink dot apart from the station
  palette), newest first and aged out, snapshotting the Wi-Fi task's map
  and projecting/fading with the host-tested `heard_draw_prep`.
- **Simulator** (`sim/sim_main.c`): a `heard` script command feeds made-up
  spots so the layer can be screenshotted without a network.

### THE FETCH ITSELF IS A STUB (said plainly)

No firmware opens the socket to wspr.live or PSKReporter yet: WEATHER
(`app/wx.c`) reads a card cache and fetches nothing, so there was no HTTPS
fetch path to share, and `wifi/tcp_stream.h`'s TLS has never run on a radio.
So the task's plumbing is built behind a stub: `heard_run.c` runs the
planner, builds the query and paces it, then calls `heard_fetch()`, which
**returns no body** and logs once that the transport is not wired. When the
transport lands (the secure `tcp_stream` path, shared with weather and
propagation), it sends the request, reads the answer with the `https_get`
helpers, and hands the body to `sbx_heard_parse_*` →
`heard_run_feed` → the cache write. Until then nothing is fetched, nothing
is written to `HEARD.BIN`, and the only spots on the map are those fed in
(the sim, for the screenshot).

## What was tested (and the proof it fails without the change)

Host tests (gcc), run here:

- `test_heard` — **309 checks, 0 failed**. The pure parts run everywhere;
  with shackbox-modes' PC build linked (`HEARD_HOST_LIB`, `sbx_heard_due`
  present) the end-to-end path was also checked here: a query the library
  builds (only our call, upper-cased) and a sample WSPR/PSK answer it
  parses, then our cache round-trip and drawing over those spots. It covers
  the planner's gating and pacing (both-due alternation, the 5-minute PSK
  floor, a clock that steps back), the fade curve, the cache round-trip and
  **every single-byte flip, a short/long file, and a too-large count all
  refused**, and the drawing (projection, the line from us, newest-first
  order, age-out, the cap).
  - **Fails without the change**: breaking the planner's interval check
    (`return 1` instead of `>= min_s`) fails 2 of the planner checks; the
    test guards the behaviour, not a constant.
- `test_https_get` — **28 checks, 0 failed**: the request line and headers,
  a control character refused, the status/body/Content-Length reads
  (case-insensitive, clamped).
- `test_menu_nav` — **5314 checks, 0 failed** with the new `F_HEARD` row.
- `test_sd_paths.py` — **159 checks, 0 failed** with `HEARD.BIN` added.
- Strict compile: `heard.c` and `https_get.c` compile clean under
  `-Wall -Wextra -Werror`.

Simulator:

- `make sim SDL=0` **builds and links clean** (`heard.o`, `heard_run.o`,
  `https_get.o`), after excluding the opt-in online-update sources from the
  sim glob (a pre-existing breakage, see below).
- A CLOCK screenshot with made-up spots: `docs/images/heard-clock.png`
  (six receiving stations worldwide, pink lines from FN42, our position
  marked). This build environment has no FAT tools (`mkfs.fat`/`mtools`),
  so the simulator could make no card: the world map tiles are absent (the
  sea is plain and "Reading WORLD.MAP" shows), but the heard layer — the
  lines, the markers and our position — renders correctly.

Not run here (environment, not the change):

- `test_settings` and `test_sd_layout` need `mkfs.vfat` to build a card
  image; it is not installed here, so both stop at setup. The settings
  change is a single appended byte with the offset verified (864) and the
  struct still fits the file buffer (868 bytes, 888 with the header, under
  1024).
- The **ARM build** (`APP.BIN`): no `arm-none-eabi-gcc` in this
  environment, so it was not built. `heard.c`/`heard_run.c`/`https_get.c`
  are registered in `APP_SRC`; `heard.c` and `https_get.c` compile clean on
  the host, and all three compile and link in the simulator (which uses the
  same code with FreeRTOS stand-ins).
- Nothing ran on a radio.

## A pre-existing sim-build fix made along the way

The simulator globs every `app/*.c`, so it pulled in `app/update.c`,
`upd_sweep.c` and `update_cmd.c` — the online update's radio side, which the
ARM build links only with `UPDATE=1` and whose library (`sbx_upd_*`) nothing
stands in for. The sim link therefore failed on the base branch before this
work. `sim/sim.mk` now excludes the three, the same way the ARM build gates
them, so the simulator builds again (needed here for the screenshot). Noted,
not fixed in passing silently.

## What was NOT done (the remaining firmware steps)

- **The HTTPS fetch transport** (the point of the stub): drive the secure
  `tcp_stream` from the Wi-Fi task, send the request `heard_run` builds,
  read the body with the `https_get` helpers, parse with `sbx_heard_parse_*`
  and feed it in. Keep it a shared helper so weather and propagation reuse
  it. TLS is untried on a radio and the one `tcp_stream` is shared with
  Winlink (one connection at a time), so this needs care and a radio.
- **The cache runtime wiring**: write `HEARD.BIN` (the remote task, after a
  good fetch) and read it at CLOCK (via `cfg_file`, as `wx_ui.c` reads
  `WEATHER.BIN`). The format and the reader/writer are done and tested; only
  the plumbing to the card is left, which is dead until the fetch lands.
- Our own position for the parser's distance/bearing (from the grid via
  `maiden_pos`) when the fetch is wired — not needed for the stub.
- A `PSKReporter` `appcontact` — `sbx_heard_psk_query` already carries it in
  the target when a value is passed; `heard_run` passes none for now.
- The site workbench entry and the CLAUDE.md Ideas update (the laptop adds
  those at the merge; this branch does not touch `site/` or `CLAUDE.md`).
- The ARM RAM/stack/code-size measurement (no cross toolchain here). The map
  store is ~3 KB of `.bss` in `heard_run.c` (HEARD_MAX = 48 spots × 64
  bytes); `heard.c`/`https_get.c` add no static state.
