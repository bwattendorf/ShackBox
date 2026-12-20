# Voice mode settings: audit and the second pass

Branch `cloud/settings-voice2` (2026-12-20, a cloud session with no radio),
the "Settings pass for every mode" (CLAUDE.md, Ideas list), voice side:
SSB, AM, FM, WFM and the digital voice modes D-STAR, DMR, YSF, P25, NXDN,
M17, dPMR. The first try (`cloud/settings-voice`, 2026-12-18) is not used
here; what of it reached master (SET > Voice Modes, bytes 616..634) is
audited below like any other code.

Status: **audit done (this table)**; the build section at the end is
filled in as each piece lands. Nothing here ran on a radio.

## How to read the table

- **Menu**: where the operator sets it today.
- **Saved**: the `struct settings` field (`src/rtos/settings.h`) and its
  byte, or "no" (kept only while the radio is on, or not at all).
- **Read**: the code that uses the saved value (not only the page that
  shows it). A setting that is saved but read by nothing is a **bug**
  (marked BUG).
- **Missing**: what is not there. "TX" means it would change what goes
  on the air: such a setting may only take effect inside the existing
  transmit path (Transmit switch, Max TX Power cap, SWR trip, watchdog,
  tx_guard), and nothing in this pass keys the radio.

## Analog voice: SSB, AM, FM, WFM

| Setting | Modes | Menu today | Default | Saved | Read by | Missing / note |
|---|---|---|---|---|---|---|
| AF gain | all | AF knob | 0 / stock's | `af` (8) | main.c start, radio_volume | - |
| RF gain | all | AF/RF-SQL knob | as stock | `rf` | main.c start | - |
| Squelch | all (one for all modes, as stock) | AF/RF-SQL knob, SQL | as stock | `sql` | main.c start, radio_sql | per-mode squelch not kept (stock has one too: fine) |
| Filter (FIL1..3 choice) | LSB..WFM | FILTER popup, SET > Voice Modes | each mode's default | `vs_filter[8]` (622..629) | voice_radio.c at start (radio_mode_keep) | - |
| Filter widths (FIL presets) | LSB, USB, CW, CW-R, RTTY, AM | FILTER popup | stock's | `fil_preset[6][3]` (320..337) | radio.c radio_filter_word | FM/WFM fixed widths (stock-like) |
| PBT shift | LSB..RTTY | FILTER popup | 0 | `pbt[6]` (338..343) | radio.c | - |
| Filter shape SHARP/SOFT | SSB, CW | SET > Function | SHARP | `rx_soft` (316) | radio.c | - |
| SSB RX HPF / LPF | LSB, USB | SET > Tone Control/TBW | OFF | `ssb_hpf`, `ssb_lpf` (161, 162) | main.c -> radio_ssb_hpf/lpf | AM/FM HPF/LPF: not in the DSP |
| AGC | LSB..AM (FM/WFM fixed) | main screen, SET > Voice Modes | MID | `vs_agc[6]` (616..621) | voice_radio.c | AGC time constants: no DSP word known |
| NB on/off | SSB, AM, CW | FUNCTION | OFF | `vs_funcs` (630) bit | voice_radio.c at start | - |
| NB level / depth / width | as NB | none | stock 50 % / 8 / 50 | no | - | the stock 24 word is known (DSP.md), but our SHARC program does not read it: **needs DSP work (laptop)** |
| NR on/off | SSB, AM, FM | FUNCTION | OFF | `vs_funcs` bit | voice_radio.c | - |
| NR level | as NR | none | 4 (radio.c sends 46000004) | no | - | our SHARC program does not read the 46 word: **DSP work (laptop)** |
| Auto notch | SSB, AM | FUNCTION | OFF | `vs_funcs` bit | voice_radio.c | - |
| Manual notch (position, width) | SSB, AM | none | - | no | - | not in our DSP: **laptop** |
| NB/NR/notch at start | all | SET > Voice Modes | AS LEFT | `vs_funcs_start` (631) | voice_set.c | - |
| WFM stereo / mono | WFM | **none** | stereo (on the phones) | **no** | radio.c reads `radio_wfm_mono` (66 word bit 1), but **nothing sets it** | **BUILT here** (see below) |
| WFM RDS line | WFM | SET > Function | ON | `rds_off` (306) | yes | - |
| WFM de-emphasis (75/50 us) | WFM | none | as our DSP | no | - | DSP work (laptop) |
| Mic gain | SSB, AM, FM (TX) | MULTI | 50 % | `mic_gain` (multi) | main.c, radio_ui -> radio_mic_gain (DSP) | - |
| Compressor on / level | SSB (TX) | FUNCTION COMP, MULTI | OFF / 5 | `comp_on` (408), `comp` | main.c -> radio_comp_* | upstream #47's, as merged |
| ALC | SSB, AM (TX) | none (upstream #47's loop) | - | no | - | not a setting in stock either |
| SSB TX bandwidth (TBW) WIDE/MID/NAR | LSB, USB (TX) | **none** (Tone Control page says "not yet") | MID | **no** | radio.c reads `radio_ssb_tbw` into the 22 word, but **nothing sets it** | **BUILT here** (see below); TX side, only inside the transmit path |
| Monitor level | all (TX) | MULTI | 50 % | `monitor` (multi) | **nothing** | **BUG**: saved, read by no code (no monitor audio path in our DSP). Laptop: a DSP path, or drop it from MULTI |
| RTTY TPF | RTTY (data, listed because it sits in MULTI) | MULTI | OFF | `tpf` | **nothing** | **BUG**: saved, read by none (for the data pass / laptop) |
| VOX (on, gain, anti-VOX, delay) | SSB, AM, FM (TX) | VOX key says "no transmit" | - | no | - | would key the radio: **not built in a cloud pass** (laptop, behind tx_guard, bench) |
| CTCSS / DCS tone (encode) | FM (TX) | none | - | no | - | no tone path on transmit: laptop, bench |
| Tone squelch (TSQL / DCS decode) | FM | none | - | no | - | needs a tone decoder on the receive audio: laptop (PC-testable decoder could be a library crate) |
| Repeater offset / duplex (DUP-/+) | FM | none (D-STAR has DV Repeater Monitor; memories/CHIRP drop offsets) | - | no | - | changes the transmit frequency: tx_guard band check; laptop, bench |
| RX EQ (bass / treble) | SSB, AM, FM | Tone Control says "no EQ in the audio path" | - | no | - | needs a DSP EQ; cloud/presets builds the biquads (library) |
| TX EQ (incl. K9EID / Ragchew presets) | SSB, AM, FM (TX) | Tone Control says "not yet" | - | no | - | cloud/presets (library); firmware hook on the laptop, bench |

## Digital voice

| Setting | Mode | Menu today | Default | Saved | Read by | Missing / note |
|---|---|---|---|---|---|---|
| MY call, note | D-STAR, YSF, M17 | SET > My Station | empty (no TX) | `my_call`, `my_note` (280, 289) | dstar.c, dv_send, hotspot | - |
| UR / R1 / R2 / MY (call routing) | D-STAR | MENU > CS, DR | CQCQCQ / DIRECT | `dv_ur`, `dv_r1`, `dv_r2`, `dv_my`, `dv_note` (180..215) | dstar.c, dr | - |
| Digital squelch (CSQL) | D-STAR | SET > DV Set | OFF | `dv_dsql` | main.c -> dv_set_apply -> D-STAR receiver | DSQL code squelch (stock's DSQL with a code): missing |
| RX history: latest only | all DV | SET > DV Set | all | `dv_rx_latest` | call_log.c | - |
| DV Repeater Monitor shift | D-STAR | SET > DV Repeater Monitor | -600 | `dv_rpt_shift` | dv_rpt_ui (the monitor key) | - |
| Auto reply | D-STAR | MENU > DV A-RPLY | OFF | `dv_reply` | dv_send (nothing sent until bench) | - |
| DTMF speed | FM/DV | MENU > DTMF | 100 ms | `dtmf_speed` | dtmf.c | - |
| Who is calling display | all DV | MENU > CALL | OFF | `call_show` | call_ui.c | - |
| My DMR ID | DMR | SET > My Station | 0 (no TX) | `dmr_id` (296) | dmr.c, hotspot | - |
| RX colour code | DMR | SET > DV Modes | any | `dv_dmr_cc` | dv_filter (dmr.c) | - |
| RX timeslot | DMR | SET > DV Modes | both | `dv_dmr_ts` | dv_filter | - |
| RX talk group | DMR | SET > DV Modes | any | `dv_dmr_tg` (168) | dv_filter | **RX group list: only ONE TG today -> BUILT here** (three more TGs) |
| TX talk group / private contact / CC | DMR | SET > DV Modes (TX) | 91 / none / 1 | `dvtx_dmr_*` (424..) | dv_tx.c (bench lock: fixed values until unlocked) | - |
| Contact list (names from IDS.BIN) | DMR (and NXDN/P25 IDs) | none (IDS.BIN read for caller names only) | - | card file | ids.c (names), hs_lookup | picking a TX contact from IDS.BIN: laptop (page) |
| DG-ID RX / TX, destination | YSF | SET > DV Modes | ALL / 0 / ALL | `dv_ysf_dgid`, `dvtx_ysf_*` | dv_filter, dv_tx | YSF rooms: network side only (hotspot) |
| My P25 ID | P25 | SET > My Station | 0 | `p25_id` | p25.c | - |
| NAC RX / TX, TX talk group | P25 | SET > DV Modes | any / 293 / 1 | `dv_p25_nac`, `dvtx_p25_*` | dv_filter, dv_tx | RX talk-group filter: missing (laptop, small) |
| My NXDN ID | NXDN | SET > My Station | 0 | `nxdn_id` | nxdn.c | - |
| RAN RX / TX, TX group | NXDN | SET > DV Modes | any / 1 / 1 | `dv_nxdn_ran`, `dvtx_nxdn_*` | dv_filter, dv_tx | RX group filter: missing (laptop, small) |
| CAN RX / TX, destination | M17 | SET > DV Modes | any / 0 / ALL | `dv_m17_can`, `dvtx_m17_*` | dv_filter, dv_tx | - |
| Voice on/off, polarity, channel | dPMR | SET > DV Modes > dPMR | on / normal / as tuned | `dpmr_*` (632..634) | dpmr_ui.c / dpmr_rx | dPMR ID and colour code: dPMR is receive only; nothing to set until transmit |
| Vocoder options (AMBE/IMBE/Codec2 gain, etc.) | all DV | none | - | no | - | none exist in the code to set: nothing to build |
| Network rooms / reflectors / passwords | YSF, DMR, M17, D-STAR | MENU > DV GW (hotspot) | none | `hsx_*` (464..615) | hotspot | password masked, never logged (as is) |

## Bugs found by the audit

1. `monitor` (MULTI > MONITOR): saved, read by nothing. Left for the
   laptop (needs a monitor audio path in the SHARC program, or the item
   removed from MULTI); not changed here.
2. `tpf` (MULTI > TPF, RTTY): saved, read by nothing. Data side; noted for
   cloud/settings-digital2 and the laptop.
3. `radio_wfm_mono`: the driver honours it, nothing sets it. Fixed here.
4. `radio_ssb_tbw`: the driver honours it, nothing sets it. Fixed here
   (setting + start + page), default MID as always sent.

## Bytes

The task asked for new bytes 450..599. On master those bytes are already
the DV TX settings (424..463) and the hotspot's (464..615): int16 is
merged and the struct runs to byte 727 (docs/SETTINGS_MAP.md). Writing
there would make every int16 file read wrong. So this branch appends
after 727 instead, from **byte 728**, and **the laptop renumbers them at
the merge** (cloud/settings-digital2 may also take 728 on: one of the two
moves). Every older file (728 bytes or shorter) reads 0 there: each new
setting's default, and Transmit stays as the file has it (OFF unless
saved ON at 344).

## Built on this branch

(filled in as each piece lands)
