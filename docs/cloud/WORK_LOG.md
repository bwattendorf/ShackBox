# Cloud work log, 2026-12-18 to 2026-12-22

Moved word for word from CLAUDE.md: which cloud branches were started and
what each was allowed to touch. History only; the current rules are in
CLAUDE.md, "Cloud sessions in parallel".

**CLOUD WORK STARTED 2026-12-18 09:52 ET (to avoid doing it twice):**
cloud/tx-hooks writes docs/TX_HOOKS.md (the list) and any missing
library-only modulators in crates/ (no firmware); cloud/xmas-morse adds
the speaker-only Morse sidetone in crates/cw (sbx_cw_sidetone_*);
cloud/launch-posts drafts docs/launch/; cloud/winlink builds crates/winlink
(B2F login and mail over ARDOP/packet). This session keeps the transmit
work in firmware/ (hooks, tx_guard, bench build) and skips writing those
files itself; merge the cloud branches when they land and use their list.

**CLOUD SETTINGS PASS STARTED 2026-12-18 15:52 ET (Bruce):** two cloud
sessions do the "Settings pass for every mode" in firmware/ on their own
branches (Bruce allowed firmware edits for this task only):
cloud/settings-voice (SSB/AM/FM/WFM and digital voice, new settings bytes
450..599, docs/SETTINGS_VOICE.md) and cloud/settings-digital (data modes,
bytes 600 and up, docs/SETTINGS_DIGITAL.md). EVERY PAGE (Bruce, 16:00:
"an audit of all the pages ... any settings that page would need got an
area for it"): cloud/settings-digital also audits every non-voice page and
system screen not named in its task: CLOCK/HamClock, SCOUT, SAT, FOX,
instant replay, CHIRP import/export, repeater directory, GPS logger, voice
memories, keyer memories, DV GW/hotspot, MMDVM, CI-V/USB audio, Wi-Fi/web
page, themes and display, SD layout/logs, FPGA choice, transmit switch and
power cap, sweep, D-STAR DR, awards/log sync, Winlink. For each: what it
needs to be set, whether it has a place to set it, saved and read. Pages
it cannot finish go in its doc as a list for the laptop. MMDVM/hotspot
needs a full set (Bruce, 16:00, "a whole bunch"): mode on/off per DV mode,
RX/TX frequencies and offset, colour code and DMR ID, YSF/P25/NXDN/M17
network IDs and rooms, talkgroups/static groups, network server, port and
password (masked, never logged), callsign and location, timeouts, relay
on/off (RF relay stays receive-only), Wi-Fi network choice. This session does not build
the settings pages itself; it merges those branches (renumbering their
settings bytes if they clash with ones taken since) and walks the pages on
the radio.

**CLOUD WORK STARTED 2026-12-20 11:21 ET (Bruce):** cloud/weather
(crates/weather: NWS and SWPC parsers, cache, units, why-no-data, fetch
planner; no network code), cloud/presets (crates/presets: one-tap preset
file and defaults, nearest repeaters, K9EID/Ragchew/Flat/user EQ biquads),
cloud/settings-voice2 and cloud/settings-digital2 (the settings pass again,
firmware/ allowed for this task; the 12-18 branches cloud/settings-voice and
cloud/settings-digital never saved anything and are dead). Merge when they
land; renumber settings bytes at the int16 merge.

**CLOUD WORK STARTED 2026-12-20 12:24 ET (Bruce, 4 more):**
cloud/web-mic-dv (11:24: web page mic to DV, via the radio or straight to
the network; secure-page research first), cloud/online-update (signed
manifest, Ed25519, SHA-256, delete-on-fail planner, rollback),
cloud/map-pbf (OSM .osm.pbf to our map file in the browser, byte-identical
to mapbake; page in web/ for the laptop to move to site/), cloud/pskreporter
(spot encoder and queue, OFF by default; rules from PSKReporter's docs),
cloud/civ-safety (refuse CI-V 1A D0..EF and other dangerous writes; band
plan by region vs firmware's table, differences listed for Bruce). Merge
when they land.

**CLOUD WORK STARTED 2026-12-20 evening ET (Bruce):** cloud/fd-rate
(Field Day rate meter, Cabrillo/ADIF download), cloud/sat-uplink (uplink
planner, Doppler, CTCSS, linear transponders; no keying), cloud/morse-extend
(game save bytes and accuracy speed-up, QSO copy check, audiobook pause,
paragraph skip, resume bytes), cloud/shackbox-sign (release signing tool,
docs/RELEASE_KEY.md; test key only), cloud/adif-check (logbook bands and
modes against the ADIF spec). Merge when they land.

**CLOUD WORK STARTED 2026-12-21 11:43 ET (Bruce, 5 more; he merges them
after the release):** cloud/sim-all-pages (simulator opens every `ui open`
page with stand-in data, screenshot test; firmware/src/sim and tests
allowed for this task only), cloud/chirp-import (CHIRP CSV to MEMORY.CSV
library, tones/DCS/offsets/duplex/modes, out-of-band TX refused),
cloud/street-map (tiles on top of the existing map format, caller-lent
reader), cloud/pota-activator (10-count, park file, dupes, ADIF POTA
fields; no network, no SOTA spotting), cloud/winlink-lib (compose/parse,
card inbox/outbox, B2F handshake tests; no plain-text passwords).

**CLOUD WORK STARTED 2026-12-21 15:46 ET (Bruce, 6 more):**
cloud/update-radio (radio-side online update driving crates/update on the
card file layer; firmware/ allowed for a new update module, its tests and
a console command only, not wired into start-up or menus; card files only,
never flash/EEPROM; power loss at every write tested), cloud/awards
(extends crates/awards: DXCC/WAS/VUCC/POTA/SOTA, sync file formats only),
cloud/p25-trunk (receive-only TSBK and grants, no decryption, 824-849 and
869-894 MHz always refused), cloud/freedv-research (docs/FREEDV_RESEARCH.md,
no code), cloud/radio-research (docs/RADIO_RESEARCH.md: IC-7100, IC-7110,
IC-9700; no Icom files), cloud/settings-tx-matrix
(docs/SETTINGS_TX_MATRIX.md from the code, plus PC-testable library
modulators only; nothing unlocked).

**CLOUD WORK STARTED 2026-12-21 16:26 ET (Bruce, 4 more):**
cloud/net-finder (crates/netfinder: net list, CSV import/export, next/on
now, reminders, sbx_net_*; made-up nets only, no network), cloud/sota-spot
(offline library only: summit refs, spot request/response from SOTA's
public API docs, Wi-Fi-down queue; Bruce approved SOTA spotting code
2026-12-21, but nothing connects to SOTA until the SOTA team approves),
cloud/morse-pages-sim (Morse trainer pages in firmware/src/app + sim
screenshots, firmware/ allowed for this task; tx_guard must see no request),
cloud/porting-layer (docs/PORTING.md from the code, then ONE piece, band
tables or screen size, behind a per-radio interface with no behaviour
change; firmware/ allowed for this task).

**CLOUD WORK STARTED 2026-12-22 (Bruce):** firmware/ allowed for these two
tasks only: cloud/rx800-build (470-900 MHz receive option, OFF by default,
824-849 and 869-894 MHz refused from every entry point, never transmits)
and cloud/hamclock-app (HAMCLOCK.BIN through the app loader; QRZ/HamQTH/
RadioID lookups OFF until the user's own credentials, masked, never logged,
HTTPS only). Also offered the same day (library/tools/web only):
cloud/nr-lab, cloud/rds, cloud/ft8-ab, cloud/aprs-pos, cloud/hs-dash. The
laptop keeps the SHARC DSP work (NB/NR, WFM de-emphasis, monitor path,
RTTY TPF) and hotspot transcoding (branch hs-transcode). Review rx800-build
and hamclock-app at high effort before merging.
**CLOUD WORK STARTED 2026-12-22 afternoon (Bruce, 7 more):**
cloud/ram-find (firmware/ allowed: free or lend >= 8 KB of static RAM;
master is near the 32768 floor and sharc-rx leaves 296 B), cloud/test-fixes
(firmware tests/sim/tools: test_update UPD_NO_LIB stubs, sim sbx_upd_*
stand-ins, test_dsp_boot.py), cloud/settings-bytes (one byte map for master
+ sharc-rx 864..869, hs-transcode, rx800, freedv; overlap test),
cloud/web-auth (firmware/src/wifi: web audit M1 password out of URLs, M2
TCI login), cloud/my-call (firmware/: one call everywhere, DV editable),
cloud/p25-phase2 (library, receive only, no vocoder, no decryption),
cloud/riscon-research (docs/RISCON.md, public sources). The laptop does
the nightly self-test additions. Merge when they land.

**CLOUD WORK STARTED 2026-12-22 ~14:45 ET (Bruce, one session, 6 tasks
in order):** cloud/ram-rec (lend rec.c's ~65 KB staging buffers),
cloud/tinysa-tool (tools/tinysa_log.py for BENCH_TINYSA.md),
cloud/p25-trunk-follow (P25 Phase 1 trunk following in the scanner,
receive only), cloud/small-fixes (KEY SPEED range, FPGATEST re-check,
`tx on 31` answer, `bt found` name, KEYER double SEND note),
cloud/heard-fetch (who-heard-me fetch and CLOCK layer, OFF by default),
cloud/release-notes-refresh (docs/site text). Merge when they land.
