# ShackBox

**Open replacement firmware for the Icom IC-705, with digital modes built in.**

<p align="center">
  <img src="docs/images/start-screen.png" width="480" alt="The ShackBox start screen">
</p>

ShackBox runs on the IC-705 in place of the stock firmware and adds digital
modes, decoders and screens, so that more can be done with the radio alone,
without a laptop. This repository holds both parts: the firmware, a fork of
[Open705](https://github.com/va3bpf/Open705), in [`firmware/`](firmware/),
and a Rust library of digital modes that the firmware links in, at the top
level.

> **ShackBox is built on Open705 by va3bpf** (MIT licence). Open705 did the
> hard work that makes ShackBox possible: the SD-card start-up, its own DSP
> program, the drivers, the main screen and the digital-voice modes. ShackBox
> keeps Open705's copyright and licence notices. Thank you, va3bpf.

> **Not affiliated with Icom.** ShackBox is an independent project. It is not
> made, supported or endorsed by Icom. "IC-705" is Icom's model name, used
> here only to say which radio this runs on. Use it at your own risk.

**Transmit warning.** Transmit is **OFF by default**: SET > Function >
Transmit is OFF on a new install, after a settings reset and after an update
from an older version, until you turn it on, on the radio. From then on it
stays as you left it, over a power-off too. Nothing keys by itself after a
power-on: every automatic or remote transmission waits for a touch on the
radio, and must be started again by hand. While Transmit is OFF nothing keys the radio (the transmit code itself checks
it, for every path). Next to it, **Max TX Power** is a ceiling no feature
or knob goes above. It starts at **100 %** (full power, 10 W) on a new
install or a settings reset; a value you saved is kept. Power by band is
not yet calibrated (see [Bench results](docs/MANUAL.md#bench-results-for-this-release)).
**Bench first:** before any antenna, set Max TX Power to 1 % and transmit
into a dummy load, with deviation and spectrum measured on an SDR or
spectrum analyser. ShackBox test builds have been keyed on the bench, into
a dummy load (December 2026): the switch refused while OFF, the Max TX
Power ceiling held, transmissions ended on time, and the signal was
measured on a tinySA. In v1.0.0-rc.1
**every transmit feature is open once Transmit is ON, and most have never
been measured on a radio** (see
[Transmit safety](#transmit-safety)). Read
[Safety and the rules](#safety-and-the-rules) and
[Turning transmit on](#turning-transmit-on-at-your-own-risk) before you key up.

**ShackBox's FPGA and transmit.** ShackBox starts on its own FPGA
(`FPGATEST.BIN`) when it is on the card, as it is in the release. It is built
from VA3BPF's Open705 design with our fixes, and was measured on the
bench: transmit works on it as on stock's, with no question. ShackBox knows
that file by its SHA-256. With **any other** `FPGATEST.BIN` (VA3BPF's
original too, whose opposite sideband is only 14–34 dB down on SSB and data)
the status bar says "TEST FPGA" and transmit is **refused** unless you allow
it at SET > Function > TX on Test FPGA (asked again at every start).

## Contents

- [What's new in this release](#whats-new-in-this-release)
- [How it starts](#how-it-starts)
- [Status labels](#status-labels)
- [Features](#features)
  - [Main screen](#main-screen)
  - [Menus and settings](#menus-and-settings)
  - [Digital modes](#digital-modes)
  - [Digital voice and the hotspot](#digital-voice-and-the-hotspot)
  - [Winlink: ARDOP and the VARA monitor](#winlink-ardop-and-the-vara-monitor)
  - [From Open705 v0.4.0](#from-open705-v040)
  - [HF transmit (test build)](#hf-transmit-test-build)
  - [Transmit safety](#transmit-safety)
  - [The library on its own](#the-library-on-its-own)
  - [ACARS receive](#acars-receive)
  - [Card, log and start-up](#card-log-and-start-up)
  - [Tools and testing](#tools-and-testing)
  - [Memory](#memory)
  - [New in December 2026](#new-in-december-2026)
- [Roadmap](#roadmap)
- [Known issues](#known-issues)
- [Installing](#installing)
- [Updating](#updating)
- [Building from source](#building-from-source)
- [Testing](#testing)
- [Safety and the rules](#safety-and-the-rules)
- [Support](#support)
- [Licences and credits](#licences-and-credits)

## What's new in this release

v0.6.0-beta.0 (2026-12-22, pre-release), the beta after v0.5.0-beta.1.
The release card passed the screen self-test on a radio (253 passed, 0
failed, 2 skipped). The full release notes, with what ran on a radio and
the known issues: [docs/release/v0.6.0-beta.0.md](docs/release/v0.6.0-beta.0.md).
Among what is new:

- **Transmit stays as you left it.** It is OFF until you turn it on once,
  on the radio. Whatever keys by itself, or from away, must still be
  started by hand after each power-on. Max TX Power (100 % on a new
  install) is kept.

- **Network Terminal mode** (MENU > DV > DV GW > TERM): talk to a D-STAR
  (DExtra), DMR (Homebrew/BrandMeister), YSF or M17 network over Wi-Fi on
  the radio's own microphone. The PTT goes to the network only: **the radio
  is never keyed on the air.** It needs TERM on, Transmit ON and has a 3-minute talk
  limit; the DMR password from `\SHACKBOX\CONFIG\HOTSPOT.TXT`, never
  logged. **PC-TESTED**: not yet tried against a real network
  ([firmware/docs/NET_TERMINAL.md](firmware/docs/NET_TERMINAL.md)).
- **The phone keyboard** (`http://<radio>/kbd`): pair a Bluetooth keyboard
  to a phone or laptop (or use its own keyboard), open the page, and typing
  goes into the field open on the radio. Enter works as OK only where that
  sends nothing on the air; password fields show as stars; nothing is
  logged. The radio's Bluetooth module pairs a keyboard but cannot connect
  to one, so this is the supported way. **PC-TESTED**: not yet tried from a
  phone ([firmware/docs/WEB_KEYBOARD.md](firmware/docs/WEB_KEYBOARD.md)).
- **Bluetooth search and pair** at SET > Bluetooth Set (SEARCH, PAIR,
  PIN/passkey YES/NO): new devices no longer need the stock firmware to
  pair. On the radio a keyboard was found and paired; a new headset has not
  been tried yet.
- **ShackBox's own FPGA by default** when `FPGATEST.BIN` is on the card
  (the "fixed5" build of VA3BPF's design, pinned by SHA-256, with our
  sideband fix, measured on the bench in the build before it).
  VA3BPF's original rides along as `FPGA\VA3BPF.BIN` for comparison
  testing (docs/INSTALL.md says how to switch); a saved Stock choice is
  kept, and Stock loads from the radio's own memory, so `FPGA.BIN` is no
  longer needed. Transmit on any other design stays refused (see above).
- **Security:** over Wi-Fi, the radio's web pages and the network console
  (port 7050) stay closed until `CONSOLE_PASSWORD` is set in `WIFI.TXT`,
  so `ic705_update.py --host` needs `--password`; `md` (memory read) works
  only over USB; USB needs no password. The web page refuses
  requests made by other web sites (Host and same-origin checks), gives
  each open page a random token, and takes no password for a second after
  a wrong one.
- The radio's web page links the hotspot dashboard (`/hotspot`), the BBS
  (`/bbs`) and the keyboard (`/kbd`).
- **Windows launchers** in the release zip: `ShackBox-Setup.bat`,
  `ShackBox-Update.bat` and `ShackBox-EEPROM-Backup.bat` find Python 3 (or
  say where to get it), run the tool and keep the window open
  ([Installing](#installing)).
- Console: `netterm`, and `smeter` averaging.
- Fixes: console commands past the 24th answered "unknown command" (the
  command table now holds 64); a USB console answer of exactly 64, 128 or
  192 bytes hung (zero-length packet); the CW keyer's BK-IN time-out; raw
  console writes are refused while keyed; RAM savings.

## How it starts

ShackBox uses Open705's start-up method. Nothing about it is new to ShackBox.

1. **The hook.** You install, once, a small change (the "hook") to the
   loader in **your own copy** of Icom's official firmware package
   (`705E140.dat`). It goes in with the radio's own firmware updater. This is
   the only change made to the radio's flash memory. Installing the official
   package again removes it.
2. **A short press of POWER** starts `\IC-705\BOOT.BIN` from the SD card when
   it is there. `BOOT.BIN` then starts `\IC-705\APP.BIN`, the ShackBox radio
   program, which loads the FPGA (Open705's from the card, or stock's from
   the radio's own memory) and the DSP program from the card.
3. **Hold POWER at switch-on to start the stock firmware.** Without the card,
   the radio also starts the stock firmware as usual.
4. **Nothing else is written to the radio.** ShackBox keeps its settings and
   files on the SD card, never in the radio's flash or EEPROM. The stock
   firmware's settings and the radio's factory calibration stay as they are,
   so going back to the stock firmware changes nothing. ShackBox reads the
   radio's own calibration from the EEPROM but does not write it.

The card's `\IC-705\` folder holds:

| File | What it is |
|---|---|
| `BOOT.BIN`, `APP.BIN` | the boot stage and the ShackBox radio program |
| `DSPPROG.BIN` | Open705's own DSP (SHARC) program |
| `FPGATEST.BIN` | ShackBox's own FPGA, built from VA3BPF's Open705 design with our fixes (MIT), shipped with the release and used by default when present; stock's FPGA is loaded from the radio's own memory when you choose Stock or if it fails |
| `FPGA.BIN` | optional: stock's FPGA cut from Icom's package on your own computer (older cards; `shackbox-setup` up to v0.6.0-beta.0 made it). Not needed: stock's FPGA loads from the radio's own memory (no Icom code is in this project) |
| `SETTINGS.BIN`, `SETTINGS.BAK` | the settings, written in turn so one good copy always stays; `SETBAK.BIN` is a copy you save and load yourself |
| `SPLASH.BMP` | optional: the start screen picture (480 x 272 BMP) |
| `WORLD.MAP` | the world map for the CLOCK page (from Natural Earth, public domain) |
| `WIFI.TXT` | the Wi-Fi network and switches (also set at SET > WLAN Set) |
| `MEMORY.CSV`, `MPAD.CSV`, `DTMF.CSV`, `RPT.CSV`, `HOME.CSV` | memory channels, memo pad, DTMF codes, the repeater list, home-automation codes |
| `IDS.BIN` | optional: the DMR ID database (Open705's format) |
| `CALLLOG.BIN` | the last 100 digital-voice calls |
| `BBS\`, `SSTV\`, `PICTURE\`, `REC\` | BBS mail, SSTV pictures, D-STAR pictures, audio recordings (newer builds write these under `\SHACKBOX\`, below) |
| `LOG.TXT`, `LOG1.TXT` .. `LOG3.TXT` | newer builds: the radio's log, written to the card as it runs |
| `CHIRP.CSV`, `SCANNER.CSV`, `SCANLOG.CSV` | newer builds: CHIRP import/export, the scanner's channel list and its heard log |
| `POTA\`, `FOX\`, `SAT\` | newer builds: POTA/SOTA logs and spots, fox-hunt tracks, satellite element sets |

Newer builds (the 2026-12-17 test build on) also make a `\SHACKBOX\` folder
tree for what you see, swap or keep: `MAPS`, `SPLASH`, `SSTV`, `RECORD`,
`PICTURE`, `NAVTEX`, `BBS` and `ACARS`. They read the new folder first, then
the old place in `\IC-705\`, and move nothing. See
[firmware/docs/SD_LAYOUT.md](firmware/docs/SD_LAYOUT.md).

## Status labels

Every feature below carries one or more of these labels. They say what has
actually been done, not what is hoped.

| Label | Meaning |
|---|---|
| **ON RADIO** | Runs on a real IC-705 now (seen on the screen, or checked by the nightly test on the radio). |
| **PC-TESTED** | Tested only on a PC: host tests, synthetic signals, or recordings. Not yet seen working on the radio. |
| **RX ONLY** | Receives only. It never transmits. |
| **TX LOCKED** | Can transmit in principle, but is locked until bench-checked (low power, dummy load, deviation and spectrum). |
| **KEYS WHEN TRANSMIT IS ON** | Not locked: it keys once SET > Transmit is ON (OFF by default, capped at Max TX Power, 100 % on a new install). Not yet bench-checked: try it into a dummy load at Max TX Power 1 % first. |
| **BETA** | In a test build and run on a radio, but only lightly tested so far. Expect rough edges. |
| **COMING** | Not in a build you can load yet, or not yet run on a radio. Parts may be built and PC-tested. |
| **IN PROGRESS** | Being built now; not finished. |
| **PLANNED** | Not started, or only researched. |

In plain words: **ON RADIO** means it works on a radio; **BETA** means it
ran on a radio but needs more testing; everything else (PC-TESTED, COMING,
IN PROGRESS, PLANNED) is coming, not ready yet.

"ON RADIO" for a receive page means the page runs on the radio. It does not
always mean its decoder has been proven on real off-air signals; where that
is not yet known, the text says so. "PC-TESTED (in the firmware)" means the
feature is in the firmware build and its logic passes the host tests, but it
has not yet been checked on the radio.

The beta.2 test builds (in [`firmware/`](firmware/)) hold many new pages.
Loaded on a radio on 2026-12-17: SCOUT decoded FT8 stations on 80 m;
POTA/SOTA, FOX and ACARS opened with sensible data; SAT listed passes from
CelesTrak's elements with Doppler (no real pass heard yet); the S-meter
followed real signals. The newest test build (2026-12-18) was loaded on the
radio, and joined Wi-Fi, but its new pages have not been checked there yet:
they are labelled **PC-TESTED (in the test build, radio check pending)**.
Everything else not yet run on a radio is labelled **PC-TESTED (in the
firmware)**.

Since then, newer test builds have run on the radio: the 2026-12-20 build
in [`firmware/`](firmware/) passed the screen self-test on the radio (215
checks passed, 0 failed, 1 skipped for a quiet band) on Open705's FPGA,
and transmit was checked on the bench into a dummy load at 1 % (see
[Transmit safety](#transmit-safety)). The 2026-12-21 test build (int21)
also ran on the radio. Work merged after it (2026-12-21 evening and
2026-12-22) has not run on a radio yet: see
[New in December 2026](#new-in-december-2026). The download on
shackbox.app may be an older build than `firmware/`.

## Features

### Main screen

<p align="center">
  <img src="docs/images/main-screen-3d-scope.png" width="480" alt="Main screen with the 3D band scope">
</p>

| Feature | Status | Notes |
|---|---|---|
| 3D band scope | **ON RADIO** | The last sweeps of the scope drawn in perspective. Steady signals show as ridges; a quiet band as a solid surface. An automatic noise floor and a peak trace along the front. The receive passband is drawn as a lane, with the VFO line and a filter flag. In CENTER mode the history follows the window as you tune. |
| Scope views and the view picker | **ON RADIO** | Four views: SP+WF (spectrum and waterfall), SPEC, WF and 3D. The chip in the scope header shows the view; touch it to pick another from a popup. Holding EXPD/SET still steps to the next view. |
| FT8/FT4 calls on the band scope | **ON RADIO** | In all four views, the calls of the latest FT8 or FT4 decodes are written over their signals at their RF frequency. CQs are green, calls to you red, others cyan, in rows that keep them apart (up to 12). They show only when the radio is in USB on the FT8 page's dial frequency, and only for the slot they were heard in and the two after it. Needs GPS time. |
| REF and grid | **ON RADIO** | The scope's reference level and dB per division set with the MULTI knob. |
| Stock-style meter, fonts, step mark | **ON RADIO** | From Open705 v0.4.0: a stock-style bar meter (S scale, and a switchable Po, SWR, ALC, COMP, VD or ID scale), the frequency in Saira and text in Atkinson Hyperlegible, and a small triangle over the digit the tuning step moves. |
| WFM RDS | **ON RADIO** (needs Open705's FPGA) | From Open705 v0.4.0: the station name and radio text of WFM broadcasts. On or off at SET > Function > RDS. |
| Start screen | **ON RADIO** | Shows `\IC-705\SPLASH.BMP` for 2 s at start-up. Turn it off at SET > Display > Start screen. Any 480 x 272 PNG can be turned into one with the firmware's `tools/png2bmp.py`. |
| Mode labels on the scope | **PC-TESTED** (in the firmware), **RX ONLY** | SET > Function > Mode Labels on Scope (off by default): the mode detector's guess written over each signal, in all four views. Touching a label opens that mode's receive page tuned to the signal (CW, RTTY, PSK, Hell, FT8/FT4, WSPR, SSTV, APRS, BBS). It only suggests: it never switches mode on its own or transmits. Pauses while FT8, FT4 or WSPR hold the shared work area. |
| Receive audio on both codec builds | **ON RADIO** (AK4951 build) | IC-705s have been built with two kinds of audio codec. Upstream Open705 sets up only one, so some radios gave no receive audio. ShackBox detects the codec and sets up either, as the stock firmware does. Tried on an AK4951 radio; the other build's path is unchanged from Open705 but has not been tried again since. |

### Menus and settings

ShackBox fills in many of the menu pages that Open705 marks "not yet". Pages
marked **ON RADIO** have run on the radio, and most of them are pressed
through automatically every night by the [nightly test](#tools-and-testing).

MENU is one page of folders: RADIO, DV, DIGITAL, CW, PACKET, LISTEN, FIELD,
MAPS and TOOLS, and SET. Each mode, app and tool has one tile, in one
folder; every settings page is a row of SET, and a folder with settings of
its own (DV, CW) has a tile that opens them. EXIT and the return key go back
to the page you came from. See
[firmware/docs/MENUS.md](firmware/docs/MENUS.md).

<p align="center">
  <img src="docs/images/menu-folders.png" width="400" alt="MENU: the folders">
  <img src="docs/images/time-set.png" width="400" alt="SET > Time Set">
</p>

| Page | Status | What it does |
|---|---|---|
| MENU as folders | **ON RADIO** (2027-01-01, the test build of online update 10) | MENU's three pages and DIGITAL's seven became one page of folders, nothing on two tiles; EXIT goes back to the page a page was opened from (DV Modes from MENU > DV > SETTINGS goes back there, from SET back to SET). SET has every setting: the ones an app keeps behind its own SETUP key (DV GW, AllStar, EchoLink, MORSE, BBS, MESHCORE, WL GW, DX CLUSTER) are rows of SET > App Settings, each opening the app on its settings and coming back to the list. Your own menu ([firmware/docs/MENU_EDIT.md](firmware/docs/MENU_EDIT.md)) moves tiles between folders. |
| MENU > RADIO > MEMORY | **ON RADIO** | 100 memory channels kept in `MEMORY.CSV` on the card. Write, clear, tune with MULTI push. |
| MENU > RADIO > MEMORY > CHIRP | **ON RADIO** (2026-12-22: a made-up 4-channel file imported and written) | Import and export of CHIRP's generic CSV, `\SHACKBOX\CONFIG\CHIRP.CSV` (an older card's `\IC-705\CHIRP.CSV` is moved there once, the old one kept as `CHIRP.OLD`). IMPORT reads the file through the library's CHIRP reader and changes nothing yet: it shows the channels to be written and replaced, the rows refused (by line, with the reason) and the channels marked receive-only (Duplex off, or outside the amateur bands of the plan in force). IMPORT again first copies `MEMORY.CSV` and `MEMEXT.CSV` to `.OLD`, then writes. Offsets, tones, DCS and skip are kept in `MEMEXT.CSV` but not used on the air yet; Power is never imported; D-STAR calls are not kept. EXPORT writes every channel (asks before replacing the file). An import never touches transmit and never tunes the radio. Not yet tried with a file from a real CHIRP; On the radio 2026-12-22 (a made-up 4-row file sent with `put CHIRP.CSV`, moved to `\SHACKBOX\CONFIG` at the next start): IMPORT showed 4 channels into 97-100, none in use, line 5 receive-only (outside the amateur bands); IMPORT again wrote them, `MEMORY.OLD` kept first, `MEMEXT.CSV` written. Over USB: `ic705_update.py CHIRP.CSV`, then a restart moves it into place; the stock IC-705 memory CSV is not read yet (its columns are not published). See [firmware/docs/CHIRP.md](firmware/docs/CHIRP.md). |
| MENU > RADIO > SCAN | **ON RADIO** | Program scan of the band, and memory scan. |
| SCAN > SCANNER | **PC-TESTED** (in the firmware, radio check pending), **RX ONLY** | A conventional scanner for public safety, weather and other channels: your own list in `\SHACKBOX\CONFIG\SCANNER.CSV`, the memory channels, a band between two frequencies or a built-in set (2 m, 70 cm, marine, airband, weather...: **SOURCE**), up to 8 groups, a priority channel checked every 2 s, hold, skip and lockout (kept in the settings), a carrier that stays on 60 s skipped, P25 unit and talkgroup IDs, encrypted P25 calls skipped, and a heard log (`SCANLOG.CSV`). Newer: a CODE column per digital channel (P25 NAC, DMR colour code and slot, NXDN RAN) so calls with another code are passed by; `SET` lines in the file change the scan's times; **AUTO** channels try the radio's decoders in turn (P25, DMR, NXDN, YSF, D-STAR) and keep the one that hears frames, else FM; the US cellular bands (824-849 and 869-894 MHz) are never scanned. No trunking yet. No agency's frequencies are shipped. Scanner laws differ by state and country: see [firmware/docs/SCANNER.md](firmware/docs/SCANNER.md). |
| MENU > RADIO > MPAD | **ON RADIO** | Ten quick memos in `MPAD.CSV`. |
| MENU > RADIO > METER | **ON RADIO** | Every meter the radio reads, at once. |
| MENU > RADIO > SWR | **ON RADIO** | The SWR of the last transmission. The SWR sweep is **KEYS WHEN TRANSMIT IS ON**. |
| MENU > RADIO > AUDIO | **ON RADIO** | An audio scope of the receive audio. |
| MENU > RADIO > RECORD | **ON RADIO** | Records the receive audio to the card as WAV files. |
| MENU > TOOLS > DTMF | **PC-TESTED** (in the firmware) | 16 DTMF memories of up to 24 digits in `DTMF.CSV`, with an on-screen keypad. SEND is **KEYS WHEN TRANSMIT IS ON**. |
| SET > Function | **ON RADIO** | MAIN Dial Auto TS; Auto Power OFF (off, 30 to 120 min); PTT Lock; Time-Out Timer (1 to 30 min, default 3); TX Protection (shows a latched trip); RDS; FT8 in Background; REF Adjust (from Open705). |
| SET > Function > Transmit, Max TX Power | **BETA** (checked on the bench, December 2026) | The master transmit switch, OFF until you turn it on, on the radio, then kept as you left it, and the power ceiling (kept), 100 % on a new install (1, 2, 5, 10, 25, 50, 100 %). The rows only set the values; the transmit guard checks them before any keying. On the bench, into a dummy load: keying was refused while OFF, turning it OFF during a transmission ended it at once, and the Max TX Power ceiling held RF POWER. See [Transmit safety](#transmit-safety). |
| SET > Function > Instant Replay | **PC-TESTED** (in the test build, radio check pending), **RX ONLY** | Keeps the last 10, 20, 30 or 60 s of receive audio (off by default). The SPEECH key plays it again; held for 1 s, it saves it to the card as a recording. Not on transmit or in digital voice modes. How it sounds on a radio is not known yet. See [firmware/docs/REPLAY.md](firmware/docs/REPLAY.md). |
| SET > Function > USB Audio | **PC-TESTED** (in the test build, radio check pending), **RX ONLY** | The radio's receive audio to the PC as a second USB sound card ("ShackBox RX audio"), for WSJT-X, fldigi or a recorder. OFF by default. Nothing goes from the PC to the transmitter: the USB function has no audio output to the radio. See [firmware/docs/USB_AUDIO.md](firmware/docs/USB_AUDIO.md). |
| SET > Function > CI-V USB | **PC-TESTED** (in the test build, radio check pending), **RX ONLY** | A second serial port on the USB cable that speaks Icom's CI-V, so wfview, WSJT-X and fldigi (hamlib's IC-705) and logging programs can read and set the frequency, mode and filter and read the S-meter. OFF by default. PTT and every command that touches transmit are answered NG. See [firmware/docs/CIV.md](firmware/docs/CIV.md). |
| SET > Function > GPS Logger | **PC-TESTED** (in the test build, radio check pending) | The GPS track saved to `\SHACKBOX\LOGS\TRACK` as GPX 1.1 or CSV: an automatic interval (a point on moving 25 m or turning, a heartbeat while parked) or a fixed 1 to 60 s. The track is private and is never copied by the release tools. Nothing keys. See [firmware/docs/TRACK.md](firmware/docs/TRACK.md). |
| SET > Function > Web PTT | **COMING** (in the test build, not yet tried on a radio); transmit bench only | A PTT key on the radio's web page. **OFF by default.** It keys only when Web PTT is ON, Transmit is ON, and `CONSOLE_PASSWORD` is set in `WIFI.TXT`; the page must log in with that password, and every command is signed so it cannot be replayed. It stops when you let go, when the page closes or the network drops (no keep-alive for 1.5 s), and after **30 s** at most. The audio is the radio's own microphone, not the browser's. It goes through the same transmit guard as every other source: capped at Max TX Power (100 % on a new install), refused if nobody has touched the radio for 10 minutes. It has not been checked on a radio: leave Web PTT OFF unless you are testing into a dummy load. See [firmware/docs/WEB_PTT.md](firmware/docs/WEB_PTT.md). |
| SET > Display > Theme: Tiles | **PC-TESTED** (in the test build, radio check pending) | The Tiles card theme, and the tile style lines in theme files and the theme editor (`tile_radius`, `tile_shape` raised or flat, `list_style` lines or tiles). See [firmware/docs/THEMES.md](firmware/docs/THEMES.md). |
| QUICK MENU > SSB RX: DSB, ISB | **PC-TESTED** (in the test build, radio check pending), **RX ONLY** | DSB (suppressed carrier, both sides demodulated together) and ISB (two programmes, one in each sideband) inside SSB, with ISB Listen: both, USB or LSB. The audio to the jack is one channel for now, so ISB is not yet in stereo. Every keying is refused while either is chosen. See [firmware/docs/DSB_ISB.md](firmware/docs/DSB_ISB.md). |
| SET > Function > FPGA | **ON RADIO** (receive) | Chooses stock's FPGA (Stock) or ShackBox's FPGA (ShackBox, the file `FPGATEST.BIN`; "ShackBox (test)" for any other design than this release's) for the next start; it offers a restart. SET > Function > FPGA Running shows which one runs. If `FPGATEST.BIN` is missing or fails, stock's runs. In builds from 2026-12-20 the default is ShackBox's FPGA when `FPGATEST.BIN` is on the card (a Stock choice you saved stays Stock); older builds start on Stock. Receive works on both (checked on the radio, December 2026). Transmit works on stock's and on this release's ShackBox design. On any other `FPGATEST.BIN` the status bar says "TEST FPGA" and **transmit is refused**; SET > Function > TX on Test FPGA can allow it until the next start, for the bench only. |
| SET > Function > TX Band Plan | **PC-TESTED** (in the firmware, radio check pending) | Which band plan transmit is held to: US, Japan, UK, EU (CEPT) or Narrowest (only what the US, UK and EU plans all allow). At start ShackBox reads the radio's own destination code. A radio whose code it knows gets that plan; so far only one US radio's code is known. **Every other export (E) radio gets the Narrowest plan**, in the US too. A Japanese (J) radio keeps Japan's plan (locked). A radio whose region cannot be read transmits nothing until it is switched off. A touch on the row moves to a narrower plan; a wider one only from the USB console with Transmit OFF (`tx region us`, `uk`, `eu` or `jp`). The choice is kept for the next start. Keep to your own licence whatever the plan. |
| SET > Function > FT8 in Background | **PC-TESTED** (new, in the firmware), **RX ONLY** | Keeps FT8 (or FT4) decoding with the FT8 page closed while the radio is in USB on an FT8 dial frequency, so the band scope and the CLOCK page still get calls. Off by default. It lets the receiver go when you tune away or open WSPR. Added on 2026-12-16; not yet checked on the radio. |
| SET > Display | **ON RADIO** | LCD backlight (auto from the light sensor or fixed), screen saver, start screen on or off. |
| SET > Display > Start-up Morse (holiday greeting) | **COMING** (in the firmware, not yet heard on a radio) | At switch-on on 24 and 25 December only (by the radio's local date), a short greeting in Morse through the **speaker only** (default `HAPPY HOLIDAYS DE` and your call). ON or OFF, and the text, at SET > Display > Start-up Morse. It never keys the radio and never touches the transmit path. See [firmware/docs/MENUS.md](firmware/docs/MENUS.md). |
| SET > Time Set | **ON RADIO** | UTC offset (in quarter-hour steps), the UTC date and time, local time, and GPS time sync. |
| SET > Time Set > UTC Offset Mode: Auto (GPS) | **PC-TESTED** (in the firmware) | The time zone from the GPS position (a coarse table of rectangles drawn from border facts, with the IANA time zone database's offsets and rules) and daylight saving by the zone's rule, so local time follows you across zones and the DST changes. At sea, the nautical offset, shown as approximate. The position is used for the lookup only: not saved, logged or sent. Manual stays the default. |
| SET > Bluetooth Set | **ON RADIO** | The module on or off, the full list of paired devices, and connecting the headset you pick. |
| SET > Bluetooth Set: SEARCH, PAIR | **ON RADIO** (with a keyboard), headset untried | Finds and pairs new devices from ShackBox, with the frames the stock firmware uses, and answers the module's PIN or passkey question (YES/NO). A keyboard pairs but this module will not connect to it: use the phone keyboard. Pairing a new headset this way has not been tried yet. |
| Web keyboard (`/kbd`) | **PC-TESTED** (in the firmware) | Type into the field open on the radio from a phone or computer on the same Wi-Fi (a Bluetooth keyboard paired to the phone works). Enter is held back where OK would transmit; passwords show as stars; nothing logged. See [firmware/docs/WEB_KEYBOARD.md](firmware/docs/WEB_KEYBOARD.md). |
| SET > SD Card | **ON RADIO** | The card's size and free space; save or load a copy of the settings (`SETBAK.BIN`). |
| SET > Others | **ON RADIO** | Information lines: the DSP program's version tags, uptime, GPS state. |
| SET > Tone Control/TBW | **ON RADIO** | SSB receive high-pass and low-pass filters; the passband read back. |
| SET > Connectors | **ON RADIO** | The USB console and the AF output. |
| SET > QSO/RX Log | **ON RADIO** | The RX history of digital-voice calls. |
| SET > My Station | **ON RADIO** | Your callsign and grid locator, used by FT8, APRS, the BBS and the CLOCK page. |
| SET > DV My Station | from Open705 | Open705's digital-voice identity: callsign, D-STAR note, DMR, NXDN and P25 IDs. |
| SET > DV Modes | **PC-TESTED** (in the firmware) | Per-mode receive filters (DMR colour code, timeslot, talk group; YSF DG-ID; P25 NAC; NXDN RAN; M17 CAN) and what each mode last heard. |
| SET > WLAN Set, Battery, GPS | **ON RADIO** | From Open705. |

### Digital modes

These are in MENU's folders: **DIGITAL** (the keyboard and weak-signal
modes), **CW**, **PACKET**, **LISTEN** (the receive-only decoders),
**FIELD**, **MAPS** and **TOOLS**. Each page takes its memory when it
opens and gives it back when it closes (see [Memory](#memory)).

Since v1.0.0-rc.1 most of them are card apps, a program each in `\IC-705\APPS`.
Beta.3 shipped seven (JS8, JT9, CW SKIM, WEFAX, XARA, HAMCLOCK, FREEDV);
v1.0.0-rc.1 adds the rest: RTTY, PSK, Olivia, Hell, SSTV,
NAVTEX, ACARS, SAT, FOX, AIS, POCSAG, dPMR, MORSE, WEATHER, ARDOP, WINLINK,
WL GW, DSC, SELCAL, NWR SAME, ALE, CUBESAT, PACKET, WWV, P25 TRUNK, MAP,
ROUTE, PROP, DX CLUSTER, AWARDS, MESSAGES, NETS and BEACONS; v1.0.0-rc.3 adds
MESHCORE. The tile
starts the app, and EXIT comes back to the tiles; ShackBox itself, with
FT8, WSPR, the hotspot and Wi-Fi's pages, does not run meanwhile. "ON
RADIO" below was seen with the page inside ShackBox: **as a v1.0.0-rc.1 card app,
none of them has run on a radio yet**.

<p align="center">
  <img src="docs/images/folder-digital.png" width="400" alt="MENU > DIGITAL, a folder">
  <img src="docs/images/ft8.png" width="400" alt="FT8 page">
</p>

| Mode | Status | Notes |
|---|---|---|
| **FT8** | **ON RADIO**, receive; transmit **KEYS WHEN TRANSMIT IS ON** | Decodes real FT8 on the radio (tried on 40 m; it heard the same stations as a PC decoder fed from the radio's USB audio). About 7 s to decode a slot on the radio. Waterfall with the calls written over their signals (the picked call first, then calls to you, CQs, newest); touch a call on the waterfall, or a row, to pick it. Rows coloured by who they are to, with the distance to the sender's locator. Slot bar, TUNE to the band's FT8 frequency, tap the kHz scale to set your transmit offset. CQ, REPLY and the contact sequencer send once Transmit is ON; not yet checked on a radio. On the PC, on ft8_lib's real recordings, the decoder finds 85% of what WSJT-X finds (299 of 353) plus 21 that WSJT-X did not report. |
| **FT4** | **ON RADIO** (page), **PC-TESTED** (decoder), **RX ONLY** | The FT8/FT4 key on the FT8 page switches to FT4's 7.5 s cycles. Tested only on synthesised signals; no real FT4 signal has been decoded yet. |
| **WSPR** | **ON RADIO** (page), **PC-TESTED** (decoder), **RX ONLY** | Two-minute slots; spots with UTC, SNR, call, grid, power, distance and bearing; calls over the waterfall; TUNE to the band's WSPR frequency. A spot heard only once is shown grey (WSPR has no CRC, so one decode may be false). On the PC: 10 of 10 at -27 dB in 2500 Hz on synthetic audio, and 4 stations from one real band recording. Transmit (2 m first) is built in the library and **KEYS WHEN TRANSMIT IS ON**. |
| **CW decoder** | **ON RADIO** (page), **PC-TESTED** (decoder), **RX ONLY** | Decoded text, speed, pitch and S/N; PITCH AUTO follows the strongest tone (200 to 1400 Hz) or LOCK holds it; waterfall to tune by. On synthetic audio about 0.4% of characters wrong at 11 dB in 250 Hz. The CW keyer is built in the library; the key-line driver is not. |
| **RTTY decoder** | **ON RADIO** (page), **PC-TESTED** (decoder), **RX ONLY** | 45.45 to 100 baud, any shift, reverse, unshift-on-space; touch the mark tone on the waterfall to tune. One real 45-baud recording decoded on the PC. RTTY transmit is built in the library and **KEYS WHEN TRANSMIT IS ON**. |
| **APRS** | **ON RADIO** (page), **PC-TESTED** (decoder), **RX ONLY** | Station list and a radar view (true distance and bearing around your position, range rings, fading by age), TUNE to 144.390 MHz FM. Parsing matches aprslib on the PC. Beacons, messages and the digipeater are built in the library and **KEYS WHEN TRANSMIT IS ON**. |
| **Packet BBS** | **ON RADIO** (page), **PC-TESTED** (AX.25), **KEYS WHEN TRANSMIT IS ON** | A personal mailbox on AX.25 connected mode: mail, bulletins, files, talk to the operator, and games (Zork I, II, III and four short ones). LOCAL uses it on the radio itself with nothing sent. It also monitors: frames heard and connect requests to your call. Mail is kept on the card (`\SHACKBOX\BBS`) and shown read-only on the radio's web page at `/bbs`. Answering calls is OFF until turned on; it is held to its band list (see [Safety](#safety-and-the-rules)) and sends its station ID. |
| **Feld Hell** | **ON RADIO** (page), **PC-TESTED** (decoder), **RX ONLY** | The received picture as a strip; SLIP to straighten the letters, contrast setting. Tested on synthetic audio; a real recording showed shapes but was not read as text. |
| **SSTV (Martin M1/M2)** | **ON RADIO** (page), **PC-TESTED** (decoder), **RX ONLY**; transmit **KEYS WHEN TRANSMIT IS ON** | Waits for a VIS header, draws the picture line by line, saves it to the card (`\IC-705\SSTV`, or `\SHACKBOX\SSTV` in newer builds) automatically or on SAVE. The format is from the published Martin descriptions and has **not** been checked against a real SSTV signal yet. |
| **SSTV: Scottie, Robot, PD** | **PC-TESTED** (in the firmware), **RX ONLY** | The SSTV page in the newer test build also receives Scottie S1/S2/DX, Robot 36/72 and PD90/120/180 (PD is what ISS events use), scaled to the page's 320-wide picture. Timings and VIS codes from the Dayton SSTV paper (N7CXI, 2000). Checked with synthetic audio; on the air only part of one Robot 36 picture (ISS) so far. |
| **HOME (DTMF home automation)** | **ON RADIO** (page), **PC-TESTED** (logic), **RX ONLY** | The radio listens for `*PIN CODE #` sent from your handheld, looks the code up in `\IC-705\HOME.CSV`, and sends an HTTP request or an MQTT message over Wi-Fi (Home Assistant, Node-RED, Shelly, Tasmota and so on). PIN lockout after wrong tries. **DTMF is sent in the clear: never use this for locks, garage doors, alarms or anything that must be safe.** |
| **PSK31 / PSK63** | **PC-TESTED** (in the firmware), **RX ONLY** | MENU > DIGITAL > PSK: text under a 0 to 3 kHz waterfall, touch or MULTI to tune, AFC, squelch on phase quality, IMD read on the sender's idle. The page's decoder is a C port of the library's `psk` receiver. Tested on synthetic audio only; no real PSK signal decoded yet. PSK transmit is built in the library only (audio), **KEYS WHEN TRANSMIT IS ON**. |
| **NAVTEX** | **PC-TESTED** (in the firmware), **RX ONLY** | MENU > LISTEN > NAVTEX: live text under a waterfall, TUNE to 518, 490 or 4209.5 kHz, a list of the messages heard, saved to the card. The decoder (`crates/navtex`) is tested on synthetic audio only; no real NAVTEX recording yet. |
| **MarsChat** | **PC-TESTED** (in the firmware), **RX ONLY** | On the WSPR page (MARS key): M0NKA's mcHF text chat sent as WSPR frames, put together across slots per station. Synthetic audio only; never heard from a real mcHF. See [docs/MARSCHAT.md](docs/MARSCHAT.md). |
| **SAT (satellite passes)** | **ON RADIO** (pass list and Doppler), **RX ONLY** | MENU > FIELD > SAT: the next passes of the satellites you list, a sky plot, where the satellite is now, and the downlink frequency corrected for Doppler; TRACK keeps the receiver on it through the pass. Element sets from `\IC-705\SAT\TLE.TXT`, downlinks from `SATS.TXT`. The page's SGP4 is a C port of the library's `sat` crate, which matches the published SGP4 verification cases. On the radio it listed passes from CelesTrak's elements with Doppler; no real pass has been heard with it yet. No uplink, no transmit. See [firmware/docs/SAT.md](firmware/docs/SAT.md) and [docs/SATELLITES.md](docs/SATELLITES.md). |
| **POTA / SOTA** | **ON RADIO** (page; 2026-12-22 also the two-fer, P2P, park names line and LOG); SPOT **PC-TESTED**; **RX ONLY** | MENU > FIELD > POTA, phase 1. Activator: checks the reference, counts toward the 10 (POTA) or 4 (SOTA) contacts by POTA's own dupe rule, and writes the ADIF log with your park or summit, one file per park per UTC day, to `\SHACKBOX\LOGS\POTA` (an older card's `\IC-705\POTA` is still read); SPOT only queues a self-spot on the card. Newer (2026-12-21; checked on the radio 2026-12-22 by the screen self-test): a two-fer (two parks joined by `/` in MY PARK; each contact counts for both and goes in both parks' files), a **P2P** key for a park-to-park contact, and park names from your own `PARKS.CSV` (none ships). Hunter: a spot list from a card file; a touch tunes to it. No network code yet: POTA's and SOTA's spot services need their permission first. See [firmware/docs/POTA_SOTA.md](firmware/docs/POTA_SOTA.md). |
| **SCOUT (band watch)** | **ON RADIO**, **RX ONLY** | MENU > MAPS > SCOUT: hops FT8's dial frequencies band by band (160 m to 2 m, 1 to 4 slots a band), decodes what it hears and puts the stations on the CLOCK map in each band's colour, with a summary per band. Runs with the page closed; not at the same time as the hotspot. Never transmits. On the radio it decoded FT8 stations on 80 m and put the frequency back when it stopped. See [firmware/docs/SCOUT.md](firmware/docs/SCOUT.md). |
| **FOX (fox hunting)** | **ON RADIO** (page), **RX ONLY** | MENU > FIELD > FOX, the hound's side: about one reading a second (S-meter, the scope's level, GPS position, ATT, RF gain) drawn as coloured dots around you, a best guess from the strongest readings, bearings marked by hand and their crossings, the track saved to `\IC-705\FOX`. The page has opened on the radio; no hunt has been done with it yet. The fox (transmitter) side is not built. See [firmware/docs/FOX.md](firmware/docs/FOX.md). |
| **ACARS** | **ON RADIO** (page), **RX ONLY** | MENU > LISTEN > ACARS: six airband channels in AM, the message list and full text, messages that fail the check marked, positions as text only (not on the map), saved to `\SHACKBOX\ACARS`. Airband transmit is refused on every channel. The decoder reads a real public-domain recording on the PC; see [ACARS receive](#acars-receive) and [firmware/docs/ACARS.md](firmware/docs/ACARS.md). Listening is not legal everywhere. |
| **EMERGENCY** | **PC-TESTED** (in the test build, radio check pending), **RX ONLY** | MENU > FIELD > EMERGENCY, or CALL pressed 4 or 5 times quickly (SET > Function > Emergency Key, OFF by default), then a confirm screen: your own net list from the card (none ships), a dimmed screen, the battery hours left, and a check-in and message log with the GPS time. It never transmits and never changes the transmit settings. See [firmware/docs/EMERGENCY_MODE.md](firmware/docs/EMERGENCY_MODE.md). |
| **POCSAG** | **PC-TESTED** (in the test build, radio check pending), **RX ONLY** | Pager messages on an FM channel (DAPNET's 439.9875 MHz unless the radio was already in FM), at 512, 1200 or 2400 baud, listed and saved to the card. Needs ShackBox's `DSPPROG.BIN`. Not yet heard from a real pager transmitter. See [firmware/docs/POCSAG.md](firmware/docs/POCSAG.md). |
| **AIS** | **PC-TESTED** (in the test build, radio check pending), **RX ONLY** | Ships' AIS on 161.975 or 162.025 MHz as a list and a radar around your position, saved as NMEA. **Not for navigation.** The digital receive channel is 12.5 kHz wide and AIS needs 25 kHz, so until that DSP work is done only strong, near ships may decode. Not yet tried on the air. See [firmware/docs/AIS.md](firmware/docs/AIS.md). |
| **RPT DIR** | **PC-TESTED** (in the test build, radio check pending), **RX ONLY** | The repeaters nearest you (by GPS, else your grid square), from your own `REPEATER.CSV` in `\SHACKBOX\CONFIG`; no repeater list ships with ShackBox. A repeater you pick sets its shift and tone too, and SAVE keeps it in REPEATERS. See [firmware/docs/RPTDIR.md](firmware/docs/RPTDIR.md). |
| **VOICE MEM** | **PC-TESTED** (in the test build, radio check pending); SEND **KEYS WHEN TRANSMIT IS ON** | Eight clips of up to 20 s of the receive audio, recorded to the card and played through the speaker. SEND puts a clip on the air once SET > Function > Transmit is ON (OFF until you turn it on), and goes up to full power (Max TX Power starts at 100 %); check it on the bench into a dummy load first. See [firmware/docs/VMEM.md](firmware/docs/VMEM.md). |
| **KEYER** | **BETA** (SEND keyed on the radio into a dummy load at 1 %, December 2026), **KEYS WHEN TRANSMIT IS ON** | Eight CW memories (M1 to M8) from `\SHACKBOX\CONFIG\KEYER.TXT`, with fields such as their call, RST and serial number filled in; SEND sends the picked one as CW at KEY SPEED. Transmit is OFF by default (SET > Function > Transmit) and capped at Max TX Power (1 % by default); try it into a dummy load first. KEY SPEED (the MULTI knob in CW) goes from 6 to 48 WPM, and SEND works at all of them (it was refused above 40 WPM in earlier builds). The TX line under the keys says what came of the last SEND: sending, or why it was refused, the transmit guard's own reason too. Both fixes: **fixed, radio check pending**. See [firmware/docs/KEYER.md](firmware/docs/KEYER.md). |
| **CONTEST** | **PC-TESTED** (in the test build, radio check pending) | Field Day and four general contest kinds: a dupe check as you type, score, QSO count and rate, Cabrillo 3.0 and ADIF to the card. Logging only: nothing on the page keys, tunes or changes the mode. Field Day's shared log over Wi-Fi is not built yet. See [firmware/docs/CONTEST.md](firmware/docs/CONTEST.md). |
| **APRS notices and QSY** | **PC-TESTED** (in the test build, radio check pending), **RX ONLY** | On the APRS page: a frequency heard in a packet is offered for 2 minutes as a QSY key that tunes the radio when touched; messages to your call and stations within 5 km are shown. Nothing is ever done by itself, and nothing is sent (no acknowledgements). See [firmware/docs/APRS_NOTICES.md](firmware/docs/APRS_NOTICES.md). |
| **CLOCK** | **ON RADIO**, display only | A world map (Natural Earth) with the gray line and the sun's position, UTC and local time, and the stations heard: FT8, FT4, WSPR and APRS by their locator or position, digital-voice callers by their callsign prefix (hollow dots, approximate). Also the hotspot's state and the farthest station in the last hour. No solar flux or K index: the radio has no source for them. |
| **PRESETS** | **COMING** (in the firmware, not yet on a radio) | MENU > RADIO > PRESETS. One-tap presets: pick "POTA 20m CW", "FT8 40m" or "2m APRS" and the radio sets the frequency, mode, filter and a few of that mode's settings, then opens that mode's page. Your list lives in `\SHACKBOX\CONFIG\PRESETS.TXT` (a few defaults ship). **A preset never turns transmit on, never keys and never changes the power.** Frequencies outside the receiver's range are refused, not changed. Tried in the simulator only. File format: [docs/PRESETS.md](docs/PRESETS.md). |
| **WEATHER** | **PC-TESTED** (radio check pending), **RX ONLY** | MENU > MAPS > WEATHER: conditions, today and 3 days ahead, alerts first in red, and space weather (solar flux, K index), for your GPS position (or the middle of your grid square). From the US National Weather Service and NOAA SWPC, so **US only**. A card app (`WEATHER.BIN`): while it is open with Wi-Fi joined it **sends your position to the NWS** to ask for the forecast, and nothing else about you; nothing is fetched while it is closed. The last data is kept on the card. Not yet tried on a radio. See [firmware/docs/WEATHER.md](firmware/docs/WEATHER.md). |
| **PSKReporter spotting** | **COMING** (in the firmware, not yet on a radio), **RX ONLY** | SET > Function > PSKReporter: sends the stations ShackBox's own decoders hear (FT8, FT4, JT65, WSPR) to the public PSKReporter map over Wi-Fi, as a receiving station. **OFF by default.** It sends your call, a **4-character** grid (never your exact position), the antenna text you type and "ShackBox" with its version. Nothing transmits on the air. Nothing has been sent to PSKReporter from a radio yet. See [firmware/docs/PSKREPORTER.md](firmware/docs/PSKREPORTER.md). |

<p align="center">
  <img src="docs/images/cw.png" width="400" alt="CW decoder">
  <img src="docs/images/rtty.png" width="400" alt="RTTY decoder">
  <img src="docs/images/wspr.png" width="400" alt="WSPR receive">
  <img src="docs/images/aprs.png" width="400" alt="APRS station list">
  <img src="docs/images/bbs.png" width="400" alt="Packet BBS monitor">
  <img src="docs/images/hell.png" width="400" alt="Feld Hell receive">
  <img src="docs/images/sstv.png" width="400" alt="SSTV receive">
  <img src="docs/images/home.png" width="400" alt="HOME, DTMF home automation">
</p>

<p align="center">
  <img src="docs/images/clock-world-map.png" width="480" alt="CLOCK: world map with the gray line">
</p>

(The CLOCK screenshot has the locator line and the position marker removed.)

### Digital voice and the hotspot

Open705 brought digital voice to the IC-705: **D-STAR, DMR, YSF, P25, NXDN
(4800/9600) and M17**, receive and transmit, with the vocoders running on the
ARM. ShackBox keeps all of it and adds D-STAR pages and a built-in
hotspot (network to speaker and handheld to network; its RF transmit is off
until you turn it on). Transmit on ShackBox builds has not been bench-checked (see the
warning at the top).

| Feature | Status | Notes |
|---|---|---|
| D-STAR, DMR, YSF, P25, NXDN, M17 | from Open705 | Open705 reports receive and low-power transmit (into a dummy load) working. Not re-tested on ShackBox builds. ShackBox adds per-mode receive filters (SET > DV Modes). |
| Call alert (SET > Function > Call Alert) | **PC-TESTED** (radio check pending), **RX ONLY** | A call to your own call sign or ID in D-STAR, DMR (private call), P25, NXDN, M17 or YSF: a note on any page, a beep, a mark until seen and a list of callers. Never answers by itself. See [docs/CALL_ALERT.md](docs/CALL_ALERT.md). |
| MENU > DV > CS | **PC-TESTED** (in the firmware) | D-STAR UR, R1, R2, MY and the note, set and saved. |
| MENU > DV > DV MEMORY | **PC-TESTED** (in the firmware) | Your repeater list from `RPT.CSV` (written on a PC); USE sets R1/R2 and tunes the receiver. Nothing transmits. |
| MENU > DV > DV A-RPLY | **PC-TESTED** (in the firmware) | The auto-reply choice is kept, and who called you is shown. Reply transmit is not built. |
| MENU > DV > PICTURE | **ON RADIO**, **RX ONLY** | D-STAR pictures from Icom radios, sent with voice or TX ALL: drawn while they come in and kept as JPEG on the card, with a history of small pictures and a viewer with zoom; one coming in while another page is open is shown small and heard (PC-tested, radio check pending); calls carrying fast data are kept raw too. |
| SET > DV Set, DV Repeater Monitor Set | **PC-TESTED** (in the firmware), **RX ONLY** | Digital squelch, RX history options; listening to the repeater input. |
| MENU > DV > DV GW (HOTSPOT) | **PAGES ON RADIO** (2026-12-22: SETUP's network and RF pages, RF TX and RELAY off); linking **PC-TESTED** (no Wi-Fi yet); RF transmit **KEYS WHEN TRANSMIT IS ON** | Links over Wi-Fi to a D-STAR reflector (DExtra), a DMR (Homebrew), YSF or M17 network, and plays what it sends through the radio's own receive path. SETUP has a network page (network, server, port, password shown as stars, talk group options) and an RF page (each DV mode on or off, RELAY, RF TX, TX MODE, TOT, HANG). RELAY ON sends a handheld's calls heard on the hotspot frequency to the network (D-STAR, DMR, YSF, M17; NXDN reframed to DMR or YSF). Putting network calls on the air to the handheld (RF TX) is OFF until turned on in SETUP and not yet checked on a radio; it goes through the transmit guard (Transmit ON, Max TX Power, 2 minutes a call, 60 an hour). Nothing has linked to a real network from ShackBox yet. Dashboard at `/hotspot` on the radio's web page. See [firmware/docs/HOTSPOT.md](firmware/docs/HOTSPOT.md). |
| MENU > DV > DV GW > TERM (Network Terminal) | **PC-TESTED** (in the firmware), never keys | Talk to the linked network on the radio's own microphone; nothing goes on the air. TERM on, Transmit ON, a 3-minute talk limit. Not yet tried against a real network. See [firmware/docs/NET_TERMINAL.md](firmware/docs/NET_TERMINAL.md). |
| MENU > DV > DR | **PC-TESTED** (in the test build, radio check pending), **KEYS WHEN TRANSMIT IS ON** | D-STAR DR, as far as this radio can do it: FROM (simplex, or a DV repeater from your `RPT.CSV`, nearest first) and TO (CQ, gateway CQ, a callsign, link, unlink, echo, info), set as UR, R1 and R2. Simplex only: repeater duplex is not built. It transmits once SET > Function > Transmit is ON (OFF until you turn it on), and goes up to full power (Max TX Power starts at 100 %); check it on the bench into a dummy load first. See [firmware/docs/DR.md](firmware/docs/DR.md). |
| SET > DV Modes > dPMR | **PC-TESTED** (in the test build, radio check pending), **RX ONLY** | dPMR calls heard: the calling and called IDs, the channel code, voice or data, emergency; dPMR446's 16 channels. Voice through the AMBE+2 decoder is untested. Not yet heard from a real dPMR radio. See [firmware/docs/DPMR.md](firmware/docs/DPMR.md). |

### Winlink: ARDOP and the VARA monitor

| Feature | Status | Notes |
|---|---|---|
| ARDOP modem and ARQ | **PC-TESTED**, **KEYS WHEN TRANSMIT IS ON** | A `no_std` Rust ARDOP v1 modem and ARQ session (4FSK, 4PSK, 8PSK, 16QAM; 200 to 2000 Hz), written from the public ARDOP specification with ardopcf (MIT) as a reference. Tested on the PC against ardopcf 1.0.4.1.3: byte-identical frames for all 55 frame types tried, every data mode decoded both ways, and 12 live ARQ sessions (200 to 2000 Hz, clean and noisy) delivered every byte both ways. Not yet tried against ARDOP_Win, Winlink/Pat, real radio audio or a station on the air. Not in the firmware yet, and transmit needs an SSB audio transmit path the firmware does not have. |
| VARA HF monitor | **PC-TESTED**, **RX ONLY** | Listens to VARA HF and decodes what it can: bursts, the callsign frame, and the 500 Hz tone-shift levels 1 to 3. It learns VARA's two seeds from the signal. On real recordings from vara-by-ear it learned the seeds and decoded all six tone-shift frames with valid checksums. It never transmits or connects; VARA itself is closed software and ShackBox does not implement it. Not on the radio yet. See [docs/VARA_RX.md](docs/VARA_RX.md). |

### From Open705 v0.4.0

ShackBox is merged with Open705 v0.4.0. Its main additions, all Open705's work:

- **An open FPGA design** (`FPGATEST.BIN`): the card carries ShackBox's own
  build of it, with our transmit fixes, and it is the default when it is on the card; if it fails to load, stock's FPGA is
  loaded from the radio's own memory, so the radio always starts. It does
  HF receive, WFM, the wide band scope and transmit.
- **Band scope up to 0–32 MHz wide** (with Open705's FPGA): all of HF on one
  screen.
- **Transmit on 28 and 50 MHz.**
- **PA protection:** reflected power over 1 W folds the drive back (halved at
  once over 2 W); PA current over 2.6 A folds back and over 3.2 A ends the
  transmission.
- The stock-style meter, the new fonts, raised keys and the tuning step mark,
  WFM RDS, 200–400 MHz receive.

See [Open705's README](https://github.com/va3bpf/Open705) for its full feature
list and its own limits (when this was written: no CI-V or USB audio, no new
Bluetooth pairing, CW and RTTY transmit sending only a carrier; ShackBox
adds receive-only CI-V and USB audio, Bluetooth pairing and per-element CW
above).

### HF transmit (test build)

New ways to transmit on HF, all in the newest test build and none of them
on the air yet. They transmit once SET > Function > Transmit is ON (OFF until you turn it on), and go up to full power (Max TX Power starts at 100 %); check it on the bench into a dummy load first. See [firmware/docs/HF_TX.md](firmware/docs/HF_TX.md).

| Feature | Status | Notes |
|---|---|---|
| CW keyed per element | **PC-TESTED** (in the test build, radio check pending), **KEYS WHEN TRANSMIT IS ON** (bench-check first) | Before this, CW sent a steady carrier while keyed; now each element is keyed in the DSP. Used by the KEYER page's SEND. |
| SSB speech compressor (COMP) | **PC-TESTED** (in the test build, radio check pending), **KEYS WHEN TRANSMIT IS ON** (bench-check first) | COMP 0 (off) to 10 on the MULTI knob, USB and LSB microphone audio only, up to 15 dB. The software ALC loop is built but off. See [firmware/docs/HF_TX_SSB.md](firmware/docs/HF_TX_SSB.md). |
| RTTY transmit | **PC-TESTED** (in the test build, radio check pending), **KEYS WHEN TRANSMIT IS ON** (bench-check first) | From the RTTY page: a line of up to 63 characters sent as FSK at the page's mark, shift and baud rate, HF only. See [firmware/docs/HF_TX_RTTY.md](firmware/docs/HF_TX_RTTY.md). |
| Power control and ALC | **IN PROGRESS** | Being merged from VA3BPF's Open705 work. Full power is on in this release; power by band is not yet calibrated. |

### Transmit safety

ShackBox adds a transmit guard (`tx_guard` in the firmware) that every keying
path goes through: the microphone PTT (and with it the digital voice modes),
a Bluetooth headset's PTT, the console, FT8, the CW keyer's SEND, RTTY's TX
line and the web page's PTT. It is built and covered by host tests, but **it has not yet been
checked on the bench**, and its SWR readings come from the radio's own
bridge, which needs checking against a wattmeter.

| Guard | What it does |
|---|---|
| Transmit switch (newer test build) | SET > Function > Transmit: OFF until you turn it ON on the radio, then kept as you left it. A new install, a settings reset, settings from an older version, a damaged settings file or no card: OFF. Max TX Power is kept. While it is OFF the guard refuses every keying path and the screen says "transmit is off" instead of keying; a transmission in progress is cut when it goes OFF. Host-tested, including a check of every transmit path in the sources, and **checked on the radio** on the bench (December 2026): refused while OFF, and a key-up cut within a few milliseconds of turning it OFF. |
| Max TX Power (newer test build) | SET > Function > Max TX Power: a ceiling in percent of RF POWER that no feature or knob goes above (only the SWR sweep has its own 5 %), 100 % (full power) on a new install; a saved value is kept. Host-tested and **checked on the radio** on the bench (December 2026): at 1 %, setting RF POWER to 50 % did not raise the output. Power by band is not yet calibrated ([Bench results](docs/MANUAL.md#bench-results-for-this-release)). |
| A touch since the start | After every power-on or restart, only the microphone's PTT, a Bluetooth PTT and the key keep working at once, and only with a fresh press: held while the radio starts, they key nothing. Everything automatic or remote (the digital modes, beacons, the digipeater, the hotspot, Web PTT, PC TX, VOX, the console) is refused until you have touched the radio, and none of them starts itself again. PC-tested, radio check pending. |
| Test FPGA (newer test build) | This release's Open705 design, known by its SHA-256, transmits as stock's does. With any other `FPGATEST.BIN` every keying is refused until you allow it at SET > Function > TX on Test FPGA, asked again at every start. Please do not allow it on the air: such a design is not measured, and VA3BPF's original leaves a weak copy on the other sideband. |
| Band-plan allow-list | Transmit is refused unless the whole emission lies inside an allocation of the plan in force (SET > Function > TX Band Plan). The US plan is a programmer's reading of 47 CFR 97.301/97.303 (70 cm starts at 430 MHz unless you are known to be south of Line A); the Japan, UK, EU (CEPT) and Narrowest plans do the same with theirs, and each is also kept inside the stock IC-705's own plan for that region. On HF, SSB and digital emissions must fit on both sides of the carrier until the HF sideband has been checked. Only a radio whose destination code ShackBox knows gets the US plan (so far one US radio); **every other export radio gets the Narrowest plan** (for example 80 m is 3.500-3.540 MHz and 2 m is 144-146 MHz); Japanese radios keep Japan's. A wider plan only from the USB console with Transmit OFF (`tx region us`, `uk`, `eu` or `jp`). PC-tested, radio check pending. The plans do not know your licence class (the US plan does once SET > Function > US License Class is set): keep to your own licence. With the US plan, voice, pictures and data are each also kept to the segments 47 CFR 97.305(c) gives them, judged by what keys and not by the sideband (the microphone is voice, FT8 is data, CW may go anywhere in a band); the whole emission must fit. Sound from a PC (MOD Input at USB, PC TX) and the console's `tx on` cannot be told apart and are left to the band and class check; voice on 7.075-7.100 MHz is refused everywhere. A reading of the rule as of 2027-01-01, not legal advice. PC-tested, radio check pending. 4 m (70 MHz) is in the UK plan only, locked until bench-checked. |
| Full power | Earlier betas held drive at the radio's calibrated 10 % point; this release allows full power (10 W), up to Max TX Power. Drive moves one step at a time, as stock's does. |
| SWR fold-back and latch | Over 3:1 the drive folds back to minimum for the rest of the transmission; over 5:1 the transmitter goes off and stays off until the PTT is released and the trip is cleared on the screen. |
| Time-out timer | 3 minutes by default (1 to 30 at SET > Function). Console transmit stops after 30 s and FT8 after 14 s. |
| Heartbeat | If the radio task stops while keyed, the watchdog interrupt turns the transmitter off within about 0.4 s and latches a fault. |
| PTT Lock | SET > Function > PTT Lock: while ON, the microphone, Bluetooth PTT and the key jack (BK-IN, the paddle) key nothing. It is not saved: **OFF at every start**. Transmit OFF and Max TX Power still hold the microphone back. |
| Network Terminal | TERM never keys the radio: its PTT goes to the network over Wi-Fi only, behind its own USB-console switch, Transmit ON and a 3-minute talk limit (a network PTT still goes out on real reflectors). |
| Transmit features | All open once Transmit is ON (Bruce, 2026-12-25): FT8 and the other digital modes, the BBS, beacons and digipeater, the SWR sweep, DTMF SEND, SSTV send, VOICE MEM's SEND, Web PTT, PC TX and the hotspot. Most have never been measured on a radio: dummy load first. The ones that send by themselves stay off until turned on. The USB console can shut one until the next start (`gen_tx lock NAME`). AUTO TUNE and sending PICTUREs are not built. |
| PA temperature | Stock's two steps, from the PA's own sensor: hot, the drive goes to minimum; too hot, a sensor fault, or no reading for 5 seconds, transmit goes off and stays off until it is cool or read again. PC-tested, radio check pending. |
| Battery and external DC | 5 W at most unless the radio is on external DC (USB power counts as the battery); pulling the DC plug lowers a transmission at once. Less power as the supply sags and none when it is too low, by the radio's own factory thresholds; none from 15.9 V. SET > Function has a ceiling for each: Max TX Power (DC) and Max TX Power (Batt). PC-tested, radio check pending. |

### Turning transmit on (at your own risk)

ShackBox is beta test firmware, provided as is with no warranty (MIT
licence): **you transmit at your own risk.** You need an amateur licence
and must keep to your country's bands and power limits; you are
responsible for your signal. This release allows full power (10 W);
power by band is not yet calibrated.

1. Test first into a **dummy load** at Max TX Power 1 %, with an SDR or spectrum
   analyser (attenuated) watching. Never leave it transmitting unattended.
2. MENU > SET > Function > **Transmit**: touch the row so it reads ON.
3. SET > Function > **PTT Lock** is OFF at every start. If it reads ON,
   touch it to OFF to use the microphone's PTT.
4. SET > Function > **Max TX Power** starts at 100 % (full power) on a
   new install, a saved value is kept; it steps 1, 2, 5, 10, 25, 50,
   100 %. Stock's FPGA and this release's Open705
   design both transmit; with any other `FPGATEST.BIN` transmit is refused,
   and SET > Function > **TX on Test FPGA** is for the bench only.
5. To stop: Transmit back to OFF. Report anything odd with the
   [Beta bug report](https://github.com/bwattendorf/ShackBox/issues/new?template=beta-bug.yml) form.

Transmit stays ON over a power-off until you turn it OFF; the automatic and
remote features do not start themselves again. Max TX Power is kept. The full
steps, and what still protects you while it is ON:
[docs/INSTALL.md](docs/INSTALL.md#turning-transmit-on-at-your-own-risk).

The audit of every keying path, with the try limits and key-down limits of
each automatic one, is in
[firmware/docs/TX_WATCHDOG.md](firmware/docs/TX_WATCHDOG.md).

### The library on its own

This repository is a Rust workspace. Each mode is a `no_std` crate with no
heap, tested with `cargo test`. One crate, `shackbox-ffi`, puts a C interface
over all of them (`sbx_*` functions, `shackbox_*.h` headers) and builds a
static library for the radio's Cortex-A9.

| Crate | What it holds | Status |
|---|---|---|
| `ft8` | FT8 and FT4: packing, CRC, LDPC, receiver, modulator, contact sequencer | receive **ON RADIO** (FT8); FT4 **PC-TESTED**; transmit **KEYS WHEN TRANSMIT IS ON** |
| `wspr` | WSPR encoder and receiver (Fano decoder) | **PC-TESTED**; transmit **KEYS WHEN TRANSMIT IS ON** |
| `cw` | Morse keyer (WPM, Farnsworth, weight, PTT hold) and adaptive decoder | **PC-TESTED** |
| `rtty` | ITA2 Baudot, FSK decoder and modulator | **PC-TESTED** |
| `skimmer` | CW skimmer: every CW signal in 12 kHz audio at once (up to 16), each through the `cw` decoder, callsigns spotted with offset, speed and SNR. 65 kB. See [docs/cloud/skimmer.md](docs/cloud/skimmer.md) | **PC-TESTED** on synthetic audio only (eight stations at once), **RX ONLY**; no real band recording yet; not in the firmware |
| `psk` | PSK31, PSK63 and PSK125: Varicode (checked against ITU-R M.2034), receiver with AFC and squelch, modulator. See [docs/cloud/psk.md](docs/cloud/psk.md) | **PC-TESTED** on synthetic audio only; transmit (audio) **KEYS WHEN TRANSMIT IS ON** |
| `olivia` | Olivia MFSK, 4 to 64 tones, 125 to 2000 Hz: receiver and modulator, written from the published draft specification. See [docs/cloud/olivia.md](docs/cloud/olivia.md) | **PC-TESTED** against itself only: compatibility with real Olivia stations or programs is not shown; transmit (audio) **KEYS WHEN TRANSMIT IS ON** |
| `wefax` | HF weather fax receive (IOC 576 and 288, 60 to 240 lines a minute): start tone, phasing, slant correction, lines handed out one at a time. See [docs/cloud/wefax.md](docs/cloud/wefax.md) | **PC-TESTED** on synthetic audio only (no real fax recording yet), **RX ONLY** |
| `jt65`, `jt9` | JT65 (A/B/C) and JT9: message packing, Reed-Solomon or convolutional code, one-minute receivers in the shared work area, transmit samples. See [docs/cloud/jt65.md](docs/cloud/jt65.md) | **PC-TESTED**, including real recordings from the WSJT project's samples (JT65 on HF and EME, JT9); transmit **KEYS WHEN TRANSMIT IS ON** |
| `marschat` | MarsChat (M0NKA mcHF text chat carried in WSPR frames). See [docs/MARSCHAT.md](docs/MARSCHAT.md) | **PC-TESTED** on synthetic audio, **RX ONLY**; on the WSPR page in the firmware |
| `navtex` | NAVTEX receive (SITOR-B: CCIR 476 FEC, 100 baud, 170 Hz shift): demodulator with AFC, DX/RX time-diversity repair, phasing sync, ZCZC/NNNN messages, repeat list, station/kind filter | **PC-TESTED** on synthetic audio only, **RX ONLY** |
| `acars` | ACARS receive (VHF airband, 2400 bit/s MSK on AM): demodulator, block fields, parity, BCS (confirmed on a real recording), multi-block joining, positions (scaling unconfirmed); see [ACARS receive](#acars-receive) | **PC-TESTED** on one real recording and synthetic audio, **RX ONLY** |
| `aprs` | AFSK 1200 modem, HDLC, AX.25, APRS parsing, station table, SmartBeaconing, digipeater, radar and map geometry, web-map JSON | **PC-TESTED** |
| `ax25link`, `bbs` | AX.25 connected mode (several links at once, modulo 128 optional) and the personal mailbox | **PC-TESTED** |
| `fx25`, `il2p` | FX.25 and IL2P forward error correction for packet and APRS, with a receiver that takes plain AX.25 and FX.25 from the same bits. Tag values and examples checked against the specifications. See [docs/cloud/il2p.md](docs/cloud/il2p.md) | **PC-TESTED**; never against another TNC or on air; not in the firmware |
| `hell` | Feld Hell, FM Hell (FSK), full-resolution Hell receive | **PC-TESTED** |
| `sstv` | Encoder and decoder for Martin M1/M2, Scottie S1/S2/DX, Robot 36/72 and PD90/120/180. See [docs/cloud/sstv-modes.md](docs/cloud/sstv-modes.md) | **PC-TESTED** (format not yet checked against real signals) |
| `sat` | Satellite tracking: two-line element sets, SGP4/SDP4, look angles, Doppler, pass search and sky-plot tracks. Matches all of the published SGP4 verification cases (Vallado et al. 2006). See [docs/SATELLITES.md](docs/SATELLITES.md) and [docs/cloud/sat.md](docs/cloud/sat.md) | **PC-TESTED**, **RX ONLY**; no real pass observed (the firmware's SAT page uses a C port of it) |
| `vara` | VARA HF receive-only monitor | **PC-TESTED** on real recordings, **RX ONLY** |
| `detect` | Guesses the mode of a signal from 6 s of audio (CW, RTTY, AFSK, Hell, FT8, PSK31, WSPR, SSTV). It only suggests; it never switches mode or transmits. | **PC-TESTED** |
| `audio` | One receive-audio feed fanned out to several decoders at their own rates | **ON RADIO** (FT8 receive takes its 12 kHz through it) |
| `logbook` | QSO records, ADIF 3 export and import, dupe check, POTA activation count | **PC-TESTED** (used by the LOG app) |
| `contest` | Contest logging on top of `logbook`: exchange checks, live dupe and new-multiplier checks, score and rate, merging several stations' logs into one dupe list, ARRL Field Day 2026 rules (classes, power multiplier, bonus points) and Cabrillo 3.0 export. See [docs/cloud/contest.md](docs/cloud/contest.md) | **PC-TESTED**; no screen, no networked logging yet |
| `emergency` | Emergency mode logic: the quick-press start with a confirm screen (no transmit item exists), the operator's net list from a card file (nothing preset), a net log with ADIF, a battery-time estimate, ICS-213 messages as text. See [docs/EMERGENCY.md](docs/EMERGENCY.md) | **PC-TESTED**; the firmware page is not in the test build yet |
| `antenna` | SWR sweep logic with the radio's own bridge | **PC-TESTED**, **TX LOCKED** (refuses everything until ranges are added); see [docs/ANTENNA_ANALYZER.md](docs/ANTENNA_ANALYZER.md) |
| `pota` | POTA activator: the 10-count and POTA's dupe rule, two-fers, park to park, ADIF per park per day, park file lookup. See [docs/cloud/pota-activator.md](docs/cloud/pota-activator.md) | **PC-TESTED** (used by the firmware's POTA page) |
| `chirp` | CHIRP generic CSV reader: tones, DCS, duplex and offsets, out-of-band transmit marked receive-only. See [docs/cloud/chirp-import.md](docs/cloud/chirp-import.md) | **PC-TESTED** (used by MEMORY > CHIRP); no file from a real CHIRP yet |
| `awards` | DXCC (ADIF entity list), WAS, VUCC, POTA and SOTA progress from the log; log sync file formats. See [docs/LOGSYNC.md](docs/LOGSYNC.md) | **PC-TESTED** (used by the AWARDS app) |
| `netfinder` | Net list, CSV import and export, next and on-now, reminders, time zones. See [docs/cloud/net-finder.md](docs/cloud/net-finder.md) | **PC-TESTED**; made-up nets only, no screen |
| `sotaspot` | SOTA summit references, spot request and spot list, offline queue. See [docs/cloud/sota-spot.md](docs/cloud/sota-spot.md) | **PC-TESTED**; no network code: nothing connects to SOTA until the SOTA team approves |
| `morse_trainer` | Morse trainer: generator, echo, Koch, game, QSO copy check, book reader | **PC-TESTED** (used by the firmware's MORSE page, not yet on a radio) |
| `update` | Signed update manifest (Ed25519, SHA-256), install planner and rollback. See [docs/UPDATE_MANIFEST.md](docs/UPDATE_MANIFEST.md) | **PC-TESTED**; the radio side is built but off |
| `mapfile`, `tools/mapbake` | Street maps baked from OpenStreetMap for the SD card, and their reader | **PC-TESTED**; see [docs/MAP_FORMAT.md](docs/MAP_FORMAT.md) |
| `web/` | A Wi-Fi map page (radar and baked map) | **PC-TESTED** in a headless browser with mock data |


### ACARS receive

`crates/acars` decodes plain-old VHF ACARS, the short text messages aircraft
and ground stations exchange on the airband (131.550 MHz worldwide, 131.725
Europe, 130.025 / 129.125 / 130.450 / 131.125 US and others): 2400 bit/s MSK
on AM, so it works from the radio's AM receive audio (12 kHz). **Receive
only**: nothing here transmits. C interface: `shackbox_acars.h`
(`sbx_acars_*`). The firmware's ACARS page (MENU > LISTEN > ACARS, in the
newer test build, not yet on a radio) uses it; see
[firmware/docs/ACARS.md](firmware/docs/ACARS.md).

What it does: MSK demodulator (our own: 1800 Hz mixer, one-bit differential
detector, clock loop, a sync search on all five sample phases, either
polarity), the block fields (mode, registration, ack, label, block id,
text), odd-parity check per character, the block check (BCS), joining of
multi-block (ETB) messages when the block ids follow, drop of resent blocks,
flight id and message number of downlinks, and positions in labels H1 and 20.

- **The BCS is confirmed** on a real recording (Wikimedia Commons
  `Acars_sample.ogg`, public domain): CRC-16 with the reflected polynomial
  0x8408, start 0 (CRC-16/KERMIT), over Mode..ETX with the parity bits, low
  byte first. That recording decodes to B-18722, flight CI5118, label B9,
  with a good BCS and no parity errors. A message that fails the BCS is given
  marked failed, never as good.
- **Positions are unconfirmed**: `POSN43312W123174` is read as thousandths
  of a degree (43.312, -123.174) as the public notes do; it could be degrees
  and tenths of minutes. The raw text is kept next to it.
- **Tested** (PC, `cargo test -p acars`): the one real recording (an
  `#[ignore]`d test, file not in the repository), and synthetic audio from a
  test-only transmitter: clean, tones off by up to 50 Hz, bit clock off by
  0.5%, through an AM carrier and envelope detector, two messages back to
  back, a bad parity character, a bad BCS, multi-block messages, noise alone
  (no messages), and fuzzed bits and audio. With white noise, every block of
  a 20-block run decodes at 11 dB SNR in 3 kHz, 16 of 20 at 10 dB, 9 of 20
  at 9 dB, none at 6 dB.
- **Not tested**: on the radio, real airband reception
  (only the one recording), real multi-block messages (the block id order
  is our assumption), uplinks.

**The law.** Listening to ACARS is allowed in the US (18 U.S.C.
2511(2)(g)(ii)(IV)), but in the UK it is an offence under the Wireless
Telegraphy Act 2006 s.48, in Germany receiving addressed traffic is not
permitted (TDDDG s.5), and in Japan divulging or using what is heard is
forbidden (Radio Act art. 59). Other countries have their own rules. Check
yours before using this; it is not legal advice.

### Card, log and start-up

The first three are fixes in the newer test build, each host-tested with a
test that fails without it, and **none yet tried on a radio**. The EEPROM
backup has run on a radio.

| Fix | Status | Notes |
|---|---|---|
| The log on the card | **PC-TESTED** (in the firmware) | The radio's log was only a ring in RAM, lost at a battery pull. Now it is also written to `\IC-705\LOG.TXT` as it runs (errors and warnings at once), with three older files kept, and the previous run's log is saved at the next start. Card writes time out, and a card error stops only the file log, never the radio. Passwords are masked. |
| Card write errors | **PC-TESTED** (in the firmware) | Several FAT fixes: a failed write no longer marks unsaved data as saved, a read error is no longer taken as the end of a file, and failed deletes and folder makes no longer lose clusters. A write error while freeing a file's old clusters is now reported. |
| Starting after a lockup | **PC-TESTED** (in the firmware) | After a hang, ShackBox sometimes would not start again until the battery was pulled. The sub-CPU is now reset at every start, as stock does, the one start-up wait with no limit (Wi-Fi) has one, and start failures show on the screen. The chip's hardware watchdog is built but off by default. |
| EEPROM backup at start | **ON RADIO** | At a start with no backup on the card, the two EEPROMs (this radio's calibration) are saved to the card, read twice and never overwritten, plus a dated copy of a chip that changed, at most once a week. Keep these files private. |

### Tools and testing

| Tool | Status | Notes |
|---|---|---|
| Nightly UI test on the radio | **ON RADIO** | Every night a script presses the screen controls through the USB console (touches, keys, dials) and checks the result from the console or the screen's pixels: MEMORY, SCAN, Bluetooth, FT8, Display, SD Card, Others, METER, SWR, CW, RTTY, APRS, MPAD, RECORD, Time Set, Tone Control and more. It never presses CQ or REPLY, and runs nothing unless Transmit is OFF. Screenshots and a report are kept for each day. On 2026-12-16: 76 passed, 0 failed, 1 skipped. |
| PC screen simulator | **IN PROGRESS** | The 480 x 272 screen drawn on a PC with the same pixels, for quick UI work and screenshots: `shackbox-sim` runs the firmware's pages from a script (`python3 build.py --sim` makes it). The newer pages' screenshots come from it. See [firmware/docs/SIMULATOR.md](firmware/docs/SIMULATOR.md). |
| Bluetooth multimeter | **IN PROGRESS** | Showing a BLE multimeter's readings (OWON and similar) on the radio. The radio's Bluetooth module cannot act as a BLE central, so a small ESP32 bridge reads the meter over BLE and serves the reading over Wi-Fi to the MENU > TOOLS > DMM page. See [firmware/docs/DMM.md](firmware/docs/DMM.md). |
| Emulator | from Open705 | Open705's QEMU-based IC-705 emulator runs the firmware for start-up and update tests. |

### Memory

Useful to know when a page says "Not enough memory":

- Receive pages take their memory when they open and give it back when they
  close. The BBS and HOME keep running once opened (so they can answer and
  act), and keep their memory.
- FT8, FT4 and WSPR share one large work area, so only one of them decodes at
  a time. FT8 in Background gives way when you open WSPR.
- If a page cannot open, close another receive page (or turn off FT8 in
  Background) and try again.

### New in December 2026

What changed in the newest test builds, and what is on its way. Each line
says whether it works on a radio yet. Transmit is always **OFF by
default**, Max TX Power starts at **100 %** (full power) on a new install,
and anything that keys should go into a dummy load first.

| What | Status | In short |
|---|---|---|
| FPGA choice | **ON RADIO** (receive) | SET > Function > FPGA picks stock's FPGA or Open705's (`FPGATEST.BIN`) for the next start. From the 2026-12-20 builds, Open705's is the default when the file is on the card. Transmit on Open705's FPGA is refused for now: use Stock to transmit. See [Menus and settings](#menus-and-settings). |
| KEYER (CW memories) | **BETA** | SEND has keyed CW into a dummy load on the radio. SEND now works at every KEY SPEED, 6 to 48 WPM (it was refused above 40), and the page shows the transmit guard's reason for a refusal: fixed, radio check pending. |
| PTT Lock | **BETA** | Now OFF at every start. Transmit OFF and Max TX Power still hold the microphone back. |
| Web PTT | **COMING** | In the test build, not yet tried on a radio. OFF by default, needs the console password, stops after 30 s or when the page closes. Leave it OFF unless you are testing into a dummy load. |
| Transmit band plans by country | **COMING** | US, Japan, UK, EU (CEPT) and Narrowest plans, picked from the radio's own destination code. Only a known code gets the US plan (so far one US radio); every other export radio gets the Narrowest plan, and Japanese radios Japan's. Wider only from the USB console with Transmit OFF (`tx region`). In the firmware, not yet checked on a radio. |
| 4 m (70 MHz) | **COMING** | For radios with the UK stock plan only, and locked until bench-checked. Refused today. |
| Holiday Morse greeting | **COMING** | 24 and 25 December, at switch-on, through the speaker only. ON/OFF and the text at SET > Display > Start-up Morse. It never keys the radio. In the firmware, not yet heard on a radio. |
| PRESETS page | **COMING** | One touch sets frequency, mode and filter and opens the page. Never touches transmit. In the firmware, simulator only so far. |
| WEATHER page | **COMING** | US only (National Weather Service). A card app that fetches over Wi-Fi while it is open; not yet tried on a radio. |
| PSKReporter spotting | **COMING** | OFF by default. Sends your call and a 4-character grid to the public PSKReporter map. Receive only. In the firmware, not yet tried from a radio. |

Merged on 2026-12-21 and 2026-12-22. Built and tested on a PC (host tests,
the screen simulator), so it is coming, not working. On the radio
(2026-12-22) only the POTA, MEMORY > CHIRP and DV GW pages themselves were
checked (see their rows above); nothing else here has run on a radio yet.

| What | Status | In short |
|---|---|---|
| POTA activator: two-fers, park to park, park names | **COMING** (in the firmware) | Two parks in MY PARK joined by `/`, a P2P key, names from your own `PARKS.CSV`, one ADIF file per park per day. See the POTA / SOTA row above. |
| MEMORY > CHIRP import | **COMING** (in the firmware) | Through the library's CHIRP reader: refused rows by line, receive-only marks, `.OLD` backups before writing, extras kept in `MEMEXT.CSV`. |
| Scanner groups, codes and AUTO | **COMING** (in the firmware), **RX ONLY** | CODE column, SET lines for the times, AUTO channels find the digital mode, cellular bands never scanned. |
| Hotspot, both ways | **COMING** (in the firmware); RF transmit **KEYS WHEN TRANSMIT IS ON** | Handheld to network (D-STAR, DMR, YSF, M17) and network to handheld; the RF side is OFF until turned on. |
| Morse trainer | **COMING** (in the firmware) | MENU > CW > MORSE: generator, echo trainer, Koch lessons, a falling-letters game, settings, and a BOOK view that plays a text book in Morse with pause and resume. Speaker side tone only; never keys. Simulator only so far ([firmware/docs/MORSE.md](firmware/docs/MORSE.md)). |
| Morse book page | **COMING** (web page, PC only) | `web/morsebook.html`: turns an EPUB, PDF, HTML or text file into the plain `.TXT` the BOOK view plays. Runs in your browser, offline. Not on shackbox.app yet. |
| Theme editor page | **COMING** (web page, PC only) | `web/theme-editor.html`: edit a theme's colours and the main-screen layout in the browser, with the radio's own checks. Not on shackbox.app yet. |
| Online update, radio side | **COMING** (built, off) | Checks, downloads, verifies and installs signed card files, with rollback; card files only, never flash or EEPROM. Not in the normal build, and no release key is set, so it does nothing yet ([docs/cloud/update-radio.md](docs/cloud/update-radio.md)). |
| Awards, logbook and LoTW | **PC-TESTED** (card apps, not yet on a radio) | AWARDS: DXCC, WAS, VUCC, POTA and SOTA from the log. LOG: one logbook for every mode. LOG SEND: signs the log on the radio with your own LoTW certificate and writes the signed file to the card, to upload from a PC. QRZ, eQSL, Club Log, HamQTH and Wavelog can not be sent to yet ([docs/LOGSYNC.md](docs/LOGSYNC.md)) |
| Net finder | **COMING** (library only) | A net list with CSV import and export, what is on now and next, and reminders. No screen yet. |
| SOTA spotting | **COMING** (library only, offline) | Summit references, spot requests and the spot list, a queue for when Wi-Fi is down. **Nothing connects to SOTA** until the SOTA team approves ShackBox. |
| Porting layer | **COMING** (groundwork) | [docs/PORTING.md](docs/PORTING.md) lists the IC-705-specific places; the transmit band tables moved behind a per-radio file with no change in behaviour. |
| FreeDV | **ON RADIO** (starts and runs), **KEYS WHEN TRANSMIT IS ON** | VA3BPF's FreeDV (700D, 700E, 1600) from Open705 as its own app, MENU > DV > FREEDV (`APPS\FREEDV.BIN`), with its codec2 (LGPL-2.1) notice. No signal decoded off the air yet; its own signal was decoded in an ARM emulator. Its transmit is not checked on a radio. |

## Roadmap

What is still to come. Anything marked **PLANNED** is researched or wanted,
not built; anything marked **IN PROGRESS** has a start (in the library, or
on a firmware page not yet on a radio). Transmit is
OFF until you turn it on: dummy load first. [docs/FEATURES.md](docs/FEATURES.md) lists
features asked for and their state.

**Satellites** (the IC-705 is half duplex, so you cannot hear your own
downlink while transmitting):

1. **IN PROGRESS.** Receive-only pass list and Doppler-tracked tuning:
   orbit prediction (SGP4) from elements on the SD card, GPS time and
   position, a pass list and sky plot, the downlink kept centred through a
   pass. Built: the `sat` crate and the firmware's SAT page; not yet tried
   on a radio or a real pass.
2. **PLANNED.** Satellite digital receive: APRS via the ISS and other
   digipeaters, SSTV for ISS events, 1200 BPSK telemetry, and 9600 baud once
   the DSP can give a wide FM discriminator.
3. **IN PROGRESS.** Transmit: FM uplinks with split, tone and Doppler, and
   linear transponders, are built and computer-tested (UPLINK on the SAT
   page) and locked until the bench check. APRS via the ISS is planned.

**More modes**, in the order the research ranked them (use for a portable
operator against effort; MIT-compatible specifications only):

1. More SSTV modes (PD, Scottie, Robot): **IN PROGRESS**, in the library and
   on the firmware's SSTV page, synthetic audio only.
2. PSK31/63/125: **IN PROGRESS**, in the library; PSK31/63 receive on a
   firmware page.
3. NAVTEX (SITOR-B): **IN PROGRESS**, in the library and on a firmware page.
4. POCSAG paging (for example DAPNET on 439.9875 MHz): **IN PROGRESS**, in
   the test build, radio check pending.
5. IL2P and FX.25 error correction on the packet and APRS stack: **IN
   PROGRESS**, in the library only.
6. A CW skimmer, every CW signal in the passband at once: **IN PROGRESS**, in
   the library only.
7. Olivia: **IN PROGRESS**, in the library only.
8. WEFAX (HF radiofax): **IN PROGRESS**, in the library only.
9. JT65 and JT9: **IN PROGRESS**, in the library only. MSK144 and FST4-60
   receive: apps of their own under the GPL,
   [ShackBox-MSK144](https://github.com/bwattendorf/ShackBox-MSK144) and
   [ShackBox-FST4](https://github.com/bwattendorf/ShackBox-FST4).
10. A 9600 baud path (then AIS and 9600 satellite telemetry), which needs
    DSP-side work first: **PLANNED**.

Not planned, for licence or hardware reasons: VARA transmit (closed), PACTOR II-IV, LoRa/Meshtastic, Meteor
LRPT.

**Other plans:**

- Emergency mode and the contest page (**IN PROGRESS**: in the test build,
  radio check pending) and Field Day (**IN PROGRESS**: its page comes in the
  next build; no shared log over Wi-Fi yet).
- POTA/SOTA phase 2: spots over Wi-Fi, once POTA and SOTA allow it.
  Scanner phase 2: trunk tracking.
- Japanese menus and card fonts (the translation table is in the firmware,
  see [firmware/docs/LANGUAGES.md](firmware/docs/LANGUAGES.md); no
  translation yet), and checks on a Japanese radio.
- Stock features back: D-STAR DR (simplex), CI-V, USB audio, voice
  memories and a GPS track logger are in the test build, radio check
  pending; D-STAR repeater duplex and Terminal/AP mode are still to come.
- DSB and ISB (independent sideband) transmit (receive is in the test
  build), and ISB receive in stereo (lower sideband in one ear, upper in
  the other), after SSB transmit, power
  control and the SWR cut-off are bench-checked.
- An FT8 A-B test: the stock firmware with WSJT-X over USB against
  ShackBox's own decoder, same band and time, counting decodes.
- The bench checks themselves: low power, dummy load, deviation and spectrum,
  band by band, then raising the power ceiling step by step.
- Screens for the logbook and the APRS map with baked street maps.
- A ready SD-card file set for release, with no Icom code in it.

## Known issues

- **Plug the USB cable in after switching the radio on.** If the USB cable
  is plugged into a radio that ShackBox has switched off, the next press of
  POWER can start Icom's stock firmware instead of ShackBox. If that
  happens: switch off, unplug the USB cable (and DC), and tap POWER again;
  see [docs/INSTALL.md](docs/INSTALL.md#power-down-fully-then-power-up-into-shackbox).
  A fix is being worked on.
- **Transmit band plans:** a radio gets the US plan only when ShackBox
  knows its destination code (so far one US radio's code is known). Every
  other export radio, in the US too, gets the **Narrowest** plan: only
  what the US, UK and EU plans all allow (for example 80 m is 3.500-3.540
  MHz and 2 m is 144-146 MHz). A Japanese radio keeps Japan's plan. A
  wider plan can be chosen only from the USB console, with Transmit OFF
  (`tx region us`, `uk`, `eu` or `jp`); SET > Function > TX Band Plan
  only moves to a narrower one. The choice is kept for the next start.
  Not yet checked on a radio. Whatever the plan, keep to your own licence
  (see [Transmit safety](#transmit-safety)).
- **Another FPGA design than the release's:** transmit is refused on it
  until you allow it, at every start.
- **Web PTT:** it has not been checked on a radio. Leave it OFF unless you are
  testing into a dummy load.
- **S-meter in FM on 2 m and 70 cm** read S9 or more on an empty
  channel. The calculation is corrected; until it is checked on a radio, use
  it to compare, not as a true signal level.
- **Start screen:** the main screen can show briefly before and after the
  start picture.
- **Two call fields:** SET > My Station's call (FT8, APRS, KEYER and
  others) and DV My Station's call are kept apart; set both.

Report anything else with the
[Beta bug report](https://github.com/bwattendorf/ShackBox/issues/new?template=beta-bug.yml)
form.

## Installing

There are three ways to make the card, all from your own copy of Icom's
`705E140.dat` (only the hook package, `705SDB40.dat`, is made from it, on
your own computer; no Icom file is ever shipped):

- **The web installer** (easiest): <https://shackbox.app/install/>. It
  works inside your browser (nothing is uploaded) and writes the card in
  Chrome or Edge, or gives you a zip.
- **The release zip** from
  [GitHub Releases](https://github.com/bwattendorf/ShackBox/releases):
  the card files, Open705's FPGA, `shackbox-setup.py` (which makes the hook
  package and lays out the card) and the guide. Check its SHA-256 against
  the one on <https://shackbox.app/#get>
  (`certutil -hashfile ShackBox-VERSION.zip SHA256` on Windows,
  `Get-FileHash` in PowerShell, `sha256sum` or `shasum -a 256` elsewhere);
  `SHA256SUMS.txt` inside lists every file.
- **On Windows**, the zip's launchers: `ShackBox-Setup.bat` (make the
  card), `ShackBox-Update.bat` (update over USB or Wi-Fi) and
  `ShackBox-EEPROM-Backup.bat` (back up the radio's EEPROMs; **the backup
  is private: never share it**). Each needs **Python 3.8 or newer** from
  [python.org](https://www.python.org/downloads/) and says so if it is
  missing; they need no admin rights and download nothing.
  `README-WINDOWS.txt` in the zip explains them. The same `.py` tools run
  on macOS and Linux.

Step by step: [docs/INSTALL.md](docs/INSTALL.md). It is beta: a card made
by the web site has started on one IC-705, one made by the `shackbox-setup`
program has not been tried yet, and the release blockers are listed there and in [docs/RELEASE_CHECKLIST.md](docs/RELEASE_CHECKLIST.md).

**Icom version 1.41.** Our own radio runs `705E140.dat` (version 1.40) with the
hook. `705E141.dat` (1.41, what Icom's site offers now) works on one European
radio (December 2026, a tester's report). It is still marked **untested**, and
`shackbox-setup` takes it only with `--untested` (the web installer has a
tick box for it). Its FPGA, DSP and Wi-Fi parts are the same as 1.40's.
Japanese radios (`705J140.dat`) are untested on a radio too.

ShackBox installs the way Open705 does (the hook and the stock updater are
Open705's). **Follow [docs/INSTALL.md](docs/INSTALL.md)**; in short:

1. **Back up first**: Icom's Save Setting, and a full chip backup if you
   can (docs/INSTALL.md, step 0). ShackBox copies your EEPROMs (the
   radio's calibration) to the card by itself at its first start.
2. **Make the card** with `shackbox-setup` or the
   [web installer](https://shackbox.app/install/), from your own copy of
   Icom's `705E140.dat`.
3. **Install the hook** with the radio's own updater: MENU > SET > SD Card >
   Firmware Update, choose `705SDB40.dat`. Use a full battery or a steady
   DC supply: a power cut during this update can leave a radio that only a
   flash programmer and your backup can bring back.
4. **Power down fully:** switch off, and unplug the USB cable and the DC
   supply (Icom's firmware never fully switches off while either is
   plugged in).
5. **Tap POWER:** ShackBox starts. If Icom's firmware starts instead, take
   the battery off for about 30 seconds and tap POWER again
   ([details](docs/INSTALL.md#power-down-fully-then-power-up-into-shackbox)).

**To use the stock firmware**, hold POWER for about half a second at
switch-on, or take the card out. To remove the hook completely, install
Icom's official package again with the radio's firmware updater.

## Updating

Once the hook is in, new versions go to the card without taking it out,
using Open705's `tools/ic705_update.py` (on Windows, `ShackBox-Update.bat`
runs it). Over the USB cable it needs the Python package `pyserial`; if that
is missing, the tool says so and shows the command that installs it. Over
Wi-Fi it needs no package:

- **Over USB.** With ShackBox running and the USB cable in,
  `python3 tools/ic705_update.py BOOT.BIN APP.BIN DSPPROG.BIN --restart`
  sends the files and restarts ShackBox with them. The same tool takes
  screenshots (`--shot`) and runs console commands (`--cmd`).
- **Over Wi-Fi.** With the radio on your network, the same tool talks to the
  radio's command line on TCP port 7050:
  `python3 tools/ic705_update.py --host <radio address> APP.BIN --restart --password PW`
  (PW: the `CONSOLE_PASSWORD=` in `WIFI.TXT`). It is required: with none set, port 7050 and
  the radio's web page are closed, so that nobody else on the network can
  see or drive the radio.
- **With a card reader.** Copy the files to `\IC-705\`, put the card back,
  then power down fully (USB and DC unplugged) and tap POWER.

If the radio shows Icom's firmware after an update, power down fully and
tap POWER ([details](docs/INSTALL.md#power-down-fully-then-power-up-into-shackbox)).

A file reaches the card only if its CRC is right, and `BOOT.BIN` and
`APP.BIN` only with a valid header.

### If it crashes or hangs

1. **Remove all power:** USB, DC and the battery, for about 30 seconds.
2. **Save the evidence first:** copy `\IC-705\LOG.TXT` (and `LOG1.TXT` to
   `LOG3.TXT`) off the card; they keep what led up to the crash.
3. Put everything back and **tap POWER**. If ShackBox still will not
   start, hold POWER 0.5 s to check the radio under Icom's firmware, then
   reseat the card and check its files against the release.
4. Report it with the
   [Beta bug report](https://github.com/bwattendorf/ShackBox/issues/new?template=beta-bug.yml)
   form. Read the log first and remove anything private (it can hold your
   Wi-Fi network name and IP addresses); never attach `WIFI.TXT`, EEPROM
   files or a settings backup.

The full steps, with settings recovery and going back to stock for good:
[docs/INSTALL.md](docs/INSTALL.md#recovering-from-a-crash-or-hang).

**A large `APP.BIN`** (over 1.5 MB, as beta.2's is) is refused by builds up
to beta.2, after the smaller files were already sent: copy such a build with
a card reader. The newer test build streams a large `BOOT.BIN` or `APP.BIN`
to the card, checks it as it arrives and puts it in place only if every
check passes, and the tool checks every file's size before it sends any.
That is host-tested (a power cut at every write, simulated), **not yet
tried on a radio**.

## Building from source

### The library (top level)

The Rust toolchain is pinned in `rust-toolchain.toml` (Rust 1.97.0 with the
`armv7a-none-eabihf` target); `rustup` picks it up.

```sh
cargo test --workspace --release                                   # all host tests
cargo clippy --workspace --all-targets --release -- -D warnings    # lints
cargo build --release -p shackbox-ffi --target armv7a-none-eabihf  # the radio library
```

The static library is then at
`target/armv7a-none-eabihf/release/libshackbox_modes.a`, and its C headers in
`crates/shackbox-ffi/include/` (`shackbox_*.h`). How the firmware links it,
and the float-ABI rule (no float or double by value across the C interface;
the `abi_guard` test enforces it), are in
[docs/INTEGRATION.md](docs/INTEGRATION.md).

### The firmware

The firmware is in [`firmware/`](firmware/) and builds with Open705's `build.py`, which fetches and checks its
pinned toolchains on the first run (Arm GNU toolchain 9-2020-q2, FreeRTOS,
LVGL and va3bpf's SHARC toolchain). On Windows it runs inside WSL:

```sh
cd firmware
python3 build.py           # results in build/card/IC-705/
python3 build.py --test    # also runs the host tests
```

The firmware's Makefile links `libshackbox_modes.a` from the path in
`SBX_MODES_LIB` (by default `~/shackbox-modes/target/armv7a-none-eabihf/release/`);
the headers it uses are copied into `firmware/src/include/`. Build the
library first, from the commit the firmware build was tested with: the
beta.2 test build was built against a fixed master commit (`0d47b04`),
not the newest master, whose added crates take about 26 KB more RAM. See
[docs/INTEGRATION.md](docs/INTEGRATION.md).
[docs/RENAME.md](docs/RENAME.md) maps the library's old names
(`libopen705_modes.a`, `o705_`) to the new.

### Making your own app

An app is one file on the SD card, started from the radio's menu.
[docs/MAKE_AN_APP.md](docs/MAKE_AN_APP.md) has the steps with the ShackBox SDK
(one zip, receive only, no source tree needed) and a prompt you can give
Claude. `tools/make_sdk.py` makes the zip. For an app inside this source tree,
[docs/APP_SPEC.md](docs/APP_SPEC.md) has the integration spec. The SDK is
PC-tested; its radio check is pending.

## Testing

- **Library:** `cargo test --workspace --release`. Slower or data-dependent
  tests (noise sweeps, real recordings used in place, never copied into the
  repository) are `#[ignore]`d; the crate docs give their commands. The C
  interface is tested against Open705's real `modes.h` with
  `make -C crates/shackbox-ffi/c test OPEN705=/path/to/firmware`, and the map
  page's reader with `node web/test/o7map.test.js`.
- **Firmware:** `python3 build.py --test` (or `make -C src test`) runs the
  host tests: the same C files built for the PC with the hardware replaced by
  stubs. Open705's emulator test runner (`tools/emu_test.py`) runs the built
  programs on an emulated radio.
- **On the radio:** the nightly UI test described under
  [Tools and testing](#tools-and-testing).
- **Transmit:** not yet. The bench checks come first.

## Safety and the rules

- **Transmit is OFF until you turn it on.** SET > Function > Transmit then
  stays as you left it; what keys by itself or from away must be started by
  hand after each power-on. If others can reach the radio, turn Transmit
  OFF when you leave it. Max TX Power starts at 100 % (full
  power) on a new install.
- **Transmit only after the bench checks.** Not every new transmit feature
  has been checked on the bench yet. Before any transmit test: 1 % power,
  a dummy load, and deviation and spectrum measured on test equipment
  (attenuated, so its front end is not overloaded). Never transmit
  unattended.
- **VA3BPF's original FPGA** (the spare, `FPGA\VA3BPF.BIN`) has a known
  transmit sideband fault (the opposite sideband 14–34 dB down on SSB and
  data). Transmit on it stays refused. ShackBox's own, the default, has the fix.
- **You are the control operator.** The licence, the band, the power and
  what goes out on the air are your responsibility, under your country's
  rules. The transmit guard's band plan is a programmer's reading of the US
  rules, not legal advice, and it knows nothing of your licence class or of
  the sub-bands by emission type.
- **Automatic control (US Part 97).** A BBS or digipeater that answers
  unattended runs under automatic control (47 CFR 97.221). That is allowed
  for data on 6 m and shorter bands and only in certain HF segments. The
  BBS and digipeater are band-locked to 50.1–54, 144.1–148, 222–225, 430–450
  and 902–928 MHz by default; the HF automatic-control segments are off
  until you load them on purpose. They send station ID. See
  [docs/PART97.md](docs/PART97.md) (a reading of the rule text, not legal
  advice).
- **ACARS (airband) receive** is not legal everywhere: allowed in the US, an
  offence in the UK (WTA 2006 s.48), not permitted in Germany, and in Japan
  what is heard may not be divulged or used. See
  [ACARS receive](#acars-receive).
- **DTMF home automation** receives only, but your handheld sends the digits
  in the clear; identify as your licence requires and never use it for
  anything that must be secure.
- **Use at your own risk.** This is experimental firmware for a radio you
  own. Back up the radio before installing.

## Support

ShackBox is free and stays free. If it is useful to you, a donation on
[Buy Me a Coffee](https://buymeacoffee.com/bwattendorf) helps pay for the
next radio to bring ShackBox to and for the test gear on the bench.
Donations do not unlock features or priority support.

## Licences and credits

- **ShackBox** (this library and ShackBox's changes to the firmware): MIT.
  See [LICENSE](LICENSE).
- **Open705** by va3bpf: MIT. ShackBox's firmware is a fork of Open705 and
  keeps its copyright, `LICENSE` and `NOTICE.md`. The release's
  `FPGATEST.BIN` is Open705's FPGA design (v0.3.0, commit 5c13e93, MIT,
  "Copyright (c) 2026 The Open705 authors"), unchanged and pinned by
  SHA-256; see [firmware/THIRD_PARTY_NOTICES.txt](firmware/THIRD_PARTY_NOTICES.txt)
  and [docs/PROVENANCE.md](docs/PROVENANCE.md). Some of the digital-voice
  code Open705 carries (ported from OpenDMR, and vocoder parts based on
  mbelib and DSD) has its own licence in each file's header; check those
  headers before any commercial use, as at least one of them restricts it.
- **Fonts:** Atkinson Hyperlegible (Braille Institute of America) and Saira
  (The Saira Project Authors), both SIL Open Font License 1.1, as used by
  Open705.
- **World map:** made with Natural Earth (public domain).
- **Zork I, II and III:** by Infocom, released by Microsoft under the MIT
  licence (2025). The names are trademarks of their owner, who has no part in
  ShackBox. The player is our own.
- **FT8 LDPC tables:** generated from kgoba's ft8_lib (MIT).
- **ARDOP:** written from the public ARDOP specification, with ardopcf (MIT)
  as a reference; its notice is kept with the crate.
- **VARA monitor:** a Rust port of the method in whatthebaud's vara-by-ear
  (MIT).
- **Maps** baked from OpenStreetMap data are ODbL and must be shown with
  "(c) OpenStreetMap contributors". No OpenStreetMap data is in this
  repository.
- **Contributors:**
  - [datosg](https://github.com/datosg) tests on a radio, reports and fixes;
    D-STAR picture receiving and the weather fix outside the US are theirs.
  - [KQ9I](https://github.com/jimdawdy-hub) (James Dawdy) shares
    [Codeplugger](https://github.com/jimdawdy-hub/codeplugger) under the MIT
    licence: the Baofeng DM-32UV's file format and the layouts of repeater
    directories, for the code plug builder (rc.3).
  - N6MUD (Craig) shares a 10-band transmit
    equalizer under MIT
    ([705-ESSB-DSP](https://github.com/n6mud/705-ESSB-DSP)), the source of
    the N6MUD profile on the TX EQ page (rc.3, OFF until you turn it on).
  - Scott Price VE3SCP reported the band scope drawing signals too low, and
    tests rc.2 and the satellite page on the radio.
  - G7MEI (Peter) reported the weather page failing in the UK and the dark
    charging light.
  - EA5SW (Jose) gave the transverter list's idea and its file format, from
    their QO-100 app (rc.3).
- **No GPL code** is used or copied: the modes are written from published
  specifications, not from Dire Wolf, fldigi, WSJT-X, JS8Call, slowrx or other
  GPL programs. **No Icom code** is included.
- Every outside fixture, constant and data source is listed with its source
  and licence in [docs/PROVENANCE.md](docs/PROVENANCE.md). The firmware's
  licence inventory is [firmware/docs/LICENSES.md](firmware/docs/LICENSES.md).
