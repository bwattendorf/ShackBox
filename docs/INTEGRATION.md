# Putting the modes into the ShackBox firmware

The ShackBox firmware is our fork of va3bpf's Open705 (MIT). The source
paths, tasks and interfaces named below (`src/modes/modes.h`, `struct
dv_mode`, the `voc` task, `src/wifi/web.c` and so on) are Open705's, which
the fork keeps.

Section 0 says how the ShackBox firmware (`firmware/` in this repository)
uses the library today. Sections 1 to 6 are the reference for each mode;
section 2 is the first plan, written against Open705's `develop` branch
(read 2026-12-14), and the firmware took another route for APRS (below).
Anything offered back to Open705 itself must be agreed in an issue first
(docs/OPEN705_ISSUE.md); Open705 closes untested pull requests.

## 0. How the ShackBox firmware does it today

- **Linking.** `firmware/src/Makefile` links `libshackbox_modes.a` into
  `APP.BIN` from `SBX_MODES_LIB` (default
  `~/shackbox-modes/target/armv7a-none-eabihf/release/libshackbox_modes.a`)
  with `-Wl,--no-warn-mismatch` (see the float ABI below). The headers it
  uses are copied into `firmware/src/include/` (`shackbox_*.h`); copy a
  header again when its C interface changes. A host test (ACARS) links the
  PC build of the same library (`SBX_MODES_HOST_LIB`).
- **The pinned library.** Build the library from the commit the firmware
  build was tested with, not from the newest master. The beta.2 test build
  (2026-12-17) was built against master `0d47b04` (ACARS in; the PSK,
  satellite and newer SSTV crates not). A library built from newer master
  takes about 26 KB more RAM, which eats into the firmware's RAM margin
  (the build fails below it). Move the pin on purpose, with the firmware's full host tests and
  its RAM figure, never as a side effect.
- **One task per library state.** Each receiver runs the library from its
  own FreeRTOS task (APRS has its task, FT8 its own, and so on), the only
  task that calls into that part of the library; screens read copies.
- **Receive audio, not the discriminator.** The firmware decodes APRS from
  the shared receive audio (16 kHz, taken to 24 kHz for the modem), not
  through a `dv_mode` with an `RX_APRS` SHARC mode as section 2 planned: in
  FM the speaker's audio is the discriminator de-emphasized, and the
  modem's per-tone AGC takes the twist, so the SHARC needs no APRS mode.
  Nothing in the firmware gives `dv_aprs` to the modes' task, so APRS
  cannot transmit.
- **The shared audio feed.** Open705's receive-audio feed (`7F 00 00 kk`,
  `scope_audio_sample`) runs at 16 kHz for the web page. The firmware points
  `scope_audio_sample` at one function, `audio_sample()` in
  `firmware/src/app/main.c`, that hands each sample to the web page and to
  every receiver's own ring (a store each, nothing heavy in the radio
  task). Each user sets its bit with `radio_audio_use(RADIO_AUDIO_x, 1)`
  (`firmware/src/drivers/radio.h`) while it needs audio and clears it when
  done; the SHARC feed runs while any bit is set. Users today: WEB, FT8,
  CW, RTTY, APRS, SCOPE (MENU > AUDIO), REC, SSTV, HELL, HOME, WSPR, AUTOID
  (the scope's mode labels), PSK, NAVTEX, REPLAY and ACARS. A receiver
  that wants 12 kHz drains its ring in its own task and converts there
  (FT8 with `sbx_audio_add(12000, cb)` / `sbx_audio_feed()`, see "Audio
  feed" in section 6). FT8 receive works this way on a real IC-705.
- **The receivers' shared work area** (`shackbox_rxmode.h`): FT8, FT4,
  WSPR, the mode detector (the scope's mode labels) and, when wired, VARA,
  JT65, JT9 and Olivia receive claim one area in turn. The firmware's pages show "not
  enough memory" or pause when another holds it.
- **C ports in the firmware.** A few pages do not call the library but a
  C port of it, written from the crate and checked with the firmware's own
  host tests: the PSK page (`app/psk_dec.c`, from `crates/psk`), the SAT
  page (`apps/sat/sat_sgp4.c`, from `crates/sat`, which avoids the newer
  library's RAM above) and the SSTV page's Scottie, Robot and PD modes
  (`app/sstv_pd.c`; Martin stays with the library). The crate stays the
  reference; a change to one should be checked against the other.
- **Not wired into the firmware yet:** ARDOP, VARA, JT65, JT9, Olivia, the
  CW skimmer, WEFAX, FX.25, IL2P, the contest and emergency logic, the
  street-map file and the Wi-Fi map page. The emergency page is on a
  firmware branch, not in the beta.2 test build.

## 1. Build the library

```sh
cargo build --release -p shackbox-ffi --target armv7a-none-eabihf
# -> target/armv7a-none-eabihf/release/libshackbox_modes.a
```

`.cargo/config.toml` sets `-C target-cpu=cortex-a9`.

### The float ABI (read this)

Open705 builds C with `-mcpu=cortex-a9` and the soft-float calling
convention (`-mfloat-abi=softfp`, `src/Makefile`). Its digital modes and
vocoders use the VFP/NEON unit inside their own code (`FPU_CFLAGS`), in the
`voc` task, which calls `portTASK_USES_FLOATING_POINT()`.

Stable Rust has no softfp target: `armv7a-none-eabi` never emits FPU
instructions (every float op becomes a library call), and forcing
`+neon,+vfp3` on it crashes rustc 1.97. So the library is built hard-float
(`armv7a-none-eabihf`), and its C interface passes **no float or double by
value**. With only integers and pointers in arguments and returns, the two
conventions are the same. A test (`abi_guard`) fails if a float sneaks into
a signature or the header.

GNU ld refuses to mix objects with different `Tag_ABI_VFP_args` unless told:
add `-Wl,--no-warn-mismatch` to the link of `APP.BIN`. Check with
`arm-none-eabi-readelf -A` on the final ELF that nothing else changed.

The library uses D0 to D31 like Open705's NEON mode code, so it must run in
a task that called `portTASK_USES_FLOATING_POINT()` (the `voc` task does).

### memcpy and friends

The archive carries Rust's `compiler_builtins`, which defines `memcpy`,
`memset` and others as **weak** symbols, so Open705's own definitions win.
Link with `--gc-sections` (Open705 already does) to drop unused code; the
`.a` is large because it holds all of `core` and debug info, not because the
mode is.

## 2. Add the mode (the first plan, as a `dv_mode`)

The firmware does not do this today (see section 0): it decodes APRS from
the receive audio. This stays as the way to use the FM frequency path, for
a mode that must transmit through it.

1. Copy `crates/shackbox-ffi/c/aprs_mode.c` to `src/modes/` and
   `crates/shackbox-ffi/include/shackbox_aprs.h` to `src/include/` (or add
   the include path).
2. In `src/modes/modes.h`: `extern const struct dv_mode dv_aprs;`.
3. In `src/dsp/rx.h`: `#define RX_APRS 0x27`, and make the SHARC run
   `rx_link` for it like `RX_DSTAR .. RX_NXDN96` (check `src/dsp/main.c`
   where the receive machine is picked, and the channel filter: 12.5 kHz is
   right for 1200 baud AFSK).
4. In the ARM mode table (`app/voc_cmd.c`, `drivers/radio.c`): add APRS
   with the same rate word as the other modes (`LINK_WORD`, 24 kHz
   discriminator, 8 kHz audio).
5. In the Makefile: compile `aprs_mode.c` with the mode flags, link
   `libshackbox_modes.a`, add `-Wl,--no-warn-mismatch`.

## 3. Transmit

APRS sends whole frames on its own schedule, unlike voice, which follows
PTT. The UI queues a frame (`sbx_aprs_send_position`, `_send_message`),
then keys the transmitter while `sbx_aprs_tx_pending()` is 1. The
transmitter calls `dv_aprs.tx_start()`, then `tx_sample()` until it returns
0 (preamble, frame, tail flags all sent), then drops.

Defaults: 3000 Hz peak tone deviation (`sbx_aprs_set_deviation`), 30-flag
TXDELAY = 200 ms (`sbx_aprs_set_txdelay`). The tones go out flat (no
pre-emphasis); receivers de-emphasize, which costs the 2200 Hz tone about
5 dB. Most decoders handle that; measure on the bench and add pre-emphasis
if needed.

**Bench first:** low power into a dummy load, deviation on the service
monitor, spectrum on the SDR, and decode by a known-good TNC or Dire Wolf
before any on-air test.

## 4. Screens

- List: `sbx_aprs_station_count()` / `sbx_aprs_station_get()`, sorted by
  distance from the GPS fix (`aprs::stations::distance_bearing` has the
  math, or do it in C).
- Raw traffic and the log: `sbx_aprs_on_frame()` gives TNC2 text per frame.
- Map: see the roadmap doc's APRS maps section.

## 5. What to measure on the radio

- CPU: the PC does 120 s of discriminator in 0.066 s (about 1800x real
  time, 23 ns a sample). A 400 MHz Cortex-A9 should still be tens of times
  faster than real time; measure it with Open705's `voc_bench` approach.
- Receive: frames decoded from a live 144.390 channel versus a reference
  TNC or Dire Wolf on the same signal; the WA8LMF TNC test CD (track 2)
  resampled to 24 kHz is the standard comparison.
- Transmit: deviation, TXDELAY needed by your local digipeaters, decode by
  aprs.fi through an iGate.

## 6. The other modes

Same library, same float-ABI rule, same link flags. Each has a header in
`crates/shackbox-ffi/include/`. Unless the row says otherwise, it was tested
on a PC only; the README's tables say which run on a radio.

| Mode | Header | How it is used |
| --- | --- | --- |
| CW keyer and decoder | `shackbox_cw.h` | Call `sbx_cw_tick()` every 1 ms and drive the key line with its result (the key-line driver and the KEY jack pins are bench work, not done). Feed receive audio to `sbx_cw_rx_samples()`; the firmware's CW page takes it from the shared 16 kHz feed (section 0) in its own task. |
| WSPR transmit | `shackbox_wspr.h`, `c/wspr_mode.c` | A `dv_mode` (transmit only; receive does nothing). Start on the second `sbx_wspr_seconds_to_start()` gives, set the radio to the dial frequency (144.489 MHz on 2 m), then run `tx_sample()` until it returns 0. 3 samples per call, 162 symbols, 110.6 s. |
| AX.25 connected mode | `shackbox_ax25.h` | Shares the APRS modem: no extra radio setup. Poll `sbx_aprs_tx_pending()` as for APRS; call `sbx_ax25_tick(100)` every 100 ms; `sbx_ax25_set_extended(1)` turns on modulo-128 sequence numbers (tried with our own stations only); set `sbx_ax25_set_channel_busy()` from the squelch if you can (the modem does no carrier sense). |
| AX.25 switch (several links) | `shackbox_axsw.h` | Four connected-mode links at once on the same APRS modem (frames routed by the caller's address, transmit in turn, a fifth caller gets "busy"). Same setup as the single link (`sbx_axsw_set_call/listen/set_channel_busy`, `sbx_axsw_tick(100)`, poll `sbx_aprs_tx_pending()`); `sbx_axsw_connect()` returns the link number and every call takes it. Use it OR `shackbox_ax25.h`, not both. 17 kB of `.bss`. The BBS can use it (`sbx_bbs_use_switch`). PC-tested through the real modem with two callers and one call out. |
| Packet BBS | `shackbox_bbs.h` | Runs on the AX.25 link: set its call with `sbx_ax25_set_call()`, `sbx_bbs_enable("OWNER")`, tell it the dial frequency with `sbx_bbs_set_frequency()` whenever it changes, call `sbx_bbs_poll(100)` every 100 ms. With `sbx_bbs_use_switch(1)` (before `sbx_bbs_enable`; set the call and tick with `shackbox_axsw.h`) it serves up to four callers at once, one session each; otherwise one caller on the single link. Messages are in RAM (16, lost at power-off) until you give it an SD-card store (`sbx_bbs_set_store`). It will not answer on a frequency outside its allowed list (default 6 m and up) and sends IDs. |
| APRS digipeater | `shackbox_digi.h` | Off until `sbx_digi_enable("CALL-3", mode, max_n)`. Tell it the dial frequency with `sbx_digi_set_frequency()`; it only runs inside its allowed ranges (default 6 m and up; unknown frequency = off) and only repeats when the channel is not marked busy (`sbx_ax25_set_channel_busy`). It is fed from the APRS receive path and sends through the same modem; no extra call needed. Fill-in mode repeats WIDE1-1 only; wide mode counts WIDEn-N down up to `max_n`. Dedupe 30 s. |
| SmartBeaconing | `shackbox_smartbeacon.h` | Feed it speed and heading; it says when to beacon. |
| Logbook | `shackbox_log.h` | `sbx_log_add()` a contact; `sbx_log_is_dupe()` first to warn; write `sbx_log_header()` once and each `sbx_log_record()` to a file on the card as contacts are made; `sbx_log_load()` the file at start. `sbx_log_unique()` is the POTA count (10 for a valid activation). Time must be UTC from the radio's clock. |
| APRS map | `shackbox_map.h` | Geometry only, no drawing. `sbx_map_set_view()` for the window, `sbx_map_to_screen()` per position, `sbx_map_stations()` to get every heard station that is in view with a draw/skip flag so crowded areas stay readable; `sbx_map_pan/zoom_*` for touch. LVGL draws the tiles and symbols. |
| APRS radar | `shackbox_radar.h` | Radar view, no base map. `sbx_radar_set()` (own position, scale, window, fade and expiry ages), `sbx_radar_set_own()` on each GPS fix, `sbx_radar_items(now, min_dist, ...)` gives every heard, unexpired station in the window with x/y, bearing, distance, age, brightness (255 down to 64), symbol codes and a draw flag; `sbx_radar_rings()` the 1-2-5 range rings; `sbx_radar_hit()` for a tap; `sbx_radar_format_distance()` for labels. Great-circle based, so it is right at any range, over the date line and near the poles. The station table keeps each station's comment (40 bytes, printable ASCII: `sbx_aprs_station_comment()`), so a details panel can show it with speed, course, distance and last heard. LVGL drawing and the symbol glyphs are not done. 28 bytes of `.bss`. |
| Street map file | `shackbox_mapfile.h` | Baked map from the SD card (format `docs/MAP_FORMAT.md`; made with `tools/mapbake` from OpenStreetMap data, so the screen must say "(c) OpenStreetMap contributors"). Give it size and read callbacks over the file (FAT): `sbx_mapfile_open()` checks it (CRC over all of it; negative codes for a bad or cut file, never a crash), `sbx_mapfile_pick()` chooses the smallest file covering the GPS position, `sbx_mapfile_draw()` calls back with each visible line piece already clipped and in pixels, through the window of `sbx_map_set_view()`. 1288 bytes of `.bss`. The FAT callbacks, the LVGL drawing and the choice of colours are not done. Tested on the PC with hand-made and baked files only. |
| Wi-Fi map page | `shackbox_webmap.h`, `web/aprsmap.html`, `web/o7map.js` | `sbx_webmap_stations_json()` writes the heard stations as JSON (always complete and valid; newest first; fields in the header) for a new endpoint beside Open705's existing web handlers (`src/wifi/web.c`), e.g. `/aprs/stations.json`; serve `web/aprsmap.html` and `web/o7map.js` as they are, and the map file from the card as raw bytes at `/aprs/map.o7m` for the offline street map (the page hides the Map button if there is none). The page is plain JS on a canvas: a radar view with range rings and a map view of the baked file, glyphs of our own for car, house, digi, weather, person, bicycle and a dot for the rest, tap for details, fading by age, refresh every 5 s, no library and no outside request, so it works with the phone offline. It shows "(c) OpenStreetMap contributors" with the map. **Not done:** online map tiles (they need the phone's internet and a bundled library such as Leaflet, BSD-2-Clause), the Open705 web.c changes, which need the issue agreed first. Tested: the JSON by a parser in the tests (escapes, every buffer size), the JS reader with `node web/test/o7map.test.js` against the hand-made file and a baked one, and the page rendered in headless Chromium with mock data (radar and map, no console errors); not on a radio or a real phone. |
| WSPR receive | `shackbox_wsprrx.h` | Needs 12 kHz audio from the SSB path (the shared receive-audio feed, see "Audio feed" below). Claim the receivers' shared work area first, `sbx_rxmode_claim(SBX_RXMODE_WSPR)` (`shackbox_rxmode.h`), and release it when done. At the start of every even UTC minute call `sbx_wsprrx_start()`, push audio with `sbx_wsprrx_push()`, and at the end of the slot call `sbx_wsprrx_finish()` from a low-priority task (a second or two of CPU), then read spots with `sbx_wsprrx_spot()`. The receiver is 911 kB, in the shared work area (the area is the size of this, the largest receiver). WSPR has no CRC: show a spot only after the same message repeats, or mark it unconfirmed. |
| MarsChat receive | `shackbox_marschat.h` | Receive only. MarsChat frames come out of the WSPR receiver: after `sbx_wsprrx_finish()` (which keeps them out of the spots), give each `sbx_wsprrx_mc_frame()` to `sbx_marschat_heard()` with the slot start (UTC seconds of the day), then call `sbx_marschat_slot_end()`. Read `sbx_marschat_msg()` (newest first) and `sbx_marschat_station()` for the screen; `sbx_marschat_changes()` says when to redraw. About 3 kB of static RAM. Not thread-safe: keep the screen and the decoder task apart (a critical section around each call). `sbx_marschat_show_cyrillic(0)` for a screen without Cyrillic glyphs. See docs/MARSCHAT.md. |
| FT8 receive | `shackbox_ft8.h` | Needs 12 kHz audio from the SSB path (the shared receive-audio feed, see "Audio feed" below). Claim the receivers' shared work area first, `sbx_rxmode_claim(SBX_RXMODE_FT8)` (`shackbox_rxmode.h`); while FT8 holds it WSPR and FT4 cannot, and the other way round. At the start of every 15 s UTC slot call `sbx_ft8_start()`, push audio with `sbx_ft8_push()`, and a moment after the slot call `sbx_ft8_finish()` from a low-priority task, then read `sbx_ft8_spot()`. The receiver (750 kB: the slot's audio and its spectrogram) is in the shared work area. Decoding takes about 0.3 s a slot on a PC and was not measured on the ARM; if the reply must be ready soon after the slot ends use `sbx_ft8_finish_fast()` (one round, about a third of the work, about 70% of the decodes) and not both. Messages pass a 14-bit CRC plus LDPC, so a decode is very unlikely to be false; it finds fewer weak signals than WSJT-X. `sbx_ft8_encode()` gives the 79 symbols for transmit; `c/ft8_mode.c` is the `dv_ft8` struct (transmit only: its receive entries do nothing, because FT8 receive needs SSB audio, not the discriminator) and `c/test_ft8.c` checks a whole transmission against Open705's real `modes.h`; `sbx_ft8_set_message` / `sbx_ft8_tx_start` / `sbx_ft8_tx_sample` / `sbx_ft8_tx_stop` have the shape of `struct dv_mode`'s transmit side (3 frequency samples per call, Q15 of 4000 Hz, Gaussian-shaped). Start 0.5 s into a slot. Not bench-tested: check deviation and spectrum at low power on a dummy load first. |
| FT4 receive | `shackbox_ft4.h` | As FT8 receive with 7.5 s cycles (UTC seconds 0, 7.5, 15, ...): `sbx_rxmode_claim(SBX_RXMODE_FT4)`, then each cycle `sbx_ft4_start()`, `sbx_ft4_push()`, `sbx_ft4_finish()` (or `_fast`, one round) and `sbx_ft4_spot()`, which fills FT8's `struct sbx_ft8_spot`. 370 kB, in the shared work area. Receive only. Written from the QEX 2020 description; tested on synthesised signals only (about -13 dB in 2500 Hz for 3 decodes in 4), never on a real FT4 signal. A cycle's decode cost about 0.4-0.5 of an FT8 slot's on a PC; not measured on the ARM. |
| JT65 receive and transmit samples | `shackbox_jt65.h` | Receive: 12 kHz audio from the SSB path (the shared receive-audio feed, see "Audio feed" below). Claim the shared work area, `sbx_rxmode_claim(SBX_RXMODE_JT65)` (the receiver is about 900 kB, under WSPR's 911 kB, so the area does not grow). At each UTC minute `sbx_jt65_start(submode, fmin, fmax)`, push audio with `sbx_jt65_push()`, after 52 s `sbx_jt65_finish()` from a low-priority task (0.1 to 1.5 s a minute on a PC; NOT measured on the ARM; `sbx_jt65_set_trials()` trades time for weak signals), then `sbx_jt65_decode()`; the decodes stay readable after release. No CRC: a decode is accepted only when the signal carries every tone of the codeword. Transmit: `sbx_jt65_encode()` gives the 126 tone numbers, `sbx_jt65_tx_start()` / `sbx_jt65_tx_next()` the 24 kHz frequency samples (Q15 of 4000 Hz; JT65 is plain FSK, no shaping), `sbx_jt65_audio_*` audio. Start 1 s into a minute (`sbx_jt65_seconds_to_start()`). Outside the work area JT65 keeps only the last minute's decodes (580 B `.bss` on the ARM) and the transmitters (296 B `.data`); a program that only sends links the transmitters alone. Nothing keys: a transmit hook must go through the transmit switch, power cap and watchdog, and has not been bench-checked. |
| JT9 receive and transmit samples | `shackbox_jt9.h` | As JT65 above, with `SBX_RXMODE_JT9` (receiver 821 kB, under WSPR's) and `sbx_jt9_*`: `start(fmin, fmax)` searches a 1778 Hz window, `finish()` after 55 s (about 0.1-0.2 s a minute on a PC; NOT measured on the ARM), `decode()`. Same messages as JT65 (`sbx_jt65_check()`), 85 tone numbers from `sbx_jt9_encode()`, 24 kHz frequency samples from `sbx_jt9_tx_*` (Q15 of 4000 Hz, plain FSK), audio from `sbx_jt9_audio_*`. Outside the work area: decodes 516 B `.bss`, transmitters 208 B `.data` (ARM). Nothing keys; a transmit hook must go through the transmit switch, power cap and watchdog. |
| VARA HF monitor | `shackbox_vara_rx.h` | Receive only: nothing in it can transmit or connect. Needs 12 kHz audio from the SSB path (as WSPR and FT8 receive), upper sideband, the VARA signal centred on 1500 Hz. Claim the shared work area, `sbx_rxmode_claim(SBX_RXMODE_VARA)`, call `sbx_vara_rx_start()`, then `sbx_vara_rx_seeds_load()` with the seeds file from the SD card if there is one. Push audio with `sbx_vara_rx_push()` (detection only, cheap); from a low-priority task call `sbx_vara_rx_work(budget)` (a few hundred units at a time) and read `sbx_vara_rx_next_event()`: bursts (detect only), decoded frames (level, callsign, text, bytes), and once `SBX_VARA_EV_SEEDS` arrives, save `sbx_vara_rx_seeds_save()` (18 bytes) to the SD card so the seed search runs once. `sbx_vara_rx_status()` gives the search's progress for the screen. 235 kB in the shared work area. The seed search's time on the ARM is not measured (guessed at minutes). Decodes 500 Hz tone-shift levels 1-3 and the callsign frame only; see docs/VARA_RX.md. |
| FT8 contacts | `shackbox_ft8q.h` | Once per slot: `sbx_ft8q_hear()` for each decoded message, then `sbx_ft8q_next_tx()` and hand the text to `sbx_ft8_set_message()`. `sbx_ft8q_log_done()` logs a finished contact (date, time, frequency from the radio) as FT8 through `shackbox_log.h`. Choosing whom to answer and the even/odd transmit slot is up to the screen code. |
| RTTY | `shackbox_rtty.h` | Receive needs SSB audio (8, 12, 24 or 48 kHz) from the audio tap (the shared receive-audio feed, see "Audio feed" below): `sbx_rtty_rx_init()`, then `sbx_rtty_rx_push()` and `sbx_rtty_rx_read()` for ASCII. Transmit: `sbx_rtty_tx_config()`, `sbx_rtty_tx_send()`, then `sbx_rtty_tx_start/sample/stop` have the shape of `struct dv_mode`'s transmit side (3 frequency samples per call, Q15 of 4000 Hz; ends when the queue is sent unless `sbx_rtty_tx_keep_open(1)`). `c/rtty_mode.c` is `dv_rtty` (transmit only) and `c/test_rtty.c` runs text through it and back. About 0.7 kB of static data (`.data`, because the decoder holder starts non-zero). Not bench-tested: check tone frequencies, deviation and spectrum at low power on a dummy load first. |
| Hell | `shackbox_hell.h` | Receive needs SSB audio (8, 12, 24 or 48 kHz) from the audio tap (the shared receive-audio feed, see "Audio feed" below): `sbx_hell_rx_init()`, `sbx_hell_rx_push()`, then `sbx_hell_rx_read()` gives columns of 7 grey pixels (top first) for a scrolling picture; the screen must offer `sbx_hell_rx_slip()` because the signal does not say where a column starts. Transmit makes 24 kHz audio (`sbx_hell_tx_send/start/audio`): Open705's transmit path takes frequency, so there is no `dv_mode`; it needs an SSB audio transmit path. About 0.4 kB of static data. Not bench-tested. |
| Hell, full resolution | `shackbox_hellt.h` | Receive only, SSB audio from the audio tap: `sbx_hellt_rx_init()`, `sbx_hellt_rx_push()`, `sbx_hellt_rx_read()` gives columns of 14 slots (the real-signal format, 245 slots a second); the screen must offer `sbx_hellt_rx_slip()` (14 slips). Tested on a synthesiser only; a real recording showed shapes but was not read as text. |
| FM Hell | `shackbox_fmhell.h` | A real two-way `dv_mode` (`dv_fmhell` in `c/fmhell_mode.c`): `rx_samples` takes the FM discriminator, `tx_sample` gives 3 frequency samples. `sbx_fmhell_rx_read()` gives columns of 7 grey pixels; the screen must offer `sbx_fmhell_rx_slip()`; pass the radio's squelch to `sbx_fmhell_rx_allow()`. The default shift (245 Hz) is that of IZ8BLY's FSK-Hell, ink low there (`sbx_fmhell_tx_polarity`, receiver `reverse`); it is not the MSK "FM-Hell". Both ends must agree. About 0.3 kB of static data. PC-tested only; deviation and spectrum need the bench. |
| Audio feed | `shackbox_audio.h` | Receive audio fan-out. How the ShackBox firmware does it (firmware/src/app/main.c `audio_sample`, drivers/radio.c `radio_audio_use`): `scope_audio_sample` points at one C function that passes each 16 kHz sample to the web page and to every decoder's own ring (cheap: a store each); each user sets its `RADIO_AUDIO_*` bit while it needs audio, and the SHARC feed runs while any bit is set. A decoder that wants 12 kHz drains its ring in its own task and converts there with `sbx_audio_add(12000, cb)` / `sbx_audio_feed()` (FT8 does this, app/ft8_rx.c), so nothing heavy runs in the sample path. FT8 receive works this way on a real IC-705. The library API itself: `sbx_audio_set_rate()` says what the feed is (8, 9.6, 12, 16, 24 or 48 kHz; it drops consumers), `sbx_audio_add(out_hz, cb)` registers a decoder (up to 4) that gets blocks of 64 samples at its own rate (windowed-sinc conversion, 64 taps, aliases more than 40 dB down in the tests). The callback is `void cb(const int16_t *, int)`: `sbx_detect_push` returns int and `sbx_ft8_push` takes `uint32_t`, so those need a one-line wrapper. About 9.9 kB of `.bss`. PC-tested with the detector reading CW through a 16 kHz feed; the feed's own level, squelch and AGC behaviour on a radio are unknown. |
| SSTV (Martin M1/M2) | `shackbox_sstv.h` | Receive: register `sbx_sstv_rx_set(start, line, end)` and feed 12 kHz audio from the audio feed (`sbx_audio_add(12000, ...)` with a one-line wrapper for `sbx_sstv_rx_push`); a callback per line gives 320 RGB pixels, so the screen or SD writer can draw it as it comes. Needs about 50 ms of audio after the last line to finish it. Reads clean in tests, tuning off by up to 60 Hz and a sample clock 0.4% off; lines stay in step down to about 20 dB signal-to-noise in 3 kHz, below that the VIS is missed. Transmit (`sbx_sstv_tx_start/read`, the picture pulled by a callback) is an AUDIO mode: it needs an audio transmit path, which Open705 (and so the ShackBox firmware) does not have. 13 kB `.bss`. Martin's format is from memory of the published descriptions; Scottie S1/S2/DX, Robot 36/72 and PD90/120/180 (mode codes 3..10, timings from the Dayton paper) are in the same decoder, with `sbx_sstv_width()` / `sbx_sstv_height()` for the picture size (up to 640 x 496). **Receive starts with only Martin M1/M2 enabled**: call `sbx_sstv_rx_modes()` to allow the others. Not checked against another SSTV program or a real recording. |
| ARDOP ARQ | `shackbox_ardop.h` | One ARQ session (as Winlink uses): `sbx_ardop_init(mycall, bandwidth, forced)`, then `sbx_ardop_connect()` or wait to be called; `sbx_ardop_send()`/`sbx_ardop_read()` carry the data and `sbx_ardop_event()`/`sbx_ardop_state()` say what happened. Receive: 12 kHz SSB audio, centred on 1500 Hz, into `sbx_ardop_rx_push()` with a millisecond clock (from the audio feed, `sbx_audio_add(12000, ...)` with a wrapper; it needs the receiver's audio with any squelch open, and no AGC pumping if that can be helped). Transmit is an AUDIO mode and half duplex: call `sbx_ardop_tx_poll(now)` every 10 to 50 ms; when it returns 1, key the transmitter (PTT), send the 12 kHz samples from `sbx_ardop_tx_audio()` through an SSB audio transmit path, unkey, and call `sbx_ardop_tx_done(now)`. The firmware has neither the audio transmit path nor this keying yet, so transmit stays locked. Timing matters: ARDOP stations expect the answer within about a second of a frame ending, so key-up and audio latency must be short and known (the ARQ repeats every 1.5 to 2.4 s). The session should also be refused or stopped outside the bands and powers the operator allows, and the station must send its own ID (ARDOP's ID frame is not sent automatically here). About 38 kB `.bss` plus 2.6 kB initialised data; stack about 4.5 kB at most (from the ARM frame sizes, not measured on the radio). CPU on a PC (i5-1035G4): the receiver uses about 0.05 to 0.14% of real time and the modulator about 0.3% of a frame's length for 8-carrier frames; on a 384 MHz Cortex-A9 that is estimated (not measured) at roughly 2 to 10% and up to about 20% while sending 2000 Hz frames. Tested on the PC against itself and against ardopcf 1.0.4.1.3 (frames byte for byte, every frame type decoded both ways, live ARQ sessions both ways); never against ARDOP_Win, Winlink or a station on the air. No 600 baud FM frames. |
| Mode detector | `shackbox_detect.h` | Needs 12 kHz SSB audio (the shared receive-audio feed, see "Audio feed" below). `sbx_detect_push()` returns 1 every six seconds; `sbx_detect_result()` gives the mode code (noise, carrier, CW, RTTY, AFSK 1200, Hell, FT8, unknown, PSK31, WSPR, PSK63, SSTV), a confidence, the frequency and, for RTTY and AFSK, the tone spacing. For the screen to OFFER a switch: it must never change mode or transmit on its own. Its 262 kB live in the receivers' shared work area (`shackbox_rxmode.h`): claim `SBX_RXMODE_DETECT` before pushing (push takes nothing otherwise), release it when FT8, FT4, WSPR or VARA is wanted; the last answer is kept across a release. Tried on real audio only in a small survey (an ignored test: CW, RTTY, PSK31, Hell and WSPR samples); otherwise synthetic signals. In the firmware it drives the scope's mode labels (`app/autoid_rx.c`). |
| Antenna SWR sweep | `shackbox_antenna.h` | Logic only: the transmit hook, the power setting and the scope plot are Open705-side work that needs the maintainers' agreement (docs/OPEN705_ISSUE.md, second draft). |
| PSK31/63/125 | `shackbox_psk.h` | Receive: `sbx_psk_rx_init()` (mode, rate 8 to 48 kHz, centre), `sbx_psk_rx_push()` SSB audio, `sbx_psk_rx_read()` text; AFC, squelch and quality readouts. Transmit is AUDIO only (`sbx_psk_tx_*`): it keys nothing and needs an SSB audio transmit path. The firmware's PSK page uses a C port of this receiver (section 0). |
| NAVTEX | `shackbox_navtex.h` | Receive only: radio in USB 1 kHz below 518, 490 or 4209.5 kHz; `sbx_navtex_rx_init()`, `sbx_navtex_rx_push()` (8, 12 or 16 kHz), `sbx_navtex_rx_read()` live text, `sbx_navtex_msg_take()` each finished message with its header. Used by the firmware's NAVTEX page. Synthetic audio only. |
| ACARS | `shackbox_acars.h` | Receive only: AM receive audio at 12 kHz into `sbx_acars_push()`, decoded messages from `sbx_acars_take()`; `bcs_ok = 0` must be shown as failed, and positions are unconfirmed (show the raw text). Used by the firmware's ACARS page. Read a real public-domain recording on the PC. |
| Satellites | `shackbox_sat.h` | Receive side only, nothing tunes or keys: `sbx_sat_load()` the card file's text, `sbx_sat_set_observer()` from GPS, then `sbx_sat_look()`, `sbx_sat_rx_freq()` (Doppler), `sbx_sat_passes()`, `sbx_sat_track()` and `sbx_sat_sky_xy()` for the sky plot. Times in Unix ms, angles in centidegrees. 32 satellites, about 25 kB static. The firmware's SAT page uses a C port (section 0). See docs/SATELLITES.md. |
| Olivia | `shackbox_olivia.h` | Receive: claim the shared work area, `sbx_rxmode_claim(SBX_RXMODE_OLIVIA)` (the receiver, 74 kB, is made there; each claim gives a new one), `sbx_olivia_rx_init()`, 12 kHz audio into `sbx_olivia_rx_push()`, text from `sbx_olivia_rx_read()`, and `sbx_rxmode_release(SBX_RXMODE_OLIVIA)` when the page closes; while Olivia does not hold the area the rx calls do nothing (`rx_init` -1), so it cannot receive while FT8, WSPR or another big receiver holds it. Transmit needs no claim: audio (`sbx_olivia_tx_audio()`) or, configured at 24000, the transmitter's frequency (`sbx_olivia_tx_freq()`, Q15 of 4000 Hz, tones gliding into each other: our own waveform, read by our receiver only, not bench tested). The transmitter is its own static (about 400 B), so a firmware that only sends links none of the receiver. Not checked against any other Olivia program. |
| CW skimmer | `shackbox_skim.h` | Receive only: `sbx_skim_start(12000)`, `sbx_skim_samples()`, spots from `sbx_skim_spot()` (audio offset, call, WPM, SNR) and per-channel text for a screen. 65 kB `.bss`. |
| WEFAX | `shackbox_wefax.h` | Receive: radio in USB 1.9 kHz below the listed frequency, 12 kHz audio into `sbx_wefax_rx_push()`; callbacks for start, each line and the end (`sbx_wefax_rx_set()`); the line rate must be set (`sbx_wefax_rx_set_lpm()`), the signal does not carry it. About 60 kB. Transmit: `sbx_wefax_tx_start()` then `sbx_wefax_tx_read()` (audio) or, started at 24000, `sbx_wefax_tx_read_freq()` (the transmitter's frequency, Q15 of 4000 Hz; not bench tested). No real fax recording decoded yet. |
| FX.25, IL2P | `shackbox_fx25.h`, `shackbox_il2p.h` | Encoders give bytes; receivers take bits (`sbx_fx25_rx_bit()` reads plain AX.25 and FX.25 from the same bits). Both need a raw-byte transmit mode (no bit stuffing; IL2P also no NRZI), which the APRS modulator does not have, so nothing sends them yet. |
| Contest and Field Day | `shackbox_contest.h` | One 500-contact log (about 60 kB): `sbx_contest_define()` the rules or `sbx_contest_field_day()`, `sbx_contest_check()` while typing (dupe, new multiplier), `sbx_contest_add()`, score, rates, `sbx_contest_merge_*` for other stations' contacts, Field Day bonuses (`sbx_fd_*`), Cabrillo text. Not saved by itself: write Cabrillo or ADIF to the card. No network code. |
| Emergency mode | `shackbox_emergency.h` | `sbx_emg_key()` with each press and release of the chosen key and `sbx_emg_tick()`; the confirm screen's state from `sbx_emg_state()`; the net list from the card (`sbx_emg_nets_load()`), the net log (`sbx_emg_log_*`, ADIF and text), the battery estimate (`sbx_emg_batt_*`) and ICS-213 text. Nothing in it can turn transmit on. See docs/EMERGENCY.md. |

### Rules the code enforces, and ones it cannot

Enforced: nothing is sent by the WSPR modulator until `tx_start()`; the BBS
refuses outside its band list and with an unknown frequency; the antenna sweep
refuses outside the bands you give it, limits carrier time and stops on a
missing antenna.

Not enforced, and your job before anything goes on the air: the
dummy-load bench check (power, deviation, spectrum), the rules for your
licence and country (the BBS band list was **not** checked against the rule
text; read Part 97 or your national equivalent before adding HF), and a
check that the radio is on the right frequency and mode for what you are
about to send.

## Memory

Measured on 2026-12-15 (before the receivers shared one work area, and
before the crates added since: PSK, satellites, more SSTV modes, contest,
emergency, FX.25/IL2P, Olivia, skimmer, WEFAX, JT65/JT9) from `libshackbox_modes.a` built for `armv7a-none-eabihf`
(release), with `llvm-size` and `llvm-nm`. These are the sizes of the whole
archive before the linker drops what is never called, so a real image is
smaller in code. Statics only; stack use was not measured.

| What | Size | Where |
|---|---|---|
| Code, all crates | about 680 kB | flash |
| Initialised statics (`.data`) | about 41 kB | flash and RAM |
| Zero-initialised statics (`.bss`) | about 1.96 MB | RAM only |
| of which WSPR receiver | 911 kB | RAM only |
| of which FT8 receiver (audio and spectrogram) | 750 kB | RAM only |
| of which mode detector (six seconds of audio and transforms) | 262 kB, inside the receivers' shared work area since branch scope-autoid (no RAM of its own) | RAM only |
| of which logbook (256 contacts) | 35 kB | RAM only |

The two receivers are by far the biggest. They now share one work area
(`shackbox_rxmode.h`), claimed by one receiver at a time, so their sizes no
longer add up; the area is the size of the largest (WSPR, 911 kB).

Its users (2026-12-18, ARM sizes from `llvm-nm`/`nm` on the archive): FT8,
FT4, WSPR, the VARA monitor, the mode detector, JT65, JT9 and Olivia
receive (`SBX_RXMODE_OLIVIA`, 74 kB; until branch lib-ram-modes a 74,128 B
static of its own in `.data`). The area itself is 910,520 B. A mode's
transmitter is never in the area and needs no claim: the Olivia, JT65 and
JT9 transmitters are separate statics of 396, 296 and 208 B, and the last
JT65/JT9 decodes 580 and 516 B, so a page that only sends links no
receiver. `make -C crates/shackbox-ffi/c test_tx_only_size` checks that:
it links a send-only program with `--gc-sections`, as the firmware links,
and fails on any static of 4 kB or more. What a mode still adds is its
code, which on the radio is RAM too (APP.BIN runs from RAM): about 19 kB
for JT65, 12.6 kB for JT9 and 10.7 kB for Olivia (archive, opt-level
"s", before the linker drops unused functions).

### State in memory the page lends (work areas)

A static costs its RAM for as long as the firmware runs, page open or not.
Four modules can keep their big state in memory the caller lends
instead (`crates/shackbox-ffi/src/work.rs`): the page takes it from the
heap when it opens and gives it back when it closes. A firmware that calls
only these functions links none of the module's static state; the old
functions stay and keep working on the static.

| Module | Size from | Make, use, give back | Bytes (ARM) |
|---|---|---|---|
| SSTV receive | `sbx_sstv_rxw_size(modes)` | `sbx_sstv_rxw_init(mem, len, modes)`, then `sbx_sstv_rxw_set/reset/busy/push/modes(mem, ...)`, `sbx_sstv_rxw_done(mem)` | 14143 for Martin, Scottie S1/S2, Robot 36/72; 31103 with Scottie DX or PD |
| Emergency | `sbx_emg_work_size()` | `sbx_emg_work_init(mem, len)`, then the `*_in(work, ...)` net list, log and ICS-213 functions, `sbx_emg_work_done(work)` | 12627 |
| Contest and Field Day | `sbx_contest_work_size()` | `sbx_contest_work_init(mem, len)`, then the `*_in(work, ...)` functions, `sbx_contest_work_done(work)` | 63875 |
| Field Day network log | `sbx_fdnet_work_size()` | `sbx_fdnet_work_init(mem, len)`, `sbx_fdnet_init_in(work, node)`, then the `*_in(work, ...)` functions, `sbx_fdnet_work_done(work)` | 42139 |

`init` returns 0, -1 for a NULL `mem`, -2 when `len` is under the size
(nothing is written then); the memory may have any alignment. A `work`
that `init` did not make (or after `done`) is refused: the int functions
return -9 (`SBX_EMG_BAD_WORK`, `SBX_CONTEST_BAD_WORK`, `SBX_FDNET_BAD_WORK`;
but `sbx_fdnet_entry_in` returns 0, "no entry", so a loop over the
entries ends), the unsigned ones 0, the void ones do nothing. The states are made in place, never on the
caller's stack (tests/state_stack.rs makes all three from a 16 kB stack).
On the ARM (2026-12-17): `sbx_sstv_rxw_size` 14143 B (the small
receiver) or 31103 B, `sbx_emg_work_size` 12627 B, `sbx_contest_work_size`
63875 B. The statics they replace: SSTV receiver 31096 B (transmitter
4064 B, a separate static linked only by a program that transmits),
emergency 12620 B, contest 63872 B.

Keep large state all-zero at start. A static that has any non-zero initial
byte goes to `.data` and adds its whole size to the firmware image; the FT8
receiver was once 398 kB of flash because the transmit modulator (which
starts "finished") shared its static. They are separate statics now
(`RX` and `TX` in `ft8_if.rs`). After changing a static, re-run:

    cargo build --release -p shackbox-ffi --target armv7a-none-eabihf
    llvm-size target/armv7a-none-eabihf/release/libshackbox_modes.a
    llvm-nm --size-sort --print-size -S target/armv7a-none-eabihf/release/libshackbox_modes.a | grep -E " [dD] "
