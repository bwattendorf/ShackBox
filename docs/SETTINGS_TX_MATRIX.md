# Settings and transmit matrix: every mode, from the code

Written 2026-12-21 on branch `cloud/settings-tx-matrix` (from master
b66cc97d) by a cloud session with **no radio**. It did not edit
`firmware/`. Every claim here comes from reading the code on master, with
`file:line` (paths under `firmware/src/` unless they start with `crates/`)
so the laptop can check it. Where the code and a doc disagree, **the code
wins** and the doc is listed in §5. Nothing here was keyed or run on a
radio.

What actually ran for this document:

- `firmware/tools/test_tx_paths.py`: 33922 checks, 0 failed (every keying
  goes through `radio_tx_ask`; only `radio.c` sets `radio_want_tx` to non-0).
- `firmware/tools/test_tx_fp.py`: 15 gen_tx modes, 144 checks, 0 failed.
- A script that took `struct settings` (`rtos/settings.h`) through the host
  C compiler for every field's byte offset (728 bytes, matching
  `docs/SETTINGS_MAP.md`), then grepped every read and write of each field
  in `firmware/src` (tests and the simulator left out). A field written by
  its page but read nowhere else is flagged in §4 after a look by hand.
- Greps of `radio_tx_ask(`, `gen_tx_start(`, `TXG_SRC_*` and every
  `GEN_TX_BENCH_*` / `*_LOCKED` / `TX_AUDIO_ARM_ENABLED`.

Not done: no firmware build, no simulator run, no radio. Settings that live
only on unmerged branches (`cloud/settings-voice2` bytes 728..743,
`cloud/settings-digital2` bytes 800..883) are named as "branch", not as on
master.

## 1. The one gate (every row below goes through it)

- Every keying asks `radio_tx_ask(seconds, TXG_SRC_x)` (`drivers/radio.c:2656`)
  or is the mic/BT PTT (`ptt_poll`, `drivers/radio.c:2492`). `tx_poll`
  calls `tx_guard_may_key()` (`drivers/radio.c:2772`, `:2811`;
  `drivers/tx_guard.c:894`) before keying.
- **Transmit OFF** is checked first for every source (`drivers/tx_guard.c:575`
  returns `TXG_TX_OFF`). The switch is byte 344 (`rtos/settings.h:195`),
  ON only when exactly `TXG_ENABLE_ON` 1 (`drivers/tx_guard.h:133`,
  `tx_guard_enabled_of` at `drivers/tx_guard.c:175`), loaded by
  `app/tx_enable.c:9`.
- **Max TX Power** byte 345 (`rtos/settings.h:198`), default 1 %
  (`drivers/tx_guard.h:541`), steps 1/2/5/10/25/50/100 (`app/tx_enable.c:22`),
  and the build ceiling `TX_GUARD_POWER_MAX_PCT` 10 (`drivers/tx_guard.h:533`):
  `tx_guard_ceiling()` (`drivers/tx_guard.c:206`) is the lower of the two.
  MULTI's RF POWER is clamped to it (`app/radio_ui.c:659`).
- SWR fold-back/trip, heartbeat, time-out (byte 276, `rtos/settings.h:123`,
  read `app/main.c:785`), band plan, region hold, test-FPGA hold, the
  per-source limits `tx_guard_rules[]` (`drivers/tx_guard.c:472-509`) and
  the automatic-transmit watchdog: all inside `tx_guard_may_key`.
- **gen_tx** (`app/gen_tx.h`, `app/gen_tx.c:197`) is the shared path for
  program-made signals. It refuses a locked mode (bench switch
  `GEN_TX_BENCH_*` 0, `app/gen_tx.h:82-142`, unlockable only by the USB
  console's `gen_tx unlock NAME`, not saved), needs an operator touch in
  the last 3 s to arm, and asks only by `radio_tx_ask(m->ask_s, m->src)`
  (`app/gen_tx.c:247`). Three carriers:
  - **FREQ**: frequency samples at 24 kHz, Q15 of 4000 Hz, the SHARC's
    digital FM modulator. Works today.
  - **AUDIO**: 12 kHz audio to the SHARC's source 4. **Refused while
    `TX_AUDIO_ARM_ENABLED` is 0** (`drivers/radio.h:239`,
    `drivers/radio.c:246`, `app/gen_tx.c:218`): "needs SSB audio out".
  - **PC**: the PC's USB sound (source 3), the same compile switch
    (`app/gen_tx.c:220`).

No keying path that skips `tx_guard` was found (the two tools above, and
the greps). Every source in `TXG_SRC_*` (`drivers/tx_guard.h:223-254`) has
a rule row; two have **no caller** at all: `TXG_SRC_DIGI` and
`TXG_SRC_HOTSPOT`.

## 2. Transmit matrix

State words:

- **keys (no bench lock)**: keys today once Transmit is ON (the gate still
  holds).
- **built, locked (FLAG)**: hook and library done; refused until FLAG is 1
  or the console unlocks it on the bench.
- **needs SSB audio out**: hook built on gen_tx's AUDIO/PC carrier;
  refused while `TX_AUDIO_ARM_ENABLED` 0, then also its own bench switch.
- **missing hook**: library modulator exists, no firmware caller.
- **missing modulator**: no library or firmware signal source.
- **never**: refused by rule.

"Bench" names the check in `docs/TX_HOOKS.md` / firmware
`docs/TX_STATUS.md` that unlocks it: dummy load, 1 %, the SDR watching
(through the 50 dB attenuator once Bruce has it), and a second receiver
decoding.

### 2.1 Voice, keyer and operator paths

| Mode / page | Library | Firmware hook (source) | Carrier | State | Bench |
|---|---|---|---|---|---|
| SSB, AM, FM (mic) | none (SHARC) | `ptt_poll`/`tx_poll` (`MIC`, `BT`) | mic | keys (no bench lock); PTT Lock now OFF by default | HF SSB/AM/FM at 1 % on both FPGAs (weekend list item 3); radio results so far in CLAUDE.md |
| WFM | none | none | - | **never**: `tx_guard_emission` gives `TXG_NO_MODE` (`drivers/tx_guard.c:271`, `:304`) | - |
| DSB / ISB transmit | `sideband::Tx` (`crates/sideband/src/lib.rs:480`, PC reference); DSB on the SHARC (`firmware/src/dsp/tx.c`, RX_DSB: USB's real part) | QUICK MENU SSB RX: DSB (what is heard is sent) | I only (Q = 0) | DSB built (#115): voice only, +-3 kHz at the band edges (`TXG_DSB_DATA`, `tx_guard_set_dsb`); ISB still refused (`TXG_RX_ONLY`) | bench: 1 %, dummy load, tinySA |
| D-STAR voice | Open705's (`modes/`) | mic PTT; DV My Station check (`radio_tx_check`) | FREQ (voc) | keys (no bench lock); keyed on air at 1 % 2026-12-19 [CLAUDE.md] | deviation/spectrum not yet measured |
| DMR, YSF, P25, NXDN, M17 voice | Open705's | mic PTT | FREQ (voc) | keys; **saved DV TX settings are ignored** (fixed upstream values sent) until `DV_TX_BENCH_*` 1 or `dvtx unlock` (`modes/dv_tx.h:52-64`) | a second radio decoding each call |
| D-STAR DV memory SEND | Open705's | `app/dv_send.c:128` (`DVMEM`) | FREQ | built, locked (`DV_SEND_BENCH_MEM`, `app/dv_send.h:53`) | second D-STAR radio |
| D-STAR auto reply | Open705's | `app/dv_send.c:340` (`DVREPLY`) | FREQ | built, locked (`DV_SEND_BENCH_REPLY`, `app/dv_send.h:56`) | as above |
| dPMR voice | `crates/dpmr` (receive) | none; page holds the receiver (`TXG_RX_PAGE`, `app/voc_cmd.c:197`) | - | **missing modulator** (needs an AMBE+2 encoder, none exists) | - |
| CW, KEY jack paddle / BK-IN | none (upstream's DSP keyer) | `radio.c` (`KEY`) | CW line | keys (no bench lock) | keying shape, T/R hold |
| CW, KEYER memories SEND | `cw` keyer, `kmem` | `app/kmem.c` → `drivers/cw_key.c:45` (`CW`) | CW line | keys (no bench lock); keyed 13.4 s into the dummy load 2026-12-19 [CLAUDE.md] | spectrum not yet measured |
| Web page PTT | `webptt` | `app/web_ptt.c:171` (`WEB`) | mic path | keys when SET > Function > Web PTT ON (byte 399, default OFF) | heartbeat drop unkeys |
| Web mic to DV (path A) | `crates/webmic`, `sbx_webmic_*` (`shackbox-ffi/src/webmic_if.rs`) | none in firmware | FREQ (voc) | missing hook | CLAUDE.md "Web mic for DV" (8) |
| Console `tx on S` | none | `remote/dsp_cmd.c:721` (`ASKED`) | carrier | keys (USB console only, 30 s) | bench tool |
| Voice memory SEND | `voicemem` (playback) | `app/vmem_send.c:104`, `:169` (`VMEM`) | AUDIO | **needs SSB audio out**, then `GEN_TX_BENCH_VMEM` | TX_AUDIO B0-B11 |
| PC sound by USB (WSJT-X, VARA on the PC) | none | `app/usb_tx.c:96`, `:129` (`USBAUDIO`) | PC | **needs SSB audio out** (same switch), then `GEN_TX_BENCH_USBAUDIO` | as above |
| Network Terminal (all DV) | `nt_*` | network only, never RF (`app/nt_core.c:9`, "netterm unlock") | - | no RF by design | path B on reflectors (CLAUDE.md) |

### 2.2 Data modes

| Mode / page | Library modulator (tests) | Firmware hook (source) | Carrier | State | Bench |
|---|---|---|---|---|---|
| FT8 | `ft8::modulator::Modulator` (`crates/ft8/src/modulator.rs:29`), `sbx_ft8_tx_*` (`shackbox-ffi/src/ft8_if.rs:253`); decoded back by own rx | `app/ft8_tx.c:132`, `:574` (`FT8`) | FREQ | built, locked (`GEN_TX_BENCH_FT8`, `app/gen_tx.h:82`) **and** `ft8 unlock` every start (`app/ft8_tx.c:368`, `:588`) | tones/GFSK spectrum, second receiver |
| FT4 | `ft8::ft4::Modulator` (`crates/ft8/src/ft4.rs:189`), `sbx_ft4_*` (`ft4_if.rs:169`) | `app/ft8_tx.c:146` (`FT4`) | FREQ | built, locked (`GEN_TX_BENCH_FT4`) | as FT8; key-up splatter (no end ramps on this path) |
| JT65 | `jt65::modulator` (`crates/jt65/src/modulator.rs:38`), `sbx_jt65_tx_*` (`jt65_if.rs:274`) | `app/ft8_tx.c:160` (`JT65`) | FREQ | built, locked (`GEN_TX_BENCH_JT65`) | tone spacing |
| JT9 | `jt9::modulator` (`crates/jt9/src/modulator.rs:23`), `sbx_jt9_tx_*` (`jt9_if.rs:205`) | none (no JT9 page) | FREQ | missing hook | tone spacing |
| MSK144, Q65, JT4, PI4 | none | none | - | **missing modulator**; not built here (§3.3) | - |
| WSPR | `wspr::modulator` (`crates/wspr/src/modulator.rs:20`), `sbx_wspr_tx_*` (`wspr_if.rs:144`) | `app/wspr_tx.c:53`, `:216` (`WSPR`) | FREQ | built, locked (`GEN_TX_BENCH_WSPR`) | 1.46 Hz spacing and drift, 2 m first |
| MarsChat beacon | `marschat::tx` (`crates/marschat/src/tx.rs:50`, `:89`) through WSPR | none (receive monitor only, `app/wspr_rx.c`) | FREQ | missing hook (frames carry no call: CW ID after) | as WSPR |
| RTTY | `rtty::Modulator` (`crates/rtty/src/modulator.rs:26`), `sbx_rtty_tx_*` (`rtty_if.rs:197`) | `app/rtty_tx.c:45`, `:85` (`RTTY`) | FREQ | built, locked (`GEN_TX_BENCH_RTTY`); HF USB/LSB only | shift, polarity |
| PSK31/63 (PSK125 in the library only) | `psk::Modulator` (`crates/psk/src/modulator.rs:37`), `sbx_psk_tx_*` (`psk_if.rs:186`) | `app/psk_tx.c:43`, `:79` (`PSK`) | AUDIO | **needs SSB audio out**, then `GEN_TX_BENCH_PSK` | IMD/spectrum |
| Olivia | `olivia::Modulator::fill_freq` (`crates/olivia/src/modulator.rs:282`), `sbx_olivia_tx_freq` (`olivia_if.rs:216`) | `app/olivia_tx.c:58`, `:97` (`OLIVIA`) | FREQ (constant-envelope variant; read back by our receiver only) | built, locked (`GEN_TX_BENCH_OLIVIA`) | a second Olivia program decoding the FREQ waveform |
| FSK Hell (FM Hell) | `hell::fm::FmModulator` (`crates/hell/src/fm.rs:30`), `sbx_fmhell_tx_*` (`fmhell_if.rs:230`) | `app/hell_tx.c:60`, `:95` (`HELL`) | FREQ | built, locked (`GEN_TX_BENCH_FSKHELL`) | shift, polarity |
| Feld Hell | `hell::Modulator` (`crates/hell/src/modulator.rs:21`), `sbx_hell_tx_*` (`hell_if.rs:177`) | `app/feld_tx.c:65`, `:97` (`FELD`) | AUDIO | **needs SSB audio out**, then `GEN_TX_BENCH_FELD` | key clicks |
| SSTV (Martin, Scottie, Robot, PD) | `sstv::Encoder::next_freq_q15` (`crates/sstv/src/lib.rs:582`), `sbx_sstv_tx_read_freq` (`sstv_if.rs:196`) | `app/sstv_tx.c:96`, `:133` (`SSTV`) | FREQ | built, locked (`GEN_TX_BENCH_SSTV`); asks 118 s (Martin M1); PD over 2 min not offered | image on another SSTV receiver, PA heat |
| WEFAX | `wefax::tx::Encoder::next_freq_q15` (`crates/wefax/src/tx.rs:228`), `sbx_wefax_tx_*` (`wefax_if.rs:188`) | none (no WEFAX page in firmware) | - | **never** (Bruce, 2026-12-18: receive only) | - |
| APRS beacon (operator's press) | `aprs::afsk::Modulator` (`crates/aprs/src/afsk.rs:173`), `sbx_aprs_tx_*` (`shackbox-ffi/src/lib.rs:229`) | `app/aprs_tx.c:130`, `:215` (`BEACON`) | FREQ | built, locked (`GEN_TX_BENCH_APRS`) | 1200/2200 levels, ±3 kHz deviation, a second TNC |
| APRS timed beacon | as above | `app/aprs_tx.c:143`, `:247` (`TBEACON`) | FREQ | built, locked (`GEN_TX_BENCH_TBEACON`) | as above |
| APRS digipeater | `aprs::digi`, `sbx_digi_*` | **none** (`TXG_SRC_DIGI` has a rule, no caller) | FREQ | missing hook | dedupe on air |
| Packet link / BBS (AUTO and the operator's) | `ax25link`, `bbs`, the APRS modulator | `app/pkt_link.c:164`, `:457` (`BBS`) | FREQ | built, locked (`GEN_TX_BENCH_BBS`) | a second TNC, Part 97.221 band lock |
| FX.25 on air | `fx25::tx::encode` + **new** `aprs::afsk_line` (§3.1), `sbx_fx25_tx_*` | none | FREQ | missing hook (modulator added on this branch) | a second FX.25 TNC |
| IL2P on air | `il2p::tx::encode` + **new** `aprs::afsk_line`, `sbx_il2p_tx_*` | none | FREQ | missing hook (modulator added on this branch) | a second IL2P TNC |
| 9600 G3RUH packet | **new** `g3ruh::tx::Modulator` (§3.2), `sbx_g3ruh_tx_*` | none | FREQ (wide) | missing hook; also needs a wide FM baseband path (DSP work) | deviation, 7.2 kHz baseband, a 9600 TNC |
| ARDOP (and Winlink over it) | `ardop::tx::Modulator` (`crates/ardop/src/tx.rs:208`), `sbx_ardop_tx_*` (`ardop_if.rs:393`) | `app/ardop_tx.c:52`, `:302` (`ARDOP`) | AUDIO | **needs SSB audio out**, then `GEN_TX_BENCH_ARDOP` | multi-carrier spectrum, ALC |
| XARA (XARA.BIN) | `xara-phy` | `apps/xara/xara_tx.c:57`, `:120` (`XARA`) | AUDIO | **needs SSB audio out**, then `GEN_TX_BENCH_XARA` | as ARDOP |
| VARA | monitor only (`crates/vara`) | none | - | **never** (paid VARA levels never; VARA itself receive-only monitor) | - |
| DTMF send | firmware's own generator (`app/dtmf_tx.c`, no library) | `app/dtmf_tx.c:167`, `:200` (`DTMF`) | FREQ | built, locked (`GEN_TX_BENCH_DTMF`) | tone levels, twist |
| Antenna sweep (and its CW ID) | `antenna` (planning) | `app/sweep_tx.c:404` (`SWEEP`), `drivers/cw_key.c:66` (`SWEEP_ID`) | carrier steps | built, locked (`GEN_TX_BENCH_SWEEP`, armed `app/sweep_tx.c:140`) | wattmeter, a mismatch, then an antenna |
| Hotspot RF (network call to the handheld) | none needed (DV modes) | **none**: `hs_route_net` refuses `HSW_TX_LOCKED` (`app/hs_core.c:140`); `TXG_SRC_HOTSPOT` no caller | FREQ | built only as a lock: `GEN_TX_BENCH_HOTSPOT` 0 (`app/hotspot_tx.h:23`); RF path not wired | automatic-control decision first |
| Fox beacon | `cw` keyer | none (hound side only, `apps/fox/fox_ui.c:1`) | CW line | missing hook | as CW; unattended rules |
| Satellite FM/SSB uplink | `sat` (downlink Doppler); uplink planner on branch `cloud/sat-uplink` | none (`apps/sat/sat_tune.h`: downlink only) | mic | missing hook (split, Doppler, CTCSS) | uplink accuracy |
| CTCSS / DCS encode (FM voice) | `tonesq::encode::CtcssTx`/`DcsTx` (`crates/tonesq/src/encode.rs:16`, `:55`), `sbx_tonesq_ctcss_tx_*` (`tonesq_if.rs:214`) | none for voice (only DTMF's own CTCSS, `app/dtmf_tx.c`) | FREQ/mic | missing hook and setting | deviation of the tone |
| Emergency beacons | APRS path | none (`app/emg.h:19`: never transmits) | - | missing hook (would reuse the APRS beacon) | as APRS |
| Start-up / practice Morse | `cw::sidetone` | none (speaker only) | - | **never keys** by design | that tx_guard sees no request |

### 2.3 Never transmit (receive-only by rule)

| Page / mode | Why | Where |
|---|---|---|
| ACARS (airband) | not allowed for amateurs | `apps/acars/acars_ui.c:1`; airband refusal tested (CLAUDE.md) |
| AIS | maritime; receive-only page | `apps/ais/ais_ui.c:1`, `TXG_RX_PAGE` (`app/voc_cmd.c:197`) |
| NAVTEX | maritime broadcast | `crates/navtex`; `apps/navtex/navtex_ui.c` |
| POCSAG | paging receive | `apps/pocsag/pocsag_ui.c:1`, `TXG_RX_PAGE` |
| Scanner | listening | `app/scanner.c:1` |
| 800 MHz (rx800 test build, P25 trunk) | receive-only test build; 824-849/869-894 MHz always refused (`cloud/p25-trunk`) | not on master |
| VARA monitor | never transmits or connects | `crates/vara` |
| BPSK1200 telemetry | a satellite downlink | `crates/bpsk1200` |
| WEFAX | Bruce's rule (no WEFAX send) | §2.2 |
| WFM, 200-400 MHz | no emission / no transmit path | `drivers/tx_guard.c:271`, `tx_path_at` |
| Encrypted anything | never | MarsChat refuses `FLAG_ENCRYPTED`; P25 encrypted calls skipped |

## 3. Missing modulators: what this branch built, what it did not

### 3.1 Built: Bell 202 AFSK for framed packets (FX.25, IL2P)

`crates/aprs/src/afsk_line.rs` `LineModulator`: sends bytes an encoder
already made, with the framing each format needs (FX.25 draft 0.01.06:
LSB first, NRZI, HDLC flags around, no stuffing; IL2P draft v0.6: MSB
first, no NRZI, 0x55 preamble). Output: frequency samples at 24 kHz, Q15
of 4000 Hz, integer table, phase continuous. C:
`sbx_fx25_tx_bytes/_init/_send/_read/_busy/_abort` and
`sbx_il2p_tx_*` (memory lent by the caller, `shackbox-ffi/src/lent.rs`,
`line_tx.rs`; a handle's tag also tells an FX.25 handle from an IL2P one).

Tests (all ran, all pass):

- unit: the line bits read back from the tones (IL2P MSB-first levels;
  FX.25 LSB-first NRZI), refusals, sample count and peak deviation.
- `crates/fx25/tests/line_tx.rs`: every check size (16/32/64) through the
  APRS demodulator: clean, the **plain** AX.25 receiver reads every frame
  once; with noise 1500-1800 Hz rms, plain 49 of 120 and FX.25 gave back
  11 of the 71 lost, never a wrong frame.
- `crates/il2p/tests/line_tx.rs`: payloads 0..1023 with and without the
  trailing CRC through the APRS demodulator, all back; 20 of 20 at 1200 Hz
  rms noise, 17 of 20 at 1600, never a wrong frame.
- C `crates/shackbox-ffi/c/test_mod_tx.c`: FX.25 from the C calls read by
  `sbx_aprs_rx_samples` as TNC2 "W1BAW-9>APZ705:FX.25 from the library";
  IL2P length and deviation; handle and size refusals.

### 3.2 Built: G3RUH 9600 direct-FM modulator

`crates/g3ruh/src/tx.rs` `Modulator`: HDLC (FCS, stuffing), NRZI, the
1 + x^12 + x^17 scrambler (G3RUH's published 1988 description, from
memory of the facts, as `crates/g3ruh` already uses; docs/PROVENANCE.md), levels shaped by **our own**
raised-cosine pulse (roll-off 0.5, Hann-windowed, ±4 symbols; G3RUH's EPROM
filter is not reproduced), frequency samples Q15 of 4000 Hz at 24..96 kHz.
C: `sbx_g3ruh_tx_bytes/_init/_send/_read/_busy/_abort` (caller's memory).

Tests (all ran, all pass):

- unit: the pulse is zero at every other symbol centre; at a symbol centre
  the baseband equals that symbol alone, whatever its neighbours; refusals.
- `crates/g3ruh/tests/tx.rs`: our receiver reads 10 frames back at 24 kHz,
  and at 48/96 kHz, also inverted; a frame of 0xFF and flag bytes (bit
  stuffing); 20 of 20 with the sender's clock 0.1 % fast and white noise
  of 0, 300 and 600 Hz rms per sample at 24 kHz; the highest spectrum bin
  more than 1.2 kHz above the 7.2 kHz edge is 49.2 dB below the highest
  inside; at 2000 Hz deviation the peak is 1.32 x the set deviation and the
  RMS 0.91 x, mean near 0.
- C `test_mod_tx.c`: the C calls into `sbx_g3ruh_push`, frame back
  byte for byte; peak 32491 of 32767 at 3000 Hz deviation.

Note: with 3000 Hz deviation the overshoot comes within 1 % of the 4000 Hz
full scale (clamped there if it ever passes it). 2500..2900 Hz leaves room.

### 3.3 Not built here (and why)

| Missing | Why not on this branch |
|---|---|
| MSK144 | its own LDPC (128,90), sync and an MSK modulator: a full mode, not a modulator; no receiver exists here to test a round trip against |
| Q65, JT4, PI4 | likewise whole modes (Q65's QRA codes; JT4/PI4 from published specs); the only open code (sq6emm's ICAP apps, WSJT-X) is GPL and off limits |
| dPMR voice | needs an AMBE+2 voice encoder; none exists in ShackBox |
| FreeDV | research only (`cloud/freedv-research`); codec2/FreeDV library is LGPL |
| TETRA | receive-only idea; never transmit |
| Emergency/fox/satellite uplink | need no new modulator (APRS, CW keyer, mic); they need hooks |

## 4. Settings matrix

Byte = offset in `struct settings` (728 bytes, `rtos/settings.h`).
"Read" = where the code uses it (not only the page that shows it). 0 in
a byte means "the page's default" unless said. Every field below is saved
in `\IC-705\SETTINGS.BIN` through `settings_set`/`settings_save`.

### 4.1 Transmit master and shared

| Setting | Menu | Byte (`settings.h`) | Default | Read by |
|---|---|---|---|---|
| Transmit | SET > Function > Transmit | 344 (`:195`) | OFF (only 0xA7 is ON, remembered since 2026-12-26; older builds' 1 is OFF) | `app/tx_enable.c:9` → `tx_guard` |
| Max TX Power | SET > Function | 345 (`:198`) | 1 % | `app/tx_enable.c:8`; ceiling also ≤ 10 % by build |
| Time-out timer | SET > Function | 276 (`:123`) | 0 → 3 min | `app/main.c:785`, `apps/kit/app_kit.c:288` |
| TX on Test FPGA | SET > Function | not saved (RAM, every start refused) | refused; the release's own design needs no question | `tx_guard` (`TXG_TEST_FPGA`) |
| FPGA | SET > Function > FPGA | 348 (`:207`) | **1, Open705's FPGA** (`settings.h:11`) | start-up FPGA choice |
| Web PTT | SET > Function | 399 (`:281`), OFF at every start until turned ON by hand | OFF | `app/web_ptt.h:14`, `wifi/web.c:1391` |
| My call (FT8, WSPR, APRS, BBS, ARDOP, Winlink, KEYER ...) | SET > My Station | 133 `ft8_call` (`:65`) | "" | 64 reads (e.g. `app/aprs_tx.c:204`, `app/wspr_tx.c:136`) |
| My grid | SET > My Station | 145 `ft8_grid` (`:66`) | "" | 25 reads (`app/wspr_tx.c:139` ...) |
| DV MY CALL / DMR / P25 / NXDN IDs | SET > DV My Station | 280, 296, 300, 304 (`:131-138`) | none: DV TX refused | `radio_tx_check`, `modes/` |
| TX band plan region | console `tx region` (`remote/dsp_cmd.c:700`), SET > Function > TX Band Plan (`app/menu_ui.c:1708`, `:1876`) | 313 `tx_region` (`rtos/settings.h:163`) | 0 (`TXG_SAVED_NONE`), not chosen: the radio's own plan from its destination code (`app/radio_region.c`): the US plan for the recognised US code, the **narrowest** plan (`TXG_REGION_NARROW`: only where the US, UK and EU plans all allow, no 4 m) for an E radio whose code is not recognised, and the narrowest, with transmit held (`TXG_HOLD_WAIT`), until the code is read; a J radio is held to Japan's whatever the byte says. Five plans: `us`, `jp`, `uk`, `eu`, `narrow` (saved 2, 1, 3, 4, 5); a narrower one may be chosen from anywhere, a wider one only over USB with Transmit OFF (`tx_guard_region_may`); the one chosen is saved and used from the next start | `app/main.c:808` `tx_guard_load_region` → `tx_guard` (`drivers/tx_guard.c:139` `region_update`) |

### 4.2 Voice

| Setting | Menu | Byte | Saved | Read | Notes |
|---|---|---|---|---|---|
| RF POWER, MIC GAIN | MULTI | 103, 104 (`:29`) | yes (when `multi_saved` 1) | `app/main.c:689`, radio | RF POWER clamped to the ceiling |
| COMP level / on | MULTI, FUNCTION | 105, 408 (`:30`, `:295`) | yes | `app/main.c:669` | |
| **MONITOR** | MULTI | 106 (`:31`) | yes | **nowhere** (shown `app/radio_ui.c:620`, changed `:662`) | **bug** (§4.6) |
| KEY SPEED | MULTI | 107 (`:32`) | yes | keyer | range 6..48 here vs `cw_key` 5..40 (known Fix) |
| CW PITCH | MULTI | 110 (`:34`) | yes | keyer, CW decoder default | |
| **TPF** (RTTY) | MULTI | 108 (`:33`) | yes | **nowhere** (shown `app/radio_ui.c:640`, changed `:665`) | **bug** |
| Keyer type, ratio, rise, side tone, BK-IN, delay | SET > Function > Keyer | 412..420 (`:307-315`) | yes | `app/main.c:681-684` | upstream's keyer |
| AGC per mode, filter per mode | SET > Voice Modes | 616..629 (`:378`, `:382`) | yes | `app/voice_set.c` | |
| NB/NR/notch as left, at start | SET > Voice Modes | 630, 631 (`:385`, `:388`) | yes | `app/voice_set.c:29-49`, `app/voice_ui.c:89` | levels not settable (DSP ignores stock's words) |
| Filter presets, PBT | FIL | 320..337, 338..343 (`:184`, `:190`) | yes | passband | |
| SSB RX HPF/LPF | SET > Tone Control | 161, 162 (`:72-73`) | yes | `drivers/passband` | |
| WFM stereo/mono, SSB TX bandwidth, DMR RX group list | SET > Voice Modes / DV Modes | branch only (`cloud/settings-voice2`, 728..743) | branch | branch | not on master |
| DV RX filters (DMR TG/CC/TS, P25 NAC, YSF DG-ID, NXDN RAN, M17 CAN) | SET > DV Modes | 168..178 (`:81-87`) | yes | `modes/dv_filter.c:243-249` | |
| DV TX (DMR TG/contact/CC, YSF DG-ID/dest, P25 NAC/TG, NXDN RAN/group, M17 CAN/dest) | SET > DV Modes | 424..462 (`:327-338`) | yes | `modes/dv_tx.c:244-260` **only when unlocked** | locked: fixed values sent (`modes/dv_tx.h:67-74`) |
| D-STAR UR/R1/R2/MY/note, DSQL, RX history | MENU > DV > CS, SET | 180..217 (`:94-101`) | yes | `app/cs_ui.c`, `app/dv_set_ui.c` | |
| dPMR voice off / invert / channel | SET > DV Modes > dPMR | 632..634 | yes | `app/voice_set.c:106`, `apps/dpmr/dpmr_ui.c` | |
| Missing (voice) | - | - | - | - | VOX, CTCSS/DCS encode, FM repeater offset/duplex, TX EQ (library `crates/eq` done), RX EQ, NB/NR levels, manual notch, WFM de-emphasis, P25/NXDN RX group filters, DSQL code |

### 4.3 Data modes (transmit side)

| Mode | Settings (menu, byte, read) | Missing |
|---|---|---|
| FT8/FT4/JT65 | call/grid (133, 145), FT8 BACKGROUND 312 `ft8_bg` | TX audio offset and mode (branch `cloud/settings-digital2` bytes 800+), manual even/odd slot, retry count |
| WSPR | call/grid; offset fixed `WSPR_TX_HZ_DEF` (`app/wspr_tx.c:39`) | TX offset, interval, power field in the message |
| RTTY | mark 640, shift 642, baud 643, REV 644, USOS 645 (`:405-409`) → `app/dig_cfg.c:81-85` → `app/rtty_ui.c` → `rtty_tx_send` (`app/rtty_ui.c:128`) | TX macros, a CQ text; TPF (byte 108) unread |
| PSK | mode 649 (31/63 only), carrier 650, AFC 652, SQL 653 → `app/psk_ui.c:132` | PSK125 (library has it), TX macros |
| Hell | tone 654, mode 656 (Feld/FSK/FSK-R), contrast 657, AUTO 658 → `app/hell_ui.c:216-222` | FSK shift (fixed 245 Hz), Slow Hell (library has it) |
| Olivia | none on master (mode and centre RAM only, `app/olivia_ui.c:83`) | saved mode/centre (branch bytes 800+), squelch/sync threshold |
| SSTV | AUTO SAVE 668 | RX mode lock, slant trim, call overlay on TX pictures |
| APRS | call = `ft8_call`; path fixed `APRS_TX_PATH` (`app/aprs_tx.c:121`) | SSID, path, symbol, comment on the radio (console only, branch), fixed position without GPS, SmartBeaconing, timer minutes (branch) |
| Packet / BBS | BBS SSID 269 (`:110`) → `app/bbs.c:188`; AUTO limits in `BBS/BBS.CFG` | TXDELAY/persistence/slot/T3, welcome text, a BBS call apart from `ft8_call` |
| CW KEYER memories | cut numbers 726 → `app/kmem_ui.c` | text editing on the radio |
| DTMF | speed 220 (`:104`) → `app/dtmf_ui.c:50`, `:95` | CTCSS with DTMF from the page (passes 0) |
| ARDOP / Winlink / XARA | none on master | bandwidth, target, route/gateway (branch), FEC/leader/CW ID |
| Antenna sweep | none saved | range and steps |
| Hotspot | network 464, frequency 468, TG 472, CC 476, ESSID 477, server/port/module/slot/password/options 480..611, POSITION 613 → `app/hs_set.c`, `app/hotspot.c` | six saved-but-unread bytes (§4.6), TX frequency/offset, P25/NXDN networks, YSF room |
| D-STAR auto reply | Auto Reply 219 (`:103`) → `app/dv_send.c:144`, `:302` | - |

### 4.4 Receive-only pages (no transmit settings needed)

All saved and read through `app/dig_cfg.c:76-131` and their page (each
field's page reads its `dig_cfg` member: `apps/navtex/navtex_ui.c`,
`apps/acars/acars_ui.c`, `apps/ais/ais_ui.c`, `apps/pocsag/pocsag_ui.c`, `app/pota_ui.c`,
`app/rptdir_ui.c`, `app/scout_ui.c`, `app/cw_ui.c`, `app/sstv_ui.c`):
NAVTEX 659..667, ACARS 669..670, AIS 671..672, POCSAG 673..679, POTA
680..715, RPT DIR 720..722, SCOUT 723..725, CW decoder 646..648. Scanner
groups/lockouts 352..381 (`app/scanner.c:409-417`). Missing (from the
settings-digital2 audit): POCSAG typed frequency, ACARS user channels,
SCOUT FT4/WSPR and dwell, FOX reading period.

### 4.5 The settings struct, field by field

Every field of `struct settings` was checked for a read outside its
page. All are read where they act (or are loaded into a page's state
by `dig_cfg_read`/`voice_set`/`hs_set` and used there), except the eight
in §4.6.

### 4.6 Bugs found (saved, never read)

| Byte | Field | Where shown/kept | Status |
|---|---|---|---|
| 106 | `monitor` | MULTI > MONITOR, `app/radio_ui.c:617-621`, `:662` | **no monitor audio path**; already a Fix item in CLAUDE.md |
| 108 | `tpf` | MULTI > TPF, `app/radio_ui.c:638-641`, `:665` | **nothing reads it**; already a Fix item |
| 465 | `hsx_rf_modes` | none on master (no page writes it either) | Fix item (hotspot) |
| 466 | `hsx_relay` | none | Fix item |
| 467 | `hsx_rf_tx` | none | Fix item |
| 478 | `hsx_tx_mode` | none | Fix item |
| 479 | `hsx_tot_min` | none | Fix item |
| 612 | `hsx_hang_s` | none | Fix item |

The six hotspot bytes are neither written nor read anywhere outside
`rtos/settings.c` on master (grep), so they are reserved space today.

## 5. Docs and comments that disagree with the code

| Doc / comment | Says | Code says |
|---|---|---|
| `docs/TX_HOOKS.md` §3.1-3.2 (2026-12-18) | only FT8, CW, RTTY, web PTT transmit; WSPR, APRS, FT4, SSTV, JT65, FM Hell "no firmware hook" | all have gen_tx hooks now (`app/*_tx.c`, §2.2), each behind its bench switch |
| `docs/TX_HOOKS.md` §3.2 | "Packet BBS: `BBS_TX_LOCKED` with `#error`" | that macro is gone; the BBS keys through `app/pkt_link.c` on gen_tx, locked by `GEN_TX_BENCH_BBS` |
| `docs/TX_HOOKS.md` §1 | "PTT Lock, which is ON at every power-on" | PTT Lock OFF by default since int16.1 (CLAUDE.md) |
| `drivers/tx_guard.h:231` | `TXG_SRC_BEACON` "APRS beacon (not yet)" | used by `app/aprs_tx.c:133` |
| `drivers/tx_guard.h:234` | `TXG_SRC_CW` "beacon (not yet)" | the beacon part is still not built (fox); memory SEND uses it |
| `rtos/settings.h:103` | `dv_reply`: "kept, nothing is sent" | `app/dv_send.c:144`, `:302` send an auto reply (locked by `DV_SEND_BENCH_REPLY`) |
| `rtos/settings.h:104` | `dtmf_speed`: "nothing is sent" | `app/dtmf_ui.c:95` → `dtmf_tx_send` (locked by `GEN_TX_BENCH_DTMF`) |
| CLAUDE.md "FPGA choice" | "Default: Stock" | `FPGA_CHOICE_DEFAULT 1`, Open705's (`rtos/settings.h:11`; `docs/SETTINGS_MAP.md` agrees with the code) |
| `include/shackbox_fx25.h`, `shackbox_il2p.h`, `shackbox_g3ruh.h` (before this branch) | "the APRS modulator cannot send this" / "RECEIVE ONLY" | updated on this branch: `sbx_*_tx_*` now make the samples |

## 6. For the laptop, in order

1. Merge this branch's library modulators (no firmware change).
2. Fix the eight unread bytes (§4.6) or take the items off the menus.
3. Correct the comments in §5 (firmware/, not touched here).
4. Hooks, each on gen_tx's FREQ carrier with its own bench switch at 0:
   JT9, MarsChat, APRS digipeater (`TXG_SRC_DIGI`), FX.25/IL2P packet,
   fox beacon, emergency APRS beacon, CTCSS for FM voice. 9600 waits for
   the wide FM baseband.
5. Every "built, locked" row: Bruce's bench check, then its switch to 1.
