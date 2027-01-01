# Voice mode settings: audit and the second pass

Branch `cloud/settings-voice2` (2026-12-20, a cloud session with no radio),
the "Settings pass for every mode" (CLAUDE.md, Ideas list), voice side:
SSB, AM, FM, WFM and the digital voice modes D-STAR, DMR, YSF, P25, NXDN,
M17, dPMR. The first try (`cloud/settings-voice`, 2026-12-18) is not used
here; what of it reached master (SET > Voice Modes, bytes 616..634) is
audited below like any other code.

Status: **audit done; three settings built** (WFM stereo/mono, SSB TX
bandwidth, DMR RX group list; see "Built on this branch"). Nothing here
ran on a radio.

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
| NB level / depth / width | as NB | SET > Voice Modes, the NB row (LVL, WID, DPT) | stock 50 % / 8 / 50 | `vs_nb_level`, `vs_nb_width`, `vs_nb_depth` (865..867) | voice_radio -> rx_dsp (stock's 24 word), dsp/nb.c | built on sharc-rx (docs/SHARC_RX.md); radio check pending |
| NR on/off | SSB, AM, FM | FUNCTION | OFF | `vs_funcs` bit | voice_radio.c | - |
| NR level | as NR | SET > Voice Modes, the NB row's NR LVL | 4 (46000004) | `vs_nr_level` (868) | voice_radio -> rx_dsp (stock's 46 word), dsp/nr.c | built on sharc-rx (docs/SHARC_RX.md); radio check pending |
| Auto notch | SSB, AM | FUNCTION | OFF | `vs_funcs` bit | voice_radio.c | - |
| Manual notch (position, width) | SSB, CW, AM | FUNCTION > FILTERS | OFF, 1000 Hz, MID | `rxf_notch`, `rxf_flags` | voice_radio.c | radio check pending |
| NB/NR/notch at start | all | SET > Voice Modes | AS LEFT | `vs_funcs_start` (631) | voice_set.c | - |
| WFM stereo / mono | WFM | SET > Voice Modes (new) | stereo (on the phones) | `vs_wfm_mono` (760) | voice_radio.c -> radio_wfm_mono (66 word bit 1); before: nothing set it | **BUILT here** |
| WFM RDS line | WFM | SET > Function | ON | `rds_off` (306) | yes | - |
| WFM de-emphasis (75/50 us) | WFM | SET > Voice Modes (right of WFM on phones) | AUTO: 75 us on the US plan, 50 us elsewhere | `vs_wfm_deemph` (864) | voice_radio -> rx_dsp (5D 01 word), dsp/wfm.c | built on sharc-rx (docs/SHARC_RX.md); radio check pending |
| Mic gain | SSB, AM, FM (TX) | MULTI | 50 % | `mic_gain` (multi) | main.c, radio_ui -> radio_mic_gain (DSP) | - |
| Compressor on / level | SSB (TX) | FUNCTION COMP, MULTI | OFF / 5 | `comp_on` (408), `comp` | main.c -> radio_comp_* | upstream #47's, as merged |
| ALC | SSB, AM (TX) | none (upstream #47's loop) | - | no | - | not a setting in stock either |
| SSB TX bandwidth (TBW) WIDE/MID/NAR | LSB, USB (TX) | SET > Voice Modes (new) | MID | `vs_ssb_tbw` (761) | voice_radio.c -> radio_ssb_tbw (22 word); before: nothing set it | **BUILT here**; TX side, only inside the transmit path |
| Monitor level | all (TX) | MULTI | 50 % | `monitor` (multi) | voice_set -> rx_dsp (5D 03 word), dsp/mon.c | built on sharc-rx (docs/SHARC_RX.md): to the headphones only, on/off SET > Voice Modes MON (byte 869); radio check pending |
| RTTY TPF | RTTY (data, listed because it sits in MULTI) | MULTI | OFF | `tpf` | voice_radio -> rx_dsp (5D 02 word, with the RTTY page's shift), dsp/tpf.c | built on sharc-rx (docs/SHARC_RX.md); radio check pending |
| VOX (on, gain, anti-VOX, delay) | SSB, AM, FM (TX) | VOX key says "no transmit" | - | no | - | would key the radio: **not built in a cloud pass** (laptop, behind tx_guard, bench) |
| CTCSS / DCS tone (encode) | FM (TX) | FUNCTION > TONE (TONE / TSQL / DTCS), MULTI's TONE (the tone or code) | OFF, 88.5 Hz, 023 N | `tone_mode` 952, `tone_ctcss` 953, `tone_dcs` 954, `tone_dcs_inv` 956 | main.c -> radio_tone -> radio.c tone_send (5C word) -> dsp/tonesq.c, added after tx.c's speech low-pass | **BUILT** (branch ctcss, docs/TONE_SQUELCH.md); host-tested, bench check pending; never on data sounds |
| Tone squelch (TSQL / DCS decode) | FM | the same (TSQL, DTCS) | OFF | the same bytes | dsp/tonesq.c on nfm.c's discriminator -> the S-meter word's bits 14..0 -> radio.c squelch() (tone_sql.c's gate: 150 ms to open, 200 ms to shut) | **BUILT** (branch ctcss); host-tested, check with another radio pending |
| Repeater offset / duplex (DUP-/+) | FM | none (D-STAR has DV Repeater Monitor; memories/CHIRP drop offsets) | - | no | - | changes the transmit frequency: tx_guard band check; laptop, bench |
| RX EQ (bass / treble) | all | FUNCTION > FILTERS | 0, 0 | `rxf_tone` | voice_radio.c | radio check pending |
| CW peak filter | CW | FUNCTION > FILTERS | OFF, 160 Hz | `rxf_flags` | voice_radio.c | radio check pending |
| TX EQ (incl. K9EID / Ragchew presets) | SSB, AM, FM (TX) | Tone Control says "not yet" | - | no | - | cloud/presets (library); firmware hook on the laptop, bench |

## Digital voice

| Setting | Mode | Menu today | Default | Saved | Read by | Missing / note |
|---|---|---|---|---|---|---|
| MY call, note | D-STAR, YSF, M17 | SET > My Station | empty (no TX) | `my_call`, `my_note` (280, 289) | dstar.c, dv_send, hotspot | - |
| UR / R1 / R2 / MY (call routing) | D-STAR | MENU > DV > CS, DR | CQCQCQ / DIRECT | `dv_ur`, `dv_r1`, `dv_r2`, `dv_my`, `dv_note` (180..215) | dstar.c, dr | - |
| Digital squelch (CSQL) | D-STAR | SET > DV Set | OFF | `dv_dsql` | main.c -> dv_set_apply -> D-STAR receiver | DSQL code squelch (stock's DSQL with a code): missing |
| RX history: latest only | all DV | SET > DV Set | all | `dv_rx_latest` | call_log.c | - |
| DV Repeater Monitor shift | D-STAR | SET > DV Repeater Monitor | -600 | `dv_rpt_shift` | dv_rpt_ui (the monitor key) | - |
| Auto reply | D-STAR | MENU > DV > DV A-RPLY | OFF | `dv_reply` | dv_send (nothing sent until bench) | - |
| DTMF speed | FM/DV | MENU > TOOLS > DTMF | 100 ms | `dtmf_speed` | dtmf.c | - |
| Who is calling display | all DV | MENU > CALL | OFF | `call_show` | call_ui.c | - |
| My DMR ID | DMR | SET > My Station | 0 (no TX) | `dmr_id` (296) | dmr.c, hotspot | - |
| RX colour code | DMR | SET > DV Modes | any | `dv_dmr_cc` | dv_filter (dmr.c) | - |
| RX timeslot | DMR | SET > DV Modes | both | `dv_dmr_ts` | dv_filter | - |
| RX talk group | DMR | SET > DV Modes | any | `dv_dmr_tg` (168), group list `dv_dmr_tg_more` (764..775) | dv_filter | RX group list (three more TGs) **BUILT here**: RX GRP key |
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
| Network rooms / reflectors / passwords | YSF, DMR, M17, D-STAR | MENU > DV > DV GW (hotspot) | none | `hsx_*` (464..615) | hotspot | password masked, never logged (as is) |

## Bugs found by the audit

1. `monitor` (MULTI > MONITOR): saved, read by nothing. Left for the
   laptop (needs a monitor audio path in the SHARC program, or the item
   removed from MULTI); not changed here. Built since on branch sharc-rx
   (docs/SHARC_RX.md, the transmit monitor).
2. `tpf` (MULTI > TPF, RTTY): saved, read by nothing. Data side; noted for
   cloud/settings-digital2 and the laptop. Built since on branch sharc-rx
   (the SHARC's twin peak filter, docs/SHARC_RX.md).
3. `radio_wfm_mono`: the driver honours it, nothing sets it. Fixed here.
4. `radio_ssb_tbw`: the driver honours it, nothing sets it. Fixed here
   (setting + start + page), default MID as always sent.

## Bytes

**int17 (renumbered at the merge, docs/SETTINGS_MAP.md):** these bytes
are now **760..775** (WFM mono 760, TBW 761, padding 762..763, the DMR
RX group list 764..775), after the Start-up Morse bytes 728..759. The
text below tells the branch's own numbering.

The task asked for new bytes 450..599. On master those bytes are already
the DV TX settings (424..463) and the hotspot's (464..615): int16 is
merged and the struct runs to byte 727 (docs/SETTINGS_MAP.md). Writing
there would make every int16 file read wrong. So this branch appends
after 727 instead, from **byte 728**, and **the laptop renumbers them at
the merge** (cloud/settings-digital2 may also take 728 on: one of the two
moves). Every older file (728 bytes or shorter) reads 0 there: each new
setting's default. Transmit is byte 344's alone (docs/MENUS.md).

## Built on this branch

| Bytes | Field | Setting | Menu | Default (old files, reset) | Read by |
|---|---|---|---|---|---|
| 760 (728 on the branch) | `vs_wfm_mono` | WFM on the phones: STEREO / MONO (exactly 1 = MONO) | SET > Voice Modes, "WFM on phones" | STEREO | voice_radio.c -> `radio_wfm_mono` (the 66 word, radio_key_poll) at start and on a change |
| 761 (729) | `vs_ssb_tbw` | SSB TX bandwidth WIDE / MID / NAR (TBW + 1) | SET > Voice Modes, "SSB TX bandwidth" | MID (what was always sent) | voice_radio.c -> `radio_ssb_tbw` before the first radio_set; a change sets `radio_want_passband` so SSB's 22 word goes again. Only the SHARC's tx.c reads that byte: TX audio passband only |
| 762..763 (730..731) | `pad762` | padding, saved 0 | - | 0 | - |
| 764..775 (732..743) | `dv_dmr_tg_more[3]` | DMR RX group list: up to 3 talk groups heard besides the Talk Group row's | SET > DV Modes > DMR, "RX GRP" key (entry, SPACE apart, "-" none) | empty | dv_filter.c dvf_load -> `dvf_dmr_lc_ok` in dmr.c; idle while the Talk Group row is ANY |

Commits: `603a387` (WFM mono, TBW), `bf63a13` (DMR RX group list).

Also changed: SET > Voice Modes rows are 2 px tighter to fit the two new
rows, and its "not yet" lines are three (Monitor; tones, offset, VOX, EQ;
digital voice) instead of four (`VOICE_VOX_EQ` and `VOICE_NOT_YET_TONES`
merged into `VOICE_TONES` + `VOICE_NOT_YET_TX`). `dig_cfg.c`'s assert now
checks that the data pages' bytes end at 727 instead of "are the last".
New strings in en.txt and ja.txt (both, as test_lang_font requires).

### Tests that ran (this cloud container, 2026-12-20)

- `test_voice_set` 710717 checks, 0 failed: new `test_wfm_tbw` (old
  files and every byte value read a valid default; requests kept; applied
  at start and after a power cycle; TBW asks for the passband words, WFM
  does not; Transmit and Max TX Power untouched), and the random
  "nothing else changes" test now allows only bytes 616..634 and 728..729.
- `test_settings` 3500 checks, 0 failed: offsets 728/729/730/732, size
  744; new `test_voice2_fields` (files of 0, 344, 640, 727, 728 bytes,
  version 1 and 2, full of 0xFF: the new bytes read 0, Transmit OFF, a
  version 2 int16 file's own byte 727 still read; values saved and read
  back).
- `test_dv_filter` 60253 checks, 0 failed: new `group_list` (the filter,
  ANY idle, the strict parse and twelve refused texts, the text round
  trip, settings store/load, an older file, damaged bytes over 20000
  random rounds).
- `test_dig_cfg`, `test_fpga_choice`, `test_dv_tx`, `dv_area`, the lang
  checks (`test_lang`, `test_lang_font`, `test_tr_choice`,
  `test_format_subset`, `lang gen --check`): 0 failed.
- The full host suite (`make -C src test`, default build folder, with
  dosfstools installed for the FAT tests): **2436418 checks, 0 failed**
  (run after the DMR group list commit; the Tone Control string change
  after it was checked with the lang tests and the simulator build).
- The simulator built (`make -C src sim`, no SDL) and ran
  `sim/scripts/voice.txt` (updated touch points; the page with STEREO/MID,
  then MONO/NAR) and the new `sim/scripts/dmr_group.txt` (RX GRP entry,
  saved, a fourth talk group refused, Talk Group back to ANY). The shots
  were looked at; they are not committed.

Not run: anything on a radio; the ARM build (no arm-none-eabi toolchain
in this container), so RAM and stack figures for the changes are not
measured (the code adds 16 bytes to the settings, about 0.5 kB of code,
no task stack use beyond a 96-byte line buffer in the gui task).

## What remains (for the laptop)

1. **Renumber**: done at the int17 merge (760..775, docs/SETTINGS_MAP.md).
2. **On the radio**: SET > Voice Modes WFM MONO with the phones in (stereo
   broadcast heard in mono), back to STEREO; TBW: the 22 word's low byte
   (`dsp words` or the console log) 13/19/1C on WIDE/MID/NAR in USB; DMR
   RX GRP with a real repeater: group calls to a listed talk group play,
   others held back (the page's "held back" count).
3. **Bench (Bruce, dummy load, 1 %, SDR)**: TBW's effect on the SSB
   transmit passband (WIDE 100..2900, MID 300..2700, NAR 500..2500 are the
   SHARC's inferred edges): check no splatter at WIDE.
4. **`monitor`** (MULTI > MONITOR, a touch ON/OFF, #179): built on branch sharc-rx, the
   SHARC's transmit monitor to the headphones, receive side only
   (docs/SHARC_RX.md); radio check pending.
5. **`tpf`** (MULTI > TPF): built on branch sharc-rx, the SHARC's twin
   peak filter in RTTY (docs/SHARC_RX.md); radio check pending.
6. **NB level/depth/width**: built on branch sharc-rx (docs/SHARC_RX.md;
   our SHARC program's own blanker, stock's 24 word); radio check pending.
   **NR level**: built on branch sharc-rx (our own small NR, stock's 46
   word); radio check pending. **Manual notch**: stock's word is known
   (docs/ic705/DSP.md), but our SHARC program does not read it.
7. **WFM de-emphasis** (75/50 us): built on branch sharc-rx (docs/SHARC_RX.md);
   radio check pending.
8. **P25 RX talk-group filter, NXDN RX group filter**: the receivers report
   the destination (dvf_heard_ids); a filter like DMR's talk group needs
   the receive-side gate in p25.c / nxdn.c and a row on their pages.
9. **D-STAR DSQL with a code** (stock's DSQL/CSQL pair): only CSQL is there.
10. **DMR contact list from IDS.BIN**: picking the TX contact or an RX talk
    group from a list on the page.
11. **Transmit-side settings, not built in a cloud pass** (they key or
    change what goes on the air): VOX, CTCSS/DCS encode, repeater offset
    and duplex, TX EQ (cloud/presets builds the K9EID/Ragchew/Flat/user
    biquads as a library), RX EQ (needs a DSP EQ), tone squelch decode
    (a PC-testable decoder could be a library crate first).
12. The nightly UI test should walk SET > Voice Modes' two new keys and
    DV Modes > DMR's RX GRP key.
