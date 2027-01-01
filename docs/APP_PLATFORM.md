# The app platform (v1.0)

ShackBox is one program (APP.BIN) in 6 MB of RAM. V1.0 moves pages out of
it into **card apps**: programs of their own that ShackBox starts from the
card and that hand back when they end. Two reasons:

- **Room.** Each page moved frees its code, its text and its memory in
  APP.BIN.
- **Other radios.** An app asks the **app kit** for everything and names no
  part of the radio. A port to another radio (the IC-7110) is then the base
  radio and the kit; the apps are built again as they are.

A page is an app by default. It stays in APP.BIN only if it must run with
other pages open (FT8, APRS, the scanner, the hotspot, voice modes,
recording, the keyer), carries safety (transmit limits, the emergency key)
or is the radio itself (tuning, the scope, settings).

How to write an app: [MAKE_AN_APP.md](MAKE_AN_APP.md) with the SDK,
[APP_SPEC.md](APP_SPEC.md) in this source tree. The file format, the
RAM and every hook: [firmware/docs/APPS.md](../firmware/docs/APPS.md).

## What has moved

| Tile | App | Notes |
|---|---|---|
| DIGITAL > JS8 | JS8.BIN | since beta.3; it starts at the touch now, no page that asks first |
| LISTEN > NAVTEX | NAVTEX.BIN | the messages kept in RAM are gone when you EXIT; AUTO SAVE's files stay on the card |
| LISTEN > ACARS | ACARS.BIN | the same |
| FIELD > FOX | FOX.BIN | the hunt is logged to the card as before |
| FIELD > SAT | SAT.BIN | TRACK's frequency is kept when you EXIT |
| DIGITAL > HELL | HELL.BIN | the picture is gone when you EXIT; the tone, MODE, AUTO and CONTRAST are kept |
| DIGITAL > SSTV | SSTV.BIN | a picture not saved is gone when you EXIT; the files stay on the card |
| DIGITAL > RTTY | RTTY.BIN | the text is gone when you EXIT; the tones, BAUD, REV and UOS are kept |
| DIGITAL > PSK | PSK.BIN | the same; MODE, the carrier, AFC and SQL are kept |
| DIGITAL > OLIVIA | OLIVIA.BIN | the same; MODE and CENTRE are kept |
| MAPS > WEATHER | WEATHER.BIN | it joins your Wi-Fi itself, some 5 to 10 s after it opens; the units and the last data are kept |
| PACKET > ARDOP | ARDOP.BIN | the station to call and the bandwidth are kept; EXIT with a session on sends its DISC and CW ID first, up to 20 s |
| PACKET > WINLINK | WINLINK.BIN | the mail stays on the card; the password is forgotten at EXIT, not only at power-off; Wi-Fi and ARDOP as before |
| PACKET > WL GW | WLGW.BIN | the list stays on the card; the frequency a row tuned is kept when you EXIT |
| CW > MORSE | MORSE.BIN | settings, progress and the book's place are on the card as before |
| LISTEN > POCSAG | POCSAG.BIN | the pages kept in RAM are gone when you EXIT; SAVE's file stays on the card |
| LISTEN > AIS | AIS.BIN | the same, for the ships |
| DV > dPMR, SET > DV Modes > dPMR | DPMR.BIN | the calls heard are gone when you EXIT; VOICE, POL and CH are kept |

The tile, its place in MENU, `ui open NAME` and a preset's page work as
before. A page app starts at the touch and EXIT comes back to its tile. The
app's file must be on the card, in `\IC-705\APPS`; without it the page says
so. In an app the top line shows no battery, Wi-Fi or Bluetooth state,
because nothing reads them there. Background work that belongs to ShackBox
(FT8 decoding, the web page, the hotspot, APRS beacons) stops while any app
runs. After it, ShackBox starts as it does after any start: Transmit is
as you left it at SET > Function, what the settings turn on starts again,
and nothing keys by itself until you touch the radio.

HELL, SSTV, RTTY, PSK, OLIVIA, ARDOP and WINLINK also send (`TX_PAGE_APPS` in
`src/apps/pages.mk`): on the shared path only (`gen_tx`, `tx_guard`), each still locked until its bench check.
`src/apps/kit/kit_tx.c` makes the FREQ carrier's tones in an app, as
ShackBox's vocoder task does there. MORSE reads the paddle through
`src/apps/kit/kit_paddle.c`, only while the trainer has it: an app has no CW
keyer, so the paddle cannot key the radio there.

POCSAG, AIS and dPMR listen to the FM discriminator through
`src/apps/kit/kit_disc.c`, which offers the call ShackBox's vocoder task has
(`voc_link_listen`). While an app listens there, every keying is refused
(`TXG_RX_PAGE`). dPMR's voice goes through `src/apps/kit/kit_voice.c`.

A label on the scope (Mode Labels) that opens HELL, RTTY or PSK leaves the
signal's tone in the page's settings first; the app opens on it.

JT65 stays a mode of the FT8 page: it shares FT8's contacts, log, map and PSK
Reporter. WSPR has not moved: PSK Reporter, the world map and "who heard me" read its
spots while other pages are open. DMM keeps its alarm with the page closed, and
CONTEST, POTA and FIELD DAY are used while you operate, with the keyer, which
no app has.

## Tiles

`src/app/app_tiles.c` is the whole list of tiles that are apps: the page, the
file, the title. Moving a page changes one line there. `app_tile_back()`
decides where EXIT comes back to, and never to a page that would start the
app again. MENU > TOOLS > APPS lists every app on the card.

Every app of a release has a tile in the section it belongs to
(`menu_digi_tiles` in `src/app/menu_nav.c`; the voice apps' is Digital voice)
and a picture no other tile has (`digi_icon()` in `src/app/menu_ui.c`).
`tools/test_menu_tiles.py` fails without them. The APPS list draws the same
picture. A tile whose file is not on the card is dimmed and says "not
installed" (`apps_there()`), and its page says which file to copy.

## Launch block

4 KB at 0x209E8000 (`src/lib/launch.h`), beside the hand-over: 1 KB in, 3 KB
back out.

- **In:** who asked (a tile or the console), a frequency and mode for a
  receiver, and `KEY=VALUE` arguments. Console:
  `app NAME [FREQ [MODE]] [KEY=VALUE ...]`. `view=setup` is the kit's own:
  it opens a page app on its settings (`setup` in its `struct kit_page`),
  as a row of SET > App Settings does.
- **Out:** where a receiver was left, contacts for the log (ADIF records,
  added to `\SHACKBOX\LOGS\APPLOG.ADI`), and a line for the screen.

The last 16 bytes of the block belong to neither half: a number that every
program keeps up until the power goes (how often the Wi-Fi module's storage was
written to for its root certificates).

Each half has a magic, a version, a length, a CRC-32 and the number of the
hand-over it belongs to. A half that is damaged, stale or missing is ignored
whole; an unknown record is skipped, so old and new programs work together.
Both sides check every value.

**Nothing in the block is about transmit.** No record can turn Transmit on,
raise the power or key the radio (`tests/test_launch_tx.c`). Transmit still
goes to an app, and comes back OFF, as it did in beta.3.

## The kit's parts

| Part | File | |
|---|---|---|
| the program | `app_kit.c` | tasks, console, card, power key, EXIT |
| the radio | `kit_radio.h` | tune, S-meter, knobs, audio, scope; every call names a receiver |
| a page | `kit_page.h` | the top line, title, note, dials and theme of a ShackBox page |
| a station | `kit_station.h` | who a callsign is: ShackBox's station page over the app's |
| the console's `ui` | `kit_ui.h` | touches, keys and `ui page`, for the self-test |
| the launch block | `kit_launch.h` | arguments in, results out |
| one decoder's task | `../rxkit/dig_app.h` | audio in, text and state out |
| the FM discriminator | `kit_disc.h` | 24 kHz samples for a receive-only app; no keying while it listens |
| digital voice | `kit_voice.h` | AMBE+2 frames to the speaker |
| Wi-Fi | `kit_wifi.h` | joins the network `WIFI.TXT` names, for an app's own connections |

**Wi-Fi.** An app that links `KIT_WIFI_SRC` gets ShackBox's own driver and
Wi-Fi task. It reads `WIFI.TXT` and never writes it. Nothing serves in an app:
no web page, no network command line, no TCI, whatever `WIFI.TXT` says.

**Stacks.** A page app's screen runs on 32 KB, as in ShackBox. Each link
checks that its page and its decoder's task fit (`tools/stack_depth.py`).

**Receivers.** 0 is the main one. `kit_rx_count()` is 1 on the IC-705. A call
for a receiver that is not there is refused.

**Language.** Every text keeps its key in `ui/lang/en.txt`. The prefixes in
`ui/lang/apps.txt` belong to apps, and ShackBox's own table leaves those
texts out. An app links them all and reads the card's translation as
ShackBox does.

**Settings.** An app reads ShackBox's settings file. It writes its own page's
choices (`dig_cfg.h`) and the AF GAIN, RF GAIN and SQL knobs. It never writes
the station, the power or a limit.

**Station look-up (issue #130).** A callsign in an app opens the same station
page as in ShackBox, through one call, `kit_station_open(call)`
(`kit_station.h`); rows and decoded text open it by touch. An app must not
write a look-up of its own. HAMCLOCK, JS8, JT9, CWSKIM, FREEDV, RTTY, PSK,
OLIVIA, WINLINK and WL GATEWAYS use it. XARA does not: its modem needs all
but a few KB of the RAM.

## The portability rule

An app's source may not include a header of `drivers/`, `board/`, `rtos/` or
`include/`, nor name the radio's state, a register, an FPGA word or a RAM
address, nor drive the Wi-Fi module or serve on the network. `tools/app_port.py` checks this in the tests, for `apps/` (but the
kit) and for every source a page app links from `app/`.
`tools/app_port_known.txt` lists the names still there. A new one fails, and
so does one that is gone but still listed.

## A page as an app

1. `git mv` its files to `src/apps/NAME/`.
2. Replace the radio's calls with `kit_radio.h`'s.
3. Write `NAME_app.c`: the `app_def`, `.shell = &kit_page_shell`, the
   `struct kit_page` with the page's own functions, and its console command.
4. Add it to `src/apps/pages.mk` (its sources and its task's stack check)
   and to `APPS` in `firmware/build.py`.
5. Add its line to `src/app/app_tiles.c` and its texts' prefix to
   `ui/lang/apps.txt`. An app that was no page before also needs its page
   number and its place in `src/app/menu_nav.c`, and its picture in
   `digi_icon()`.
6. Take it out of `menu_ui.c`, `main.c`, `sim_main.c` and `APP_SRC`.
7. Give it a script, `firmware/sim/scripts/app_name.txt`, for its simulator
   (`tools/test_sim_apps.py` fails without one).
8. Add its radio checks to [BETA4_RADIO_TESTS.md](BETA4_RADIO_TESTS.md).

`tools/test_tx_paths.py` checks every file in the folder of a page app: no
transmit name, no driver. An app that transmits is not a page app yet. It
keys only through `gen_tx`, with a bench lock of its own at 0.
