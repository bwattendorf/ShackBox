# ShackBox apps

An app is a program of its own that ShackBox starts in its place, from
the card, when you pick it in **MENU > TOOLS > APPS**. It gets the
whole radio and nearly all of its RAM; **EXIT** in the app brings
ShackBox back on the band, frequency, mode and page you left. Nothing
is written to the radio's flash, ever: an app is loaded from the card
into RAM each time, as APP.BIN is.

The first app is **XARA.BIN** (docs/XARA_APP.md): the XARA ARQ modem of
shackbox-modes, which needs about 6 MB of heap, more than ShackBox can
spare beside everything else it runs. The next one planned is a
full-screen HamClock (HAMCLOCK.BIN) that also runs the hotspot.
**FREEDV.BIN** (docs/FREEDV.md) is FreeDV 700D/700E/1600 with codec2,
too big for APP.BIN's RAM. **JS8.BIN** (docs/JS8.md) is JS8 (our own,
from JS8Core, MIT), started from MENU > DIGITAL > JS8; its transmit
is locked (`GEN_TX_BENCH_JS8` 0).

Four receive-only apps carry modes too big for APP.BIN (its RAM is full:
the skimmer's 64 KB, WEFAX's 62 KB, JT9's receiver in the library's shared
area), each started from
MENU > TOOLS > APPS, or from its own tile, like any card app.
They add nothing to APP.BIN:

| App | What | Source | RAM (program) |
|---|---|---|---|
| **CWSKIM.BIN** (`src/apps/cwskim`) | CW skimmer: up to 16 CW signals in the passband, the calls heard calling spotted, alerts for the calls in `\SHACKBOX\CONFIG\SKIMCALL.TXT`, NEXT through the ranked spots | sbx_skim_*, sbx_skimalert_* | 1,965,056 B |
| **WEFAX.BIN** (`src/apps/wefax`) | HF weather fax charts drawn as they come (IOC 576/288, 60-240 LPM, slant measured) | sbx_wefax_* | 3,013,632 B |
| **JT9.BIN** (`src/apps/weak`) | JT9 receive, 60 s slots cut by UTC (the app's own GPS, else a PC's, else the hand-over's), the usual dials on BAND; transmit built, locked (docs/TX_STATUS.md) | sbx_jt9_* | 3,144,704 B |
| **NWRSAME.BIN** (`src/apps/nwrsame`) | NOAA Weather Radio SAME / EAS alerts (47 CFR 11.31) decoded from the FM audio: event, counties, expiry; a `\SHACKBOX\CONFIG\COUNTIES.TXT` filter flags alerts for your area; TUNE steps the seven NWR channels | sbx_nwr_* | 585,648 B |

Why three apps and not one with pages: the hand-over carries a file
name and the page to come back to, not an argument, so nothing outside
an app can open a page inside it; each file holds only its own receiver
(a small file, a quick load, less RAM: the skimmer's 2 MB against
JT9's 3.1 MB), and each is one row in the app list, named for what
it does. The three share
`src/apps/rxkit` (the 16 kHz receive feed into a 20 s ring, 12 kHz out
through the library's converter; the UTC clock; the screen's labels and
keys).

JT9.BIN has no MSK144 or FST4W (Bruce, 2026-12-24): shackbox-modes'
MSK144 and FST4W are ShackBox's own codes (the published papers leave out
WSJT-X's LDPC matrices and sync words), so they decode no real on-air
signal, and shipping them as modes would present a placeholder as
working. Their code stays in `apps/weak/weak_run.c` behind WEAK_OWN_CODES
(0 by default, so JT9.BIN offers JT9 alone and its build fails if either
were linked); test_weak_own builds and tests them with it on, for the
day a compatible code from a citable source replaces them. CWSKIM and WEFAX have no transmit path;
JT9's is apps/weak/jt9_tx.c on app/gen_tx.c, locked by GEN_TX_BENCH_JT9 0 (test_jt9_tx;
tools/test_tx_paths.py checks their sources). The receivers' host tests
(test_cwskim, test_wefax_app, test_weak_app, test_weak_own) link tx_guard and check it
sees no request. Not done: WEFAX charts are not saved to the card; the
skimmer alerts on the watch list only (new-country alerts need the
country table and the log's worked list); decode times on the radio are
not measured; none has run on a radio yet.

Every app of the release has a tile of its own in one of MENU's folders
(docs/MENUS.md; docs/APP_PLATFORM.md, "Tiles"), ShackBox's own pages that are apps now
(NAVTEX, ACARS, FOX, SAT, MORSE, POCSAG, AIS, DPMR, WEATHER, HELL, SSTV, RTTY, PSK, OLIVIA, ARDOP, WINLINK, WLGW: v1.0) among them. `src/apps/pages.mk` lists
those, `src/apps/template` is the one to copy. An app of your own needs no
tile: APPS lists every app in the folder, eight a page (**MORE** or MULTI).

## On the card

    \IC-705\APPS\XARA.BIN      one file per app, NAME.BIN

The page lists every `*.BIN` in `\IC-705\APPS` whose header checks
(below), with its name, version and size, and says why for any it
refuses. Copy an app there with a PC, or over the USB cable (or
Wi-Fi) with the console's `put APPS\NAME.BIN ...`
(`tools/ic705_update.py XARA.BIN=APPS\XARA.BIN`): the radio checks the
header, the app block and the image's CRC before the file is named (a
big one is streamed to the card and named only at the end), so a bad or
half-sent app never replaces a good one. Not while an app runs (its
memory is the staging area). `build.py` puts each app it builds in
`build/card/IC-705/APPS/`.

## What happens

1. **START** (a touch on the APPS page): ShackBox checks the file again
   (header, app block, the whole image's CRC). If it fails, it says why
   and stays.
2. ShackBox writes the **hand-over** (`lib/handover.h`, 64 bytes at
   `RAM_HANDOVER`, 0x209C0200, which nothing clears at a restart): the
   frequency, the mode, the page open and the app's file name, with a
   CRC, and the **launch block** beside it (below). It saves its settings
   and stops its work as the console's
   `restart` does (`remote_task_run_app`), and loads BOOT.BIN from the
   card into the staging area (`start_boot_app`, the same path as the
   console's `boot`). If BOOT.BIN cannot be loaded it wipes the
   hand-over, says why on the page, and stays. The card side is
   `app/apps.c` (tested by `tests/test_apps.c`), the page `app/apps_ui.c`.
3. BOOT.BIN sees the "APP!" word (`REMOTE_APP_MAGIC`) and the file name
   (`REMOTE_WHY`), loads `\IC-705\APPS\NAME.BIN` with the same checks it
   gives APP.BIN (`start_program`), and starts it. **It shows nothing**:
   the last frame ShackBox drew stays on the screen until the app draws
   its own. If the app cannot be loaded, BOOT.BIN starts APP.BIN again
   at once (the hand-over brings you back where you were) and the log
   says why.
4. **EXIT** in the app: the app stops its work (`app_def.leaving`), then
   `start_boot_home`: BOOT.BIN again, with "HOME", which starts APP.BIN
   quietly. ShackBox takes the hand-over at its start (`handover_take`,
   which also wipes it, so a later power-on starts as usual): the band,
   frequency and mode go back to the radio, and the page opens again.
   What the app handed back in the launch block is taken with it.

## USB and Wi-Fi on the way

Both go from program to program without a stop. Each has a note in RAM that
BOOT.BIN leaves alone, good once and with a CRC: USB's at `RAM_USB_NOTE`
(`drivers/usb.c` `usb_pass_on`), the Wi-Fi module's at `RAM_WIFI_NOTE`
(`wifi/nwp_note.h`, `wifi/nwp_pass.c`). The program that leaves closes its own
connections (web page, console, sockets) and the module stays joined, keeping
the network by itself. The next one with Wi-Fi takes the driver's message
count from the note and asks the module for its version, 1 second at most;
no answer, or a wrong count, and the module is reset and joins as after a
power-on. An app without Wi-Fi touches neither the note nor the module, so
they pass through it to ShackBox; if the radio is switched off there, the kit
stops the module first (`nwp_note_drop`). `restart`, `boot` and a fault stop
the module as ever. Tested on the PC against TI's driver
(`tests/test_nwp_pass.c`), not yet on a radio.

## The launch block

4 KB at `RAM_LAUNCH` (0x209E8000), beside the hand-over (`lib/launch.h`
has it byte by byte). The first 1 KB is what ShackBox tells the app (IN):
who asked for it, a frequency and mode for a receiver by its number (0 is
the main one), and `KEY=VALUE` arguments. The other 3 KB is what the app
hands back (OUT): where it left a receiver, contacts as ADIF records, and
one line for the screen. ShackBox appends the contacts to
`\SHACKBOX\LOGS\APPLOG.ADI`; it tunes to a frequency handed back only if
the radio has it.

Each half has a magic, a version, a size, a CRC-32 and the number of the
hand-over it belongs to (`handover_set_seq`). A half that does not match,
one left by an earlier start among them, is ignored whole. A record of an
unknown kind is skipped by its length, so old apps and new ShackBoxes work
together. The block is RAM only and used once.

No record can turn Transmit ON, raise a power or key the radio, on either
side (tests/test_launch_tx.c). One can only refuse: `LT_CP` (24 bytes, no
other length taken), the code plug channel ShackBox is on, to which every
key-up in the app is held (docs/CODEPLUG.md "Restart, and the apps").
Transmit still comes only with the hand-over, as described below.

The app's side is `apps/kit/kit_launch.h`. From the USB console:
`app NAME [FREQ [MODE]] [KEY=VALUE ...]`; `app` alone lists the card's
apps.

One argument is the kit's own: `view=setup` starts a page app on its
settings, when its page has them in a view of its own (`setup` and
`in_setup` in its `struct kit_page`, `apps/kit/kit_page.h`). ShackBox's
SET > App Settings starts an app this way (docs/MENUS.md); when the view
closes, the app goes back to ShackBox, to that list. An app without
`setup`, or one built before it, opens as ever.

Settings are ShackBox's: an app reads them (`settings_get`: our call,
Max TX Power, the time-out timer, the region) and
does not change them. Transmit and TX on Test FPGA are never read from the
file by an app (OFF and refused there): they come with the
hand-over, as the operator left them in ShackBox (byte `tx`,
`handover_set_tx` / `handover_tx_take`, app/tx_enable.h `TX_CARRY_*`;
Bruce, 2026-12-23, #109). That is RAM only and for that one start of the
app: a power-on, a second start on the same hand-over, or a hand-over
without them starts with Transmit OFF and the test FPGA refused, as
ShackBox does. The bench locks are not carried: unlock them on the app's
own USB console (`gen_tx unlock xara`, `gen_tx unlock freedv`) as in
APP.BIN. With the radio on a code plug channel the app must know of it: it
says it reads `LT_CP` with bit 1 of the word at byte 112 of its header
(`APP_K_CP`, tools/mkboot.py; bit 0 is spent: development builds set it for
another rule); one that does not (built before 2026-12-25),
or whose block has no good record, starts with Transmit OFF. One exception: FREEDV.BIN saves FreeDV's sub-mode
(700D/700E/1600, byte 864), which ShackBox itself kept there when FreeDV
was in APP.BIN (docs/FREEDV.md).

## The image

The file is BOOT.BIN's own image format (`tools/mkboot.py`): a 512-byte
header, then the program, loaded at the header's `load` address. An app
adds its **app block** at byte 64 of the header (`lib/app_image.h`):

| Bytes | Field | |
|---|---|---|
| 0-7 | `IC705SDB` | the header's magic |
| 8-11 | version | 1 |
| 12-15 | load | where the program goes: 0x20010400 for an app |
| 16-19 | size | the program's bytes after the header |
| 20-23 | entry | where it starts |
| 24-27 | image CRC | CRC-32 of the program |
| 28-31 | header CRC | CRC-32 of bytes 0-27 |
| 64-71 | `SBXAPP1\0` | the app block's magic |
| 72-87 | name | up to 15 characters, NUL-padded: shown on the page |
| 88-103 | version | up to 15 characters, NUL-padded |
| 104-107 | flags | 1: the app may transmit (`APP_F_TX`); others: refused ("made for a newer ShackBox") |
| 108-111 | block CRC | CRC-32 of bytes 64-107 |
| 112-115 | knows | what the app's kit holds itself to (`APP_K_*`) |
| 128-135 | `SBXSDK1\0` | the SDK block's magic, in an app made with the SDK; 128-175 all zeros in ours and in older files |
| 136-137 | SDK major | the SDK version the app was built for (`lib/sdk_version.h`) |
| 138-139 | SDK minor | |
| 140-171 | maker | who made it, 1 to 31 printable characters, NUL-padded |
| 172-175 | SDK block CRC | CRC-32 of bytes 128-171 |

(Little-endian; the CRC is the usual CRC-32, as `zlib.crc32`.) Refused:
a header or image CRC that does not match, a load address outside
0x20010400..0x20700000 or not 512-aligned, a file shorter than the
header says, no app block or a bad one, a name or version not printable,
an unknown flag, an SDK block that is damaged, an SDK version this ShackBox
does not have yet ("needs a newer ShackBox") or no longer takes ("too old
for this ShackBox: get a newer one"), an SDK block with the transmit flag
("an SDK app is receive only"), a file name that is not 1-8 of A-Z 0-9 _ - then `.BIN`,
and APP.BIN and BOOT.BIN themselves.

Make one with

    python3 tools/mkboot.py PROGRAM.raw NAME.BIN --load 0x20010400 \
        --app NAME --app-version 0.1 [--app-tx | --maker WHO]

`--maker` adds the SDK block (the SDK's `sdk.py build` does it). The APPS
page then shows "by WHO" where one of ours has its size, and "Made by WHO.
Not a ShackBox app." once it is picked; the console's `app` lists it too.
The maker is a label the builder typed, not proof of who made the file.
What the SDK is: `docs/SDK_PLAN.md` (the repo's), `docs/MAKE_AN_APP.md`.

## The RAM an app has

| Range | |
|---|---|
| 0x20010200-0x200103FF | the header |
| 0x20010400-... | the program: code, data, .bss, the MMU table (`apps/kit/app.ld`) |
| ...-0x206FFFFF | free: the app's to lend (`app_kit_spans`, "below BOOT.BIN") |
| 0x20700000-0x2074FFFF | BOOT.BIN, as it was loaded (it brings you back) |
| 0x20750000-0x207FFFFF | free once BOOT.BIN is known to end below it (`rtos/boot_gap.h`) |
| 0x20800000-0x2083FFFF | the frame buffer |
| 0x20840000-0x208FFFFF | uncached: the FPGA's and the SHARC's images as read from the card |
| 0x20900000-0x209BFFFF | free: the staging area's cached part, APP.BIN's .stagemem when it runs (`include/stage_mem.h`; BOOT.BIN is copied below it on the way back) |
| 0x209C0000-0x209C02FF | the trampoline, BOOT.BIN's words, the hand-over |
| 0x209C8000-0x209D0FFF | the log (BOOT.BIN's, the app's, ShackBox's: one log) |
| 0x209D1000-0x209E7FFF | free: APP.BIN's .highram, unused by an app |
| 0x209E8000-0x209E8FFF | the launch block |
| 0x209F0000-0x209FFFFF | the stacks |

`app_kit_spans` hands the four free spans to the app, once: XARA.BIN
lends them all to its library's heap (6.75 MiB). While they are lent the
console's `put`, `get` and `load` are refused (`remote_stage_lent`).
`tools/app_room.py` prints the room at each build and fails the build if
an app leaves less than it needs.

## The app kit (`src/apps/kit`)

An app is `app_kit.c` plus one `struct app_def` (`app_kit.h`): its name,
its console commands, and the hooks the kit calls:

- `start`: before the scheduler, its own tasks.
- `card_ready`, `card_poll`: the remote task, the card's owner.
- `gui_build`, `gui_tick`, `input`: the gui task (LVGL).
- `radio_up`, `radio_poll`: the dsp task, once the radio runs, then every
  10 ms.
- `radio_tick`: the dsp task, every 2 ms, for an app that reads the paddle
  (`kit_paddle.h`; it cannot key the radio). Leave it out otherwise.
- `audio_sample`: the receive audio, 16 kHz, while something asks for it.
  Use `kit_rx_audio` (below) instead, which asks.
- `leaving`: before BOOT.BIN starts again (EXIT, `boot`, `restart`).
- `switching_off` (v1.0): the power task, POWER held: for a part that must
  be told before the radio goes off (Wi-Fi: `kit_wifi_off`), 3 s at most.
- `info`: more lines for the console's `info`.
- `card_busy`: 1 while the app has work that must end first: a file being
  saved, a session's last ID on the air. Going back waits for it, at most
  `busy_ms` (0: 10 s).
- `shell` and `page` (v1.0): the app is a ShackBox page
  (`kit_page.h`): the status bar, the title bar, the theme, the language
  and the dials are the kit's, and the app gives the page itself.
- `station` (v1.0): `&kit_station` (`kit_station.h`) gives the app
  ShackBox's station page (below).
- `keep_tune` (not a hook, 1 or 0): 1 leaves the radio where the app tuned
  it instead of where ShackBox was.

The kit starts the radio exactly as ShackBox does (the FPGA, the SHARC,
`radio_init`, then the frequency and mode in the settings, which the
hand-over left as ShackBox had them), runs the console over USB (every
common command, plus `exit`), the power key, the screen and its
backlight, the log, and the shared transmit path's poll. A second app is
a second `app_def` and a line in `src/apps/pages.mk`
(`src/apps/template` is the example); it shares nothing else with the
first.

### The radio kit (`kit_radio.h`)

An app asks the kit for the radio and names no driver, so that a port to
another radio rewrites the kit and keeps the apps. Every call names a
receiver: 0 (`KIT_RX_MAIN`) is the main one, `kit_rx_count()` says how
many there are (1 on the IC-705), and one that is not there is refused.

| Call | |
|---|---|
| `kit_rx_get(rx, &now)` | frequency, mode, S-meter, squelch, knobs, attenuator |
| `kit_rx_can(rx, hz, mode)`, `kit_rx_tune(rx, hz, mode)` | may it receive there; tune there |
| `kit_rx_volume`, `kit_rx_rf_gain`, `kit_rx_sql`, `kit_rx_att` | the knobs and the attenuator |
| `kit_rx_audio(rx, take)` | its audio, 16 kHz, to `take` from the radio's task; 0 stops it |
| `kit_rx_scope(rx, &line)` | a line of its scope (link `kit_scope.c`) |

It has nothing that transmits. `tools/app_port.py` fails the build's tests
when an app names a driver, a register or a RAM address;
`tools/app_port_known.txt` lists the ones that still do.

### An app's own files (`kit_file.h`) and a receiver (`kit_listen.h`)

Two small parts made for the SDK, and good for any app:

- `kit_file_read` and `kit_file_write`: one file, whole, at most 64 KB, in
  `\SHACKBOX\APPDATA\NAME` (made by the first write). The page asks and
  looks at `kit_file_state()`; the app gives the kit `.card_poll =
  kit_file_poll` and `.card_busy = kit_file_busy`.
- `kit_listen`: the receive audio at 8, 12 or 16 kHz to the app's decoder,
  in a task of its own with 32 KB of stack.

- `kit_task` (`kit_task.h`): one task of the app's own, 8 to 64 KB of stack. An
  SDK app keeps its code in `own/`; `kit_task_sleep()` ends the task when less
  than 4 KB of its stack was never used, before anything is written over.

`apps/kit/app_kit_sdk.c` is the kit of the SDK's apps: `app_kit_big.c`
with `APP_KIT_RX_ONLY`, which does not take ShackBox's Transmit switch
over. Transmit is OFF for as long as such an app runs.

What the kit's headers have between `/* SDK: private */` and `/* SDK:
public */` is left out of the SDK (`tools/make_sdk.py`).

### Who a callsign is (`kit_station.h`)

One call, `kit_station_open("K1ABC")`, opens the page every callsign in
ShackBox opens ([LOOKUPS.md](LOOKUPS.md)): name, place, distance, IDs, past
contacts and saved online answers, each with its source and age, or why it
is missing. It goes over the app's page; EXIT, its return key or a touch
outside goes back. `stn_touch(row, STN_TAP or STN_HOLD, pick, i)` opens it
from a row and `stn_touch_text(label)` from a call in decoded text.

While it is open the app gets no key and no dial but AF. With the radio sending
or a mode armed (`gen_tx_armed`) it does not open, and it closes when one
starts, so the app's TX state and STOP are never covered, and the first EXIT
is always the app's own (`app/stn_guard.c`). An app that sends in another way
gives `stn_sending_also(fn)` a function that says when.

The app gives `.station = &kit_station` in its `app_def` and links
`$(KIT_STATION_SRC)`, or `$(KIT_STATION_OWN)` if it draws its own screen (the
fonts and the popup come with it, about 110 KB of program). The kit then reads
the card for it in the remote task, a part a turn. It never tunes, keys,
writes or reaches a network. In an app with its own screen the page is in
English and ShackBox's own colours; on the kit's page it has the theme and the
language chosen. An app keeps no RX HISTORY, so the HEARD line has only what
the app's `pick` says.

What an app can include: anything in `src/` that does not need
ShackBox's pages: the drivers, `app/gen_tx.c`, the receivers of
`shackbox-modes`, the Wi-Fi driver and the web server (`wifi/`), the
D-STAR and DMR vocoders and modes (`vocoder/`, `modes/`). A HamClock with
the hotspot inside is such an app: its own screen, the hotspot's code
from `app/hotspot.c` and `wifi/`, the DV modes, under the same rules.

## The rules

- **MIT only.** No GPL or LGPL code in an app, nor anything ported from
  it (CLAUDE.md lists them; MMDVM is GPL: never read or ported).
- **Transmit only through tx_guard and gen_tx.** An app keys the radio
  only by `gen_tx_start` (`app/gen_tx.h`) with a source of its own in
  `tx_guard` (`TXG_SRC_*`) and its rule there, so the Transmit switch
  (ON in the app only if ShackBox handed over with
  it ON), Max TX Power (100 % unless saved), the band plan, the
  SWR trip, the time-out timer and the automatic-transmit watchdog hold
  as in ShackBox. No `radio_tx_ask`, no `radio_want_tx`, no CAT PTT of
  its own. A voice app (FREEDV.BIN) keys nothing itself either: there the
  operator's PTT, which `radio.c` asks `tx_guard` for, is the
  transmission, and the app only gives the SHARC the modem audio while
  it lasts (tools/test_tx_paths.py, tests/test_fdv_app.c).
- **Locked until bench-checked.** Each app's transmit kind has its
  bench switch in `gen_tx.h` (`GEN_TX_BENCH_XARA 0`), and AUDIO needs
  `TX_AUDIO_ARM_ENABLED` 1 (`radio.h`, 0): until both are set after the
  bench checks in docs/TX_STATUS.md, the app receives only.
- **Never unattended.** An app transmits only in what the operator
  started by a touch on the panel; nothing answers calls by itself.
- **The FPGA only through `drivers/fpga_link.c`.** No writes to the
  radio's flash or EEPROM.
- **The way back always works.** `app_def.leaving` must stop the app's
  work at once (nothing keyed), and an app must not write the RAM of
  BOOT.BIN (0x20700000-0x2074FFFF), the log, the hand-over or the launch
  block (only the kit writes that).
