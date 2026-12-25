# Beta.4 radio tests: the app kit and the moved pages

What the PC tests cannot show. Nothing here has run on a radio yet. Do all of
sections 1 to 4 with **Transmit OFF** (SET > Function > Transmit) and stop if a
step keys the radio.

You need APP.BIN, BOOT.BIN and the `APPS` folder from the same build on the
card. "Back" means EXIT, then ShackBox's screen within about 10 s.

## 1. Starting and coming back

| # | Do | Expect |
|---|---|---|
| 1 | MENU > DIGITAL > NAVTEX | "Starting", then the page, in about 10 s. Note the time |
| 2 | EXIT | DIGITAL, on the page with the NAVTEX tile. Transmit OFF |
| 3 | Take NAVTEX.BIN off the card, open DIGITAL page 1 | the tile is dim and says "not installed"; touched, the page names the file to copy; EXIT works |
| 4 | MENU > DIGITAL > APPS | every app on the card, each with its tile's picture, 8 a page; MORE and MULTI reach the last one |
| 5 | Start JT9 from APPS, EXIT | APPS again |
| 6 | In NAVTEX, turn AF, RF/SQL and MAIN | the level box as in ShackBox; the frequency moves. The knobs keep their places after EXIT |
| 7 | In NAVTEX, hold POWER 1 s | the radio turns off, and starts ShackBox next time |
| 8 | SET > Display: another theme and language, then NAVTEX | the same theme and language there |
| 9 | Every tile that is an app, on DIGITAL pages 1 to 6 | the app opens; EXIT comes back to the page its tile is on (FREEDV: page 6, Digital voice) |
| 10 | HAMCLOCK | no text is cut at the right edge, with a real GPS position |
| 11 | Start and leave an app ten times | ShackBox every time, nothing slower or lost |

## 2. The launch block (USB console)

| # | Do | Expect |
|---|---|---|
| 1 | `app` | the apps on the card |
| 2 | `app NAVTEX 517000 USB` | NAVTEX opens on 517.000 kHz USB |
| 3 | `app NAVTEX 999999999` | refused, still in ShackBox |
| 4 | `app XARA tx=1 power=100` | XARA opens, Transmit still OFF, power as it was |
| 5 | `info` in the app | the app's name, no launch block error |

## 3. Each app

| App | Do | Expect |
|---|---|---|
| NAVTEX | 518 kHz USB (517 dial), 10 minutes at night | text; a message with its station and subject; FILTER hides one; AUTO SAVE writes `\SHACKBOX\NAVTEX`. `navtex` on the console: no lost audio, spare stack above 2,000 |
| NAVTEX | change the centre, FILTER and AUTO SAVE, EXIT, open again | as you left them |
| ACARS | an airport or 131.550 MHz, 10 minutes | messages; the reader; CHAN; SAVE. After EXIT the radio is where it was before |
| FOX | a 2 m signal, GPS outside | strength moves with the signal; MARK, RUN, ATT and RF; a file in `\SHACKBOX\FOX` |
| SAT | with elements under a week old | passes match another program to a minute; TRACK follows a pass; the frequency stays after EXIT |
| CWSKIM, WEFAX, JT9, JS8, XARA | start each | receives as in beta.3 (these moved to the kit's radio calls); level and frequency shown |
| HELL | 40 m or 20 m USB, a Feld Hell signal or a recording | the letters run along the strip; MODE, AUTO, SLIP and CONTRAST work and are kept after EXIT. `hell` on the console: no lost audio, spare stack above 2,000 |
| HELL | Mode Labels on Scope ON, touch a "Hell" label | HELL opens with its tone on the signal |
| RTTY | 14.080 to 14.099 MHz USB or LSB, an RTTY signal | text; SHIFT, BAUD, REV, UOS, a touch on the waterfall and MULTI work and are kept after EXIT. `rtty`: no lost audio, spare stack above 2,000 |
| PSK | 14.070 MHz USB, a PSK31 signal | text; the AFC holds the signal; MODE, AFC, SQL and the carrier are kept. `psk`: the same |
| OLIVIA | 14.072 or 14.106 MHz USB, a signal or a recording | "locked" and text; MODE and CENTRE are kept; FT8 decodes again after EXIT. `olivia`: the same |
| RTTY, PSK | Mode Labels on Scope ON, touch an RTTY or PSK label | the app opens with its tones on the signal |
| SSTV | 14.230 MHz USB, a picture | it draws line by line; SAVE and AUTO SAVE write `\SHACKBOX\SSTV`; VIEW shows it. EXIT during a save: the file is whole |
| WEATHER | Wi-Fi on in ShackBox, GPS outside, then WEATHER | within a minute it has joined and the forecast comes (the first real test of Wi-Fi in an app). `wifi` on the console: connected; `weather`: answers taken. The web page and the network console do not answer meanwhile |
| WEATHER | EXIT, and ShackBox's Wi-Fi | ShackBox joins again by itself; do it five times: the module must start each time |
| WEATHER | Wi-Fi off in ShackBox, then WEATHER | it says so and shows the last data with its age |
| ARDOP | 20 m USB, ARDOP traffic or a second station calling | frames heard count up; CONNECT says it is locked; CALL and the bandwidth are kept after EXIT. `ardop`: no lost samples, spare stack above 2,000 |
| WINLINK | Wi-Fi on, PASS, ROUTE at the CMS, CONNECT | it joins, logs in and moves the mail (the first real CMS session); the messages are on the card after EXIT, and PASS must be typed again next time |
| WL GW | Wi-Fi on, your own API key, REFRESH; then IMPORT; then a row | the list comes, or says why not; the row tunes the receiver and ShackBox is there after EXIT; nothing keys |
| MORSE | GEN, ECHO with a paddle, KOCH, GAME, BOOK | the side tone in the speaker only, even in CW with Transmit ON and BK-IN on: the radio never keys. Settings and the book's place are kept after EXIT |
| POCSAG | in FM on an amateur pager channel, then POCSAG | it stays on that frequency; messages come up; the PTT is refused while it is open and works as before after EXIT (Transmit OFF: still OFF). `pocsag`: no lost samples, spare stack above 2,000 |
| AIS | near a harbour, 161.975 MHz | ships in the list and on RADAR (few: the channel is narrow); EXIT puts the radio back. `ais`: no lost samples, spare stack above 2,000 |
| dPMR | from DIGITAL and from SET > DV Modes | both open it, EXIT goes back to the one used; a dPMR446 handheld shows a call. `dpmr`: no lost samples, spare stack above 2,000 |

## 4. Self-test

The nightly self-test touches tiles that now start an app. It needs the patch
handed over with this change before it runs on a radio.

## 5. Station page

Transmit OFF. Needs `IDS.BIN` and `STATIONS.CSV` on the card, and GPS or a grid.
On each row also look that the frequency did not move and the radio did not key.

| # | Do | Expect |
|---|---|---|
| 1 | FT8, decodes on the list: hold a row, let go | the station page of the sender; letting go answers nothing |
| 2 | FT8: a short tap on a row | the row is picked as before, no page |
| 3 | EXIT, the return key, a touch outside | FT8 again each time, still decoding |
| 4 | A DV call (DMR or D-STAR): hold the caller on the call screen (a tap opens RX HISTORY) | name from `IDS.BIN` or the code plug, HEARD with mode and time; the audio does not break while it opens |
| 5 | RX HISTORY: hold a row; STATION; the call in the details | the same page; EXIT goes back to the list or the details |
| 6 | CLOCK map with stations: tap a dot; then two dots close together | the nearest one's page |
| 7 | HAMCLOCK: tap a station, EXIT, LOOKUP | its page over the map; the map; its saved records |
| 8 | APRS: hold a row, tap a dot on RADAR | the page, WHERE from the position it sent |
| 9 | Hotspot linked, a call heard: tap it | the page (never seen in the simulator: it has no heard calls) |
| 10 | POTA and SOTA: tap a spot, hold a spot | the tap tunes as before; the hold only opens the page |
| 11 | CONTEST and POTA: type a call that is in `IDS.BIN`'s people or saved answers | its name and state beside the field about 1 s later; what is logged is what you typed |
| 12 | CW, and RTTY.BIN, PSK.BIN: tap a call in the text while it scrolls | that call's page, or nothing on other words. Is a finger precise enough? |
| 13 | JT9, CWSKIM, JS8: tap a decode | the page in English; EXIT goes back to the app, the next EXIT to ShackBox |
| 14 | `/hamclock` and `/hotspot` on a phone: touch a station | the same facts within about 2 s |
| 15 | A card with a full `CODEPLUG.BIN` (once the code plug branch is in) | the first page within 2 s; sound, scope and decoding go on |
| 16 | Take the card out, open a page | each source says "no card"; nothing hangs |
| 17 | LOOK UP | says it needs a secure link and that nothing was sent |
| 18 | FT8, a row held, the station page open: turn and push MULTI, turn MAIN, press MENU | nothing happens; after EXIT the FT8 page is as it was, nothing picked, nothing answered |

## 6. Transmit, at the bench only

Not for the first evening. Into a dummy load through the attenuator, Max TX
Power 1 %, the operator there. All of these modes are locked
(`GEN_TX_BENCH_*` is 0): without the console's `gen_tx unlock` nothing below
can send.

`src/apps/kit/kit_tx.c` is new: in an app it makes the tones of the modes that
send on the FREQ carrier. JS8.BIN had nothing that did, so an unlocked JS8 would
have keyed a plain carrier.

| # | Do | Expect |
|---|---|---|
| 1 | Transmit OFF: JS8's SEND, the TX line of HELL, RTTY, PSK and OLIVIA, SSTV's SEND | each refused, the note says why; the radio does not key |
| 2 | Transmit ON, still locked: the same | "TX locked"; the radio does not key |
| 3 | Unlock one mode (USB console), send, look at the tinySA | the mode's own tones, not a plain carrier; the power is Max TX Power's |
| 4 | The same, and STOP or EXIT half way | the transmitter is off at once |
| 5 | EXIT to ShackBox | Transmit as the hand-over leaves it, the mode locked again |
| 6 | RTTY or JS8 unlocked and sending (JS8: also while it waits for its slot): tap a call in the text | a short note, no station page; the TX state and STOP stay in sight; one EXIT leaves the app and the transmitter is off |
