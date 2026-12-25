# Transmit hooks: what can send today, what is missing

> **Behind the code (2026-12-21).** Since this was written, most rows in
> §3.2-3.3 got gen_tx hooks (each behind its own bench switch), the BBS
> lock moved to `GEN_TX_BENCH_BBS`, and PTT Lock is OFF by default. The
> current per-mode state, read from the code with `file:line`, is
> [SETTINGS_TX_MATRIX.md](SETTINGS_TX_MATRIX.md).

Written 2026-12-18 on branch `cloud/tx-hooks` (master 06ee5dc) for the
Ideas item "Finish the transmit hooks". **A cloud session with no radio
wrote this by reading the code.** It did not edit `firmware/`. Nothing in
it has been keyed, and no claim here comes from a radio unless CLAUDE.md
records it.

How each claim was checked:

- **[read]**: read in this repo's source, with file and function given.
  The firmware is `firmware/src/` (the ShackBox fork of Open705, as of
  master 06ee5dc). The library is `crates/` and `crates/shackbox-ffi/`.
- **[doc]**: taken from a firmware or library doc (`firmware/docs/HF_TX*.md`,
  `firmware/docs/TX_WATCHDOG.md`, `docs/SSB_TX_PATH.md`, `docs/TX_SAFETY.md`)
  and not checked again line by line.
- **[CLAUDE.md]**: recorded there from Bruce's radio sessions.
- **[inferred]**: follows from the above but was not seen directly.

## 1. One gate for every transmission

Everything that keys goes through one function, `firmware/src/drivers/radio.c`
`tx_poll()`, in the radio task [read]. Requests come in two ways:

- `radio_tx_ask(seconds, TXG_SRC_x)`, used by every caller that keys:
  `app/ft8_tx.c`, `app/rtty_tx.c`, `drivers/cw_key.c`, `app/web_ptt.c` and
  `remote/dsp_cmd.c` (the console's `tx on`) [read];
- the microphone or Bluetooth PTT, read by `ptt_poll()` inside `tx_poll()`
  [read].

A bare write to `radio_want_tx` is only used to *stop* a transmission
(`ft8_tx.c`, `rtty_tx.c`, `dsp_cmd.c` write 0). A request that does not
name its source is held as `TXG_SRC_AUTO`, the strictest rule (`take_ask`)
[read]. `firmware/tools/test_tx_paths.py` checks that the source tree keeps
it that way [doc: TX_WATCHDOG.md].

Before keying, `tx_poll()` checks four things, in this order [read]:

1. **Transmit OFF.** If `tx_guard_enabled()` is 0, `tx_guard_may_key()`
   refuses with `TXG_TX_OFF` for every source, before anything else. The
   switch is SET > Function > Transmit, settings byte 344 [doc]. It is ON only
   when the saved byte is exactly `TXG_ENABLE_ON` (1), so a fresh install
   or a settings reset reads OFF (`tx_guard_enabled_of`).
2. **No transmit path** (`tx_path_at`): 200-400 MHz is receive only.
3. **DV My Station not set** (`radio_tx_check`) for the DV modes.
4. **Everything else in `tx_guard_may_key()`** (`drivers/tx_guard.c/.h`):
   - the region hold;
   - Open705's test FPGA (`TXG_TEST_FPGA`);
   - receive-only DSB/ISB (`TXG_RX_ONLY`);
   - a receive-only page that holds the receiver (`TXG_RX_PAGE`);
   - PTT Lock (ON at every power-on until the 2026-12-19 builds, OFF at
     every start since);
   - the SWR latch and the heartbeat fault;
   - the band plan (US, or Japan's);
   - the time-out timer;
   - each automatic source's limits in `tx_guard_rules[]`: longest
     key-down, tries without a reply, key-ups an hour and the gap between
     them;
   - the automatic-transmit watchdog (`TXG_NO_OPERATOR`: no operator touch
     for 10 min by default).

While keyed, the following hold:

- **Power ceiling.** Every drive is held to `tx_guard_ceiling()`, the lower
  of SET > Function > Max TX Power (1 % by default and after a reset,
  `TX_GUARD_MAX_POWER_DEFAULT`; byte 345 [doc]) and the build's
  `TX_GUARD_POWER_MAX_PCT` (10). This goes through `tx_guard_power()` and
  `tx_guard_drive_target()` [read].
- **SWR.** The drive folds back over 3:1. Over 5:1 the transmitter trips
  and the trip latches. Two checks do this: one in the radio task, and one
  in the 2 ms watchdog interrupt (`tx_guard_swr_fast`) [read, doc].
- **Heartbeat.** If the radio task stops beating, the transmitter is
  forced off (`tx_guard_watch`) [read].

`TXG_SRC_*` (tx_guard.h) lists who keys:

- MIC, BT and ASKED;
- AUTO, FT8, WSPR, BEACON, DIGI, BBS, CW, WEB and RTTY.

WSPR, BEACON, DIGI and BBS have limits ready in `tx_guard_rules[]` but no
caller yet [read].

**So a new hook needs no safety code of its own.** It must ask through
`radio_tx_ask(seconds, its TXG_SRC)`. If its kind is new, it also needs a
row in `tx_guard_rules[]`. Its tests must show the request is refused
while Transmit is OFF and that the ceiling holds. `tests/test_tx_enable.c`
already checks every source for this [doc].

## 2. Three ways onto the air

| Path | What the ARM gives | State | Fits |
|---|---|---|---|
| **Frequency path** (`radio_tx_digital = 1`, the SHARC's digital-mode FM modulator, word 74) | Frequency samples at 24 kHz, Q15 of 4000 Hz (8.192 units a Hz), 3 per call: `struct dv_mode`'s `tx_sample(mic, out[3])` | **Exists** and is used by FT8 and RTTY [read: ft8_tx.c, rtty_tx.c]. In USB a carrier at dial + f is the same signal as an audio tone at f [doc: SSB_TX_PATH.md] | Constant-envelope modes: FSK, MFSK, GFSK, FM-SSTV, AFSK-on-FM, the DV modes' 4FSK/GMSK |
| **CW key line** (SHARC word 71, element queue) | Key-down/up runs from the `cw` keyer | **Exists**: `drivers/cw_key.c` [read] | CW, and other on/off keying [inferred] |
| **SSB audio out** (ARM sound, transmit source 4) | 48 kHz audio | **Compiled out**: `TX_AUDIO_ARM_ENABLED 0` (drivers/radio.h). `radio_tx_audio_source()` refuses [read] | Anything with a changing envelope: PSK, Olivia, Feld Hell, ARDOP/VARA, voice memories, PC audio (source 3) |

So the work splits three ways:

- **Frequency-path modes** need only a firmware hook and a page.
- **SSB-audio modes** wait for SSB audio out, which is SHARC work with its
  own bench checks (docs/SSB_TX_PATH.md).
- **HF modes of any kind** also wait for HF transmit to be bench-checked
  (power, ALC, harmonics). Open705's transmit results so far are on V/UHF
  [doc: SSB_TX_PATH.md].

## 3. Every mode and page

"In firmware" means a page or task that calls `radio_tx_ask` for it today.

### 3.1 Transmits today

All of these are behind Transmit OFF and the rest of §1 [read].

#### Mic voice: SSB, AM, FM on HF and V/UHF

- **Keys:** `radio.c` `ptt_poll`/`tx_poll` (`TXG_SRC_MIC`/`TXG_SRC_BT`).
- **Library:** none.
- **Locks of its own:** PTT Lock at power-on. COMP is new (0x6A). On
  Bruce's radio the int13 DSPPROG runs, so COMP is inactive there
  [CLAUDE.md].
- **Bench:** the weekend bench list's transmit items: HF SSB/AM/FM at 1 %
  into the dummy load, on the stock and test FPGA.

#### DV voice: D-STAR, DMR, YSF, P25, NXDN48/96, M17

- **Keys:** the mic PTT through `tx_poll`. `modes/*.c` `*_tx_sample` →
  `modes/txmod.c` (RRC / GMSK to frequency).
- **Library:** none (Open705's own code).
- **Locks of its own:** SET > DV My Station (`radio_tx_check`). D-STAR DR
  only sets the route (`app/dr.h`).
- **Bench:** Open705 tested these at low power on V/UHF. They have not
  been re-tested on a ShackBox build [CLAUDE.md]: deviation and spectrum
  per mode.

#### FT8

- **Keys:** `app/ft8_tx.c` `ft8_tx_poll` → `radio_tx_ask(14, TXG_SRC_FT8)`,
  `radio_tx_digital = 1`.
- **Library:** `ft8::modulator` (frequency), `sbx_ft8_tx_*`, `ft8::qso`.
- **Locks of its own:** `ft8 unlock` on the console is needed at every
  start (`ft8_tx_locked`). It calls CQ 5 times at most.
- **Bench:** USB at 1 %: tone spacing and GFSK spectrum on the SDR. Check
  decodes on a second receiver.

#### CW, keyer memories (MENU > DIGITAL > KEYER, SEND)

- **Keys:** `drivers/cw_key.c` `cw_key_send` →
  `radio_tx_ask(30, TXG_SRC_CW)`. The keyer is run by `tx_poll`, and
  elements go to the SHARC as word 71. Its only caller is `app/kmem.c`
  `kmem_send`.
- **Library:** `cw` keyer (`sbx_cw_*`), `kmem`.
- **Locks of its own:** CW or CW-R mode only. A key-down over 1.5 s is
  cut.
- **Status:** int14's DSPPROG, which holds word 71, is the suspect in the
  V/UHF receive fault. The radio runs int13's DSPPROG, so CW element
  keying is inactive there [CLAUDE.md].
- **Bench:** keying shape (5 ms ramps) and the T/R hold, at 1 %.

#### RTTY (the RTTY page's TX line)

- **Keys:** `app/rtty_tx.c` `rtty_tx_send` →
  `radio_tx_ask(30, TXG_SRC_RTTY)`, `dv_rtty` on the frequency path.
- **Library:** `rtty::Modulator` (frequency), `sbx_rtty_tx_*`.
- **Locks of its own:** HF, USB or LSB only. Needs the operator's OK.
- **Bench:** shift and mark polarity on the SDR, at 1 % (firmware
  docs/HF_TX_RTTY.md).

#### Web page PTT

- **Keys:** `app/web_ptt.c` → `radio_tx_ask(30, TXG_SRC_WEB)`.
- **Library:** `webptt` (signed commands).
- **Locks of its own:** SET > Function > Web PTT is OFF by default
  (settings byte 399). Needs the console password and the gate's login
  and heartbeat. Held as automatic.
- **Bench:** that a dropped heartbeat unkeys it.

#### Console `tx on [S]`

- **Keys:** `remote/dsp_cmd.c` → `radio_tx_ask(sec, TXG_SRC_ASKED)`.
- **Library:** none.
- **Locks of its own:** USB console only (`tx_guard_console_ok`); 30 s at
  most.
- **Bench:** a bench tool only.

### 3.2 Library transmitter on the frequency path, no firmware hook

These need no new DSP work: a hook, a page and a bench check.

| Mode | Firmware today [read] | Library [read] | Missing | tx_guard source | Bench check |
|---|---|---|---|---|---|
| **FT4** | Receive only. `app/ft8_ui.c` `ft4_refused` ("FT4 is receive only") | **New on this branch:** `ft8::ft4::Modulator` (4-GFSK, BT 1, 24 kHz Q15), `ft4::ms_to_cycle`, and `sbx_ft4_set_message`/`_tx_start`/`_tx_sample`/`_tx_stop`/`_ms_to_cycle` | Hook in `ft8_tx.c` on 7.5 s cycles (the sequencer's timing for FT4 is not checked); lifting `ft4_refused` | `TXG_SRC_FT8` (its 14 s limit covers 5.04 s) or a new one | As FT8. Also, the paper's amplitude ramp on the end symbols cannot be made on this path, so look at the key-up and key-down splatter |
| **WSPR** (2 m first, then HF) | Receive only (`app/wspr_rx.c`) | `wspr::modulator` (frequency, exact 12 units a tone), `sbx_wspr_tx_*`, `c/wspr_mode.c` `dv_wspr` | Hook, page TX, start on an even minute from GPS time, a band/power setting. Rule ready (`TXG_SRC_WSPR`: 120 s, 5 tries) | `TXG_SRC_WSPR` | Tone spacing of 1.46 Hz and drift over 110 s, at 1 %. A second receiver decodes |
| **MarsChat beacon** | Receive only (`wspr_rx.c` hands frames to the monitor) | **New on this branch:** `marschat::tx` (`Beacon`, `encode`, `symbols`), `sbx_marschat_beacon_start`/`_next`/`_next_seq`, and `sbx_wspr_set_symbols` to send them through WSPR's transmitter | Hook as WSPR, one frame a slot, **then the callsign in CW** (frames carry none; 97.119). Chat (acknowledged two-way) is not built | `TXG_SRC_WSPR` | As WSPR. Also the CW ID after the last frame |
| **JT65, JT9** | Nothing (only `include/shackbox_rxmode.h` names them) | `jt65::modulator`, `jt9::modulator` (frequency, and audio), `sbx_jt65_tx_*`, `sbx_jt9_tx_*` | Receive page and transmit hook both missing in firmware | new, or `TXG_SRC_AUTO` | Tone spacing, 1 % |
| **FM Hell** (FSK-Hell) | Receive only (`app/hell_rx.c` is Feld Hell receive) | `hell::fm::FmModulator` (frequency), `sbx_fmhell_tx_*`, `c/fmhell_mode.c` `dv_fmhell` | Hook, a page TX line | new, or `TXG_SRC_AUTO` | Shift and polarity, 1 % |
| **SSTV, all modes** (Martin, Scottie, Robot, PD) | Receive only. The page shows "TX locked, bench first" (`app/sstv_ui.c`, `STR_SSTV_TX_LOCKED_BENCH_FIRST`) | Audio encoder `sstv::Encoder::next_sample`. **New on this branch:** `Encoder::next_freq_q15` and `sbx_sstv_tx_read_freq` (1100-2300 Hz as Q15, so no SSB audio is needed) | Hook (a `tx_sample` wrapper that pulls `sbx_sstv_tx_read_freq`), a picture picker. Up to 4 min key-down (PD180) is longer than the 3 min default TOT, so a source rule is needed | new `TXG_SRC_SSTV` | Deviation/spectrum and image quality on another SSTV receiver, at 1 %. A long key-down's PA temperature |
| **APRS beacon, messages** | Receive only. `app/aprs_rx.h`: "Nothing here sends ... sbx_aprs_tx_pending() ... is called nowhere" | `aprs::afsk::Modulator` (AFSK on FM, frequency), `sbx_aprs_send_position`/`_message`, `c/aprs_mode.c` `dv_aprs`, SmartBeaconing | Hook, a position source (GPS), beacon timer, path setting | `TXG_SRC_BEACON` (rule ready: 5 s, 10 tries) | 1200/2200 Hz tone levels and ±3 kHz deviation on 2 m. A second TNC decodes |
| **APRS digipeater** | Not in firmware | `aprs::digi`, `shackbox_digi.h` (off by default, band-locked) | Hook, settings | `TXG_SRC_DIGI` (rule ready: 30 an hour) | As APRS. Dedupe on air |
| **Packet BBS** | Receive and store only. `app/bbs.c` `BBS_TX_LOCKED` with `#error` if 0 | `bbs`, `ax25link` (one link and the 4-link switch), over the APRS modem | Lifting the lock (deliberately impossible today), the modem's transmit hook, ID every 9 min | `TXG_SRC_BBS` (rule ready) | Connected session with another TNC at 1 % on 2 m. Part 97.221 automatic-control band lock |
| **Packet terminal** | No terminal page | `ax25link` (`sbx_ax25_*`, `sbx_axsw_*`) | Page, keyboard, hook | `TXG_SRC_ASKED`-like (operator), or new | As BBS |
| **Fox beacon** | Not built (the hound side, `apps/fox/fox_ui.c`, is receive only) | `cw` keyer | A timer and text, sent through `cw_key_send` | `TXG_SRC_CW` or new `FOX` | As CW. Long unattended runs: automatic-control rules |
| **Satellite FM uplink** | Receive only (`apps/sat/sat_tune.h`: downlink Doppler) | `sat` (pass, Doppler) | Split uplink with Doppler, CTCSS, half duplex | MIC (operator PTT) | Uplink frequency accuracy, 1 %. Never against a live bird until checked |
| **Christmas start-up Morse** | Not built | `cw` keyer timing | Sidetone only: must **never** key (an Ideas item) | must not ask | That `tx_guard` sees no request |

### 3.3 Waiting for SSB audio out (`TX_AUDIO_ARM_ENABLED 0`)

| Mode | Library [read] | Why not the frequency path | Missing |
|---|---|---|---|
| PSK31/63/125 | `psk::Modulator` (12 kHz audio, cosine-shaped BPSK), `sbx_psk_tx_*` | Phase reversals pass through zero amplitude | SSB audio out, hook, page TX |
| Olivia | `olivia::Modulator` (audio, overlapping Hann bursts), `sbx_olivia_tx_*`; frequency samples `fill_freq`, `sbx_olivia_tx_freq` (2026-12-18) | The audio's overlapping bursts beat in amplitude; the frequency output is a different, constant-envelope waveform (tones gliding into each other) that our receiver reads; no other Olivia program tried | Hook and page TX for the frequency output; SSB audio out for the standard waveform |
| Feld Hell | `hell::Modulator` (24 kHz audio, on/off keyed tone), `sbx_hell_tx_*` | On/off keyed | As PSK. [inferred] It might be sent instead as on/off carrier keying through the CW key line (pixels 8.16 ms; the queue is 1 ms), not tried |
| WEFAX | `wefax::tx` (audio, phase-continuous FM; frequency samples with `next_freq_q15`, `sbx_wefax_tx_read_freq`) | Constant-envelope: it can use the frequency path (output built 2026-12-18, read back by our receiver only, not bench tested) | Hook and page TX |
| ARDOP (and Winlink over it) | `ardop` modulator (12 kHz audio, 1-8 carriers PSK/QAM), `sbx_ardop_tx_*`, ARQ | Multi-carrier | SSB audio out, PTT timing, host side. Winlink B2F not built |
| Voice memories SEND | `voicemem` (playback only) | Audio | `app/vmem.h`: SEND locked until `TX_AUDIO_ARM_ENABLED` |
| USB audio from a PC (WSJT-X/fldigi) | none | Audio (SHARC source 3 exists) | `radio_tx_audio_source(3)` gated off; `app/usb_audio.c` is receive-to-PC only |
| DSB / ISB transmit | `sideband` `sbx_dsb_tx_process`/`sbx_isb_tx_process` (audio to I/Q, "TRANSMIT IS LIBRARY ONLY") | Needs an I/Q path to the SHARC | `tx_guard` refuses SSB keying while DSB/ISB is chosen (`TXG_RX_ONLY`); a SHARC I/Q input, then lifting that |

### 3.4 Missing more than a hook

- **IL2P, FX.25** (`il2p`, `fx25`): the encoders give bytes. Both headers
  say the APRS modulator's `send()` cannot send them, because it stuffs
  bits and adds an FCS itself. They need a raw-bit mode in
  `aprs::afsk::Modulator` (FX.25: LSB first, NRZI, no stuffing; IL2P: MSB
  first, no NRZI), then the packet hook. Not added here: it changes the
  APRS modem's core, and that wants its own branch and review.
- **G3RUH 9600** (`g3ruh`, receive only): transmit is direct FM of the
  filtered, scrambled NRZI. At 24 kHz that is 2.5 samples a bit. Whether
  the SHARC's FM modulator passes about 4.8 kHz of baseband is unknown.
  This waits for the same DSP work as 9600 receive.
- **dPMR** (`dpmr`, receive only): voice needs an AMBE+2 encoder, and
  there is none. The page holds the receiver as a receive-only page
  (`TXG_RX_PAGE`).
- **Antenna sweep** (`antenna`, `sbx_ant_*`): no firmware caller. The
  library allows nothing until ranges are added. It needs a low-power
  carrier step through `tx_poll` with SWR read-back, and its own source
  rule.
- **Hotspot / DV GW reflector transmit**: `app/hotspot.c` and `dextra.c`
  are receive only. They send only DExtra link and keep-alive packets,
  which are network, not RF. Sending to a reflector, and an MMDVM modem
  mode, are not built.
- **Emergency mode** (`app/emg.c`): "Never transmits". APRS beaconing
  from it would use the APRS hook above.
- **Contest and Field Day**: `app/contest_ui.h` is "Logging only: nothing
  on this page keys". A CW keyer on it would reuse `kmem`/`cw_key_send`.
  The Field Day page is left out of int14.
- **DTMF**: `app/dtmf.h`: "Nothing is sent". On FM the two tones become
  frequency samples (the deviation times their sum), which the frequency
  path takes. A generator would be a small library piece. It is not added
  because no page would use it yet.
- **CI-V**: `app/civ.c` answers "transmitting?" (0x1C) read only, and
  refuses setting it (NG). Keying over CI-V would be a new source and
  needs Bruce's decision.
- **AUTO TUNE, XFC, VOX**: `tx_guard_feature` always answers
  `TXG_LOCKED` [read].

### 3.5 Never transmit

These are refused by design and stay that way:

- **ACARS / airband.** `apps/acars/acars_ui.c` is receive only. Airband transmit
  refusal is tested for all six channels [CLAUDE.md]. Transmitting there
  is not allowed for amateurs.
- **Scanner.** `app/scanner.c`: "Receive only: nothing here keys or
  transmits".
- **NAVTEX** (`apps/navtex/navtex_*`, `crates/navtex`). Receive only.
- **AIS, POCSAG, dPMR pages.** These are receive-only pages:
  `tx_guard_set_rx_page` refuses every keying while one holds the receiver
  (`TXG_RX_PAGE`, via `app/voc_cmd.c` `voc_link_listen`) [read].
- **BPSK1200 satellite telemetry** (`crates/bpsk1200`). A downlink format.
  Receive only.
- **800 MHz receive test build.** Not built. When it is, its transmit is
  to be hard-disabled in that build.
- **VARA HF.** `crates/vara` is a monitor that never transmits or
  connects. VARA transmit (XARA) is a separate research item that waits
  for Bruce's decision.
- **WFM, RDS.** `tx_guard_emission` gives no emission for WFM
  (`TXG_NO_MODE`) [read].
- **Encrypted anything.** No encoder sets an encryption flag. MarsChat's
  `tx::encode` refuses `FLAG_ENCRYPTED`. P25 encrypted calls are skipped
  on receive.
- **The 200-400 MHz receive range.** `tx_path_at` refuses it [read].

## 4. Missing hooks, by effort and value

Effort is for the firmware hook, on the PC, before the bench. Every row
then needs Bruce at the bench: dummy load, 1 %, the SDR watching.

| # | Hook | Effort | Value | Needs first |
|---|---|---|---|---|
| 1 | **WSPR transmit** (2 m 144.489, then HF) | Small: `dv_wspr` exists. Copy FT8's hook (even-minute start, `TXG_SRC_WSPR`) | High: a beacon, propagation, and first proof of the frequency path at 2 m | GPS time on the page. 2 m first because V/UHF transmit is the tested side |
| 2 | **FT4 transmit** | Small: the library is done here. Reuse FT8's hook and sequencer on 7.5 s cycles | High (contests) | The FT8 hook bench-checked first; the qso sequencer's timing for 7.5 s |
| 3 | **APRS beacon** (then messages) | Small to medium: `dv_aprs` exists. Add a beacon timer, GPS position and SmartBeaconing | High (the original goal: APRS maps) | 2 m deviation check |
| 4 | **SSTV transmit** | Medium: the frequency output is here. Add a picture picker and a long key-down rule | Medium-high (ISS events need receive only; transmit is fun) | A source rule over the 3 min TOT, PA heat at 1 % |
| 5 | **MarsChat beacon** | Small once WSPR's hook exists: frames per slot and a CW ID after | Low-medium (niche) | #1 |
| 6 | **Fox beacon** | Small: a timer around `cw_key_send` | Medium (fox hunts) | CW keying back in DSPPROG (vhf-fix) |
| 7 | **JT65/JT9, FM Hell** | Small each (`dv_*` style wrappers), plus receive pages | Low | — |
| 8 | **APRS digipeater, packet terminal, BBS on air** | Medium: the switch, the store and lifting `BBS_TX_LOCKED` | Medium | #3, Part 97.221 reading |
| 9 | **SSB audio out** (unlocks PSK, Olivia, Feld Hell, ARDOP/Winlink, voice memories, USB audio, DSB/ISB) | Large: SHARC transmit source 4, a limiter, `TX_AUDIO_ARM_ENABLED` bench checks | Very high (many modes at once) | HF transmit bench-checked (power, ALC, harmonics) |
| 10 | **Antenna sweep** | Medium: carrier steps with SWR read-back | Medium | Power at the very lowest point bench-checked |
| 11 | **FX.25/IL2P on air** | Medium: a raw-bit AFSK mode in the library, then #8 | Low-medium | #8 |
| 12 | **Satellite FM uplink** | Medium-large: split, Doppler and tone | Medium | Satellite receive proven on a real pass |
| 13 | **Hotspot/reflector transmit, MMDVM modem** | Large | High for DV users | The DV modes re-tested on ShackBox |
| 14 | **G3RUH 9600, dPMR voice** | Large (DSP, vocoder) | Low | DSP work |

## 5. Library transmit pieces added on this branch

All three give samples or symbols only. None keys anything, and each is
documented that way in rustdoc and in the C headers.

1. **FT4 frequency modulator**: `crates/ft8/src/ft4.rs` `Modulator`,
   `tone_q15`, `ms_to_cycle`, `TX_*`. The C side is in `ft4_if.rs` and
   `include/shackbox_ft4.h` (`sbx_ft4_set_message`, `_set_offset_hz`,
   `_ms_to_cycle`, `_symbols_sent`, `_tx_pending`, `_tx_start`,
   `_tx_sample`, `_tx_stop`). It works like FT8's: Gaussian frequency
   pulses with the paper's BT = 1, 1152 samples a symbol at 24 kHz, and
   tones of 170.67 units rounded per tone (under 0.05 Hz off).
2. **SSTV frequency output**: `sstv::Encoder::next_freq_q15` and
   `sbx_sstv_tx_read_freq`. It gives the same tone as the audio output, as
   Q15 of 4000 Hz.
3. **MarsChat beacon frames**: `crates/marschat/src/tx.rs` (`encode`,
   `code_of`, `symbols`, `Beacon`). The C side is
   `sbx_marschat_beacon_start`, `_next` and `_next_seq`, plus
   `sbx_wspr_set_symbols` so WSPR's existing transmitter sends them.

Tests and counts are in `docs/cloud/tx-hooks.md`.

## 6. What was not checked

- Nothing was run on a radio or the emulator. The firmware was only read.
- The new transmitters were checked only against this repo's own
  receivers (FT4, SSTV, MarsChat/WSPR), never against WSJT-X, an SSTV
  program or mcHF. The FT4 cycle start of 0.5 s is assumed, as in
  `ft4.rs`.
- Whether the SHARC's FM modulator in USB really puts a frequency sample
  f at dial + f with no filtering that matters (for FT4's GFSK and SSTV's
  fast steps) is taken from docs/SSB_TX_PATH.md and FT8's design. It was
  not measured.
- The table of "transmits today" rests on a grep of `radio_tx_ask`,
  `radio_want_tx` and `TXG_SRC_` in `firmware/src` (tests and the
  simulator left out). A caller that keys some other way would be missed.
  `firmware/tools/test_tx_paths.py` claims to catch that, but it was not
  run here.
