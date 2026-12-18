# Voice mode settings: what exists, what is saved, what is read

Status: 2026-12-18, branch `cloud/settings-voice` (cloud session, no radio).
Read from the firmware source on that branch (`firmware/src`), not checked
on a radio. Part of the Ideas item "Settings pass for every mode"; the data
modes are on `cloud/settings-digital` (`docs/SETTINGS_DIGITAL.md`).

"Saved" means a byte in `struct settings` (`firmware/src/rtos/settings.h`,
the card's `\IC-705\SETTINGS.BIN`). "Read" means some code other than the
page that shows it uses the value. A setting that is saved but read by
nothing is a bug and is listed under **Found** below.

## Settings bytes this branch takes

| Bytes | Field | Values | Default (older files read 0) |
|---|---|---|---|
| 400..449 | `pad400[50]` | named padding, saved as 0 | kept free for the laptop's own branches |
| 450..455 | `vs_agc[6]` | each mode's AGC, LSB USB CW CW-R RTTY AM: `RADIO_AGC_*` + 1 | 0: MID |
| 456..463 | `vs_filter[8]` | each mode's filter, LSB .. WFM: index + 1 (1 the widest) | 0: the mode's default (stock's FIL2; FM the widest) |
| 464 | `vs_funcs` | NB 1, NR 2, auto notch 4, as last left | 0: all off |
| 465 | `vs_funcs_start` | 1: NB/NR/notch OFF at every start | 0: as left |
| 466 | `dpmr_voice_off` | 1: dPMR voice muted | 0: voice on |
| 467 | `dpmr_invert` | 1: dPMR polarity inverted | 0: normal |
| 468 | `dpmr_chan` | dPMR446 channel 1..16 | 0: the frequency the radio was on |
| 469..471 | `pad469[3]` | named padding | |

The struct grows from 400 to 472 bytes. **For the merge:** if the laptop's
branches already took bytes from 400 up, move this block (450..471) after
theirs; everything here refers to the fields by name, and the byte numbers
appear only in `settings.h` comments, `tests/test_settings.c` (offset
checks), `tests/test_fpga_choice.c` (struct size) and this table.
`vs_agc` also covers CW, CW-R and RTTY because the AGC key on the main
screen is the same in those modes; the data-mode session should not add a
second AGC byte for them.

Note for `cloud/settings-digital` (bytes 600 and up): `settings.c` reads a
file into a 512-byte buffer (`buf[512]`, 20-byte header), so the struct can
be at most 492 bytes before that buffer must grow. `test_settings` now
checks `HEADER + sizeof(struct settings) <= sizeof buf`.

## The table

Menu names are the firmware's. "Main screen" is the radio screen's keys and
popups (`app/radio_ui.c`).

### SSB, AM, FM, WFM (analog voice)

| Setting | Where | Default | Saved | Read by | Missing / note |
|---|---|---|---|---|---|
| AF gain | AF knob | stock's 0x36 | `af` | radio.c at start | |
| RF gain / squelch | RF/SQL knob | 255 / 0 | `rf`, `sql` | radio.c | squelch is one value for every mode |
| Filter FIL1..3 (and SSB's 5.0k/4.0k with our DSP) | FILTER popup; **SET > Voice Modes** | FIL2 (FM: FIL1) | **new: `vs_filter`** | radio.c (`radio_mode_keep`, then `filter_of`) | was lost at every restart |
| Filter widths (presets per FIL slot) | FILTER popup | stock widths | `fil_preset` | radio.c `radio_filter_word` | AM has no presets for FM |
| Filter shape SHARP/SOFT | FILTER popup, SET > Function | SHARP | `rx_soft` | radio_ui, main.c | SSB and CW only |
| PBT | filter chip | 0 | `pbt` | radio_ui, main.c | not AM/FM |
| AGC FAST/MID/SLOW | AGC key; **SET > Voice Modes** | MID; FM/WFM fixed FAST | **new: `vs_agc`** | radio.c (`mode_agc`) | was lost at every restart |
| NB, NR, auto notch | FUNCTION popup | OFF | **new: `vs_funcs`** | voice_radio.c at start (`radio_funcs`) | were lost at every restart; NB/NR levels not settable (stock default level only) |
| NB/NR/notch at start | **SET > Voice Modes** | AS LEFT | **new: `vs_funcs_start`** | voice_set.c | |
| SSB RX HPF / LPF | SET > Tone Control/TBW | OFF | `ssb_hpf`, `ssb_lpf` | main.c → radio.c passband | |
| AM/FM HPF/LPF, RX bass/treble | SET > Tone Control/TBW (greyed) | – | no | – | no EQ in the DSP's audio path (DSP work) |
| WFM RDS line | SET > Function | ON | `rds_off` | radio_ui | |
| WFM de-emphasis | – | fixed in dsp/wfm.c | no | – | no setting; would need a DSP word |
| FM tone squelch (CTCSS/DCS receive) | – | – | no | – | no tone decoder in the DSP; greyed on the page |
| CTCSS/DCS encode, repeater offset/duplex (FM) | – | – | no | – | transmit side; no tone path, TX not bench-checked. Repeater lists (RPT DIR, CHIRP import, D-STAR DR) carry offsets/tones but nothing applies them in FM |
| RF POWER | MULTI popup | 100 % (clamped by Max TX Power) | `rf_power` | radio.c via tx_guard ceiling | transmit |
| MIC GAIN | MULTI popup | 50 % | `mic_gain` | radio.c mic word | transmit |
| COMP | MULTI popup | 0 (OFF) | `comp` | radio.c 0x6A word | transmit; one of the vhf-fix suspects (int14 DSPPROG) |
| MONITOR | MULTI popup | 50 % | `monitor` | **nothing** | **bug: saved, not read** (no monitor path to the DSP) |
| ALC | – | – | no | – | compiled out (`tx_alc.c`); VA3BPF #47 has his own: prefer his |
| VOX | VOX key | – | no | – | key says transmit not available (`tx_guard` TXG_LOCKED) |
| TX bass/treble, TX bandwidth | SET > Tone Control (greyed) | – | no | – | transmit not bench-checked |
| Transmit, Max TX Power, TOT | SET > Function | OFF, 1 %, 3 min | `tx_enable`, `tx_max_pct`, `tx_tot_min` | tx_guard, tx_enable.c | untouched by this branch |

### Digital voice (D-STAR, DMR, YSF, P25, NXDN, M17, dPMR)

| Setting | Where | Default | Saved | Read by | Missing / note |
|---|---|---|---|---|---|
| My call, note (D-STAR, M17, YSF) | SET > DV My Station | none | `my_call`, `my_note` | dstar.c, m17.c, ysf.c, dprs.c | |
| DMR ID, P25 unit ID, NXDN ID | SET > DV My Station | none | `dmr_id`, `p25_id`, `nxdn_id` | dmr.c, p25.c, nxdn.c | |
| D-STAR UR / R1 / R2 | MENU > CS | CQCQCQ / DIRECT | `dv_ur`, `dv_r1`, `dv_r2` | dstar.c, dr_ui.c | |
| D-STAR MY / note in CS | MENU > CS | ft8_call | `dv_my`, `dv_note` | **only cs_ui (shown)** | **found:** D-STAR transmits with `my_call` (DV My Station), CS shows `dv_my`; and DV Set's CSQL "MY call" uses `ft8_call`. Three "my call" values; should be one |
| Digital squelch (OFF/CSQL) | SET > DV Set | OFF | `dv_dsql` | dv_set.c (applied at start, main.c) | CODE squelch not built |
| RX history latest only | SET > DV Set | ALL | `dv_rx_latest` | call_log.c | |
| Who is calling | FUNCTION popup (DV) | OFF | `call_show` | call_ui.c | |
| DV repeater monitor shift | SET > DV Repeater Monitor | -600 kHz | `dv_rpt_shift` | dv_rpt_ui (its monitor) | |
| DV auto reply, DTMF speed | MENU > DV A-RPLY, DTMF | OFF | `dv_reply`, `dtmf_speed` | their pages only | kept; nothing is sent (transmit), by design |
| DMR talk group, colour code, timeslot | SET > DV Modes > DMR | any | `dv_dmr_tg`, `dv_dmr_cc`, `dv_dmr_ts` | modes/dv_filter.c | receive filter only; no TX talk group / contact list |
| YSF DG-ID | SET > DV Modes > YSF | all | `dv_ysf_dgid` | dv_filter.c | no room/WIRES-X choice |
| P25 NAC | SET > DV Modes > P25 | any | `dv_p25_nac` | dv_filter.c | |
| NXDN RAN | SET > DV Modes > NXDN | any | `dv_nxdn_ran` | dv_filter.c | |
| M17 CAN | SET > DV Modes > M17 | any | `dv_m17_can` | dv_filter.c | no M17 destination / reflector module |
| dPMR voice on/off, polarity, channel | SET > DV Modes > dPMR | on, normal, found | **new: `dpmr_*`** | dpmr_ui.c → dpmr_rx | were lost at every restart; no colour-code filter |
| Hotspot reflector, module, host | MENU > HOTSPOT | none | `hs_ref`, `hs_mod`, `hs_host` | hotspot.c | |
| Vocoder options | – | – | no | – | none exist (AMBE/IMBE/Codec2 fixed); nothing to save |
| DV squelch level per mode, BK/EMR, DV fast data, auto detect | SET > DV Set (greyed) | – | no | – | not built (listed on the page) |

## What this branch built

* **SET > Voice Modes** (new SET group, the last, `P_VOICE`,
  `app/voice_ui.c`): LSB, USB, AM, FM rows with AGC (FM fixed FAST) and
  filter keys, the "< now" mark on the mode the radio is in, and "NB/NR/Notch
  at start: AS LEFT / OFF". Greyed rows say what is not there (monitor,
  CTCSS/DCS and offset, VOX and TX EQ) and where the DV settings are. The
  return key goes back to SET on its row; EXIT as on every page.
* **Kept as left, from anywhere**: the radio task (`app/voice_radio.c`,
  called from `main.c`'s loop and the simulator's) saves the mode's AGC and
  filter and NB/NR/notch whenever they change, whoever changed them (main
  screen, FILTER popup, CI-V, this page), and puts them back at the next
  start before the first `radio_set` (`radio_mode_keep`, new in radio.c).
  A change still waiting for `radio_poll` is not tracked over.
* The page never writes those bytes itself: it sends one request
  (`voice_set_req`) and the radio task saves and applies it, so the
  tracking cannot put an older value back.
* **dPMR**: voice, polarity and the dPMR446 channel are saved and read back.

Nothing here reaches transmit: no new byte is read by `tx_guard` or the
transmit path, Transmit stays OFF by default and after a reset, and the
host test checks that 20000 random states and requests change no byte
outside 450..468.
