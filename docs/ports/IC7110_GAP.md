# IC-7110: our code against that radio

Written 2026-12-24 on branch `port-ic7110` by reading file names, headers and
`docs/PORTING.md`, at the code of this branch. Nothing was built for an IC-7110
and nothing ran on a radio. The radio's facts and their sources are in
`IC7110.md`; what is unknown there is unknown here.

**Two columns, because there are two ways:**

- **Native**: our firmware runs *inside* the IC-7110. Only possible if the radio
  accepts it, and its update package is reported signed (`IC7110.md` section 2).
- **Beside**: our code runs on a small Linux box or laptop next to a stock
  IC-7110, over USB. This is the recommended way.

| Mark | Meaning |
|---|---|
| **OK** | works as it is |
| **SET** | needs a setting or a table (screen size, band table, folder name) |
| **DRV** | needs a new driver or a new layer underneath |
| **NO** | cannot work, or has no meaning there |
| **LIB** | (beside) the firmware file is not used; the same job is done by our Rust crate or web page, named in the row |

File patterns are under `firmware/src/`. A script run on 2026-12-25
checked every `.c` file against these patterns: 548 files (tests, card apps,
the IC-705 board folder, the simulator and third-party code left out), none
missing, none counted twice.

## The answer in numbers

| 548 firmware `.c` files | OK | SET | DRV | NO | LIB |
|---|---|---|---|---|---|
| **Native**: our firmware inside the radio | 184 | 167 | 186 | 11 | - |
| **Beside**: our program next to a stock radio | 17 | 3 | 42 | 201 | 285 |

Files, not lines or effort: one driver can take longer than fifty pages.

**What stands out:**

1. The mode library needs **nothing** on either way. It never knew about the
   radio.
2. Native: 227 files mention the one global `radio` directly (grep on this
   branch). They keep working on the Main receiver through the shim
   `docs/PORTING.md` proposes, so a first port would ship with one receiver.
3. Native: everything in `drivers/`, `dsp/` and `sub/` that touches a chip is
   new work, on chips nobody has named in public.
4. Beside: most pages become a web page or a view over a crate. The firmware's
   own C pages do not run there, but their logic does.

## 1. Drivers (`drivers/`)

| Files | What | Native | Beside | Why |
|---|---|---|---|---|
| `drivers/radio.c`, `radio_band.c`, `rf.c`, `sublink.c`, `fpga_link.c`, `fpga_test.c` | tuning, RF path, synthesiser, FPGA words | DRV | LIB | The chips and links are unknown. Beside: `crates/civ` tunes and reads |
| `drivers/dsp.c`, `dsp_load.c`, `rx_dsp.c`, `scope_rx.c`, `flash_wait.c` | SHARC loading, its words, the audio and scope taps | DRV | LIB | Two unknown DSPs. Beside: USB audio and the CI-V scope |
| `drivers/tx_guard.c`, `txfreq.c`, `duplex.c` | every transmit decision, where a key-up goes | SET | SET | **Shared, never forked.** Needs the IC-7110 band and power table and a low power default for 100 W |
| `drivers/cw_key.c`, `vox.c`, `alc_peak.c`, `play_tx.c` | keying, VOX, drive | DRV | NO | Beside, keying is designed and not enabled |
| `drivers/ssb_rx.c`, `fm_sql.c`, `tone_sql.c`, `passband.c`, `filpreset.c`, `rx800.c` | receive helpers | DRV | NO | They steer our own DSP program. Icom's DSP does this job beside. `rx800` relies on the IC-705's synthesiser: NO on either |
| `drivers/audio_pair.c`, `call_rx.c`, `codec_info.c` | audio routing | DRV | LIB | Another codec; beside: `crates/audio` |
| `drivers/lcd.c`, `touch.c`, `input.c`, `keys.c`, `dials.c` | screen, touch, keys, dials | DRV | NO | Same screen size is likely; the panel and key wiring are unknown |
| `drivers/bt.c`, `bt_frames.c`, `gps.c`, `usb.c`, `usb_desc.c`, `sd.c`, `eeprom.c`, `i2c.c`, `adc.c` | peripherals | DRV | NO | New parts. Beside: the operating system does it |
| `drivers/charger.c` | battery charger | NO | NO | No battery in this radio |
| `drivers/power.c`, `wdt.c` | rails, POWER key, watchdog | DRV | NO | Two units to start in order, not one |

## 2. Our DSP program, sub-CPU, boot and system

| Files | What | Native | Beside | Why |
|---|---|---|---|---|
| `dsp/*` | our SHARC program | DRV | NO | Main DSP and RF DSP parts unknown. If they are SHARCs the filters and demodulators carry over; the board half does not |
| `sub/*` | sub-CPU program | NO | NO | The IC-705's STM32L051 board. The IC-7110 has a Front CPU and an RF CPU instead |
| `boot/*`, `rtos/start.S`, `rtos/boot_gap.c`, `lib/mmu.c`, `lib/app_image.c`, `lib/handover.c` | start-up, memory map, app loading | DRV | NO | New memory map. The app format and the hand-over idea stay |
| `../hook/*` | the hook in Icom's boot loader | NO | NO | Another package format, reported signed |
| `rtos/heap.c`, `hooks.c`, `irq.c`, `locks.c`, `tick.c`, `watchdog.c`, `remote_task.c` | FreeRTOS glue | DRV | NO | OK as it is if the CPU is a Cortex-A9 |
| `rtos/settings.c` | settings file | SET | LIB | Folder name; the byte layout is shared |
| `board/config.c` | the board table | SET | NO | Add `board/ic7110/` |
| `lib/draw.c`, `json.c`, `lib.c`, `log.c`, `log_card.c` | helpers | OK | NO | No hardware in them, or only through a driver |
| `fs/*` | FAT, card paths | SET | NO | `IC-7110` in place of `IC-705`; `\SHACKBOX` stays |
| `remote/*` | console, card transfer, restart | DRV | NO | Needs USB and the boot path |
| `gui/*` | LVGL port, tiles | SET | NO | Screen size from the board |
| `vocoder/*` | voice codecs | OK | OK | Plain arithmetic, some of it NEON |
| `sim/*` | the PC simulator | SET | NO | **Useful now**: a two-receiver screen can be tried here with no radio |

## 3. Screen (`ui/`)

| Files | What | Native | Beside | Why |
|---|---|---|---|---|
| `ui/band_popup.c`, `mode_popup.c`, `func_popup.c`, `multi_popup.c`, `span_popup.c`, `ts_popup.c`, `view_popup.c`, `popup.c` | pop-ups | SET | LIB | Need to know which receiver they act on |
| `ui/freq.c`, `meter.c`, `smeter.c`, `status_bar.c`, `level_box.c` | main readouts | SET | LIB | Two of each when Dualwatch is on |
| `ui/scope.c`, `scope3d.c`, `scope_view.c` | band scope | DRV | LIB | A new scope source. Beside: CI-V gives 475 points, one band at a time |
| `ui/fonts/*` | fonts | OK | NO | Pictures of letters; a browser has its own |
| `ui/layout.c`, `lanes.c`, `softkeys.c`, `chip.c`, `entry.c`, `warn.c`, `theme.c`, `theme_set.c`, `lang.c`, `lang_font.c`, `str_en.c` | layout, themes, language | OK | LIB | OK at 480 x 272, which Icom's opening pictures suggest. Beside: `web/theme.js` |

## 4. Voice and digital voice

| Files | What | Native | Beside | Why |
|---|---|---|---|---|
| `modes/*` | D-STAR, DMR, YSF, P25, NXDN, M17, FreeDV, RDS | DRV | DRV | They need the raw FM signal at 24 kHz. Native: from the new DSP. Beside: only from the DATA2 socket in 9600 mode through a sound card, not tried. FreeDV is the exception: it takes SSB audio, so USB is enough |
| `app/dpmr_*`, `p25_trunk.c` | dPMR, P25 trunk | DRV | DRV | the same signal |
| `app/voc_cmd.c`, `voc_wait.c`, `dvstream.c`, `voice_radio.c` | vocoder task | DRV | NO | Tied to the firmware's tasks |
| `app/dv_*`, `dvmem_ui.c`, `dvmode_ui.c`, `cs_ui.c`, `dr.c`, `dr_ui.c` | DV settings, calls, DR | OK | LIB | Beside: D-STAR stays Icom's; `crates/dstar-dr` lists repeaters |
| `app/dextra.c`, `hbp.c`, `m17net.c`, `ysfnet.c`, `nt.c`, `nt_*`, `refl_list.c`, `dvdir_*` | network voice | SET | LIB | Needs the network driver; beside: `crates/hsnet` |
| `app/hotspot.c`, `hotspot_*`, `hs_*` | hotspot | DRV | NO | Needs raw FM both ways and keying |
| `app/voice_set.c`, `voice_ui.c` | voice settings | SET | NO | Steer our DSP |

## 5. Decoder pages

| Files | What | Native | Beside | Why |
|---|---|---|---|---|
| `app/ft8_*` | FT8, FT4 | OK | LIB | `crates/ft8`. The best first feature beside |
| `app/wspr_*` | WSPR | OK | LIB | `crates/wspr` |
| `app/dig_*`, `autoid.c`, `autoid_rx.c` | shared receive path, mode finder | OK | LIB | `crates/detect` |
| `app/psk_*`, `rtty_*`, `olivia_*`, `hell_*`, `feld_tx.c` | text modes | OK | LIB | `crates/psk`, `rtty`, `olivia`, `hell` |
| `app/sstv_*` | SSTV | OK | LIB | `crates/sstv` |
| `app/navtex_*`, `acars_*` | NAVTEX, aircraft text | OK | LIB | Audio only. ACARS is AM on the VHF side |
| `app/ais_*`, `pocsag_*` | ships, pagers | DRV | DRV | Raw FM again |
| `app/aprs_*`, `pkt_*`, `track_card.c`, `track_log.c` | APRS, packet, GPS track | OK | LIB | 1200 baud works from audio: `crates/aprs`, `ax25link`, `track` |
| `app/bbs.c`, `bbs_*` | mailbox | OK | LIB | `crates/bbs`; answering needs transmit |
| `app/ardop.c`, `ardop_*`, `wl_*`, `wlgw_*` | ARDOP, Winlink | OK | LIB | `crates/ardop`, `winlink`, `wlgw` |
| `app/cw_ui.c`, `kmem*`, `macro_*`, `startup_cw.c`, `morse_*` | CW, keyer, Morse trainer | SET | LIB | `crates/cw`, `kmem`, `macros`, `morse_trainer`. Keying waits for transmit |
| `app/gen_tx.c`, `usb_tx*`, `dtmf*`, `sweep_tx.c`, `swr_ui.c`, `tx_enable.c` | transmit sources and sweep | DRV | NO | All behind `tx_guard`; the sweep needs its own look at 100 W |

## 6. Operating pages

| Files | What | Native | Beside | Why |
|---|---|---|---|---|
| `app/pota*`, `contest*`, `fd_*`, `call_*`, `log_ui.c`, `emg*` | logging, parks, contests, Field Day, emergency | OK | LIB | `crates/pota`, `contest`, `fdnet`, `logbook`, `emergency`; `web/fieldday.html` |
| `app/sat_*` | satellites | SET | LIB | `crates/sat`. The manuals show no full duplex and no satellite mode |
| `app/fox_*` | fox hunt | SET | LIB | S-meter over CI-V, once or twice a second. `crates/track` |
| `app/scan.c`, `scan_ui.c`, `scanner*`, `scout*` | scanning, band watch | SET | LIB | Slower over CI-V. **Scout on HF while Main stays on 2 m is new here** |
| `app/memory.c`, `memory_ui.c`, `mpad*`, `preset*`, `rpt.c`, `rpt_file.c`, `rptdir*`, `chirp_*`, `ids.c` | memories, presets, repeaters | SET | LIB | `crates/presets`, `repeaters`, `chirp`, `ids`. The radio's own memories have another layout |
| `app/heard*`, `world_*`, `prefix*`, `sun.c`, `moon.c`, `maiden.c`, `hc_*`, `lookup_*` | maps, heard lists, lookups | OK | LIB | `crates/heardmap`, `hamclock`, `lookups`; `web/hamclock.html`, `aprsmap.html` |
| `app/wx.c`, `wx_*`, `pskrep*` | weather, PSK Reporter | SET | LIB | Needs the network. `crates/weather`, `pskreport` |
| `app/dmm*`, `home*`, `mqtt_pkt.c` | meter, home control | SET | LIB | Network only |
| `app/rec.c`, `rec_ui.c`, `recfile.c`, `replay*`, `vmem*`, `pic*` | recording, replay, voice memories, pictures | OK | LIB | `crates/voicemem`. Two receivers want two rings |

## 7. Settings, system and radio pages

| Files | What | Native | Beside | Why |
|---|---|---|---|---|
| `app/main.c`, `radio_ui.c`, `menu_*`, `page_mem.c`, `cfg_file.c` | the main program and screen | DRV | NO | One receiver throughout; see `docs/PORTING.md`, "Two receivers" |
| `app/apps.c`, `apps_ui.c` | card apps launcher | SET | NO | |
| `app/audio_*`, `af_scope.c`, `meters.c`, `meter_ui.c` | audio scope, meters | SET | LIB | `crates/ascope`; meters 15 11-16 over CI-V |
| `app/tone_ui.c`, `display*`, `conn*`, `others*`, `station*`, `timeset.c`, `tz*`, `setup_*`, `theme_card.c`, `lang_card.c`, `splash.c`, `sdcard*`, `sd_text.c`, `sha256.c`, `sdcard_ui.c`, `gps_ui.c` | settings pages | SET | LIB | Fewer beside: call, grid, units, ports |
| `app/batt_low.c`, `battery_ui.c`, `apo.c` | battery, auto power off | NO | NO | 13.8 V only. The low-voltage idea is worth keeping: `15 15` reads the supply |
| `app/bt_cmd.c`, `bt_ui.c`, `wifi_ui.c` | Bluetooth, Wi-Fi settings | DRV | NO | |
| `app/civ.c`, `civ_usb.c` | the radio's side of CI-V | SET | NO | Answers as BAh, adds D0-D2. Beside, **we are the controller** |
| `app/usb_audio.c`, `uac_rate.c` | USB sound | DRV | NO | |
| `app/dsp_files.c`, `fpga_choice.c`, `refcal*`, `eebackup.c`, `radio_region.c` | IC-705 parts | NO | NO | A new radio needs its own versions; "back up first" stays the rule |
| `app/upd*`, `update*`, `https_get.c`, `http_req.c` | online update | SET | NO | A PC program updates in the usual way |
| `app/start_why.c`, `ui_cmd.c` | start reason, console screen control | SET | NO | |
| `app/web_*` | web PTT, web keyboard | OK | LIB | `crates/webptt`, `webmic` |

## 8. Wi-Fi and web (`wifi/`)

| Files | What | Native | Beside | Why |
|---|---|---|---|---|
| `wifi/nwp.c`, `wifi.c`, `netcon.c`, `tcp_*`, `udp_*` | TI Wi-Fi chip, sockets | DRV | NO | A newer module, maker not public |
| `wifi/web.c`, `web_enc.c`, `web_guard.c`, `web_sess.c`, `tci.c`, `tci_server.c` | web server, logins, TCI | OK | LIB | On top of sockets. Beside, a normal web server with the same pages and the same login rule |

## 9. The card apps

What the app kit gives today is one receiver, 16 kHz audio, the shared transmit
path, the screen and the card (`apps/kit/app_kit.h`).

| App | Needs only the kit | What else |
|---|---|---|
| HAMCLOCK | **yes** | Wi-Fi in the kit for live data |
| NAVTEX, ACARS, SSTV, HELL, WSPR (planned moves) | **yes** | receive audio only |
| CWSKIM, WEFAX, JT9, JS8 (on `beta4` and other branches, not in this tree) | **yes** | receive audio; JS8 is a separate licence question (CLAUDE.md) |
| SAT, FOX (planned moves) | **yes** | tune, GPS, S-meter from the kit |
| MORSE | nearly | paddle input and a side tone |
| XARA, FREEDV, ARDOP | receive: yes | transmit through `gen_tx`, locked until a bench check **on this radio** |
| AIS, POCSAG, dPMR, PACKET 9600, P25 TRUNK | no | the raw FM feed, a new DSP piece |
| WEATHER, WINLINK, DX CLUSTER | no | Wi-Fi in the kit |
| NETS, AWARDS, PROP, MESSAGES, MAP, ROUTE (planned) | **yes** | files on the card |

An app that keeps to the kit needs **no source change** for the IC-7110, only a
rebuild. That is worth protecting: `apps/xara` and `apps/freedv` reach the
vocoder and DSP headers in places, so check each before promising it.

**Beside, no card app runs.** They are ARM programs for our own boot loader.
Their crates and logic are what carries over.

## 10. What two receivers make possible

The pairs are fixed by the radio: one from HF, 50 or 70 MHz with one from 144 or
430 MHz.

| Feature | Receivers | Needs from the app kit | Beside | Open |
|---|---|---|---|---|
| **APRS on 2 m while working HF** | Main HF, Sub 144.39 | Audio tagged with its receiver; an app allowed to run on receiver 1 in the background | Sub audio from ACC or DATA2 and a sound card, or USB if stereo | Does Sub hear while Main transmits? |
| **Two decoders at once** (FT8 on 20 m, packet or FT8 on 2 m) | both | Two audio subscriptions; **CPU and RAM for two heavy decoders** (one FT8 work area is about 0.9 MB on the IC-705) | Easy: a PC has the room | |
| Repeater or net watch while on HF | Sub on FM | S-meter and squelch per receiver; an alert | CI-V visits to Sub, every few seconds | Visits move the radio's focus |
| Scout HF while talking on 2 m | Main 2 m, Sub HF | Tune receiver 1 without touching 0; settings restored afterwards | the same visits | |
| "Someone is calling you" on the other band | Sub | As APRS | As APRS | |
| Contest: listen on 2 m for multipliers | both | Which receiver transmits, always shown | Reading only | |
| Record both bands | both | Two rings, each with its receiver's name | Two inputs | |
| Two scopes | both | A scope source per receiver | **No**: CI-V sends one at a time | |

**What does not become possible:** 2 m with 70 cm, or HF with 6 m; two D-STAR
voices; two transmitters; full-duplex satellites (nothing in the manuals).

**The rule that keeps it safe:** a second receiver never becomes a second way to
transmit. One place decides which receiver transmits, and `tx_guard` checks that
frequency. `crates/receivers` (part 3) holds this as tested code.

## 11. The plan

### Stage 0, for both outcomes (now, no radio)

| Step | Proves | Stops it |
|---|---|---|
| CI-V client, two-receiver rules, band and power tables | the logic, on made-up frames | nothing: done in part 3 |
| A two-receiver top bar in the simulator | the screen has room for two | Bruce does not like it |
| The kit takes a receiver number in every call | the 705 behaves the same with `receivers = 1` | any 705 test that changes |

### If it is signed (likely): beside the radio

| Stage | What | Proves | Stops it | Size |
|---|---|---|---|---|
| S1 | **Ten minutes with a stock radio, receive only**, checking Transmit settings first: ID, frequency, S-meter, `07 D2`, dualwatch, a scope line, and whether USB audio is stereo | Icom's guide matches the radio | No radio yet | 1-2 days with a radio |
| S2 | A Rust program: open the port, hold the state of both receivers, a plain web page | It stays connected for a day | Focus jumps annoy the operator: then Main only | 1-2 weeks |
| S3 | USB audio into FT8, then WSPR, CW, RTTY, PSK, SSTV; decodes on the page | Decodes match a PC program on the same audio | Audio drop-outs on a small box | 2-3 weeks |
| S4 | APRS on the second receiver; map, heard list, logbook, POTA, contest | The feature Bruce wants most on this radio | No usable Sub audio: a cable and sound card | 3-4 weeks |
| S5 | An installer and an image for a small box, a manual, beta testers | Someone else can set it up | | 2-3 weeks |
| S6 | Transmit: designed, bench only, one source at a time | Every rule in `tx_guard` holds from outside the radio | **Bruce's bench check, or a rule that cannot be kept from outside** | not estimated |

**S1 to S5: about 2 to 3 months to a receive-only beta**, for one developer
working with Claude at about the pace of this project so far, with a radio on
the bench from S1. The error is large: audio over USB on small Linux boxes is
where such projects lose weeks.

### If it is not signed: inside the radio, after S1 to S3

| Stage | What | Proves | Stops it |
|---|---|---|---|
| N1 | Bruce lifts the hold; study of his own package, on his laptop only | The format; CPU family; where code goes | It turns out signed after all: go back to "beside" |
| N2 | An emulator that starts Icom's own firmware | We understand the memory and devices | An unknown CPU with no manual |
| N3 | A full backup, and a restore **proved** by someone, before any change | A way back exists | **No proven way back: stop** |
| N4 | A hook tested in the emulator, then one radio, with a flash programmer on the bench | Our code runs from the card | A radio that does not start |
| N5 | Screen, keys, card: our base program with no radio functions | The controller half | |
| N6 | The link to the RF unit | Tuning and audio from the other half | **An undocumented link between two computers: the biggest unknown** |
| N7 | One receiver, then the second; the DSPs | Receive beta | DSP parts with no public tools |

**There is no honest number for N1 to N7.** The IC-9700 estimate in
`docs/RADIO_RESEARCH.md` was 4 to 10 months to a receive-only beta, for a radio
with a known CPU family, a known format and proof that changed firmware starts.
The IC-7110 has none of the three, plus the second receiver and the link. If N1
to N3 go well: **at least 9 to 18 months**, and it can stop at any row.

### What decides

- Confirmed signed: build "beside", close the native plan, say so on the site.
- Shown to be unsigned: build "beside" anyway (S1 to S3 teach us the radio),
  then N1.
- Still unknown in April 2027, after the FCC photos: carry on "beside".

**Either way the next step is the same: S1.**
