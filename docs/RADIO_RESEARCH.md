# Other Icom radios for ShackBox: IC-7100, IC-7110, IC-9700

Status: research only, written 2026-12-21 by a cloud session (branch
`cloud/radio-research`). No code. Nothing here was tried on a radio.

What this is: what is publicly known about the hardware, the firmware
update and the boot of three Icom radios Bruce has named as possible next
targets for ShackBox, and what a port would take. The IC-705 facts it is
compared against come from this repository (`firmware/docs/ic705/`,
`firmware/docs/install.md`, `firmware/decoder/README.md`, CLAUDE.md).

How it was made, and what was NOT done:

- Read only: Icom's own product pages, firmware download pages and
  published manuals, Wikipedia, dealer pages, news pages, community blogs,
  and the README/doc pages of community repositories (MIT ones).
- Never downloaded, opened, disassembled or analysed any Icom firmware or
  update file (`.dat`, updater `.exe`), and never read a service manual.
  Service manuals for all three older radios are on unofficial sites
  (manualslib, rigpix); they were deliberately left unread. If Bruce wants
  their block diagrams, the clean route is a copy bought from Icom or a
  dealer.
- No GPL or unknown-licence source code was read. No one was contacted.

Confidence tags used below:

| Tag | Meaning |
|---|---|
| **[Icom]** | Icom's own page, brochure, manual or firmware page |
| **[Comm]** | Community work with a public write-up (named, licence given) |
| **[Repo]** | Already in this repository (from the IC-705 work) |
| **[Inf]** | Our inference from the above; not confirmed |
| **[?]** | Unknown: no public source found |

FCC filings: amateur-only transceivers are not certified in the US (the
IC-7100 manual carries only the Part 15 Class B digital-device notice and
no FCC ID [Icom]). No FCC ID with internal photos was found for the
IC-7100 or IC-9700. The IC-705 has one (AFJ407500) because of its Wi-Fi and
Bluetooth; the IC-7110 has Wi-Fi and Bluetooth too, so an FCC filing with
internal photos may appear once it is approved in the US [Inf]. Watch
fccid.io for a new AFJ grant around its US launch; that would be the
first public look inside.

## Short answer

| | IC-9700 | IC-7110 | IC-7100 |
|---|---|---|---|
| Main processor | Renesas RZ/A1 family (ARMv7-A) [Comm] | [?] | [?] |
| Same firmware family as the 705 | yes: same container codec, unkeyed MD5 [Comm] | no: different container, per Bruce's own look (CLAUDE.md) | no: USB updater EXE, different scheme [Icom] |
| Signal path | RF direct sampling, FPGA on 2 m/70 cm; IF sampling on 23 cm [Icom] | RF direct sampling + FPGA below 74.8 MHz; IF sampling above [Icom] | triple-conversion superhet, 32-bit float IF DSP, 36 kHz last IF [Icom] |
| Screen | 4.3-inch colour touch TFT [Icom] | 4.3-inch colour touch [Icom] | small resistive touch "dot matrix" LCD in a separate head [Icom] |
| Update | `.dat` on SD card [Icom] | `.dat` on microSD, or online over Wi-Fi [Icom] | Windows updater over USB, both CPUs at once [Icom] |
| Community proof that a modified bootstrap boots | yes: sq6emm's A/B bootloader ships for the 9700 [Comm] | none (radio not shipped) | none found |
| Rough port size to a receive-only beta (estimate) | 4-10 months | unknown until hardware is public | 9-18+ months, may not be worth it |
| Look at it | **first** | second, after it ships | last |

## 1. IC-7100

HF/6 m/2 m/70 cm all-mode mobile, first made in 2013 [Wikipedia], still
supported: firmware Release E6 came out 2024-12-06 [Icom].

### Hardware

| Part | What is known | Tag |
|---|---|---|
| Layout | Main unit plus a separate slanted controller (head) on a separation cable (OPC-2253); the head cannot be fixed to the body. Speaker, mic, key and phones jacks are on the head | [Icom] |
| Main CPU | "CPU M" in Icom's update notes. Part number not public outside the service manual (unread) | [Icom] name only; part [?] |
| Controller CPU | "CPU C" in the update notes, updated together with CPU M. CLAUDE.md records it as an STM32 (Bruce's statement); no public source checked in this pass | [Icom] name; STM32 = Bruce, unconfirmed |
| Other updatable parts | Icom's update instructions (French dealer copy) list two groups: "secondary CPU, CPU controller and DSP" and "main CPU and CPU controller" | [Icom] |
| DSP | "Dual DSP chips" [AB4OJ, from Icom's launch material]; "high-performance 32-bit floating point IF DSP" [Icom]. A 32-bit float DSP suggests an Analog Devices SHARC-class part like the 705's, but the part is not public | [Icom]; part [?]; SHARC = [Inf] |
| FPGA | None mentioned anywhere | [?] |
| RF | Triple conversion superhet. IFs 124.487 MHz, 455 kHz, 36 kHz (SSB/CW/AM/FM/RTTY/DV); WFM 134.732 MHz and 10.7 MHz. 12.5 kHz IF output for DRM | [Icom] |
| Coverage | RX 0.030-199.999 and 400-470 MHz; TX amateur bands 1.8-450 MHz; 100 W HF/6 m, 50 W 2 m, 35 W 70 cm | [Icom] |
| Display | Resistive touch screen 48.6 x 75.9 mm, "dot matrix LCD"; band scope. Resolution and colour depth not published | [Icom]; resolution [?] |
| Storage | SD card slot (memories, settings, voice memory, DV data) | [Icom] |
| USB | Mini-B; USB audio in/out and CI-V. A Silicon Labs CP210x USB-UART bridge driver is used (named in Icom's update guide), so the USB is a bridge chip, not the CPU's own USB | [Icom]; bridge = [Inf] from the driver name |
| Wi-Fi / Bluetooth / LAN | None | [Icom] |
| D-STAR | DV and DR; optional GPS | [Icom] |

### Firmware update

- Icom ships a Windows program in a zip (`7100_firmup_release_e*.zip`,
  containing `7100_fu_release_e*.exe`). The radio connects with its mini-B
  USB cable after the USB driver is installed [Icom: dealer copy of the
  update instructions; Icom America download pages].
- Update mode: hold AUTO TUNE, XFC and DR while pressing POWER; the screen
  shows update mode and the TX/RX LED blinks green [Icom].
- "You must update both the controller (front panel) and the transceiver
  at the same time" [Icom]. Releases name CPU M and CPU C versions (E4:
  both 1.10; E6: CPU M 1.12) [Icom].
- Failure recovery is built in: after a failed main-CPU or controller
  update the radio "should enter update mode automatically" at the next
  power-on, and the updater is simply run again. A firmware the radio
  cannot recover from goes back to Icom (not under warranty) [Icom].
- File format, compression, checksums or signing inside the updater: not
  public. No community write-up was found [?]. (Because the image is
  inside an EXE, a study would mean reading Icom's program, which this
  task does not do.)

### Boot

- Nothing public about how the CPUs boot, from what flash, or whether a
  second-stage loader exists [?].
- The ROM-style "update mode" key combination and the automatic return to
  update mode after a failed write suggest a protected loader that the
  updater does not overwrite [Inf]. That is good for recovery but says
  nothing about whether a hook like Open705's (start code from the SD card)
  could be added.
- Brick risk: Icom's own recovery covers a failed update. A modified
  loader (the Open705 way) would be outside that; if it broke the update
  mode itself, recovery would need opening the radio and a programmer or
  debug port that nobody has documented [Inf].

### Community work

- No custom firmware, decoder or emulator for the IC-7100 was found.
- CI-V control is widely supported by PC programs (Hamlib, flrig, wfview,
  WSJT-X and others; mostly GPL/LGPL, so never read for ShackBox). They
  prove only that its CI-V is documented and used; Icom publishes the CI-V
  command list in the IC-7100 manuals [Icom].

### What a port would take (estimate)

- Carries over: every `no_std` crate (decoders, modems, logbook, maps,
  awards, tx_guard's decision logic, the band tables' structure), the web
  page code only if a network existed (it does not on the 7100), the SD
  layout.
- New per-radio layer, all of it: two (or three) CPUs, likely a different
  CPU family from the 705's RZ/A1 [?], a DSP program for an unknown DSP, a
  small resistive screen that needs a completely different UI layout,
  keys/dials on a remote head over a link protocol nobody has documented,
  audio/IF paths of a superhet (no IQ from direct sampling; any wide scope
  or second receiver is out), USB through a bridge chip, update and boot
  from scratch.
- Must be learned first, in order: (1) the main CPU and DSP part numbers
  (a bought service manual, or photos of an opened radio Bruce owns);
  (2) whether code can be started without replacing Icom's loader; (3) the
  head-to-main-unit link.
- Size: **estimate 9-18 months or more** to a receive-only beta, with a
  wide error bar because the very first step (can our code run at all) is
  unknown. Nothing from the 705's hook, decoder or emulator carries over.
- Honest view: furthest from the 705 of the three. The small screen and
  missing Wi-Fi also remove much of what ShackBox offers. Worth doing only
  if (2) turns out easy.

## 2. IC-7110 (announced; marked early)

Announced by Icom Japan on 2026-11-17 as the IC-7100's successor
(prototype name X-026); "launch ... scheduled for this winter" [Icom].
CLAUDE.md (2026-12-21) records GigaParts taking backorders at $1,899.95
with shipping expected early 2027, and Icom Japan's firmware 1.02 page
(2026-12-10, "first release"). Everything below may change when it ships.

### Hardware

| Part | What is known | Tag |
|---|---|---|
| Layout | Separable controller with front speaker, mic, KEY and phones jacks, microSD, USB-C; mounts by AMPS pattern, magnet or 1/4-20 tripod thread. Aluminium die-cast main unit with a fan | [Icom via DXZone/Icom America] |
| RF | "RF direct sampling" below 74.8 MHz, "processed by a Field Programmable Gate Array (FPGA)"; above 74.8 MHz "down conversion IF sampling", 1st IF 38.85 MHz | [Icom] |
| Receivers | Two independent receivers (HF/50/70 MHz plus 2 m or 70 cm at once), each with its own SO-239 | [Icom] |
| Coverage / power | HF, 50, 70 (EU only), 144, 430/440 MHz; 100 W HF/6 m, 50 W the others. RX 0.03-200 and 400-470 MHz (CLAUDE.md) | [Icom] |
| Display | 4.3-inch colour touchscreen, scope, waterfall, audio scope | [Icom] |
| Main CPU, DSP | Not public. The firmware page lists "Main CPU" and "RF DSP Program" versions (CLAUDE.md, from Icom Japan's page) | names [Icom]; parts [?] |
| FPGA part | Not public | [?] |
| Connectivity | Wi-Fi 2.4 and 5 GHz (RS-BA1 remote, online firmware update), Bluetooth (5.3 per CLAUDE.md) for an earphone-mic, built-in GPS, two USB-C (one on the RF unit, one on the controller; dual virtual COM and audio), microSD | [Icom] |
| D-STAR, decoders | D-STAR with DV repeater monitor; built-in CW decoder; FT8 setup help | [Icom] |

### Firmware update

- Two routes [Icom]: a `.dat` (`7110E102.dat` in a zip) on the microSD
  card, or "online updates ... over Wi-Fi" with the radio on the internet
  and a microSD card inserted.
- Online update means Icom has a download and install path in the radio
  itself; whether its packages are signed is not public [?]. Precedent:
  sq6emm reports the IC-905's packages are RSA-2048 signed over SHA-256
  [Comm], unlike the 705 and 9700. A newer radio with online updates may
  well follow the 905 [Inf]. If it does, no modified package can be
  installed and an Open705-style hook is impossible without a hardware
  route.
- CLAUDE.md records Bruce's own first look at his copy of the 1.02 package
  (different header magic and layout from the 705's; the 705 codec does
  not apply). This document does not build on that look and does not
  analyse the file; any further format study is Bruce's call, on the
  laptop.

### Boot

- Nothing public [?]. Brick risk unknown until the update scheme (signed
  or not) and the loader are understood. Do not try anything on a new,
  expensive radio until a community or our own emulator work shows a safe
  path.

### Community work

- None yet (radio not shipped).

### What a port would take (estimate)

- Promising on paper: colour 4.3-inch touch screen (possibly the same
  480x272 as the 705 [?]), FPGA direct sampling like the 705/9700 family,
  Wi-Fi, GPS, microSD, USB-C. Most of ShackBox's features would fit, and
  the two receivers would give it things the 705 cannot do (watch a second
  band, APRS on 2 m while working HF).
- Blocking unknowns, in order: (1) is the update package signed; (2) the
  CPU (an RZ/A1, a newer RZ/A3 or something else); (3) whether the
  demodulation is in the FPGA or a DSP; (4) the head-to-RF-unit link.
- Size: **no useful estimate yet.** If it turns out to be an unsigned RZ/A
  family radio like the 9700, a port would be in the 9700's range plus
  the dual-receiver and head-link work; if it is signed, a port may not be
  possible at all.
- Wait for: shipping radios, an FCC grant with internal photos, the first
  community teardown, and the IC-7110 advanced manual's CI-V list.

## 3. IC-9700

> **Newer research, 2026-12-25: docs/ports/IC9700.md.** It replaces this
> section where they differ: the CPU is an RZ/A1H, there is no SHARC (the
> FPGA demodulates), the flash chip **cannot** be written in circuit, and an
> unpublished port by GM4BRI already receives, so the estimate below is out
> of date.

2 m / 70 cm / 23 cm all-mode base radio (2019). Firmware 1.50
(2021-07-09) is the newest Icom America lists [Icom]. Bruce notes a large
user base and that it is the 705's closest cousin; the public evidence
agrees.

### Hardware

| Part | What is known | Tag |
|---|---|---|
| Main CPU | Renesas RZ/A1 family (ARMv7-A Cortex-A9): sq6emm's family decoder recovers a standard ARMv7-A main image with vectors and strings from the 9700 package, same as the 705's (main version string `AVSX3913 V5.43-E00`) | [Comm] (sq6emm, MIT) |
| Other CPUs | Icom's version list: Main CPU, Sub CPU, Front CPU, FPGA Program, FPGA Data, DV DSP (1.50: 1.50 / 1.00 / 1.00 / 1.08 / 1.00 / 1.10) | [Icom] |
| FPGA | Yes; "signals are digitized by the ADC and processed in the FPGA". Part number not public outside the service manual | [Icom]; part [?] |
| ADC / DAC | ADI LTC2156-14 ADC, TI DAC3482 16-bit DAC (AB4OJ's page, from Icom's launch material) | [Icom via AB4OJ] |
| DSP | A separate "DV DSP" (digital voice); whether there is a general DSP like the 705's SHARC, or the FPGA plus main CPU do all of the demodulation, is not public | name [Icom]; role [?] |
| RF | RF direct sampling and direct digital up-conversion on 2 m and 70 cm; on 23 cm down-conversion to an IF of 311-371 MHz, then IF sampling | [Icom] |
| Display | 4.3-inch colour touch TFT (resolution not published; the 705's 4.3-inch is 480x272) | [Icom]; resolution [?] |
| Flash | Spansion/Infineon S25FL127S SPI NOR with two A/B firmware slots plus a slot marker and a graphics pack behind the main image (sq6emm's `IC9700_FLASH_LAYOUT.md`, named in our copy of the decoder README; the layout file itself was not in our copy and its GitHub page was not reached) | [Comm] |
| Storage / ports | SD card slot; USB-B (CI-V and audio); Ethernet LAN (RS-BA1 Version 2 remote, picture sharing); SO-239 for 2 m, N for 70 cm and 23 cm | [Icom] |
| Wi-Fi / Bluetooth | None | [Icom] |
| D-STAR | DV/DR, DD (128 kbit/s) on 23 cm, satellite mode | [Icom] |

### Firmware update

- `.dat` package (e.g. `9700E150.dat`) copied to the `IC-9700` folder of an
  SD card formatted in the radio, then installed from the menu [Icom].
- Container: the same Icom RZ/A1 family codec as the 705 (autokey
  transform + Okumura LZSS), per-model key `0x2b` and start `0x38`;
  integrity is an unkeyed MD5 per component, no signature, so a rebuilt
  container can be re-sealed; identity re-pack round-trips
  [Comm: sq6emm, `firmware/decoder/README.md` in this repo, MIT].

### Boot

- sq6emm's IC-9700 build (9700E150 TRV 1.6c) replaces the bootstrap with
  a custom A/B bootloader during a normal SD-card update; holding POWER
  while connecting DC (about 5 s) boots the other slot [Comm:
  sq6emm/icom-custom-firmware, MIT]. That is the strongest public proof
  that a modified bootstrap installed through Icom's own updater runs on a
  9700, which is exactly what Open705's hook needs on the 705.
- The same project ships "ICAP" SD-card apps for the 9700 (menu SET > Apps)
  [Comm]. Some of those apps are GPL-3.0 and partly WSJT-X ports (CLAUDE.md
  SQ6EMM note): never read their source.
- Brick risk [Comm]: "A power loss at that moment can require recovery
  with a flash programmer"; the flash can be read and written in-circuit
  with a CH341A (per the layout file's description in the decoder README).
  Same risk class as the 705's hook install.

### Community work (licences)

| Project | Licence | What it proves for the 9700 |
|---|---|---|
| sq6emm/ic705-ic9700-ic905-bring-your-own-firmware | MIT | Package decode and re-seal work on the 9700; flash layout documented |
| sq6emm/icom-custom-firmware | MIT (repo); some app sources GPL-3.0 | A patched 9700 firmware with a custom bootloader runs on real radios; SD apps run |
| jeskko/ic7300-homebrew | MIT, but its QEMU patches GPL-2.0+ | A QEMU machine for the RZ/A1 (IC-7300); emulator only, nothing on hardware yet. sq6emm names it as the base for emulating 705/9700/905 |
| zarthur/ic-7300_firmware | MIT (own material) | IC-7300 package rebuilt byte-identically; research only |
| wfview, Hamlib, flrig | GPL/LGPL | CI-V and the LAN remote protocol are usable from PCs; do not read |

### What a port would take (estimate)

- Carries over unchanged: all `no_std` crates and the FFI, tx_guard's
  logic (with a new band table for 2 m/70 cm/23 cm), the SD layout, the
  web pages (if served over the LAN port instead of Wi-Fi), the logbook,
  maps, awards, decoders. Very likely also: much of the boot and hook
  tooling (`hook/make_dat.py` approach, sq6emm's codec already covers the
  9700), FreeRTOS, LVGL and most of the UI at 4.3 inches, the FAT and SD
  code, the RZ/A1 peripheral drivers that the two boards share [Inf].
- New per-radio layer: the board's pin map and power sequence, the sub
  CPU and front CPU link protocols, the FPGA interface (Icom's FPGA, not
  VA3BPF's; nothing is known about its words), the DSP question (where
  demodulation runs, and whether we can load our own program as on the
  705's SHARC), the LAN chip instead of the 705's Wi-Fi module, audio
  and IQ paths, 23 cm IF chain and LO, band tables, the keys and dials.
- Must be learned first, in order: (1) read sq6emm's 9700 flash-layout
  doc and confirm the CPU part (RZ/A1H or another RZ/A1 member);
  (2) bring up the stock 9700 image in the RZ/A1 emulator (jeskko's MIT
  device models, used as a tool; their GPL QEMU patches stay out of this
  repo) to map the board the way `firmware/docs/ic705/` maps the 705;
  (3) find where demodulation runs; (4) only then a hook, tested in the
  emulator first, then on a radio Bruce owns with a CH341A and a flash
  backup ready.
- Size, **estimate**: emulator study 1-2 months; hook plus our screen
  starting from the SD card 1-2 months; receive audio on one band
  (FM/SSB) and the decoders fed 2-6 months depending on the DSP answer.
  About **4-10 months to a receive-only beta**; transmit after that, behind
  the same bench rules as the 705. Low end assumes most 705 drivers fit
  the 9700's RZ/A1 board; high end assumes Icom's FPGA does all
  demodulation and we must work around it.
- Order: look at this one first.

## Practical and legal notes (all three)

- Icom's firmware pages make you tick an agreement before downloading and
  disclaim damage and "unauthorized use" [Icom]. Icom Japan's terms (noted
  for the 705 in CLAUDE.md) say personal use only, no redistribution, do
  not modify. ShackBox's way (the user patches their own copy on their own
  PC, no Icom file ever ships or is hosted) applies to any port, and the
  "do not modify" term needs the same weighing as for the 705.
- Never commit, host or share an Icom package, decoded image, service
  manual or schematic.
- Every port needs a radio Bruce owns to test on, a full flash and EEPROM
  backup first, and a flash programmer on the bench before the first
  hook install. The 9700's 23 cm and the 7110's second receiver are new
  transmit and receive paths: tx_guard's bench rules apply as on the 705.
- Watch for signing: the IC-905 already uses RSA-signed packages [Comm].
  Any radio that does cannot take a hook through its updater.
- Not covered here (no request): the IC-7300/IC-7300MK2 and IC-905. The
  7300 shares the RZ/A1 family and has the most emulator work (jeskko);
  the 905 is signed. The IC-7300MK2's 1.02 firmware (2025-11-13) lists Main
  CPU, DSP Program, DSP Data and FPGA [Icom].

## Next steps for Bruce (suggested)

1. IC-9700: let a session read sq6emm's `IC9700_FLASH_LAYOUT.md` and ICAP
   docs (MIT) in full, then plan an emulator bring-up. No radio needed
   until the hook stage.
2. IC-7110: wait for shipping and an FCC grant; then check whether its
   packages are signed (from public write-ups or Bruce's own study).
3. IC-7100: only if Bruce wants it, buy the service manual from Icom or a
   dealer to learn the CPU and DSP parts before deciding.

## Sources (all read 2026-12-21)

| Source | URL | Used for |
|---|---|---|
| Wikipedia, ICOM IC-7100 | https://en.wikipedia.org/wiki/ICOM_IC-7100 | Year, coverage, power, superhet |
| Icom America, IC-7100 product page | https://icomamerica.com/lineup/products/IC-7100USA/ | IFs, 32-bit float IF DSP, screen size, SD, connectors |
| Icom America, IC-7100 firmware E4 | https://icomamerica.com/support/firmware_driver/2411/ | CPU M/C, update both at once, USB |
| Icom America, IC-7100 firmware E6 | https://www.icomamerica.com/support/firmware_driver/4150/ | Release E6, 2024-12-06, CPU M 1.12 |
| Icom France, IC-7100 update instructions (FR) | https://icomfrance.com/uploads/files/produit/not-IC-7100%20FR%20Instructions%20de%20mise%20a%20jour%20du%20firmware-fr.pdf | Updater EXE, update mode keys, recovery, CPU groups, CP210x driver |
| IC-7100 blog, E4 update | https://ic7100.blogspot.com/2015/06/ic-7100-firmware-update-e4-and-cs-7100.html | Update notes |
| AB4OJ, IC-7100 page | https://www.qsl.net/a/ab4oj/icom/ic7100/main.html | Dual DSP chips, head layout |
| IC-7100 instruction manual p.2 (FCC notice) | https://www.manualslib.com/manual/2853697/Icom-Ic-7100.html?page=2 | Part 15 notice, no FCC ID |
| Icom Japan news, IC-7110 | https://www.icomjapan.com/news/4765/ | Announcement 2026-11-17, direct sampling < 74.8 MHz, dual receive, Wi-Fi/BT/GPS |
| Icom America, IC-7110 | https://www.icomamerica.com/lineup/products/IC-7110/ | FPGA, 1st IF 38.85 MHz, USB-C, microSD, online update |
| DXZone, IC-7110 | https://www.dxzone.com/icom-ic-7110-specifications/ | Head unit details from Icom's leaflet; what is not announced |
| Icom Japan, IC-7110 firmware page (read by the laptop session, CLAUDE.md) | https://www.icomjapan.com/support/firmware_driver/4792/ | 1.02, component names |
| Icom America, IC-9700 product page | https://www.icomamerica.com/lineup/products/IC-9700 | Direct sampling, FPGA, 23 cm IF, LAN, RS-BA1 |
| Icom America, IC-9700 firmware 1.50 | https://icomamerica.com/support/firmware_driver/4407/ | Component list incl. FPGA and DV DSP |
| Icom America, IC-9700 firmware 1.31 | https://icomamerica.com/support/firmware_driver/3338/ | Component versions |
| IC-9700 advanced manual p.170 | https://www.manualslib.com/manual/1558667/Icom-Ic-9700.html?page=170 | SD-card update route |
| AB4OJ, IC-9700 page | https://www.qsl.net/a/ab4oj/icom/ic9700/main.html | ADC/DAC parts, 4.3-inch TFT, ports |
| sq6emm, bring-your-own-firmware (README, our copy in `firmware/decoder/`) | https://github.com/sq6emm/ic705-ic9700-ic905-bring-your-own-firmware | RZ/A1 family, 9700 key/start, MD5, re-pack, S25FL127S A/B, IC-905 RSA |
| sq6emm, icom-custom-firmware | https://github.com/sq6emm/icom-custom-firmware | 9700 A/B bootloader in use, POWER+DC slot switch, flash-programmer recovery, ICAP apps |
| jeskko/ic7300-homebrew | https://github.com/jeskko/ic7300-homebrew | RZ/A1 QEMU machine, licences, emulator-only |
| zarthur/ic-7300_firmware | https://github.com/zarthur/ic-7300_firmware | IC-7300 package research, licence |
| Icom America, IC-7300MK2 firmware 1.02 | https://icomamerica.com/support/firmware_driver/4519/ | Component list (side note) |
| N8DMT, FCC ID notes | https://qsl.net/n8dmt/amateur-radio/fcc-id-documents-and-exhibit-information/index.html | IC-705 FCC ID AFJ407500 |
