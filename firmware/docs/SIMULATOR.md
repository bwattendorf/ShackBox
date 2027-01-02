# The screen simulator

The radio's screen on the PC: the real UI code (`src/ui`, the pages in
`src/app`, `menu_ui.c`, `radio_ui.c`, the layout in `src/ui/layout`), the
same LVGL 9.2.2, fonts and theme, drawn at 480 x 272 in RGB565 as on the
IC-705. It is for UI work: change the code, run a script, look at the
PNGs, and move to the radio once it looks right.

Two ways to use it:

- **Scripts** (the main use): a list of inputs in the radio console's own
  words (`ui key MENU`, `ui touch 287 247`, `ui dial MAIN 4`), waits and
  screenshots. A tour of twelve screens, 32 s of FT8 included, takes about a
  second.
- **A window** (with SDL2): the mouse is the touch panel, the wheel the
  MAIN dial, the keyboard the radio's keys.

## Build

On Linux (on Windows: in WSL), with the host tests' packages
(`build-essential git`, and `dosfstools mtools` for the card):

    make -C src sim                 # or: python3 build.py --sim

That makes `src/build/sim/shackbox-sim`. No ARM or SHARC compiler is
needed; LVGL is fetched into `src/third_party/` as for the firmware.

The window needs SDL2 (zlib licence): `apt install libsdl2-dev`, then
`make -C src sim` again. Without it the simulator builds and runs scripts
all the same (`SDL=0` leaves it out even when it is there).

`make -C src sim SAN=1` builds it with AddressSanitizer and UBSan into
`src/build/sim-san/shackbox-sim` (for `tools/test_sim_all_pages.py
--san`, below): each memory error or undefined behaviour is reported on
stderr with its source line.

## Run

    src/build/sim/shackbox-sim sim/scripts/tour.txt     # PNGs into sim/out/
    src/build/sim/shackbox-sim -w                        # the window
    src/build/sim/shackbox-sim -w -s 3 setup.txt         # a script, then the window, 3x

| option | |
|---|---|
| `-o DIR` | where `shot` writes (default `sim/out/`) |
| `-c DIR` | the SD card's files (default `sim/card/`, below) |
| `-w` | the window, after the scripts |
| `-s N` | the window N times the screen's size (default 2) |
| `-v` | the radio's log and the console's answers on stderr |
| `-l` | the card's `LANG.TXT` chosen, as SET > Display > Language does |

The exit status is 0, or 1 if a script line was not understood (the line is
named) or a shot could not be written.

`sim/scripts/tour.txt` goes through the main screen, MENU and its folders
(DV's two pages, DIGITAL), FT8, DMM (and back to TOOLS, the folder it was
opened from), CLOCK, SET, SET > Display and SET > Time Set.
`sim/scripts/menu_back.txt` (with `tools/test_sim_menu_back.py`) goes
through the way back: docs/MENUS.md, "Back".

`sim/scripts/scanner.txt` works SCAN > SCANNER (docs/SCANNER.md):
`sim/card/SHACKBOX/CONFIG/SCANNER.CSV` (made-up channels, one bad line) read and
scanned, a signal received and logged, a P25 call with its IDs, one
flagged encrypted and skipped, a group turned off, a lockout, the chip on
the main screen and any key stopping it.

`sim/scripts/chirp.txt` works MENU > RADIO > MEMORY's CHIRP panel: IMPORT of
`sim/card/SHACKBOX/CONFIG/CHIRP.CSV` through sim/fake_chirp.c (the CHIRP
library's stand-in): its confirm (counts, refused rows and receive-only
channels by line), the import (MEMORY.OLD and MEMEXT.OLD first), then
EXPORT, which asks before it replaces the file (docs/CHIRP.md).
`MEMORY.CSV` and `CHIRP.CSV` are in `sim/card/SHACKBOX/CONFIG/` because
the simulator's `\IC-705\` (a FAT32 image of 512-byte clusters, one
cluster a folder) has no room for another entry.

`sim/scripts/filters.txt` works the FILTER popup (presets, SHAPE), the
PBT dial and the filter chip in USB, AM and FM; `python3
tools/test_sim_filters.py` runs it and checks the console's `filter`
lines after each step (the simulator built first).

`python3 tools/test_sim_link.py` builds the simulator and fails on every
symbol the app's files use that has no stand-in in `sim/` (an undefined
reference): a console command or page that reads a new driver's state
needs one in `sim/fake_*.c`. int16.3's `coldstart` left it unbuildable
(2026-12-19); its stand-ins are in `sim/fake_radio.c`, with
`drivers/flash_wait.c` itself, and `coldstart` runs in a script.

`sim/scripts/themes.txt` steps SET > Display > Theme through the
built-in themes (docs/THEMES.md), each shot on the page and the main
screen (Night's with the PTT pressed), then the card's example theme
`sim/card/IC-705/SUNSET.THM` (its bad line reported), the editor (a
channel down, the role stepped on, SAVE) and back to Classic.

`sim/scripts/emergency.txt` opens MENU > FIELD > EMERGENCY: its confirm
screen, the made-up nets of `sim/card/IC-705/EMNETS.CSV`, a net tuned, a
check-in logged, the radio given back 7.074 USB; then the Emergency Key set
to CALL x5 and five quick CALL presses (docs/EMERGENCY_MODE.md).
`sim/scripts/tiles.txt` shoots the main screen, MENU > DIGITAL and the
DV pages (the main screen in DV, CS, HOTSPOT) in Classic, then picks the
card's `TILES.THM` (docs/THEMES.md "Tiles") and shoots them again, then
goes back to Classic. `python3 tools/test_sim_theme_style.py` checks the
tile style: Classic unchanged, bad style lines draw as Classic.

`sim/scripts/scout.txt` runs MENU > MAPS > SCOUT for five minutes of
the radio's time and shoots the page, the CLOCK map with the scan's
squares, and the radio given back its frequency after STOP. On FT8's dials
other than 20 m the made-up FT8 decoder hears a different few of its
canned decodes on each band (`src/sim/fake_modes.c`), so the bands differ.

`sim/scripts/presets.txt` opens MENU > RADIO > PRESETS with the card's
made-up `sim/card/SHACKBOX/CONFIG/PRESETS.TXT` (one line refused for its
`tx=` key), picks a preset with MULTI and touches the first, which tunes
and opens POTA (docs/PRESETS.md), on the stand-in library
`src/sim/fake_presets.c`.

`sim/scripts/app_weather.txt` runs WEATHER.BIN (`WEATHER-sim`) with the
card's `sim/card/SHACKBOX/CONFIG/WEATHER.BIN` (a record only the stand-in
`src/sim/fake_weather.c` reads: made-up place, forecast and alert) and
switches the units to metric (docs/WEATHER.md). Nothing is fetched.

`python3 tools/test_sim_station.py [OUTDIR]` opens the station page
(docs/LOOKUPS.md) from each page that has callsigns and goes back with EXIT, on
a card of made-up people it makes itself (`tools/sim_station_card.py`). `stn
page` in a script prints the page on show; in a card app's simulator `stn CALL`
opens it. Nothing is fetched.

`python3 tools/test_sim_call_alert.py [OUTDIR]` runs
`sim/scripts/call_alert.txt` (docs/CALL_ALERT.md): made-up calls to a
made-up station in each digital voice mode, a talk group, a reflector's
room, the note over a page opened later and not while sending, the list, a
caller's station page, NO BEEP and OFF.

`python3 tools/test_sim_logsend.py [--ja LANG.FNT] [OUTDIR]` walks LOG
SEND's certificate screens with a card in: the list empty, part filled and
full, DETAILS, REMOVE, and a made-up certificate loaded touch by touch to
DONE; each picture goes through `fit text`.

`sim/scripts/app_winlink.txt` runs WINLINK.BIN (`WINLINK-sim`: the inbox, the
outbox, a new message and its keyboard), `app_wlgw.txt` WLGW.BIN (the list's
lines and SETUP) and `app_ardop.txt` ARDOP.BIN, with the stand-in libraries
(`src/sim/fake_winlink.c`, `fake_modes.c`: sessions never log in, no gateway
list is read, no station answers); nothing keys
(docs/WINLINK.md).

## Card apps

A page that is a card app now (`src/apps/pages.mk`, docs/APP_PLATFORM.md)
has a simulator of its own, `src/build/sim/NAVTEX-sim`: the app's sources
and the kit's page over the same made-up radio, card and decoders, on one
thread. `-f HZ MODE` is where ShackBox had the radio, `-a KEY=VALUE` an
argument; the other options and the script lines are ShackBox's simulator's
(`ui`, `wait`, `shot`, `fit`, `utc`, `pos`, `gps`, `radio`, `scope`,
`audio`, `echo`) and the app's own console commands. EXIT prints what the
app hands back. `-a view=setup` starts an app on its settings, as a row of
SET > App Settings does (docs/MENUS.md).

ShackBox's own simulator has no BOOT.BIN to start an app with: a card app's
page says so and stays. Before that it prints what the app was handed, a
line each: `app FILE asked`, `app FILE back to PAGE` (where EXIT in the
app comes back to, as `ui page` names it) and `app FILE argument KEY=VALUE`
for each argument. For a file that passes the checks, the card (`-c`)
needs `IC-705\BOOT.BIN` and a whole app file, as `tools/mkboot.py --app`
makes one (`tools/test_sim_menu_back.py` does).

    src/build/sim/NAVTEX-sim -f 517000 USB -o OUT sim/scripts/app_navtex.txt
    python3 tools/test_sim_apps.py [--san] [--out DIR] [--only NAME]

`tools/test_sim_apps.py` opens every page app as the next section's test
opens ShackBox's pages, checks its layout and its EXIT, and runs its script.

## Every page

    python3 tools/test_sim_all_pages.py [--out DIR] [--settle MS] [--only NAME]
    python3 tools/test_sim_all_pages.py --san      # with make -C src sim SAN=1 first

opens every page the radio's `ui open` knows (83 names on 2026-12-21:
every page of `enum page`, the aliases `DV A-RPLY`, `DV GW`, `WL GW`
and `DIGITAL`, and a folder's second page, `MENU DV 2`; the count has
grown since). The list is the radio's own: the script line
`nav` prints, from `app/menu_nav.c`, each name `ui open` takes, the page
it opens and where EXIT goes from it, then every page there is; the test
keeps no list of its own, and fails on a page no name opens.

For each name, in a simulator of its own (a cold start): `ui open NAME`,
5 s of the radio's time, `ui page` must name the page and the shot
(`NAME_1.png`) must not be blank; the same again (`NAME_2.png`); EXIT must
go where `menu_nav_back` says, and EXIT again reaches the radio's screen
within 8; the simulator must end with status 0 (a crash or a refused
script line fails). Then every name in one simulator, one after the other
(a warm run), each opened, checked and left with EXIT. Then each page
with views of its own (`VIEWS` in the script; so far MORSE's GEN, ECHO,
KOCH, GAME, BOOK and SET tabs, each reached by its touches and run a
little, BOOK playing the card's made-up `SAMPLE.TXT`): `ui page` must stay
the page, each view's shot (`NAME-VIEW.png`, also on the contact sheet)
must not be blank, and EXIT must reach the radio's screen.

**Blank**: below the title bar (y 45..271), fewer than 1500 pixels differ
from that area's commonest colour, or fewer than 8 colours. A page drawn
as its frame alone has 0 such pixels; its frame and return key alone 1196
(measured by taking APPS's other keys out, not kept); the sparsest real
page (APPS, no apps on the card) 9196.

`--san` runs the same on the ASan/UBSan build and counts each report as a
failed check, named with the page it came on (`docs/cloud/sim-all-pages.md`
lists what it finds). The shots, a contact sheet (`sheet.png`, half size)
and each run's script and stderr stay in `--out` (default a temporary
folder). It takes about 30 s (45 s with `--san`).

## Deep UI regression

`tools/test_sim_ui_deep.py` goes deeper for a release candidate, on the same
page list: on every page it fires every hardware key, each dial both ways and
a grid of touches, then `fit` and EXIT from every depth (`--part inputs`);
every page in each built-in theme with `fit` (`--part fit`); a page set under
the states a script can set (no card, no GPS, receiving, a long call sign,
extreme dials; `--part states`); seeded random walks under the sanitiser build
(`--part walk --san`); and an HTML old/new/difference report against an
approved baseline (`--part report`). `--part all` runs the first four. It
prints the pages, inputs and states covered and lists what it could not cover
(Japanese layout, settings across a restart, real touch sizes, and more are
radio steps). See docs/cloud/b4-ui-deep.md.

## Scripts

One command a line; `#` starts a comment. The radio's time only moves on
with `wait` (and a little with each input): a script gives the same
pictures every time.

| line | |
|---|---|
| `ui key NAME [MS]` | a key pressed and let go, held MS ms of the radio's time: `MENU`, `FUNCTION`, `M.SCOPE`, `QUICK`, `EXIT`, `AUTO_TUNE`, `XFC`, `SPEECH`, `VOX`, `CALL`, `RIT/dTX`, `MPAD`, `SCAN`, `TWIN_PBT_push`, `MULTI_push`, `AF/RF-SQL_push`, `MIC_UP`, `MIC_DN`, `MIC_V/M`, `MIC_4th_level` (`_` for a space, case ignored) |
| `ui touch X Y [MS]` | a touch at X, Y (0..479, 0..271); held MS ms of the radio's time |
| `ui dial NAME N` | `MAIN`, `PBT`, `AF` or `MULTI` turned N counts (minus: anticlockwise); a detent is 4 counts, a list moves a row a detent |
| `ui open NAME` | the page called NAME opened, as its tile's touch would (`ui open KEYER`, `ui open MENU FIELD`, `ui open RPT_DIR`; docs/MENUS.md); the scripts open the modes' pages this way, so a page moved to another tile leaves them as they are |
| `ui main`, `ui demo`, `ui nodemo`, `ui history`, `ui reload [NAME]`, `ui default`, `ui warn` | as on the radio's console (`ui demo`: made-up scope lines) |
| `call ...`, `ft8 ...` and the rest of `app/ui_cmd.c`'s table | as on the console; their answers with `-v` |
| `wait MS` | the radio runs MS ms |
| `shot NAME.png` | the screen as a PNG, into the output folder (or an absolute path) |
| `utc YYYY-MM-DD HH:MM:SS` | the GPS's UTC time now (default 2026-12-16 14:46:55 at start) |
| `pos LAT LON` | the GPS's position, degrees (default 41.714 -72.727, FN31pr) |
| `radio HZ [MODE]` | tune, as a band key would: `LSB USB CW CW-R RTTY AM FM WFM DV DMR YSF P25 M17 NXDN48 NXDN96` |
| `scope KHZ [FIX\|CENTER]` | the band scope's span (kHz across) and mode |
| `audio FILE` | the receive audio from FILE (raw 16-bit little-endian mono at 16 kHz, the feed's rate) instead of the made-up audio, while a page has the feed on, until the file ends; `audio off` stops it |
| `detect CODE HZ [SHIFT]` | what the made-up mode detector answers for each six seconds it runs (SET > Function > Mode Labels on Scope): `include/shackbox_detect.h`'s code (2 CW, 3 RTTY, 4 AFSK, 5 Hell, 6 FT8, 8 PSK31, 9 WSPR, 10 PSK63, 11 SSTV; 0 noise; -1 none), the signal's audio Hz (the lower tone), RTTY's shift. The real detector is not in the simulator: it does not look at the audio |
| `sub E\|J\|none` | the sub-CPU's region letter (and the EEPROM tag's), before 1 s (first in a script): `J` a Japanese radio, `none` it never reports (transmit held, app/radio_region.h); `E` by default |
| `fox LAT LON`, `fox off` | a hidden transmitter at LAT LON (degrees) on the frequency tuned now (within 5 kHz), for MENU > FIELD > FOX: the S-meter and the scope from the GPS's distance to it (S9+40 at 10 m, 20 dB less a decade, +-3 dB; 20 dB less with ATT, and the RF gain's cut) |
| `busy HZ [HZ ...]`, `busy none`, `busy all` | the squelch open only on those frequencies (Hz, as tuned), on none, or everywhere (the default: the made-up radio's squelch is always open) |
| `heard MODE FROM TO [net]`, `heard dstar FROM TO msg TEXT` | a call not to us, in `dstar`, `dmr`, `ysf`, `p25`, `nxdn` or `m17`; the one before it ends and goes to the RX HISTORY (`callme off` ends the last): the DV dashboard |
| `callme MODE FROM [crypt] [net]`, `callme off` | the radio's own call and IDs set to made-up ones, and a call to them in `dstar`, `dmr`, `ysf`, `p25`, `nxdn` or `m17` from FROM (a call sign, or an ID in DMR, P25 and NXDN): the call alert |
| `dvcall SRC DST [group] [crypt]`, `dvcall off` | a digital call (P25) being received while the radio is in a digital mode with its squelch open: its IDs, to a talkgroup, flagged encrypted; for SCAN > SCANNER and the call display |
| `gps off`, `gps on` | the GPS switched off (no fix, no time) and on again |
| `time set YYYY-MM-DD HH:MM:SS.mmm`, `time use MS`, `time clear`, `time` | the console's `time` (rtos/ontime.h): a PC's time given as `tools/ic705_update.py --time` gives it over the USB cable, for what must be on time when the GPS has none (`gps off` first): `set` holds it, `use` with the round trip in ms puts it to use; its answers with `-v`. A time from 2025 on is taken here |
| `ntp YYYY-MM-DD HH:MM:SS.mmm ERR`, `ntp why N` | a time server's answer, right to ERR ms (SET > Time Set > NTP Function; there is no network here), or how the last question ended (`QSO_NTP_WHY_*`, app/qso_ntp.h): `sim/scripts/net_time.txt`, `tools/test_sim_net_time.py` |
| `clockchip ok [SECONDS]`, `clockchip lost`, `clockchip gone` | the clock chip keeps UTC + SECONDS (0), has lost its time, or does not answer |
| `card out`, `card in`, `card writefail`, `card readfail`, `card ok` | an SD-card fault, to see that an app gives a plain message and never hangs or crashes (`tools/test_sim_card_faults.py`): `out` the card pulled (every read and write then fails), `in` a good card back, `writefail` a full, write-protected or dying card (writes fail), `readfail` a card gone bad (reads fail), `ok` the faults cleared. With no card at all from boot, start the simulator with `-c none`. The faults are the host card's own failure hooks (`tests/host/host.c`); no firmware behaviour is faked |
| `ptt` | the microphone's PTT pressed (PTT Lock off): tx_guard answers as on the radio, and its note shows (with SET > Function > Transmit OFF: "transmit is off"); nothing transmits |
| `sending on`, `sending off`, `sending 146160000` | (a number: transmitting there, as with DUP-) the pages see the radio transmitting (`radio_tx.on`), or no more: what a page does then; nothing transmits. Card apps too |
| `echo TEXT` | TEXT on stdout |
| `fit` | the page opened last and the popups checked for a key partly off the screen, a text covered by a box drawn over it, or two texts printed over each other (`src/sim/fit.c`): each fault a `fit: ...` line, then `fit: N faults`; `sim/scripts/fit_pages.txt` and `python3 tools/test_sim_fit.py` run it on pages found faulty on the radio |
| `fit text` | the same, and every text on the screen that its box cuts off (`sim_fit_text`): `fit: cut off ...` |
| `texts` | what the screen says now, for a test to read: every visible text of the page opened last and of the popups, a line each, `text: "..."`; one that its box or the screen cuts off (as `fit text` finds it) is `text cut off: "..."`; then `texts: N` (`tools/test_sim_pc_time.py`) |
| `cptexts [SHOT]` | every message of the CODE PLUG page, at its longest, in the main screen's box and on the page, each checked with `fit text`, and shot (`src/sim/cp_texts.c`, `sim/scripts/cp_channel.txt`, `tools/test_sim_fit.py`) |
| `cpch N` | a made-up code plug channel picked, as a touch on it in the list (docs/CODEPLUG.md): 1 a repeater, 2 receive only, 3 with a transmit rule; tuning leaves it |
| `dvraw FILE FROM TO` | a call MENU > DV > PICTURE kept raw (RAWnnnnn.BIN; `src/tests/data/dvpic/id52_25.dvraw`) heard again, from FROM to TO per cent of it (`sim/scripts/picture.txt`) |
| `dvpic on`, `dvpic off` | MENU > DV > PICTURE's SEND with a made-up callsign and a stand-in for the transmitter that throws its frames away, 50 a second (`src/sim/fake_pic_send.c`: tx_guard is not asked; `off`, the default, is refused as on the radio) (`sim/scripts/picture_send.txt`, `tools/test_sim_picture.py`) |
| `drag X0 Y0 X1 Y1` | a finger drawn over the screen from one place to the other |
| `tuner NAME` | MENU > TOOLS > TUNER in a state, reached by its real sequence on made-up readings: `idle`, `asked`, `waiting`, `working`, `settled`, `done`, `good`, `poor`, `nopower`, `nostart`, `long`, `stopped`, `moved`, `cut`, `stuck`, `txoff`, `band`, `weak`, `nocarrier`; nothing transmits (`sim/scripts/tuner.txt`) |
| `tuner ptt SWR MW`, `tuner ptt off` | the same page with the operator's own carrier, made up and held: each line one more reading of SWR (x 10; under 10: none) at MW milliwatts forward; `off` lets go. Nothing transmits |
| `card gone`, `card back` | the card taken out, and in again (every write fails between) |
| `nav` | on stderr, from `app/menu_nav.c`: a `nav name NAME\|PAGE\|BACK` line for each name `ui open` takes (the page it opens, where EXIT goes from it), then a `nav page PAGE` line for each page; for `tools/test_sim_all_pages.py` |
| `appback FILE PAGE` | the screen as the radio starts once card app FILE has ended, started from PAGE (a `ui open` name): `app/main.c`'s way back (`menu_ui_back_from_app`): a folder on the page of tiles with the app's tile, SET > App Settings on the app's row (`appback DXC.BIN APP SETTINGS`; `sim/scripts/menu_back.txt`) |
| `dprs CALL LINE` | a D-STAR GPS line heard from CALL (its header's MY call; `-` none), as the slow data would bring it: through the same parser and checks (`modes/dprs.c`, the CRC included) into the CLOCK page's map; LINE without spaces, e.g. `$$CRCCE3E,AE5PL-T>API282,DSTAR*:!3302.39N/09644.66W>/` |
| `dvheard CALL` | a D-STAR call from CALL ended, into the RX HISTORY (so the CLOCK page places it by its prefix); one a second of the radio's time |

To find where to touch: take a shot and read the pixel position off it
(the screen is 1:1). The pages keep stock's layout, so the same places work
from run to run.

## The window

| key | the radio's |
|---|---|
| mouse | touch (press, drag, let go) |
| wheel / Shift+wheel | MAIN / MULTI dial |
| Up, Down | MAIN dial, a detent |
| Left, Right | MULTI dial |
| PgUp, PgDn | AF dial |
| Home, End | TWIN PBT dial |
| M, F, Q, S | MENU, FUNCTION, QUICK, M.SCOPE |
| Esc or Backspace | EXIT |
| Enter | MULTI push |
| C, R, P, N | CALL, RIT/dTX, MPAD, SCAN |
| A, X, V, K | AUTO TUNE, XFC, VOX, SPEECH |
| T, G | TWIN PBT push, AF/RF-SQL push |
| F12 | a shot, `window_001.png` ... into the output folder |

The window keeps the radio's time to the wall clock.

## What is real and what is made up

Real (the radio's own code, built with the PC's gcc): everything that
draws, every page and popup, the layout file, the settings
(`rtos/settings.c`), the card's files (`fs/fat.c` on a card image), the
receive modules' tasks (FT8, WSPR, APRS, CW, RTTY ...), the FT8 slot
timing, the world map and its sun, the touch queue (`gui/lv_port.c`).

Made up (`src/sim/`):

| | file |
|---|---|
| FreeRTOS: one thread, the tasks as coroutines, run to their next wait; the heap counted (576 kB, as on the radio) | `sim_rtos.c`, `include/` |
| the radio (`drivers/radio.c`): requests done at once, no DSP; the band scope's noise and stations at fixed frequencies (`stations[]`), the S-meter from them | `fake_radio.c` |
| the GPS (a 3D fix, 9 satellites, the time from `utc`), the sub-CPU (an E radio, see `sub`), Bluetooth on, Wi-Fi off (a scan finds three made-up networks), USB connected, 7.8 V, the backlight | `fake_hw.c` |
| the decoders (shackbox-modes): FT8 / FT4 decodes each slot (`ft8_heard[]`), WSPR spots (`wspr_heard[]`), APRS stations about the GPS's position (`aprs_heard[]`), CW and RTTY text; the mode detector's answer from the script's `detect`; the receive audio is noise with the FT8 stations' tones, for the waterfalls | `fake_modes.c` |
| the card: `sim/card/` copied onto a FAT32 image in memory at each start | `sim_main.c` |

The callsigns in the canned data are made up, apart from W1AW.

### Adding canned data

- **Files on the card**: put them in `sim/card/IC-705/` (the card's
  `\IC-705\`; it is full: new ones go in `sim/card/SHACKBOX/...`):
  `SHACKBOX/CONFIG/MEMORY.CSV` is there as an example, and made-up
  `REPEATER.CSV` (RPT DIR), `RPT.CSV` (DV MEMORY) and `HOME.CSV` (HOME,
  an address in a documentation range; nothing is sent); `MPAD.CSV`,
  `DTMF.CSV`, `HOME.CSV`, `LAYOUT.JSN`, `SPLASH.BMP` and a radio's
  `SETTINGS.BIN` work the same way. The card is made fresh at every start;
  what the simulator writes to it is not kept.
- **What the decoders hear**: the tables at the top of each section of
  `src/sim/fake_modes.c`.
- **What the scope shows**: `stations[]` in `src/sim/fake_radio.c`.
- **GPS, Bluetooth, Wi-Fi, battery**: `src/sim/fake_hw.c`.

## Limits

- Nothing transmits; TX meters, SWR and the PA protection stay idle.
- No DSP: no audio out, the S-meter and scope are the made-up ones above;
  RDS, digital voice calls, D-STAR, the hotspot and network clients have
  nothing coming in (they say so on their pages).
- Hellschreiber shows a made-up station's text (a stand-in receiver in
  `src/sim/fake_modes.c`, not the real one); BBS has no connections.
  SSTV receives nothing from the made-up audio, but its PD, Scottie and
  Robot modes (our own receiver, `app/sstv_pd.c`) decode a recording
  played with `audio FILE`; Martin M1/M2 (shackbox-modes) do not, as the
  simulator has a stand-in for that library.
- Wi-Fi never connects; the web page and the network console are not
  there.
- Timing: one thread, no preemption. A page that depends on two tasks
  racing will not show it here; a task that never waits would stop the
  simulator (none does).
- Memory: LVGL's heap is twice the radio's (`src/sim/include/lv_conf.h`),
  as pointers are 8 bytes on the PC. When the radio would run out of LVGL
  or FreeRTOS memory is therefore not shown exactly: check that on the
  radio.
- Auto Power OFF, the screen saver's backlight, the charger and the
  power key do nothing.
- Colours are RGB565 as on the LCD; the LCD's own gamma and viewing angle
  are not simulated.

## Trying other looks

The simulator is the place to try alternative looks before anything goes
to the radio: for example phone-style tiles in the manner of WaveX's, a
different home grid, bigger touch targets or another theme. Change the UI
code (`src/ui/theme.c`, `src/app/menu_ui.c`, the layout in
`src/ui/layout/main.jsonc`), run a script, compare the shots side by side,
and send only the look that works to the radio. Nothing here restyles the
UI by itself.

## How it fits together

- `src/sim/sim.mk` builds it (`make -C src sim` calls it): `src/app/`
  except `main.c`, `src/ui/`, the fonts, `gui/lv_port.c`, `lib/`,
  `fs/fat.c`, the pure parts of `drivers/` (keys, dials, passband,
  tx_guard), `modes/` and `vocoder/`, the host tests' `tests/host/host.c`
  (the card image, the registers), and `src/sim/`.
- `src/sim/sim_main.c` does what `app/main.c`'s gui task, the remote task's
  card work and the dsp task's loop do, one 5 ms step at a time
  (`sim_step`). The frame buffer is mapped at the radio's address
  (`RAM_FB`), so `gui/lv_port.c` draws into it unchanged.
- The firmware build does not see any of it: no shared file has an
  `#ifdef` for the simulator. `src/sim/include/` comes first on the include
  path and stands in for FreeRTOS's headers and `lv_conf.h`;
  `sim_pre.h` keeps `lib.c`'s names apart from the C library's, as the host
  tests do.
