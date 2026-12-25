# IC-9700: what of ShackBox carries over

Written 2026-12-25 on branch `port-ic9700`, from this branch's source at
94cc2a49. Read with docs/ports/IC9700.md, which has the evidence and the
source numbers (S1...). Nothing here ran on an IC-9700.

## Summary

| Verdict | Files | Meaning |
|---|---|---|
| Works as is | 319 | The file needs no change, **once the drivers under it exist** |
| Needs a setting | 70 | Radio-specific values or limits: a table, a folder name, a second receiver |
| Needs a new driver | 56 | Talks to hardware the 9700 does differently |
| Cannot work | 58 | The part is missing, or the band is |

503 C and assembler files, each counted once (30-odd of "cannot work" are the
SHARC program). The count shows where the work is, **not how much**: the 56
driver files are most of it, and "works as is" is worth nothing before them.

Three things decide the port:

1. **The radio driver.** `drivers/radio.c` and what surrounds it must be
   replaced. GM4BRI has one that receives (S1). We have not seen it.
2. **One receiver is built in.** About 120 files read a single global
   `struct radio_state` (docs/PORTING.md on branch `cloud/porting-receivers`). The 9700 has two.
3. **No Wi-Fi module means no IP stack and no TLS.** Every network feature
   waits on a new one.

## 8. Every module and page

"Why" says what it depends on. Files are named without `.c`.

### Hardware layer: `drivers/`

| What | Verdict | Files | Why |
|---|---|---|---|
| Transmit and receive control | **Needs a new driver** | `radio`, `rf`, `dsp`, `dsp_load`, `play_tx`, `codec_info` | The heart of the port. All of it speaks to the 705's SHARC, port-6 serial chain and one receiver. The 9700 needs its own, for two receivers, driving the FPGA |
| FPGA link | **Needs a new driver** | `fpga_link`, `fpga_test` | The words belong to VA3BPF's 705 design. The 9700's FPGA has others |
| Receive options sent to the DSP | **Needs a new driver** | `rx_dsp`, `ssb_rx`, `passband`, `filpreset`, `tone_sql`, `fm_sql`, `alc_peak` | The arithmetic is reusable. The words go to our SHARC program, which does not exist on a 9700; what the FPGA offers instead is not public |
| Band scope and audio input | **Needs a new driver** | `scope_rx`, `audio_pair`, `call_rx` | SSIF3 is also used on the 9700 (S5), but the frames differ, and there are two scopes |
| Sub CPU, keys, dials | **Needs a new driver** | `sublink`, `keys`, `dials`, `input` | A different STM32 program, more keys, two AF/RF knobs, a front CPU of its own |
| Display and touch | **Needs a new driver** | `lcd`, `touch` | The CPU's display unit is the same; panel timing, size and touch chip are not public |
| Power and slow signals | **Needs a new driver** | `power`, `adc`, `i2c`, `flash_wait` | Same CPU blocks, other pins. The way to switch off and wake is not known |
| SD card | **Needs a new driver** | `sd` | The CPU has the same controller; pins and slot power differ |
| Settings memory | **Needs a new driver** | `eeprom` | Two chips of the same type as the 705's. Address and layout to check. Read only, as here |
| USB | **Needs a new driver** | `usb`, `usb_desc` | On the 705 the socket goes to the CPU. On the 9700 this is not public |
| GPS | **Needs a new driver** | `gps` | No receiver inside. The NMEA reader stays; the source becomes the DATA jack or USB |
| Transmit rules | Works as is | `tx_guard`, `txfreq`, `duplex`, `vox`, `cw_key` | No hardware in them. tx_guard needs its own band tables (built, see Part 3) and must be told which receiver transmits |
| Band records | **Needs a setting** | `radio_band` | Bands and steps are the 705's: HF to 70 cm. Needs 2 m, 70 cm, 23 cm and one record per receiver |
| Watchdog | Works as is | `wdt` | Same CPU. Off by default, as now |
| Bluetooth | **Cannot work** | `bt`, `bt_frames` | No Bluetooth module |
| Battery charger | **Cannot work** | `charger` | No battery |
| 800 MHz receive | **Cannot work** | `rx800` | Uses the 705's oscillator chip |

### Network: `wifi/`

| What | Verdict | Files | Why |
|---|---|---|---|
| The network chip | **Needs a new driver** | `nwp`, `wifi`, `netcon` | TI's Wi-Fi module does the whole IP stack and TLS. The 9700 needs an Ethernet driver and our own IP stack |
| Outgoing connections | **Needs a new driver** | `tcp_client`, `tcp_stream`, `udp_bcast`, `udp_peer`, `udp_psk` | The interfaces stay; the inside is the module's socket calls. tcp_stream also needs our own TLS |
| Web server, pages, passwords, TCI | Works as is | `web`, `web_enc`, `web_guard`, `web_sess`, `web_page`, `bbs_page`, `hamclock_page`, `tci`, `tci_server` | Above the sockets. The page shows one receiver; web.c draws the 705's keys |

### Digital voice: `modes/`

| What | Verdict | Files | Why |
|---|---|---|---|
| DMR, YSF, P25, NXDN, M17, FreeDV and their vocoders | Works as is | `c2enc`, `crc`, `dmr`, `dmr_demod`, `dmr_l2`, `dprs`, `dsp_math`, `dstar_core`, `dv_call`, `dv_filter`, `fsk4`, `m17`, `m17_core`, `m17_demod`, `nxdn`, `nxdn_core`, `p25`, `p25_demod`, `p25_fec`, `p25_frame`, `p25_tsbk`, `ysf`, `ysf_core`, `dv_area`, `dv_feed`, `fdv`, `fdv_neon`, `fdv_port` | They take 24 kHz discriminator samples. Route B (the IF stream) can supply them after an FM demodulator on the ARM. On MAIN only until shown otherwise |
| D-STAR | **Needs a new driver** | `dstar`, `dstar_demod` | The C5517 decodes it and plays the voice itself. Our decoder could run from the IF stream instead; which is better is GM4BRI's to show |
| Digital transmit | **Needs a new driver** | `dv_tx`, `txmod` | Produces frequency samples for the SHARC. No known way in on stock's FPGA except D-STAR through the C5517 |
| RDS | **Cannot work** | `rds` | Broadcast FM is outside the 9700's bands |

### The SHARC program and the sub CPU program: `dsp/`, `sub/`

| What | Verdict | Files | Why |
|---|---|---|---|
| All of it | **Cannot work** | 34 files | No SHARC, and Icom's sub CPU program stays. The filters' arithmetic (filt, agc, nr, nb, tpf) could be moved to the ARM for route B |

### System: `rtos/`, `boot/`, `lib/`, `fs/`, `remote/`, `gui/`, `board/`

| What | Verdict | Files | Why |
|---|---|---|---|
| Kernel glue, locks, tick, heap, log, FAT, JSON, console, file transfer | Works as is | `rtos/heap`, `rtos/hooks`, `rtos/irq`, `rtos/locks`, `rtos/remote_task`, `rtos/tick`, `rtos/watchdog`, `rtos/start`, `lib/draw`, `lib/json`, `lib/lib`, `lib/log`, `lib/log_card`, `lib/app_image`, `lib/handover`, `lib/mmu`, `lib/mmu_off`, `fs/fat`, `fs/pack`, `fs/sd_move`, `remote/card`, `remote/console`, `remote/debug`, `remote/guard`, `remote/restart`, `remote/tramp`, `remote/transfer`, `gui/lv_port`, `gui/tiles`, `boot/screen`, `boot/start`, `board/config` | Same CPU, same RAM at the same place. The console needs a port (USB or LAN) |
| Folder name | **Needs a setting** | `fs/sd_paths` | `IC-705` becomes `IC-9700`, from the board description |
| Settings | **Needs a setting** | `rtos/settings`, `rtos/boot_gap` | One receiver's settings today; SUB needs its own, plus satellite and LAN. New bytes, old files must still load |
| Start-up | **Needs a new driver** | `boot/main` | Which rails, chips and checks, in which order, is not public |
| SHARC console commands | **Cannot work** | `remote/dsp_cmd` | No SHARC |

### Screen parts: `ui/`

| What | Verdict | Files | Why |
|---|---|---|---|
| Themes, text, popups, meters, scope drawing, status bar | Works as is | `band_popup`, `chip`, `entry`, `freq`, `func_popup`, `lanes`, `lang`, `lang_font`, `layout`, `level_box`, `meter`, `mode_popup`, `multi_popup`, `popup`, `scope`, `scope3d`, `scope_view`, `smeter`, `softkeys`, `span_popup`, `status_bar`, `str_en`, `theme`, `theme_set`, `ts_popup`, `view_popup`, `warn` | LVGL at 480x272. If the panel is another size, 26 files with fixed numbers need work (PORTING.md) |
| The main screen's layout | **Needs a setting** | `layout_default` | Shows one receiver. The 9700 needs MAIN above SUB: a second layout file |

### Pages and services: `app/`

| What | Verdict | Files | Why |
|---|---|---|---|
| ACARS page | **Cannot work** | `acars_msg`, `acars_rx`, `acars_ui` | Airband is outside the receive range |
| AIS page | **Cannot work** | `ais_msg`, `ais_rx`, `ais_ui` | 162 MHz is outside the receive range |
| NAVTEX page | **Cannot work** | `navtex_msg`, `navtex_rx`, `navtex_ui` | 518 kHz is outside the receive range |
| Bluetooth page and console | **Cannot work** | `bt_cmd`, `bt_ui` | No Bluetooth |
| Battery page, low-battery warning | **Cannot work** | `battery_ui`, `batt_low` | No battery. The supply voltage may be readable |
| Reference calibration on WWV | **Cannot work** | `refcal`, `refcal_ui` | No HF. The 9700 has a 10 MHz input instead |
| P25 trunk scanner | **Cannot work** | `p25_trunk` | 700/800 MHz and most VHF/UHF public safety are outside the receive range |
| FPGA and SHARC file choice | **Cannot work** | `fpga_choice`, `dsp_files` | They choose between the 705's own files |
| Scanner, SCAN | **Needs a setting** | `scan`, `scan_ui`, `scanner`, `scanner_file`, `scanner_found`, `scanner_log`, `scanner_ui` | Works inside the three amateur bands only. Channel lists outside them are refused |
| FT8, FT4, WSPR, Scout | **Needs a setting** | `ft8_bg`, `ft8_rx`, `ft8_slot`, `ft8_tx`, `ft8_ui`, `ft8_view`, `wspr_rx`, `wspr_slot`, `wspr_tx`, `wspr_ui`, `scout`, `scout_run`, `scout_ui` | Dial tables run 160 m to 2 m: add 432.174, 1296.174 and the rest. Needs a 12 kHz audio feed from the driver; sending needs an audio path to the FPGA |
| PSK, RTTY, Olivia, Hell, SSTV, CW decoder and their shared page | Works as is | `dig_cfg`, `dig_cfg2`, `dig_half`, `dig_rx`, `dig_text`, `dig_tune`, `dig_ui`, `psk_dec`, `psk_tx`, `psk_ui`, `rtty_tx`, `rtty_ui`, `olivia_rx`, `olivia_tx`, `olivia_ui`, `hell_rx`, `hell_strip`, `hell_tx`, `hell_ui`, `feld_tx`, `sstv_pd`, `sstv_pic`, `sstv_rx`, `sstv_tx`, `sstv_ui`, `cw_ui`, `autoid`, `autoid_rx` | Need the 12 kHz receive audio; sending waits for the audio path. Preset frequencies are HF ones |
| APRS and packet, BBS | Works as is | `aprs_note`, `aprs_rx`, `aprs_timer`, `aprs_tx`, `aprs_ui`, `aprs_view`, `pkt_auto`, `pkt_cfg`, `pkt_csma`, `pkt_link`, `bbs`, `bbs_card`, `bbs_cmd`, `bbs_json`, `bbs_mon`, `bbs_msg`, `bbs_ui` | Need FM discriminator samples and, to send, frequency samples |
| ARDOP and Winlink | Works as is | `ardop`, `ardop_id`, `ardop_mem`, `ardop_tx`, `ardop_ui`, `wl_cat`, `wl_cfg`, `wl_http`, `wl_msg`, `wl_run`, `wl_ui`, `wlgw_run`, `wlgw_ui` | ARDOP is an HF mode: little use here. Winlink over the network needs the IP stack and TLS |
| POCSAG, dPMR | Works as is | `pocsag_msg`, `pocsag_rx`, `pocsag_ui`, `dpmr_rx`, `dpmr_ui` | DAPNET (439.9875 MHz) is in range; dPMR446 is not, amateur use is. Need discriminator samples |
| Digital voice pages, D-STAR DR, calls | Works as is | `call_log`, `call_ui`, `cs_ui`, `dr`, `dr_ui`, `dv_cs`, `dv_reply_ui`, `dv_rpt_ui`, `dv_send`, `dv_send_ui`, `dv_set`, `dv_set_ui`, `dv_tx_cmd`, `dvmem_ui`, `dvmode_ui`, `dvstream`, `dvdir_card`, `dvdir_pick`, `refl_list`, `rpt`, `rpt_file`, `rptdir`, `rptdir_file`, `rptdir_ui`, `ids`, `tone_ui`, `pic`, `pic_ui`, `picfile` | Lists, settings and screens. What they start is the modes' and drivers' part |
| The vocoder task | **Needs a new driver** | `voc_cmd`, `voc_wait` | Takes samples from the SHARC link and plays through it. The 9700's audio in and out differ |
| Hotspot, network voice, Network Terminal | Works as is | `dextra`, `hbp`, `m17net`, `ysfnet`, `heard`, `heard_run`, `hotspot`, `hotspot_json`, `hotspot_ui`, `hs_air`, `hs_card`, `hs_core`, `hs_frame`, `hs_lookup`, `hs_net`, `hs_pos`, `hs_relay`, `hs_set`, `hs_xcode`, `nt`, `nt_core`, `nt_enc`, `nt_mic`, `nt_tx` | Need the IP stack. Wired LAN suits a hotspot. A real duplex hotspot becomes thinkable, but stays locked |
| Logs, contests, POTA, awards lists | Works as is | `contest`, `contest_card`, `contest_lib`, `contest_ui`, `log_ui`, `pota`, `pota_card`, `pota_tune`, `pota_ui`, `station`, `station_ui`, `prefix`, `prefix_tab`, `macro_set`, `macro_ui` | No hardware |
| Field Day network, POTA spots | Works as is | `fd_net`, `fd_ui`, `pota_spot` | Need the IP stack. POTA's API stays off, as on the 705 |
| Satellites | **Needs a setting** | `sat_list`, `sat_look`, `sat_math`, `sat_sgp4`, `sat_sky`, `sat_trk`, `sat_tune`, `sat_ui` | The 9700's best page. Today it tunes one receiver; it needs downlink on MAIN and uplink on SUB, tuned together |
| Maps, clock, time, sun and moon | Works as is | `world_card`, `world_feed`, `world_file`, `world_map`, `world_st`, `world_ui`, `sun`, `moon`, `tz`, `tz_clock`, `tz_tab`, `timeset`, `maiden` | Time from the network or typed: no GPS inside |
| GPS page, tracks, fox hunting, emergency | **Needs a setting** | `gps_ui`, `track_card`, `track_log`, `fox_card`, `fox_log`, `fox_ui`, `emg`, `emg_card`, `emg_ui` | Useful only with an external GPS. A mains-size base radio is seldom carried |
| Weather, lookups, PSKReporter | Works as is | `wx`, `wx_fetch`, `wx_ui`, `lookup_ui`, `lookup_view`, `pskrep`, `pskrep_run`, `https_get`, `http_req` | Need the IP stack; weather and lookups need TLS |
| Online update | **Needs a setting** | `upd_net`, `upd_run`, `upd_sweep`, `upd_ui`, `upd_view`, `update`, `update_cmd`, `sha256` | Same signed list, but files for another radio: the list needs a radio name, and a 705 must refuse 9700 files. Needs TLS |
| Home control, MQTT, meter over TCP | Works as is | `home`, `home_cfg`, `home_seq`, `home_ui`, `mqtt_pkt`, `dmm`, `dmm_line`, `dmm_stat`, `dmm_ui` | Need the IP stack |
| Network settings page | **Needs a new driver** | `wifi_ui` | Chooses Wi-Fi networks. Replaced by DHCP or a fixed address |
| Phone keyboard, web PTT | Works as is | `web_kbd`, `web_kbd_lv`, `web_ptt` | Need the IP stack. PTT goes through tx_guard, locked |
| CI-V | **Needs a setting** | `civ`, `civ_usb`, `conn`, `conn_ui` | Address A2h, setting numbers, MAIN and SUB: see IC9700.md section 6 |
| USB audio and PC transmit | **Needs a new driver** | `usb_audio`, `usb_tx`, `usb_tx_ui`, `uac_rate` | Depends on how the USB-B socket is wired: not public |
| Voice memories, recording, replay, keyer memories, DTMF, Morse trainer, start-up Morse | Works as is | `vmem`, `vmem_card`, `vmem_send`, `vmem_ui`, `rec`, `rec_ui`, `recfile`, `replay`, `replay_buf`, `kmem`, `kmem_file`, `kmem_ui`, `dtmf`, `dtmf_det`, `dtmf_tx`, `dtmf_ui`, `morse_card`, `morse_play`, `morse_run`, `morse_ui`, `startup_cw` | Need the audio in and out; sending is locked |
| Transmit engine | **Needs a new driver** | `gen_tx` | The way samples reach the transmitter is new. Its rules stay |
| Transmit switch | Works as is | `tx_enable` | Off at every start, as now |
| Antenna sweep, SWR page | **Needs a new driver** | `sweep_tx`, `swr_ui` | The power and reflected readings and their scale are the 705's |
| Region | **Needs a setting** | `radio_region` | Reads the 705's code from EEPROM. Until real 9700 codes are known, every radio gets the narrowest plan |
| Memories, presets, import, scratch pad, bands | **Needs a setting** | `memory`, `memory_ui`, `preset`, `preset_ui`, `mpad`, `mpad_ui`, `chirp_csv`, `chirp_file`, `others`, `others_ui` | Accept only 2 m, 70 cm, 23 cm; frequencies above 1 GHz need one more digit. The 23 cm band is new to the lists |
| Main screen and radio page | **Needs a setting** | `main`, `radio_ui`, `menu_nav`, `menu_ui`, `ui_cmd` | Built around one receiver: about 120 files read the one `struct radio_state` (PORTING.md). The largest piece of UI work |
| Meters, audio display, voice settings | Works as is | `meter_ui`, `meters`, `af_scope`, `audio_spec`, `audio_ui`, `voice_radio`, `voice_set`, `voice_ui` | Screens. The options must match what the FPGA offers |
| Display, language, splash, setup, card, apps | Works as is | `apps`, `apps_ui`, `display`, `display_ui`, `lang_card`, `theme_card`, `splash`, `setup_ui`, `setup_wiz`, `sd_text`, `sdcard`, `sdcard_ui`, `cfg_file`, `page_mem`, `apo`, `start_why`, `eebackup`, `hc_card`, `hc_feed` | eebackup saves both EEPROMs: check the sizes. setup_wiz leaves out Wi-Fi |

## Found on the way: code that breaks above 1 GHz

Read in the code; the first one also seen in the simulator (`-r ic9700`,
firmware/docs/SIMULATOR.md). None of it matters on an IC-705, which stops at 470 MHz, so
nothing was changed.

| Where | What happens at 1296.2 MHz |
|---|---|
| `ui/freq.c:150`, `place_bar` | The main frequency is taken modulo 1000 MHz: **it would show 296.200**. There is room for three MHz digits only |
| `ui/freq.c`'s callers | The band's name shows GENE on 23 cm: the band list ends at 70 cm |
| `app/hbp.c:108`, `:110` | The DMR network's frequency field is nine digits; the value is cut modulo 1 GHz, so a wrong frequency is reported |
| `app/memory.c:121` | A frequency in plain Hz above 1 GHz is refused in MEMORY.CSV; the MHz form is read |
| `app/preset.c:15`, `app/pota_spot.c:369`, `drivers/txfreq.h:57`, `drivers/radio_band.h:12`, `wifi/tci_server.c:136` | Upper limit fixed at 470 MHz: refused |

All frequencies are `uint32_t` hertz, which reaches 4.29 GHz: enough.

## 9. Card apps

An app that uses only the app kit should not care which radio it is on. The
kit itself (`apps/kit/app_kit.c`) is the piece that needs the 9700's drivers.

| App | Where | Uses only the kit? | On a 9700 |
|---|---|---|---|
| HAMCLOCK | this branch | Yes, plus the hotspot's lists | Works once kit and network do |
| XARA | this branch | Kit and transmit | An HF modem. Receive would run; little use on these bands |
| FREEDV | this branch | **No**: it uses the SHARC's FreeDV receiver and USB transmit audio | Needs a new audio path. FreeDV on 2 m SSB is a real use |
| JT9, CW skimmer, WEFAX | beta.4 line (docs) | Planned so | CW skimmer useful; WEFAX has no band here; JT9 rare |
| JS8 | beta.4 line (docs) | Planned so | Works in principle. It is an HF mode mostly |
| New apps in docs/NEW_APPS_PLAN.md | planned | By design | Follow the kit |

What the kit needs for a second radio (docs/APP_PLATFORM_PLAN.md already asks
for the first two):

- every call that tunes, reads a meter or takes audio names a receiver;
- the kit reports the number of receivers;
- which receiver transmits, from the base radio, never from the app;
- the band list, so an app offers only what the radio has;
- a build of each app per radio, unless both radios load apps at the same
  address. RAM is laid out the same, so one file might serve both. Untested.

## 10. Plan

**Do not start with a bring-up of our own.** GM4BRI's work covers stages 2 to 4
below, and our board layer already matches his.

| Stage | Needs | What it proves | What stops it |
|---|---|---|---|
| **0. Talk to GM4BRI** | Bruce | Whether his port can be our base | He declines, or does not publish. Then stages 2-4 are ours |
| **1. Decoders on a stock 9700**, on a PC | A stock 9700 on USB or LAN. No new firmware | Our decoders work on its audio and on its 12 kHz IF | Nothing serious. No risk to a radio |
| **2. A 9700 image that builds** | His repository | `make BOARD=ic9700` links and the 705's images do not change by a byte | Licence or structure differs from what he announced |
| **3. An emulator run** | VA3BPF's emulator (MIT) plus a 9700 board model | Start-up, screen, card, menus, without a radio | Unknown chips behind the FPGA, front CPU, LAN |
| **4. Receive on a radio** | A 9700 owner with the flash **already read out**, and a way to write it back | One receiver, scope, S-meter | A bad start leaves a dark radio (IC9700.md section 3) |
| **5. Two receivers in our UI** | Stage 3, not a radio | MAIN and SUB everywhere, 1 GHz display | It touches ~120 files that the 705 also uses. **Do it in beta.4's kit work, not here** |
| **6. Network** | The LAN driver from stage 2 | Web page, update, hotspot | TLS and its RAM |
| **7. Decoders on the radio** | Stage 4 and the IF stream | FT8, packet, digital voice receive | IF width: no 9600 baud, no wide FM by this route |
| **8. Transmit** | Bruce, dummy loads rated for 100 W and for 1.3 GHz, attenuator, tinySA | Each band, low power first | Everything stays locked until this passes. SUB transmits in satellite mode |

### Size, with the guesses showing

Working days of one developer with AI help, **not** calendar time. No measured
base for any of it except that this repository's 705 work went quickly on top
of Open705.

| Stage | If GM4BRI's code is usable | If not |
|---|---|---|
| 1 | 3-5 | 3-5 |
| 2 | 3-8 | 60-120: FPGA words, front CPU and LAN found from the owner's own radio |
| 3 | 5-15 | 10-25 |
| 4 | 5-10 with a radio | 20-40 with a radio |
| 5 | 15-30 | 15-30 |
| 6 | 10-20 | 15-30 |
| 7 | 10-15 | 15-25 |
| 8 | 10-20, Bruce present | 15-30, Bruce present |
| **Sum** | **about 60-125** | **about 155-305** |

Assumptions: his register work is right and complete for receive; the panel is
480x272; the 705's RAM layout holds; stage 5 is shared with beta.4 and the
IC-7110. If one is wrong, the left column moves towards the right one.
