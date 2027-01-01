# The MENU pages: how each opens, and the way back

Every page has a return key on screen, and EXIT does the same as that key.
Pressing EXIT again and again always ends on the radio's screen, in four
presses at most (DV MODE > DV MODES > SET > MENU > the radio).

Where EXIT and each return key go is set in one table,
`src/app/menu_nav.c`. Both call the same function (`go_back()` in
`menu_ui.c`), so they cannot disagree. `src/tests/test_menu_nav.c` walks the
table and checks:
- from every page, EXIT reaches the radio's screen without going round in a
  circle;
- every SET group and DIGITAL mode opens a page, and that page goes back to
  its list (SET's row it was opened from; DIGITAL's tile page with its
  tile);
- every DIGITAL mode is on exactly one of DIGITAL's tiles;
- every page can be opened from somewhere and has a name.

On the radio, the console's `ui page` reports which page is open (and
whether a popup is over it). The nightly UI test uses this.

`ui open NAME` opens a page by that name, from anywhere: the names `ui
page` gives (`ui open KEYER`, `ui open "QSO/RX LOG"` as `ui open
qso/rx_log`), MENU 2's tile names (`DV GW`, `DV A-RPLY`), `WL GW`, `MENU`
(MENU 1) and `DIGITAL 1` .. `DIGITAL 6` (DIGITAL's tile pages); case is
ignored and `_` stands for a space. Popups over the screen close first.
It answers `ok`, or `unknown page; pages:` and the names; `ui open` alone
lists them. It opens the page as a touch on its tile would (a list on its
first row, EMERGENCY on its confirm screen) and nothing more: it presses
nothing on the page, changes no setting and cannot reach a transmit
action (`tests/test_menu_nav.c` checks the names, `tools/test_ui_open.py`
the code between the console and the page). The simulator's scripts take
it too.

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
pages (MENU, DIGITAL) it moves a blue mark from tile to tile and on to the
next page. Pages with a use of their own for it (FT8's decodes, CW's pitch,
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
| MENU 1 / 2 / 3 | MENU key; MENU: the next page (after 3: 1); the MAIN dial a page a detent; a page number's touch | bottom right | radio | MENU 1's VOICE tile opens VOICE MEM (back: MENU 1); in CW it is KEY SET (KEYER SET) |
| SET | MENU > SET (either page); MENU key on QUICK | right column, bottom | MENU 1 | none: every group opens something |
| QUICK MENU | QUICK key (again: closed) | right column | radio | in LSB and USB: SSB RX (SSB, DSB, ISB) and ISB Listen (Both, USB, LSB), a touch steps each, greyed without ShackBox's DSP program, refused while transmitting (docs/DSB_ISB.md); in the other non-DV modes: one row, "not yet in this mode" |
| FUNCTION | SET > Function | right column | SET (Function row) | Beep Level steps OFF, 20..100 % (app/beep.h); Call Alert and Picture Alert step ON, NO BEEP, OFF (docs/CALL_ALERT.md, app/pic_alert_ui.h) |
| TIME SET | SET > Time Set | right column | SET (Time Set row); while editing: stops editing | NTP ("not yet"); UTC Offset Mode switches Manual / Auto (GPS) in place; UTC Offset is set with the MAIN dial in Manual only (a note in Auto); Time Zone and the clock rows are read-only (note) |
| DV MODES | SET > DV Modes | right column | SET (DV Modes row) | |
| DV MY STATION | SET > DV My Station | right column | SET (its row); entry open: closes it | |
| DIGITAL | MENU 2 > DIGITAL: six pages of tiles (below); the MAIN dial or a page number: another page | bottom right | MENU 2 | |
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
CALL key pressed quickly that many times opens MENU > DIGITAL >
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

## Pages from MENU

| Page | How it opens | Return key | EXIT | Rows/keys not there yet |
|---|---|---|---|---|
| MEMORY | MENU 1 > MEMORY | right column | MENU 1 | tone/offset (not built) |
| MEMORY > CHIRP | MEMORY's CHIRP key: a panel over the page (IMPORT / EXPORT / BACK; IMPORT confirms before it writes, EXPORT asks before it replaces `\SHACKBOX\CONFIG\CHIRP.CSV`; docs/CHIRP.md) | BACK, CANCEL or OK on the panel | MENU 1 (a staged import is let go) | stock IC-705 memory CSV (columns unknown) |
| SCAN | MENU 1 > SCAN; SCAN key | right column | MENU 1 (a scan runs on the radio's screen; any key stops it) | |
| SCAN > SCANNER | SCAN's SCANNER key; SCAN while the scanner runs (receive only: groups, priority, hold, lockout, the heard log; docs/SCANNER.md) | right column | MENU 1 (the scanner runs on; its chip or any key stops it) | trunking (phase 2) |
| MPAD | MENU 1 > MPAD; MPAD key | right column | MENU 1 | |
| METER | MENU 1 > METER | right column | MENU 1 | |
| SWR | MENU 1 > SWR | right column | MENU 1 | sweep keys TX-locked (note) |
| AUDIO | MENU 1 > AUDIO | right column | MENU 1 | |
| RECORD | MENU 1 > RECORD | right column | MENU 1 | |
| SCOPE | MENU 1 > SCOPE | (closes the menu) | | |
| DV MEMORY | MENU 2 > DV MEMORY | right column | MENU 2 | |
| CS | MENU 2 > CS | right column | MENU 2; keyboard or RX>CS list first | |
| CD (RX HISTORY) | MENU 2 > CD; QUICK > RX History | its own | radio | |
| CALLS TO YOU | the status bar's CALL (while a call to us is not seen); QUICK in the digital voice modes; the note's touch when the caller is not known | bottom right; EXIT | what was open | closes when sending begins; refused while sending or armed (note) |
| DV AUTO REPLY | MENU 2 > DV A-RPLY | bottom right | MENU 2 | TX-locked text |
| HOTSPOT | MENU 2 > DV GW | right | MENU 2; keyboard first | TX-locked text; LINK refused while SCOUT runs (note); TERM: Network Terminal, the radio's microphone to the linked network over Wi-Fi, never on the air, locked until `netterm unlock` on the USB console (docs/NET_TERMINAL.md) |
| PICTURE | MENU 2 > PICTURE | right column | MENU 2; viewer or SEND first | SEND (the picture made ready, then a touch on the page's own SEND): bench-locked (note); STOP ends it; with the page left it goes on, a strip with STOP on every page |
| GPS | MENU 2 > GPS | bottom left | MENU 2 | |
| DTMF | MENU 2 > DTMF | bottom right | MENU 2; keypad first | SEND TX-locked (note). The return key stays visible with the keypad open and leaves without keeping the edit |

## SET groups

Each of these goes back to SET, landing on its own row.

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
| REF ADJUST | SET > Function > REF Adjust | bottom left | FUNCTION | |
| DV MODE (a mode) | SET > DV Modes > a mode | right | DV MODES (its row) | |
| dPMR (card app DPMR.BIN) | DIGITAL 6, tile 2; SET > DV Modes (the last row) | right | the one it was opened from; the radio back on the frequency and mode it had | receive only: every keying refused while open; voice untested (docs/DPMR.md) |

### SET > Display > Start-up Morse

`Start-up Morse  [ ON ] [ OFF ] [ HAPPY HOLIDAYS DE W1BAW ]`
(`src/app/startup_cw.h`, `src/app/display_ui.c`). A greeting played in
Morse at power-up **from December 24 to January 1** (the radio's local date:
the GPS's UTC time with SET > Time Set's offset, Manual or Auto; before the
GPS has it, the clock chip's date when that is sure), on the
**speaker only**, at 20 WPM, at the CW pitch (MULTI's CW PITCH) and the
AF gain. It never transmits: it is receive audio on MENU > DIGITAL >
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

## MENU 3

ShackBox's own page of MENU: the DIGITAL modes used most, a touch each
instead of MENU 2 > DIGITAL > a page > the tile: FT8, APRS, CW, CW MEM (KEYER),
MORSE / CLOCK, SCOUT, POTA, SAT, SET. A page opened here goes back to
MENU 3 (`menu_nav_back_via`), CLOCK still to the radio's screen; the same
page opened from DIGITAL goes back to DIGITAL.

## MENU 2 > DIGITAL

DIGITAL is six pages of tiles, laid out as MENU's (5 x 2, the page
numbers and the return key under them), a group a page
(`menu_digi_tiles` in `src/app/menu_nav.c`):

| Page | Tiles |
|---|---|
| 1 Decoders | FT8, CW, RTTY, PSK, OLIVIA / WSPR, HELL, SSTV, NAVTEX, ACARS |
| 2 Data and links | APRS, AIS, POCSAG, BBS, ARDOP / WINLINK, WL GW (WL GATEWAYS), PC TX, XARA, HOME |
| 3 Maps and field | CLOCK, SAT, POTA, SCOUT, FOX / HAMCLOCK, CONTEST, FIELD DAY, EMERGENCY, WEATHER |
| 4 Tools | CW MEM (KEYER), MORSE, VOICE MEM, DMM, APPS / PRESETS, WWV, CODE PLUG, TUNER |
| 5 More decoders | JS8, JT9, CW SKIM, WEFAX |
| 6 Digital voice | FREEDV, dPMR, DR, RPT DIR |

A tile of a card app (`src/app/app_tiles.c`) whose file is not on the card is
dimmed and says "not installed"; its page says what to copy. Each app has a
picture of its own, the same one in the APPS list (`tools/test_menu_tiles.py`).

A touch opens the mode's page; a tile held shows what the mode is (the
list's old second column: "receive; send locked" and so on) and opens
nothing. The MAIN dial, a detent a page, or a page number's touch goes to
another page. Each mode's page goes back to DIGITAL on its own tile
page, except CLOCK (the radio's screen).

| Page | DIGITAL page, tile | Return key | EXIT | Rows/keys not there yet |
|---|---|---|---|---|
| FT8 | 1, tile 1 | right column | DIGITAL | CQ / REPLY TX-locked (note); the mode key (under RETURN) cycles FT8, FT4 and JT65 (60 s periods); JT9 not yet (RAM) |
| CW | 1, tile 2 | right column | DIGITAL | |
| RTTY (card app RTTY.BIN) | 1, tile 3 | bottom right | DIGITAL | TX line locked until its bench check |
| PSK (card app PSK.BIN) | 1, tile 4 | bottom right | DIGITAL | TX line locked until its bench check |
| WSPR | 1, tile 6 | right column | DIGITAL | |
| APRS | 2, tile 1 | right column | DIGITAL | receive only; TUNE becomes QSY for 2 minutes when a frequency is heard (docs/APRS_NOTICES.md); messages to my call shown, never answered |
| BBS | 2, tile 4 | right column | DIGITAL | "BBS OFF" TX-locked |
| HELL | 1, tile 7 | right column | DIGITAL | TX-locked text |
| SSTV | 1, tile 8 | right column | DIGITAL; saved pictures first (EXIT also drops a SEND being picked) | SEND key: "TX locked" until its bench check (GEN_TX_BENCH_SSTV) |
| HOME | 2, tile 10 | bottom right | DIGITAL | |
| CLOCK | 3, tile 1 | bottom right | the radio (straight back, by design) | |
| DMM | 4, tile 3 | bottom right | DIGITAL; a picked alarm limit let go first | |
| NAVTEX (card app NAVTEX.BIN) | 1, tile 9 | bottom right | DIGITAL | receive only |
| SAT (card app SAT.BIN) | 3, tile 2 | bottom right | DIGITAL; TRACK goes off with the page | receive only: no uplink, no transmit (docs/SAT.md) |
| POTA | 3, tile 3 | bottom right | DIGITAL; a call or reference being typed first | receive and logging only: SPOT only queues on the card, spot lists from the card (Wi-Fi is phase 2, docs/POTA_SOTA.md) |
| SCOUT | 3, tile 4 | bottom right | DIGITAL (Scout runs on with the page closed); MAP opens CLOCK | receive only: FT8 band watch, the scan on the CLOCK map (docs/SCOUT.md) |
| FOX (card app FOX.BIN) | 3, tile 5 | bottom right | DIGITAL; the run ends with the page (the track on the card is kept) | receive only (docs/FOX.md); ATT on V/UHF: a note (HF only so far) |
| ACARS (card app ACARS.BIN) | 1, tile 10 | bottom right | DIGITAL; the reader closes first; the radio back on the frequency and mode it had | receive only (docs/ACARS.md); positions as text, not on the map |
| CONTEST | 3, tile 7 | bottom right | DIGITAL; the keyboard closes first | logging only: no keyer, never tunes (docs/CONTEST.md); the log is on the card, read back when it opens |
| EMERGENCY | 3, tile 9 | bottom right | DIGITAL (the confirm screen: CANCEL; opened by the Emergency Key: the radio); the backlight, the screen saver and the frequency and mode put back | receive and logging only (docs/EMERGENCY_MODE.md); ICS-213 entry not yet |
| POCSAG | 2, tile 3 | bottom right | DIGITAL; the reader closes first; the radio back on the frequency and mode it had | receive only: every keying refused while open (docs/POCSAG.md) |
| AIS | 2, tile 2 | bottom right | DIGITAL; the reader closes first; the radio back on the frequency and mode it had | receive only: every keying refused while open; needs a wider DSP channel to hear any but near ships (docs/AIS.md) |
| RPT DIR | 6, tile 4 | bottom right | DIGITAL; a search under way stopped | receive only (docs/RPTDIR.md): your own REPEATER.CSV; a touch tunes to the output, shift and tone shown, not set (no duplex or CTCSS yet) |
| VOICE MEM | 4, tile 2 | bottom right | DIGITAL; a recording stopped unsaved, a clip playing stopped | receive audio only, played to the speaker (docs/VMEM.md); SEND locked (no ARM transmit audio yet); no microphone recording |
| DR | 6, tile 3 | bottom right | DIGITAL; a call or reflector being typed first | sets MENU > CS's route; the PTT keys as before (through tx_guard); USE sets DUP and the offset too; a repeater with an input offset is locked until its bench check (docs/DR.md) |
| KEYER | 4, tile 1 | bottom right | DIGITAL; a call or number being typed first | SEND keys CW in CW and CW-R through `cw_key_send()` and tx_guard (refused while Transmit is OFF; not yet bench-checked on the air, docs/KEYER.md); memories edited in KEYER.TXT |
| TUNER | 4, tile 9 | bottom right | DIGITAL; a tune stopped | an antenna tuner on a steady carrier, the ATU-10 (docs/TUNER_ATU10.md): TUNE is TX-locked (`TUNER_BENCH_OPEN` 0) and says so; TUNER (OFF, ATU-10) and POWER (1, 2, 3 W) are kept |
| FIELD DAY | 3, tile 8 | bottom right | DIGITAL; a call or exchange being typed first; the network stops with the page and its log's memory is given back (the others send it again) | logging only, never keys or tunes (docs/FIELDDAY.md); the node and last entry number in SETTINGS.BIN |
| OLIVIA (card app OLIVIA.BIN) | 1, tile 5 | bottom right | DIGITAL; the TX line closes first; a line being sent stopped | TX line locked until its bench check (GEN_TX_BENCH_OLIVIA); our own waveform, untested against other Olivia programs; FT8 (page, Scout, Background) gives way while it is open |
| JS8, JT9, CW SKIM, WEFAX (card apps) | 5, tiles 1 to 4 | EXIT key | DIGITAL | JS8's send TX-locked; the others receive only |
| XARA (card app XARA.BIN) | 2, tile 9 | EXIT key | DIGITAL | send TX-locked |
| HAMCLOCK (card app HAMCLOCK.BIN) | 3, tile 6 | EXIT key | DIGITAL | display only |
| FREEDV (card app FREEDV.BIN) | 6, tile 1 | EXIT key | DIGITAL | send TX-locked |
| WEATHER (card app WEATHER.BIN) | 3, tile 10 | bottom right | DIGITAL; a file being read let go | forecast, alerts, conditions and space weather, fetched over Wi-Fi while it is open (docs/WEATHER.md); why there is no fresh data; what it would fetch (nothing is fetched); TEMP/WIND/PRESS/DIST units kept (byte 860) |
| PRESETS | 4, tile 6 | bottom right | DIGITAL; a file being read let go | one-tap presets (docs/PRESETS.md): a touch tunes frequency, mode and filter and opens the preset's page; never turns Transmit on, never keys; its mode settings shown, not set; no editor yet |
| MORSE | 4, tile 2 | its return key | DIGITAL; settings saved, the paddle back to the keyer | the Morse trainer and its game: the speaker's side tone only, never keys (docs/MORSE.md) |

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
