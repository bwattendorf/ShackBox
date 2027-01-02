# Library notes, 2026-12-14 to 2026-12-16

Moved word for word from CLAUDE.md. Test results are as measured then. "Not
done" lines about screens, audio taps and firmware hooks are out of date:
look in firmware/src/app and firmware/docs for what is built.

## Where things stand

Done (phase 1 start), PC-tested only:
- `crates/aprs`: AFSK 1200 modem, HDLC, AX.25, APRS parsing (matches
  aprslib), station table. `cargo test --workspace --release` passes.
- `crates/shackbox-ffi`: C interface, `dv_aprs`, host C test against
  Open705's real `modes.h` (passes). Builds for `armv7a-none-eabihf`.
- `crates/cw`: Morse table, text keyer (WPM, Farnsworth, weight,
  prosigns), adaptive decoder (Goertzel at the pitch, noise and tone level
  tracking, dot/dah clusters, character-gap median). Passes clean,
  Farnsworth, speed-change, hand-sent and moderate-noise tests. Decoder
  has an SNR squelch (noise alone prints nothing; it used to print about 100
  junk characters per 30 s), a filter centred on the exact pitch, a
  dot-length averaging window and gaps kept in dots. Measured on synthetic
  audio (tone 2000, white noise, 20 WPM): about 0.4% of characters wrong at
  11 dB in 250 Hz, 4% at 9 dB, 25% at 7 dB, and below about 5 dB it prints
  little instead of garbage. Short dropouts inside a mark are merged. Tried and rejected: a longer
  averaging window (dot/2, dot/1.5, dot/1.2 instead of dot/3): dot/2 cut errors at 9 dB from
  4.0% to 1.2% but doubled them at 7 dB (25% to 52%) and broke the hand-sent
  test, wider was worse everywhere (short elements lose their timing). Not tried:
  real-radio audio (AGC, QSB, fading), a true matched filter with its own
  timing recovery. C interface done
  (`sbx_cw_*`, `include/shackbox_cw.h`): keyer ticked at 1 ms, decoder fed
  8 kHz audio. The key-line driver is not (needs the KEY jack bench work).
- `crates/wspr`: type 1 message packing, FEC, interleave, 162 symbols
  (matches a published known answer), frequency modulator for the 24 kHz
  transmit path, start-time helper. C interface and `dv_wspr` done
  (`sbx_wspr_*`, transmit only); host C test passes. Receive back end done in
  `wspr::decode` (Fano sequential decoder from soft symbols; tested with
  simulated noncoherent 4-FSK: decodes at about -29 dB in 2500 Hz with
  perfect timing, never returned a wrong message in testing, noise alone
  decoded 0 of 60; no CRC in WSPR so callers must require a repeat). Front end done
  in `wspr::rx` (12 kHz audio streams through a mixer, FIR decimator and
  FFT spectrogram; sync-pattern search; no audio is stored). C interface
  `shackbox_wsprrx.h`. On synthetic white noise the whole chain decodes
  10 of 10 at -27 dB in 2500 Hz, 6 of 10 at -28, 2 of 10 at -29, several
  signals at once, band edges and starts from 0 to 7.6 s; the SNR
  estimate is within about 1.5 dB; noise alone decodes nothing. Uses about
  946 KB of static RAM (check that fits in the firmware). Not handled: drift
  during the two minutes, signals closer than about 3 Hz, real receiver
  audio. Not done: the audio tap it needs in the firmware, the firmware transmit hook, 2 m frequency/T-R handling.
- `crates/ft8`: FT8 message packing (standard, free text, hashed calls shown
  as `<...>`; other types reported unsupported), CRC-14, LDPC encode and
  belief-propagation decode, and `ft8::rx` (streaming 12 kHz audio into a
  quarter-symbol spectrogram, Costas sync search, soft bits, decode). Tested
  on synthetic audio (single, offset, weak, four at once, noise alone). On
  ft8_lib's real recordings (run in place, `#[ignore]`d `real_audio` test)
  it decodes 85% (299 of 353) of what WSJT-X reported, plus 21 messages it
  did not (all passed the CRC and read as real QSOs, several matching
  neighbouring recordings). It makes up to three rounds: each decoded signal
  is refined against the audio and subtracted from it (one fitted amplitude
  and phase per symbol), the spectrogram is rebuilt, and the search runs
  again. That took it from 69% (one round) to 85%; blanking spectrogram cells
  instead gave only 72%, and a Hann window was far worse (46%). By WSJT-X's
  own SNR: 97 of 99 at 0 dB and above, 119 of 132 from -9 to -1, 52 of 68
  from -15 to -10, 31 of 54 at -16 and below. The belief-propagation decoder
  is normalised min-sum (same decodes as sum-product on the recordings, and
  it does not depend on the soft bits being scaled just right). About 0.3 s
  a slot on the PC; NOT measured on the ARM (the Cortex-A9 will be several
  times slower: use `sbx_ft8_finish_fast`, one round, when a reply is
  due soon after the slot ends). Needs about 750 KB of RAM. Not done: a
  slot-by-slot decode while the slot is still running, a-priori decoding,
  multi-symbol detection. Signals starting up to 2.3 s early are searched for. C interface done (`sbx_ft8_*`,
  `include/shackbox_ft8.h`: receive, plus message to 79 symbols). Transmit
  modulator done (`ft8::modulator`, Gaussian-shaped frequency samples for
  Open705's 24 kHz path, `sbx_ft8_tx_*`; synthesised and decoded back by our
  own receiver). Not done: the audio tap, slot timing from the radio clock,
  the firmware transmit hook, any bench check of deviation and spectrum.
  `ft8::qso` is the contact sequencer (CQ, grid, report, R+report, RR73, 73;
  retries, gives up after 5 sends, ignores other stations; two sequencers
  tested against each other with every message passed through the real
  packing and each of the first seven lost in turn). C interface
  `shackbox_ft8q.h`, with `sbx_ft8q_log_done` putting the finished contact
  in the logbook as FT8. Not done: choosing whom to answer, even/odd slot
  choice, the FT8 screen.
- `crates/antenna`, `crates/ascope`, `crates/nmea`: removed as duplicates; the
  firmware has its own (`sweep_tx.c`/`swr_ui.c`, `af_scope.c`, `drivers/gps.c`).
- `crates/ax25link`: AX.25 v2.0 connected mode for one link (SABM/UA/DISC/DM,
  windowed I frames, RR/RNR/REJ, retries, keep-alive, digipeater paths),
  FRMR (sent for a bad N(R), an undefined control field, or an information field that is too long or not allowed; a received FRMR resets the link, losing unacknowledged data); tested over a lossy simulated channel. `ax25link::switch::Switch<N>` runs
  several links at once (frames routed by source address, a new caller takes a
  free link, a caller beyond the last gets DM, transmit takes the links in
  turn; tested with three callers at once). C interface done for ONE link
  (`sbx_ax25_*`, `include/shackbox_ax25.h`), sharing the APRS modem, and
  tested through the real AFSK modem both ways; the Switch has a C interface (`shackbox_axsw.h`, four links, tested through the modem with two callers and one call out; the BBS serves several callers on it after `sbx_bbs_use_switch(1)`, tested with two callers at once; the terminal still uses the single link). Modulo 128 is done (off by default: `sbx_ax25_set_extended(1)` / `sbx_axsw_set_extended(1)`; SABME with fall back to SABM on DM or FRMR; tested between our own links including N(S) wrapping at 128, and through the modem; never against another vendor's station, and the modulo-128 FRMR layout is from memory of the standard). Not done: the rest of v2.2 (XID negotiation, SREJ), the
  terminal screen and a terminal on the switch.
- `crates/bbs` + `shackbox-ffi/src/bbs_if.rs`: personal mailbox on the AX.25
  link (L/R/S/K/B/H), private mail, text cleaned to printable ASCII, band
  lock (default 6 m and up; HF off until the operator adds ranges; unknown
  frequency = not allowed), ID at the end of each contact and every 9 min.
  Store behind a C callback interface (`sbx_bbs_store_ops`) so the SD card
  can back it; RAM store (16 messages, lost at power-off) until then.
  Tested through the real modem with a caller. Not done: the FAT-backed
  store (Open705's `src/fs/fat.h`, one file per message is the plan), the
  terminal screen, forwarding over Wi-Fi. The band list is NOT checked
  against the rule text: Bruce must read Part 97.221 before using HF. (2026-12-15: read through from eCFR, see docs/PART97.md; the default list was narrowed, a 97.221(b) HF list added; still a programmer's reading, not legal advice.)
- `crates/aprs` also has SmartBeaconing (`smartbeacon.rs`, C interface
  `shackbox_smartbeacon.h`) and a digipeater (`digi.rs`, fill-in and WIDEn-N,
  30 s dedupe). The digipeater C interface (`shackbox_digi.h`) is off by
  default, band-locked like the BBS, and hooked into the APRS modem's
  receive and transmit paths. PC-tested only; nothing on air.
- `crates/cw` keyer also has a PTT hold (`sbx_cw_set_hang_ms`,
  `sbx_cw_ptt`) so the T/R relay does not chatter between characters.
- `crates/logbook`: QSO records, ADIF 3 write and read, dupe check (call,
  band, kind of mode, UTC day), POTA activation count. C interface
  (`shackbox_log.h`, 256 contacts in RAM; the ARM side keeps the file on the
  card). Not done: the logbook screen, the SD file code, rig and WSPR/CW
  auto-logging, the ADIF band table is unchecked against the spec.
- `crates/aprs/src/map.rs` + `shackbox_map.h`: map geometry (lat/lon to
  pixels, pan, zoom, scale bar, distance, hiding crowded stations by
  priority). Equirectangular, integer, for local maps only. Not done: the
  LVGL map screen and symbols, base map tiles from the SD card.
- `crates/rtty`: RTTY. ITA2 Baudot (US figures), FSK decoder (45.45/50/75/100
  baud, mark and space channels plus two noise-reference channels, squelch,
  unshift-on-space setting, any of 8/12/24/48 kHz) and a transmit modulator
  (1 start, 5 data, 1.5 stop; LTRS/FIGS inserted; LF sent as CR LF; idles
  on mark). C interface `shackbox_rtty.h` (`sbx_rtty_*`, `dv_rtty` in
  `c/rtty_mode.c`, transmit only). Tested on synthetic audio only (see
  README for the noise figures); no real recordings, nothing on air. Not
  done: the SSB audio tap, the screen, auto-tune, RTTY contest logging.
- `crates/navtex` + `shackbox_navtex.h` (`sbx_navtex_*`): NAVTEX receive
  (SITOR-B / CCIR 476 Mode B FEC, 100 baud, 170 Hz shift; ITU-R M.476-5,
  M.540-2). 7-unit code table typed from M.476-5 Tables 1-2; FSK
  demodulator (8/12/16 kHz, any centre, +-60 Hz AFC, Gardner timing once
  phased); phasing sync in both polarities and late entry; DX/RX repair,
  '*' when both copies are mutilated; ZCZC B1B2B3B4 ... NNNN messages,
  printed only with a clean header, repeats marked (00 never); filter with
  A, B, D, L and 00 never hidden. IMO subject names are from memory,
  unchecked. Tested only on a test-only encoder's audio (tests/rx.rs): text CER
  0% at 4 dB, 0.06% at 3 dB, 0.95% at 2 dB, 16% at 0 dB (SNR in 500 Hz). No real
  NAVTEX recording available; nothing tested on air. Receive only.
- `crates/vara` + `shackbox_vara_rx.h`: receive-only VARA HF monitor
  (never transmits or connects), a Rust port of vara-by-ear's method (MIT):
  bursts reported, VARA's two seeds learned from the signal (incremental
  search, saved to a caller's 18-byte buffer for the SD card), 500 Hz
  tone-shift levels 1-3 and the callsign frame decoded. On vara-by-ear's
  real recordings it learns the seeds and decodes all 6 tone-shift frames
  with valid checksums. 235 kB in the shared work area (`SBX_RXMODE_VARA`).
  Not done: PSK/OFDM levels, control frames, compressed text, beacon
  unpacking; ARM time not measured. Format facts only in
  `crates/vara/src/format.rs`; see `docs/VARA_RX.md` (including the open
  provenance question about vara-by-ear's level table).
- `docs/OPEN705_ISSUE.md`: draft issue, not posted yet.
- `docs/INTEGRATION.md`: how to link into the ShackBox firmware (Open705-based).

## Added 2026-12-15 (late)

- **Hellschreiber** (`crates/hell`): Feld Hell done, PC-tested on synthetic
  audio only. Own 5x7 font (drawn here, nothing copied), keyed-tone audio
  transmitter (122.5 pixels/s, 7 pixels a column, 7 columns a character, soft
  edges), receiver that outputs columns of seven grey pixels (envelope, peak and
  valley scaling, percentile squelch, second-order clock loop). C interface
  `shackbox_hell.h` (`sbx_hell_*`); audio transmit, not frequency, so no
  `dv_mode`. Not done: Slow Hell, PSK Hell (FM Hell is done, below; the one that fits the
  frequency path), automatic column alignment, a noise-limit sweep, the screen,
  the SSB audio paths. The first two columns can be wrong.
- **FM Hell** (`crates/hell/src/fm.rs`, `shackbox_fmhell.h`, `dv_fmhell`): the same pixel stream, ink = upper frequency. Transmit gives Q15-of-4000 Hz frequency (3 a call); receive takes the discriminator (5 units a Hz) with level scaling, a percentile signal test (spread near the expected shift) and an optional radio squelch (`allow`). The default shift is 245 Hz, that of IZ8BLY's FSK-Hell (980 Hz black / 1225 Hz white, so ink LOW there: `set_ink_low`); this is NOT the MSK "FM-Hell" (105/245 baud, phase continuous) of IZ8BLY/ZL1BPU, which is not built. Source: ZL1BPU's Hell pages (qsl.net/zl1bpu/HELL). No FSK-Hell receiver or recording was available to test against. PC-tested only (synthetic discriminator, offset, noise, 0.5% slow clock, reversed polarity); nothing on air. The pixel clock's rate gain was lowered to 0.005 for both Hell receivers after the FM test showed edge noise moving the rate 1.5% and slipping a row after a long blank. Not done: the screen, bench check, a real discriminator recording.
- **APRS radar** (2026-12-15, from Bruce's email spec "APRS map for shackbox-modes": radar first, then a baked street map on the SD card, then the Wi-Fi page map; ideas only, the GPL DM-32UV firmware must not be read): phase 1 logic done in `crates/aprs/src/radar.rs` + `shackbox_radar.h` (`sbx_radar_*`): azimuthal equidistant around your position from great-circle distance and bearing, so right at any range, across the date line and over the poles; fading by age to a floor then expiry; moving > recent > old for the keep-out; 1-2-5 range rings (none beyond half the Earth's circumference); tap hit test; distance text. Tested against independently computed pairs (Boston-New York 306 km, London-Paris 344 km at 148 degrees, Sydney-Auckland), date line, poles, antipodes, expiry, crowding, rings; seven mutants killed. Not done: the LVGL drawing, symbol glyphs, a fixed-position setting, anything in the firmware. 
- **Baked street map, phase 2 of the same spec** (`docs/MAP_FORMAT.md`, `crates/mapfile`, `tools/mapbake`, `shackbox_mapfile.h`): file format with a CRC-32, lines as zigzag varint deltas on a 16-bit grid, labels; a streaming reader (1288 bytes of `.bss`: a 256-byte read-ahead and one 1024-byte record, no allocation) that clips to the window and skips a file that does not touch it; a PC tool that bakes OpenStreetMap XML (roads in 3 classes, water, place names; own XML reading, no dependencies). Tested: the tool's output read back against the projection; a file written by hand from the document with an independent script; clipping at the area edge and at the window; a 600-point way split and rejoined; every single flipped byte and every truncation refused; 4000 random record corruptions under a good CRC give errors not panics; a far-away file read zero times; file picking; fourteen mutants killed after adding the tests that three survivors showed were needed. Not done: real OpenStreetMap data (the tests use a made-up extract; this container has no OSM extract), relations (large lakes), the FAT callbacks and LVGL drawing in the firmware, symbol glyphs, timing on the radio. 
- **Wi-Fi page, phase 3 of the same spec**: `crates/aprs/src/json.rs` + `shackbox_webmap.h` (`sbx_webmap_stations_json`), `web/aprsmap.html` and `web/o7map.js` (JS reader of the same map files, same checks, CRC included). Tested: the JSON parsed by a test parser at every buffer size (never half a station), five mutants; `node web/test/o7map.test.js [baked file]` (golden file, every flipped byte and cut refused, a file baked from `tools/mapbake/tests/fixture.osm` with `mapbake ... --bbox 41.999 -71.001 42.011 -70.986 10`); the page screenshotted in headless Chromium with mock data. Not done: online tiles (a library and the phone's internet), the Open705 web.c endpoints (need the issue). The map spec's "done" list: phase 1 logic + tests, format documented, tool and reader round-tripping: all done on the PC; **nothing is in the firmware and nothing ran on a radio**.
- **Audio feed fan-out** (`crates/audio`, `shackbox_audio.h`, `sbx_audio_*`): one sample in (the shape of Open705's `scope_audio_sample`), four consumers each at its own rate (polyphase windowed-sinc, up to 8 phases, 64 taps; 12 kHz from 8/9.6/16/24/48 kHz). PC-tested (level, phase against an ideal sine, alias rejection, the detector reading CW through a 16 kHz feed); not in the firmware yet and the feed itself is unmeasured on a radio.
- **Real-audio survey** (2026-12-15, `crates/detect/tests/real_audio.rs`, ignored, files used in place): CW decodes ("CQ DE WS1SM ... K"), RTTY-45 decodes (needs the right polarity), the detector names RTTY, PSK31 and Hell samples right, the WSPR receiver reads 4 stations from a real band recording. After fixes (search starts at 300 Hz so mains hum is not a second signal; narrow lines are followed in a 100 Hz band; a narrow four-tone line is called WSPR before the keying is judged): the CW sample is CW, and the WSPR recording is WSPR in 15 of 20 windows (the rest unknown, carrier or FT8). Longer real JT65B recordings (54 s, WSJT samples) read as unknown (and two near-silent ones as noise), so the earlier JT65 "RTTY/WSPR" answers came from looping a 5 s clip (a comb of lines), not from the detector; 300-baud packet (WSPR) and high-speed CW (carrier) were also looped clips under 6 s and are not tested on proper audio. **Feld Hell format checked against ZL1BPU's description (qsl.net/zl1bpu/HELL/Feld.htm):** 122.5 baud, 8.163 ms pixels, 14x7 field with Hell's "two pixel rule" (half-height pixels, 4.08 ms, never sent alone), 17.5 columns/s, 5 glyph columns and 2 blank, bottom to top, left to right, 980 Hz typical, raised-cosine dot shaping. The real sample's 4.08 ms runs are those half pixels. Our full-height pixels are the same timing with half-pixel resolution dropped, so it should read on real receivers, but that is unverified by any real receiver; `hell::tall::TallDecoder` reads full-resolution Hell (14 slots a column at 245 slots/s, 14 slips) and gives 14-row columns; the real sample's picture shows text in the lower half with strokes reaching the upper half, but I could not read it as text, so that is not shown to work on real audio, only on a synthesiser (random strokes, tests/tall.rs). The plain 122.5 receiver reads the sample poorly because the real signal has half-pixel timing. C interface `shackbox_hellt.h` (`sbx_hellt_*`, receive only). Default tone: use 980 Hz.
- **SSTV Martin M1/M2** (`crates/sstv`, `shackbox_sstv.h`, `sbx_sstv_*`): encoder (audio samples, picture pulled line by line) and streaming decoder at 12 kHz (analytic-signal frequency, VIS with parity, sync found line by line from means over the edge, tuning corrected from the VIS and the sync tone; reports Start, Line, End, Lost). PC-tested on synthetic audio only: clean M1 and M2, transmitter rates 8/24/48 kHz, 0.2-0.4% wrong sample clock, receiver tuned -40..+60 Hz, noise down to 20 dB in 3 kHz (at 15 dB the VIS is missed), noise and wrong parity start nothing, two pictures in a row, a cut transmission ends as Lost; five mutants killed. Since 2027-01-02 (#298) a picture goes on through a fade to its known length (Lost only when the signal never returned), and one whose VIS was missed is joined late from its syncs (`Decoder::resumed()`, `joined()`, `gone()`, `missing()`; `sbx_sstv_rxw_signal`); tests/fade.rs. **The format is from memory of the published Martin descriptions and has NOT been checked against any real SSTV program, recording or station**; nothing was decoded from real audio. The decoder needs about 50 ms of audio after the last line. Not done: Scottie and other modes, real recordings, slant correction beyond the per-line sync, the picture screen, SD file, the audio transmit path (SSTV transmit needs SSB audio out, which Open705, and so the firmware, does not have).
- **ARDOP** (2026-12-16, branch `ardop`, `crates/ardop`, `shackbox_ardop.h`, `sbx_ardop_*`): frame types, CRCs, Reed-Solomon, modulator and demodulator at 12 kHz (4FSK, 4PSK, 8PSK, 16QAM, 1 to 8 carriers, 200 to 2000 Hz; not the 600 baud FM frames), ARQ session (ConReq/ConAck handshake, session ID, bandwidth negotiation, even/odd data with ACK/NAK, Gearshift_9, IDLE/BREAK turnover, DISC/END, timeout). Sources: ARDOP spec 2.0 (public domain) and ardopcf (MIT, notice in crates/ardop/LICENSE-ardopcf); ardopcf's lib/ (other licences, includes its RS code) not read; RS conventions measured by running ardopcf's encoder as a black box (roots alpha^-n..alpha^-1; fixed 2026-12-16). PC-tested against itself (round trips with offsets, clock error, noise sweep in the crate docs; two ARQ stations over noisy lossy simulated audio) and, 2026-12-16, against ardopcf 1.0.4.1.3 built in WSL: encoding byte for byte for every frame type, every frame type decoded both ways through WAV files, live ARQ sessions with ardopcf both ways through pipes (scratch harness outside the repo). Two ARQ fixes came out of that (auto-BREAK only on IDLE; END with session 0xFF). **Never tried against ARDOP_Win, Winlink or a station on the air.** Our DataACK qualities run higher than ardopcf's own. Transmit gives audio only and is locked: needs the SSB audio transmit path and PTT. RAM about 38 kB .bss + 2.6 kB data, stack about 4.5 kB (ARM frame sizes). Not done: FEC mode, ID frame, host protocol, the screen.
- **Automatic mode detection** (`crates/detect`): first version done, PC-tested
  on synthetic signals only. Six seconds of 12 kHz audio in; out comes noise,
  carrier, CW, RTTY (with the shift), AFSK 1200, Hell, FT8, PSK31 or WSPR, with a
  confidence, or "unknown" when the signal is too weak or matches nothing. It
  uses a Welch spectrum, a noise floor by median, peak pairs and their
  envelopes' correlation (RTTY), the keying statistics of the strongest peak
  (CW against Hell: shortest marks 8 ms against 30 ms or more) and a gate
  against a quiet part of the spectrum. C interface `shackbox_detect.h`
  (`sbx_detect_*`, 262 kB bss). It only guesses: the screen must offer, never
  switch or transmit on it. SSTV (code 11) is named from the spectrum's shape only (nearly every bin in 1500..2300 Hz up, almost none outside 1400..2400): tested on a synthetic Martin-M1-shaped signal at 20 and 10 dB; at 6 dB it was missed and read as RTTY; no real recording, no SSTV receiver. Not done: QPSK31, DMR and the other
  voice modes, packet at 9600, real audio, voice recordings, two signals at once,
  slot timing for FT8/WSPR, sharing the receivers' buffers. WSPR is named in
  about half of the six second windows (the rest read as carrier or unknown);
  PSK31 is found by its 31.25 Hz level dips, PSK63 (code 10) by 62.5 Hz dips or, idle, two lines 62.5 Hz apart (so two equal stations exactly 62.5 Hz apart read as PSK63).
