# The MENU pages: how each opens, and the way back

## MENU is folders

MENU (the MENU key) is one page of ten tiles: nine folders and SET.

| Folder | What is in it |
|---|---|
| RADIO | SCOPE, AUDIO, VOICE MEM, METER, SWR / MEMORY, SCAN, MPAD, RECORD, PRESETS |
| DV | CS, CD, DR, DV MEMORY, RPT DIR / DV GW, NET VOICE, DV A-RPLY, PICTURE, SETTINGS; its second page: CODE PLUG, FREEDV, dPMR, P25 TRUNK |
| DIGITAL | FT8, JS8, JT9, WSPR, RTTY / PSK, OLIVIA, HELL, SSTV, WEFAX |
| CW | DECODER (the CW page), CW MEM (KEYER), CW SKIM, MORSE, and KEY SET (the keyer's settings) |
| PACKET | APRS, MONITOR (the PACKET page), BBS, MESSAGES, MESHCORE / WINLINK, WL GW (WL GATEWAYS), ARDOP, XARA, PC TX |
| LISTEN | NAVTEX, ACARS, AIS, POCSAG, DSC / SELCAL, NWR SAME, ALE, WWV, CUBESAT |
| FIELD | POTA, CONTEST, FIELD DAY, EMERGENCY, FOX / SAT, NETS |
| MAPS | CLOCK, HAMCLOCK, MAP, ROUTE, GPS / WEATHER, PROP, DX CLUSTER, SCOUT, BEACONS |
| TOOLS | LOG, LOG SEND, AWARDS, APPS, DMM / HOME, TUNER, DTMF |
| SET | every settings page, a row each (below) |

A folder is a page of tiles laid out as MENU's (5 x 2, the return key
under them); DV has two pages, the page numbers under the tiles, and the
MAIN dial or a page number's touch goes to the other one. Every mode, app
and tool has one tile, in one folder: nothing is in the menu twice
(`menu_tiles` in `src/app/menu_nav.c`; `tests/test_menu_nav.c` and
`tools/test_menu_tiles.py` check it). A tile held shows what it is and
opens nothing. A tile of a card app (`src/app/app_tiles.c`) whose file is
not on the card is dimmed and says "not installed"; its page says what to
copy. Each tile has a picture of its own, a folder's a folder with what it
holds drawn in it. The tiles can be moved, renamed and taken off
(docs/MENU_EDIT.md).

**Settings are in SET, all of them**: each settings page is a row of the
SET list. A folder that has settings of its own also has a tile for them,
which opens the same pages: DV's **SETTINGS** is a list of SET's four DV
pages (DV Set, DV Modes, DV My Station, DV Repeater Monitor Set) and of
the setups of the folder's own pages (below), CW's **KEY SET** is SET >
Keyer Set.

**App Settings**: some pages and apps keep their settings in a view of
their own, behind a SETUP key on the page. SET has those too: **SET > App
Settings** is a list with a row for each, and a row opens the page
straight on that view:

| Row | Opens | What is set there |
|---|---|---|
| DV GW | MENU > DV > DV GW, on its SETUP | the hotspot's network, server, password, RF and links |
| AllStar | MENU > DV > NET VOICE, on AllStar's SETUP | the node number, its password, ON / OFF |
| EchoLink | MENU > DV > NET VOICE, on EchoLink's SETUP | call sign, name, place, password, ON / OFF |
| MORSE | MENU > CW > MORSE (card app), on its SET tab | the trainer's keyer, speed, pitch, lesson ... |
| BBS | MENU > PACKET > BBS, on its AUTO LIMITS view | the BBS' and the packet link's limits |
| MESHCORE | MENU > PACKET > MESHCORE (card app), on its SETUP | the board's address, connect at open |
| WL GW | MENU > PACKET > WL GW (card app), on its SETUP | the Winlink API key, the automatic refresh |
| DX CLUSTER | MENU > MAPS > DX CLUSTER (card app), on its SETUP | the server, NEED, SPOT ME |

The first three are also rows of DV's SETTINGS. A row named as the page's
tile is that page's (DV GW); AllStar and EchoLink are the two networks of
NET VOICE with a setup of their own. A card app whose file is not on the
card has its row greyed, "not installed", as its tile; its page says what
to copy. The setting itself stays where it was: the same view opens from
the page's own SETUP key. APRS is not in the list: its TX+ box switches
SmartBeaconing and the digipeater on for as long as the page is open, and
keeps nothing.

The list is `app_sets` in `src/app/menu_nav.c` (a row: the page, and the
view to open it on, `MENU_VIEW_*`). A page of ShackBox's is shown on its
settings by `view_show()` in `menu_ui.c`; a card app is started with the
argument `view=setup`, which the kit's page hands to the app's `setup`
(`src/apps/kit/kit_page.h`). `tools/test_menu_tiles.py` fails when an app
has a `setup` and no row, or a row has nothing to open it.

## Back

Every page has a return key on screen, and EXIT does the same as that key:
**back to the page this one was opened from**, on the row or the page of
tiles it was left on. DV Modes opened from MENU > DV > SETTINGS goes back to
that list, and from there to the DV folder; the same page opened from SET
goes back to SET, on its row. A page opened by a key on the radio's screen
(SCAN, MPAD, the FUNCTION popup's keys) goes back to the radio's screen.
Pressing EXIT again and again always ends on the radio's screen. CLOCK
alone always goes straight back to the radio's screen.

A page opened on its settings from a list (SET > App Settings, DV's
SETTINGS) goes back to that list when the settings close: EXIT, or the
view's own return key or DONE, one press. Opened by the page's own SETUP
key, the same press closes the view and the page stays, as before. BBS'
AUTO LIMITS and MORSE's SET are views among the page's others, not over
it: there EXIT leaves the page, to the list it was opened from. A card app
started from its row comes back to App Settings on that row when it ends.

The MENU key is MENU from any page (and EXIT there is the radio's
screen); pressed on MENU itself it closes it.

Where a page was opened from is kept by `menu_ui.c` (`struct menu_hist`,
`src/app/menu_nav.h`: eight steps, the pages in it all different, so it
cannot go round in a circle). When that is not known (the console's `ui
open`, back from a card app), EXIT goes where one table says,
`menu_nav_back()` in `src/app/menu_nav.c`: a tile's page to its folder (on
the page of tiles with its tile, in your own menu too), a settings page to
SET on its row. The return keys and EXIT call the same function
(`go_back()` in `menu_ui.c`), so they cannot disagree.
`src/tests/test_menu_nav.c` checks:
- from every page, EXIT reaches the radio's screen, by the table and by
  any way of opening pages one from another (a random walk);
- every SET group, folder tile and mode opens a page, and that page goes
  back to its list or folder;
- every mode and app is on exactly one tile, and every settings page is
  in SET;
- every page can be opened from somewhere and has a name.

`tools/test_sim_menu_back.py` (with `sim/scripts/menu_back.txt`) goes
through it in the simulator: the same settings page from DV's SETTINGS and
from SET, a folder's second page, a key's page, `ui open`, CLOCK, the MENU
key and the return key; then App Settings: each of ShackBox's own rows
opens the view the page's own key opens (the pictures are compared) and
goes back to the list, from SET and from DV's SETTINGS; a card app's row
starts it with `view=setup` and hands it App Settings to come back to, on
its row, while its tile starts it as ever. `tools/test_sim_apps.py` starts
each such app on its settings in its own simulator.

On the radio, the console's `ui page` reports which page is open (and
whether a popup is over it): a folder is `MENU DV`, on its second page of
tiles `MENU DV 2`. The nightly UI test uses this.

`ui open NAME` opens a page by that name, from anywhere: the names `ui
page` gives (`ui open KEYER`, `ui open "QSO/RX LOG"` as `ui open
qso/rx_log`, `ui open MENU DV 2`), some tiles' names (`DV GW`, `DV
A-RPLY`, `WL GW`) and `DIGITAL` (the DIGITAL folder, as it was called
before the folders); case is ignored and `_` stands for a space. Popups
over the screen close first. It answers `ok`, or `unknown page; pages:`
and the names; `ui open` alone lists them. It opens the page as a touch on
its tile would (a list on its first row, EMERGENCY on its confirm screen)
and nothing more: it presses nothing on the page, changes no setting and
cannot reach a transmit action (`tests/test_menu_nav.c` checks the names,
`tools/test_ui_open.py` the code between the console and the page). The
simulator's scripts take it too. The names of before the folders (`MENU
1`, `MENU 2`, `MENU 3`, `DIGITAL 1` to `DIGITAL 7`) are no more and are
refused.

**Before EXIT goes back a page, it first stops an instant replay that is
playing (the SPEECH key, docs/REPLAY.md), then closes whatever is on top of
it:**
- a popup over the page: the FUNCTION key's popup, or DV My Station's entry;
- the TIME SET offset being edited;
- a page's own keyboard, list or viewer: MY STATION, CS, DTMF's keypad, WLAN,
  HOTSPOT, SSTV's saved pictures, PICTURE's viewer.

Keys marked "not yet" or "locked" give a short note when touched. As of
2026-12-16, no key or row on these pages does nothing silently.

## The MULTI knob on the pages

Turned, MULTI moves what the MAIN dial moves on that page, a step a click: a
list's row, a file in PICTURE, a value being changed. On the tile
pages (MENU, a folder) it moves a blue mark from tile to tile and on to the
folder's next page; back on a page, the mark is on the tile it was left
on. Pages with a use of their own for it (FT8's decodes, CW's pitch,
APRS' list) keep it; on REF ADJUST only MAIN moves the value.

Pressed and let go within 1 s it opens the choice, as a second touch: the
tile, the row, the memory, the picture. Held
1 s it is EXIT. On the main screen, held 1 s, it opens MENU with the first tile
marked (with RIT or dTX on it clears their offset instead). On FT8 it answers
the decode picked as it goes down, and holding it does nothing more. It never
answers a question over a page (a restart): a touch does.

## MENU, lists and popups

| Page | How it opens | Return key | EXIT | Rows/keys not there yet |
|---|---|---|---|---|
| MENU | MENU key, from the radio's screen or any page (on MENU: closed) | bottom right | radio | |
| A folder (RADIO ... TOOLS) | its tile on MENU; DV's second page: the MAIN dial, or a page number's touch | bottom right | MENU | |
| SET | MENU > SET | right column, bottom | MENU | none: every group opens something |
| DV SETTINGS | MENU > DV > SETTINGS: SET's four DV pages, then DV GW's, AllStar's and EchoLink's setups, a row each | right column | the DV folder | |
| APP SETTINGS | SET > App Settings: the pages and apps with settings in a view of their own, a row each (above) | right column | SET (its row) | a card app not on the card: its row greyed, "not installed" |
| QUICK MENU | QUICK key, from the radio's screen or any page (again: closed) | right column | radio | in LSB and USB: SSB RX (SSB, DSB, ISB) and ISB Listen (Both, USB, LSB), a touch steps each, greyed without ShackBox's DSP program, refused while transmitting (docs/DSB_ISB.md); in the other non-DV modes: one row, "not yet in this mode" |
| FUNCTION | SET > Function | right column | SET (Function row) | Beep Level steps OFF, 20..100 % (app/beep.h); Call Alert and Picture Alert step ON, NO BEEP, OFF (docs/CALL_ALERT.md, app/pic_alert_ui.h) |
| TIME SET | SET > Time Set | right column | SET (Time Set row); while editing: stops editing | NTP Function opens its panel over the list (app/ntp_ui.h: ON/OFF, four servers, a typed name, the last answer; EXIT closes the panel first); UTC Offset Mode switches Manual / Auto (GPS) in place; UTC Offset is set with the MAIN dial in Manual only (a note in Auto); Time Zone and the clock rows are read-only (note) |
| DV MODES | SET > DV Modes | right column | SET (DV Modes row) | |
| DV MY STATION | SET > DV My Station | right column | SET (its row); entry open: closes it | |
| Popups on the radio's screen (MODE, FILTER, SPAN, TS, BAND, FUNCTION, MULTI, SCOPE VIEW) | their keys or touches | card bottom right | closes it | |

DV MY STATION's rows: My Call Sign, My Call Note (D-STAR), **TX Message
(D-STAR)** (20 characters sent in the slow data of every D-STAR
transmission; empty, none; ENT on the radio only, the web keyboard's ENT
is not taken for it), DMR ID, NXDN ID, P25 Unit ID.

FUNCTION's rows, top to bottom: REF Adjust, MAIN Dial Auto TS, Auto Power
OFF, Beep Level, Screen Capture, **Transmit**, **Max TX Power**, PTT Lock,
**Busy Lockout**, Time-Out Timer, TX Protection, TX Band Plan, RDS, FT8 in Background, Mode
Labels on Scope, SSB Filter Shape, CW Filter Shape, **Instant Replay**,
**CI-V USB**, **CI-V Address**, **USB Audio**, **Web PTT**, **FPGA**,
**FPGA Running**, **TX on Test FPGA**, **Emergency Key**, **GPS Logger**,
**GPS Log Interval**, **GPS Log Format**.

FUNCTION's **GPS Logger** row keeps the radio's GPS track on the card
(docs/TRACK.md): a touch steps OFF (the default, and what every older
settings file reads) and ON; saved in the settings (byte 396), so the
logger goes on by itself after a restart, in a new file. **GPS Log
Interval** steps Auto (a point when the radio moved 25 m or turned, a
heartbeat every 5 minutes while parked), 1 s, 5 s, 10 s, 30 s, 60 s
(byte 397); **GPS Log Format** GPX (the default) or CSV (byte 398). A
change of either while ON closes the file and starts the next. The GPS
page's **Track** row shows the logger and turns it on or off the same way.
While ON it takes about 6 KB from the heap (none while OFF). Receive only.

FUNCTION's **CI-V USB** row adds a second serial port, for PC programs
that speak Icom's CI-V (wfview, hamlib), next to the console on the USB
cable (docs/CIV.md). A touch steps OFF (the default, and what every older
settings file reads) and ON; the USB cable is detached and attached again
at once, so that the PC sees the new layout (the console goes for a
moment). Saved in the settings (byte 384). **CI-V Address** steps A4h
(the IC-705's, the default) and a few other Icom radios' (94h, A2h, 98h,
88h, 70h) for programs that know only those (byte 385). Receive only: the
PC can read and tune the receiver, never key it or change a transmit
setting.

FUNCTION's **USB Audio** row makes the radio a USB sound card's input on
the same cable: the receive audio to the PC (WSJT-X, fldigi), 16 kHz mono
(docs/USB_AUDIO.md). A touch steps OFF (the default, and what every older
settings file reads) and ON; the USB cable is detached and attached again
at once, as for CI-V USB. Saved in the settings (byte 386). While ON it
takes 4 KB from the heap (none while OFF; if the heap has not the room it
stays OFF and SET > Connectors says so). Receive only: there is no way
for the PC to send audio to the radio.

FUNCTION's **Emergency Key** row: OFF (the default), CALL x5, CALL x4 and
round; saved in the settings (byte 382, OFF in every older file). Set, the
CALL key pressed quickly that many times opens MENU > FIELD >
EMERGENCY's confirm screen from any page (docs/EMERGENCY_MODE.md); CALL's
own presses are then taken (no "not yet" note).

FUNCTION's **Web PTT** row lets the radio's web page show a PTT key
(docs/WEB_PTT.md). A touch steps OFF (the default, and what every older
settings file and a reset read) and ON; saved in the settings (byte 399).
ON holds for this start only: after every power-on or restart Web PTT
is OFF until the row is touched to ON again (Bruce, 2026-12-26). ON alone
keys nothing: the page's PTT also needs Transmit ON, the console
password set in WIFI.TXT, and a login to the gate; every keying still goes
through tx_guard (power cap, SWR trip, time-out timer, watchdogs). The
audio is the radio's own microphone.

FUNCTION's **Instant Replay** row keeps the last seconds of receive audio
for the SPEECH key to play again or save (docs/REPLAY.md). A touch steps
OFF (the default), 10 s, 20 s, 30 s, 60 s and round; saved in the settings
(byte 350). The store comes from the heap while it is on (30 s: about
122 KB) and goes back when it is OFF; if the heap has not the room, the
row says "30 s: no room" and a note says so, and nothing is kept until the
row is touched again.

FUNCTION's **FPGA** row chooses the FPGA design the radio starts on:
Open705, `\IC-705\FPGATEST.BIN` (the default: a new card, and
every settings file older than the row, start on it), or Stock (a Stock
saved in the settings stays Stock). A touch switches it; it is saved in the
settings (byte 348) and used at the next start, and the screen asks
whether to restart now. **FPGA Running** shows which one runs and whether
a restart would change it (a touch offers the restart); stock's runs
whenever FPGATEST.BIN is missing or does not start (`FPGA.BIN` from the
card, else the radio's own flash), and the screen and the log say so. The release's own design is
known by its size and SHA-256 (`TXG_RELEASE_FPGA_*`, the one pin, in
drivers/tx_guard.h; `tools/test_fpga_pin.py` holds it to the release
tool's; Bruce, 2026-12-26): on it the names say "Open705", the status bar
shows no tag, transmit works as on stock's and **TX on Test FPGA** is
greyed ("-"). On any other `FPGATEST.BIN`, one that could not be hashed
included, the names say "Open705 (test)", the status bar shows "TEST FPGA"
and every keying is
refused ("test FPGA, not allowed yet", tx_guard's TXG_TEST_FPGA) until
**TX on Test FPGA** is touched and confirmed on the radio itself; that is
not saved and is asked again at every start. It applies alongside the
Transmit row: Transmit OFF is checked first, and with Transmit ON the
test FPGA still refuses until allowed (drivers/tx_guard.h,
app/fpga_choice.h). The decisions are host-tested in
tests/test_fpga_choice.c and tests/test_tx_guard.c, and the transmit path
in tools/test_tx_paths.py.

FUNCTION's **Transmit** row is the master transmit switch: OFF after a
fresh install, a settings reset or an update from an older version, until
the operator turns it ON here (a touch switches it); then it stays as left,
over a power-off too (byte 344, Bruce, 2026-12-26), saved at once. A damaged
or missing settings file (of the two), a settings copy loaded, a settings file sent by `put`, or no
card: OFF. After a start, whatever keys
by itself or from away also waits for a touch on the radio
(docs/TX_WATCHDOG.md, 2b). The row only sets
the value: tx_guard refuses every transmit request while it is OFF, the
note "transmit is off (SET > Function)" shows instead of keying, and a
transmission in progress is cut when it goes OFF (drivers/tx_guard.h,
app/tx_enable.h). **Max TX Power** is the ceiling, in percent, that no
feature or the RF POWER knob goes above: 1 % unless raised; a touch steps
it 1, 2, 5, 10, 25, 50, 100 % and round again. The build's own 10 % limit
still applies (the row shows what is in force). Both are host-tested in
tests/test_tx_enable.c and tools/test_tx_paths.py; see docs/install.md.

FUNCTION's **TX Band Plan** row is the transmit band plan in force, as the
console's `tx region` (drivers/tx_guard.h): US, Japan, UK, EU (CEPT) or
Narrowest. An E radio starts on the plan its destination code gives
(app/radio_region.h: the US radio's code the US plan, any other code the
narrowest) unless the operator chose one, which the settings keep (byte
313). A touch steps only to a narrower plan, the next one in the order US,
Japan, UK, EU, Narrowest that tx_guard lets the screen choose (narrowing is
allowed from anywhere); with none left, the touch shows "Wider plans: USB
console only: tx region us|uk|eu|jp". Widening (or a sideways change, as
US to UK) is the USB console's alone, and only with Transmit OFF. On a J
radio the row is greyed, "Japan (locked)". The row's decisions are
`menu_nav_region` (menu_nav.c), host-tested in tests/test_menu_nav.c
against tx_guard's own rules.

FUNCTION's **Mode Labels on Scope** row (OFF by default; a touch switches
ON / OFF, saved in the settings) labels signals on the band scope with the
mode detector's guesses (app/autoid.h), in all four views. A touch on a
label opens that mode's receive page set to the signal: CW, RTTY, PSK
(PSK31 or PSK63), HELL (these three are apps: the tones are kept in the settings first, where the app reads them), FT8
(in FT4 on FT4's dials), WSPR, SSTV, APRS (FM on 2 m) or BBS; EXIT goes
back as from MENU. The dial moves only when the signal is outside the
page's tone range, and a note says so. While FT8, FT4 or WSPR have the
receivers' work area (FT8 in Background, say) the labels pause and the
scope says so. The choices are `autoid_open` (autoid.c), host-tested in
tests/test_autoid.c.

## Pages from RADIO, DV, MAPS and TOOLS

The EXIT column says where the page goes back to when it was opened from
its own tile (from somewhere else: there, see Back above), and what closes
first.

| Page | How it opens | Return key | EXIT | Rows/keys not there yet |
|---|---|---|---|---|
| MEMORY | MENU > RADIO > MEMORY | right column | RADIO | tone/offset (not built) |
| MEMORY > CHIRP | MEMORY's CHIRP key: a panel over the page (IMPORT / EXPORT / BACK; IMPORT confirms before it writes, EXPORT asks before it replaces `\SHACKBOX\CONFIG\CHIRP.CSV`; docs/CHIRP.md) | BACK, CANCEL or OK on the panel | RADIO (a staged import is let go) | stock IC-705 memory CSV (columns unknown) |
| SCAN | MENU > RADIO > SCAN; SCAN key | right column | RADIO (a scan runs on the radio's screen; any key but the AF knob's push stops it) | |
| SCAN > SCANNER | SCAN's SCANNER key; SCAN while the scanner runs (receive only: groups, priority, hold, lockout, the heard log; docs/SCANNER.md) | right column | RADIO (the scanner runs on; its chip or any key but the AF knob's push stops it) | trunking (phase 2) |
| MPAD | MENU > RADIO > MPAD; MPAD key | right column | RADIO | |
| METER | MENU > RADIO > METER | right column | RADIO | |
| SWR | MENU > RADIO > SWR | right column | RADIO | sweep keys TX-locked (note) |
| AUDIO | MENU > RADIO > AUDIO | right column | RADIO | |
| RECORD | MENU > RADIO > RECORD | right column | RADIO | |
| SCOPE | MENU > RADIO > SCOPE | (closes the menu) | | |
| DV MEMORY | MENU > DV > DV MEMORY | right column | DV | |
| CS | MENU > DV > CS | right column | DV; keyboard or RX>CS list first | |
| CD (RX HISTORY) | MENU > DV > CD; QUICK > RX History | its own | radio | |
| CALLS TO YOU | the status bar's CALL (while a call to us is not seen); QUICK in the digital voice modes; the note's touch when the caller is not known | bottom right; EXIT | what was open | closes when sending begins; refused while sending or armed (note) |
| DV AUTO REPLY | MENU > DV > DV A-RPLY | bottom right | DV | TX-locked text |
| HOTSPOT | MENU > DV > DV GW | right | DV; keyboard first | TX-locked text; LINK refused while SCOUT runs (note); TERM: Network Terminal, the radio's microphone to the linked network over Wi-Fi, never on the air, locked until `netterm unlock` on the USB console (docs/NET_TERMINAL.md) |
| PICTURE | MENU > DV > PICTURE | right column | DV; viewer or SEND first | SEND (the picture made ready, then a touch on the page's own SEND): bench-locked (note); STOP ends it; with the page left it goes on, a strip with STOP on every page |
| GPS | MENU > MAPS > GPS | bottom left | MAPS | |
| DTMF | MENU > TOOLS > DTMF | bottom right | TOOLS; keypad first | SEND TX-locked (note). The return key stays visible with the keypad open and leaves without keeping the edit |

## SET groups

Each of these, opened from SET, goes back to SET, landing on its own row;
opened from a folder's settings tile (DV's SETTINGS, CW's KEY SET), back
there. FUNCTION, TIME SET, DV MODES and DV MY STATION are in the table
further up.

| Page | How it opens | Return key | EXIT | Rows/keys not there yet |
|---|---|---|---|---|
| TONE CONTROL/TBW | SET > Tone Control/TBW | bottom right | SET | |
| MY STATION | SET > My Station | bottom right | SET; keyboard first | |
| DV SET | SET > DV Set | right | SET | code squelch (greyed, "not yet") |
| DV REPEATER MONITOR | SET > DV Repeater Monitor Set | bottom right | SET | |
| QSO/RX LOG | SET > QSO/RX Log | bottom right | SET | |
| CONNECTORS | SET > Connectors | right | SET | |
| DISPLAY | SET > Display | bottom right | SET; Start-up Morse's keyboard first | Start-up Morse below |
| BLUETOOTH SET | SET > Bluetooth Set | bottom right | SET | SEARCH and PAIR follow stock's frames, not yet tried on the radio |
| WLAN SET | SET > WLAN Set | bottom right | SET; list or keyboard first | |
| SD CARD | SET > SD Card | bottom right | SET | keys greyed while busy or without a card (the status line says why) |
| OTHERS | SET > Others | bottom right | SET | Touch Cal., Clone, Reset ("not yet" labels) |
| SETUP WIZARD | SET > Setup Wizard (the last group); by itself once at the first power-up with a settings file that has not seen it (app/setup_ui.h) | none: BACK / SKIP / NEXT, FINISH on the last screen (SKIP, FINISH: to the radio) | SET (marks it seen) | EDIT and WLAN SET open MY STATION / WLAN SET, whose return key and EXIT come back to the wizard's screen; NARROWER only narrows the band plan (greyed when nothing is narrower) |
| BATTERY | SET > Battery | bottom right | SET | |
| KEYER SET | SET > Keyer Set; MENU > CW > KEY SET | right column | SET (its row), or the CW folder; while a value is being changed: stops that | |
| REF ADJUST | SET > Function > REF Adjust | bottom left | FUNCTION | |
| DV MODE (a mode) | SET > DV Modes > a mode | right | DV MODES (its row) | |
| dPMR (card app DPMR.BIN) | MENU > DV, its second page; SET > DV Modes (the last row) | right | the one it was opened from; the radio back on the frequency and mode it had | receive only: every keying refused while open; voice untested (docs/DPMR.md) |

### SET > Display > Start-up Morse

`Start-up Morse  [ ON ] [ OFF ] [ HAPPY HOLIDAYS DE W1BAW ]`
(`src/app/startup_cw.h`, `src/app/display_ui.c`). A greeting played in
Morse at power-up **from December 24 to January 1** (the radio's local date:
the GPS's UTC time with SET > Time Set's offset, Manual or Auto; before the
GPS has it, the clock chip's date when that is sure), on the
**speaker only**, at 20 WPM, at the CW pitch (MULTI's CW PITCH) and the
AF gain. It never transmits: it is receive audio on MENU > CW >
MORSE's side tone line.

- **ON** (the default on a new card and for every older SETTINGS.BIN,
  bytes 728..759, docs/SETTINGS_MAP.md) / **OFF**. Touching ON shows a
  note saying it plays on Dec 24 to Jan 1 only.
- **The text key** shows what would play and opens a keyboard (capitals,
  digits, space, the Morse punctuation and a `{MYCALL}` key; 30
  characters). The default text is `HAPPY HOLIDAYS DE {MYCALL}`:
  `{MYCALL}` becomes SET > My Station's call when it plays (the one the
  KEYER memories use), so Bruce's radio plays "HAPPY HOLIDAYS DE W1BAW";
  with no call set it plays "HAPPY HOLIDAYS" (no dangling DE). The token
  stays a token in the settings: the call is never written into the text.
  EXIT closes the keyboard first, without saving.
- **Left out** (the log's `xmas` line says why): OFF; not Dec 24 or 25
  locally; no current GPS time within 20 s of the radio being up (the
  radio has no clock of its own); back from an app (not a power-up); AF
  gain 0; the audio on a Bluetooth headset alone (SET > Bluetooth Set's
  AF output, or Auto with a headset connected; with "both" the speaker
  plays it); a key, dial or touch before it starts; the MORSE page open.
- **No start-up delay:** the gui task looks every 0.1 s and starts it
  2.5 s after the radio is tuned (the start screen gone).
- **Stops at once** on any key, dial (but AF, the volume) or touch, the PTT (microphone or
  Bluetooth headset), the KEY jack's paddle (read in CW modes), or any
  transmission; it does not come back until the next power-up.

## The modes and apps in the folders

Each page below goes back to the folder it was opened from (see Back
above), on the page of tiles with its tile, except CLOCK (the radio's
screen). MENU's old third page and DIGITAL's seven pages of tiles are no
more: what was on them is in the folders, once.

| Page | Folder, tile | Return key | EXIT | Rows/keys not there yet |
|---|---|---|---|---|
| FT8 | DIGITAL, tile 1 | right column | DIGITAL | CQ / REPLY TX-locked (note); the mode key (under RETURN) cycles FT8, FT4 and JT65 (60 s periods); JT9 not yet (RAM) |
| CW | CW, tile 1 ("DECODER") | right column | CW | |
| RTTY (card app RTTY.BIN) | DIGITAL, tile 5 | bottom right | DIGITAL | TX line locked until its bench check |
| PSK (card app PSK.BIN) | DIGITAL, tile 6 | bottom right | DIGITAL | TX line locked until its bench check |
| WSPR | DIGITAL, tile 4 | right column | DIGITAL | |
| APRS | PACKET, tile 1 | right column | PACKET | receive only; TUNE becomes QSY for 2 minutes when a frequency is heard (docs/APRS_NOTICES.md); messages to my call shown, never answered |
| BBS | PACKET, tile 3 | right column | PACKET | "BBS OFF" TX-locked |
| HELL | DIGITAL, tile 8 | right column | DIGITAL | TX-locked text |
| SSTV | DIGITAL, tile 9 | right column | DIGITAL; saved pictures first (EXIT also drops a SEND being picked) | SEND key: "TX locked" until its bench check (GEN_TX_BENCH_SSTV) |
| HOME | TOOLS, tile 6 | bottom right | TOOLS | |
| CLOCK | MAPS, tile 1 | bottom right | the radio (straight back, by design) | |
| DMM | TOOLS, tile 5 | bottom right | TOOLS; a picked alarm limit let go first | |
| NAVTEX (card app NAVTEX.BIN) | LISTEN, tile 1 | bottom right | LISTEN | receive only |
| SAT (card app SAT.BIN) | FIELD, tile 6 | bottom right | FIELD; TRACK goes off with the page | receive only: no uplink, no transmit (docs/SAT.md) |
| POTA | FIELD, tile 1 | bottom right | FIELD; a call or reference being typed first | receive and logging only: SPOT only queues on the card, spot lists from the card (Wi-Fi is phase 2, docs/POTA_SOTA.md) |
| SCOUT | MAPS, tile 9 | bottom right | MAPS (Scout runs on with the page closed); MAP opens CLOCK | receive only: FT8 band watch, the scan on the CLOCK map (docs/SCOUT.md) |
| FOX (card app FOX.BIN) | FIELD, tile 5 | bottom right | FIELD; the run ends with the page (the track on the card is kept) | receive only (docs/FOX.md); ATT on V/UHF: a note (HF only so far) |
| ACARS (card app ACARS.BIN) | LISTEN, tile 2 | bottom right | LISTEN; the reader closes first; the radio back on the frequency and mode it had | receive only (docs/ACARS.md); positions as text, not on the map |
| CONTEST | FIELD, tile 2 | bottom right | FIELD; the keyboard closes first | logging only: no keyer, never tunes (docs/CONTEST.md); the log is on the card, read back when it opens |
| EMERGENCY | FIELD, tile 4 | bottom right | FIELD (the confirm screen: CANCEL; opened by the Emergency Key: the radio); the backlight, the screen saver and the frequency and mode put back | receive and logging only (docs/EMERGENCY_MODE.md); ICS-213 entry not yet |
| POCSAG | LISTEN, tile 4 | bottom right | LISTEN; the reader closes first; the radio back on the frequency and mode it had | receive only: every keying refused while open (docs/POCSAG.md) |
| AIS | LISTEN, tile 3 | bottom right | LISTEN; the reader closes first; the radio back on the frequency and mode it had | receive only: every keying refused while open; needs a wider DSP channel to hear any but near ships (docs/AIS.md) |
| RPT DIR | DV, tile 5 | bottom right | DV; a search under way stopped | receive only (docs/RPTDIR.md): your own REPEATER.CSV; a touch tunes to the output and sets its shift and tone; nothing keys |
| VOICE MEM | RADIO, tile 3 | bottom right | RADIO; a recording stopped unsaved, a clip playing stopped | receive audio only, played to the speaker (docs/VMEM.md); SEND locked (no ARM transmit audio yet); no microphone recording |
| DR | DV, tile 3 | bottom right | DV; a call or reflector being typed first | sets MENU > CS's route; the PTT keys as before (through tx_guard); USE sets DUP and the offset too; a repeater with an input offset is locked until its bench check (docs/DR.md) |
| KEYER | CW, tile 2 ("CW MEM") | bottom right | CW; a call or number being typed first | SEND keys CW in CW and CW-R through `cw_key_send()` and tx_guard (refused while Transmit is OFF; not yet bench-checked on the air, docs/KEYER.md); memories edited in KEYER.TXT |
| TUNER | TOOLS, tile 7 | bottom right | TOOLS; a tune stopped | the antenna and its tuner, tested and set up (docs/TUNERS.md): TEST shows the SWR and the power on bars whenever the radio transmits, whoever keyed it, and keys nothing; TUNE is TX-locked (`TUNER_BENCH_OPEN` 0) and says so on the key; SETUP's TUNER (OFF, ATU-10, T1, Z-100+, OTHER, BY HAND) and POWER (1, 2, 3 W) are kept |
| FIELD DAY | FIELD, tile 3 | bottom right | FIELD; a call or exchange being typed first; the network stops with the page and its log's memory is given back (the others send it again) | logging only, never keys or tunes (docs/FIELDDAY.md); the node and last entry number in SETTINGS.BIN |
| OLIVIA (card app OLIVIA.BIN) | DIGITAL, tile 7 | bottom right | DIGITAL; the TX line closes first; a line being sent stopped | TX line locked until its bench check (GEN_TX_BENCH_OLIVIA); our own waveform, untested against other Olivia programs; FT8 (page, Scout, Background) gives way while it is open |
| JS8, JT9, CW SKIM, WEFAX (card apps) | DIGITAL (JS8, JT9, WEFAX), CW (CW SKIM) | EXIT key | its folder | JS8's and JT9's send TX-locked; the others receive only |
| XARA (card app XARA.BIN) | PACKET, tile 9 | EXIT key | PACKET | send TX-locked |
| HAMCLOCK (card app HAMCLOCK.BIN) | MAPS, tile 2 | EXIT key | MAPS | display only |
| FREEDV (card app FREEDV.BIN) | DV (its second page), tile 2 | EXIT key | DV | send TX-locked |
| WEATHER (card app WEATHER.BIN) | MAPS, tile 6 | bottom right | MAPS; a file being read let go | forecast, alerts, conditions and space weather, fetched over Wi-Fi while it is open (docs/WEATHER.md); why there is no fresh data; what it would fetch (nothing is fetched); TEMP/WIND/PRESS/DIST units kept (byte 860) |
| PRESETS | RADIO, tile 10 | bottom right | RADIO; a file being read let go | one-tap presets (docs/PRESETS.md): a touch tunes frequency, mode and filter and opens the preset's page; never turns Transmit on, never keys; its mode settings shown, not set; no editor yet |
| MORSE | CW, tile 4 | its return key | CW; settings saved, the paddle back to the keyer | the Morse trainer and its game: the speaker's side tone only, never keys (docs/MORSE.md) |

## Keys on the radio's screen

| Key | What it does |
|---|---|
| MENU / QUICK / FUNCTION / M.SCOPE / EXIT | MENU, QUICK MENU, the FUNCTION popup, the scope on or off; EXIT closes a popup, otherwise hides the scope. While an instant replay plays, EXIT stops it first, on any page, and does nothing else |
| SCAN, MPAD | open the SCAN and MPAD pages |
| RIT/dTX | let go within 1 s: RIT on/off; held 1 s: dTX (XIT) on/off, saved. While either is on, MULTI moves their shared offset (+-9.99 kHz) and MULTI held 1 s clears it; the label says RIT, dTX or R+dTX |
| MULTI push, AF push, MIC UP/DN | the MULTI popup (held 1 s: MENU), RF/SQL, a tuning step |
| XFC | held: the receiver on the transmit frequency (dTX, SPLIT), back when let go; with SPLIT on the MAIN dial moves SPLIT's TX frequency meanwhile. Receive only |
| SPEECH | instant replay (docs/REPLAY.md): let go within 1 s, plays the last seconds heard, or stops them; held 1 s, saves them to the card as a RECORD recording. A note says what came of it (OFF, nothing heard, transmitting, a digital voice mode) |
| CALL | "not yet" note; with SET > Function > Emergency Key set, its quick presses open EMERGENCY's confirm screen (docs/EMERGENCY_MODE.md) |
| TWIN PBT push, MIC V/M, MIC 4th key | "not yet" note |
| AUTO TUNE, VOX | transmit features: refused, locked |

## Bluetooth Set's loose ends (2026-12-16)

**Fixed:**
- The paired list showed only three devices, so a fourth (for example the
  Inrico mic, once it is paired) could not be picked. The MAIN dial now
  scrolls the list.
- Touching the headset that is already connected did nothing; it now says so.
- Picking a headset while Bluetooth is OFF said "Connecting..."; it now says
  Bluetooth is OFF.
- The pairing line now gives a note when touched.
- `bt st` now reports the AF Output choice.
- A connect with no answer now logs one line instead of three.

**Since (2026-12-19, branch bt-scan):** SEARCH, PAIR, FOUND/PAIRED, and YES /
NO while the module asks for a PIN or passkey, from the frames stock 1.41
builds and takes (docs/ic705/BT_FRAMES.md). Not yet tried on the radio.

**Still open:**
- Search and pairing on the radio: the frames are read from stock, never seen.
- The Inrico mic's PTT is untested until it is paired in the stock firmware.
