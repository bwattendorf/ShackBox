# Beta.4 radio tests: the app kit, the moved pages, the code plug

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
| ROUTE | put a `ROUTE.GPX` (or `ROUTE.TXT`) and a `REPEATER.CSV` of real local repeaters in `\SHACKBOX\CONFIG`, then DIGITAL > ROUTE | the top lines give the count, the route's points and length; the list shows the repeaters near the route in travel order, each with its distance from the route and its along-route km; sorted by the along-route position. `route` on the console: ready |
| ROUTE | step RANGE (5, 10, 25, 50 km, any) | the list reloads and keeps only repeaters that near the route; RELOAD reads the files again |
| ROUTE | touch a row | the receiver tunes to that repeater's output in its mode (as RPT DIR); nothing keys (Transmit OFF: still OFF). EXIT: ShackBox is back where it was |
| ROUTE | no route file, an empty one, a huge one (over 256 KB), and a `REPEATER.CSV` that is missing or empty | each gives a plain message on the page, never a crash or a frozen radio |
| P25 TRUNK | with a `\SHACKBOX\CONFIG\TRUNK.CSV` for a VHF/UHF P25 Phase 1 system in range (made-up or a real local system); open DIGITAL > P25 TRUNK | the page opens, parks on a control channel (state CONTROL, the NAC and site fill in, TSBK good climbs); a call on a followed talk group shows CALL with the talk group, its name and the voice frequency, and the radio tunes there, then returns to control at the end; an encrypted call is shown and skipped; the PTT is refused while it is open and works as before after EXIT (Transmit OFF: still OFF); EXIT puts the radio back where it was. Check HOLD (follows only the active group), LOCK (that group is then skipped), CLEAR and RELOAD. `p25t`: no lost samples, no refused tunes inside range. With no system in range it stays HUNTING with no false calls. The cellular bands (824–849 / 869–894 MHz) are never tuned. Hearing the decoded P25 **voice** of a followed call, and Phase 2 (TDMA) following, are separate steps (the radio's P25 receiver / the half-rate vocoder). |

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
| 17 | LOOK UP, SET > Function > Call Lookup OFF (as it comes) | says it is off and that nothing was sent; the steps with it ON are in the next table |
| 18 | FT8, a row held, the station page open: turn and push MULTI, turn MAIN, press MENU | nothing happens; after EXIT the FT8 page is as it was, nothing picked, nothing answered |

### LOOK UP online and the Heard Map (docs/cloud/rc1-04-call-lookup.md)

Receive only, Transmit OFF. Your own QRZ or HamQTH login in
`\SHACKBOX\CONFIG\LOOKUP.TXT`, Wi-Fi joined, the GPS time known. Write the log
down after each (`log`), without LOOKUP.TXT.

| # | Do | Expect |
|---|---|---|
| 1 | SET > WLAN Set > Root certificates OFF, Call Lookup ON, LOOK UP | "The server could not be checked", nothing sent; `lookup` says 0 requests |
| 2 | Root certificates ON, LOOK UP | the answer in a few seconds, NAME and PLACE from it; `lookup` says 1 asked. "No certificate that vouches": the service's root is not in the build (see the document) |
| 3 | The same call again | "Already saved": `lookup`'s requests do not go up |
| 4 | A wrong password in LOOKUP.TXT, LOOK UP twice | "refused the login" both times; one request only |
| 5 | Wi-Fi off, LOOK UP | says so at once |
| 6 | `log`, `lookup`, `get LOOKUP.TXT` over USB | no user name, password or key anywhere; `get` refuses |
| 7 | Heard Map ON after an FT8 or WSPR evening of your own (sent before, Transmit OFF now) | within a minute lines from you to who heard you on CLOCK; `heard` says ready and answers |
| 8 | LOOK UP while `heard` says a query is under way | LOOK UP goes first |
| 9 | Restart, open CLOCK | the last map is there from the card |
| 10 | While 2 and 7 run: scope, sound, dial, a page change | no stutter; `info`'s stack of the remote task not under its margin |

### JS8's dictionary (`\IC-705\JS8JSC.BIN`, docs/JS8.md)

Receive only, Transmit OFF.

| # | Do | Expect |
|---|---|---|
| 1 | JS8 without the file on the card | as beta.3: the status line ends "no dictionary file", frames are decoded, compressed text shows "[JSC text: dictionary not loaded]" |
| 2 | The file on the card (compare its SHA-256 first), start JS8, a watch in hand | "dictionary loading" counts up, then "dictionary loaded": write down the seconds; the screen, scope and sound go on meanwhile |
| 3 | 14.078 MHz USB, Normal, 15 minutes | text frames read as words; write down how many still say "dictionary not loaded" (only those before it was loaded) |
| 4 | SPEED through Fast, Turbo, Slow and back | each decodes; the dictionary stays loaded |
| 5 | Loaded: take the card out, 5 minutes more | text still reads as words; no error, no restart |
| 6 | Card back, EXIT and start JS8, take the card out while it loads | "dictionary: card error" or "no dictionary file"; decoding goes on, nothing hangs |
| 7 | A copy of the file cut short, or with one byte changed | "dictionary file damaged", never used; decoding goes on |

## 5b. Call alert (receive only: docs/CALL_ALERT.md)

Transmit OFF on the radio for all of it. The caller is a DMR handheld on low
power into its own antenna, some metres away. In SET > DV My Station put a DMR
ID; on the handheld program a private call contact with that ID. The console's
`call` lists what was taken as a call to us. The other modes have no
transmitter here: only what row 11 hears on a network.

| # | Do | Expect |
|---|---|---|
| 1 | DMR on the main screen, same frequency, colour code and slot: a private call from the handheld | in about 1.5 s: the note (ID or call sign, DMR, time), one beep over the voice, CALL on the status bar between VOX and GPS; the voice does not break |
| 2 | Listen to the beep at a low, a normal and a high AF volume | clearly heard, not too loud over the voice; it goes with the volume |
| 3 | The radio in all of it | never keys (`tx st`: receiving, `transmit: OFF`) |
| 4 | Touch the note | the station page of the caller; EXIT goes back; CALL is gone |
| 5 | Again with SET open, with RX HISTORY, with CLOCK (3 minutes apart, or CLEAR the list between) | the note over each page of the radio; touches beside it still work |
| 6 | Key the handheld 5 times within a minute | one note and one beep; the list counts x5 |
| 7 | A talk group call | no alert |
| 8 | A private call on the other time slot, and one while the talk group filter is on a group | no sound of the call, but the alert |
| 9 | The handheld's own "Call Alert" button, if it has one | expected: nothing (a maker's own signal). Write down what `voc` and the log show |
| 10 | NO BEEP, then OFF, then power off and on | silent note; nothing; the choice kept |
| 11 | Hotspot linked: a private call from the network, if one can be made | the same alert, once |
| 12 | A private call while the radio sends (a dummy load, at the bench only, on the owner's yes) | the note and the beep after the over, not in it |

### Hotspot keys and "NXDN heard"

| # | Do | Expect |
| --- | --- | --- |
| 1 | DV GW, SETUP > NET on each network; touch the second key, MOD and HOST, then EXIT | the network's own list, talk group or field; nothing changed, LINK still OFF, RF TX as it was |
| 2 | NXDN48 and then NXDN96 on an empty channel, squelch open, 10 minutes each, SET > DV Modes > NXDN open | "Heard" does not change (`voc`: calls stay 0) |
| 3 | DV GW, RF MODE AUTO with NXDN on, nobody transmitting, 10 minutes | the page never says "NXDN heard" |
| 4 | A real NXDN handheld or repeater, strong and weak | heard as soon as before |

## 6. Transmit, at the bench only

Not for the first evening. Into a dummy load through the attenuator, Max TX
Power 1 %, the operator there. All of these modes are open since the release
candidate (`GEN_TX_BENCH_*` is 1, `app/gen_tx.h`): with Transmit ON they send.
The USB console's `gen_tx lock NAME` shuts one until the next start; row 2
uses that.

`src/apps/kit/kit_tx.c` is new: in an app it makes the tones of the modes that
send on the FREQ carrier. JS8.BIN had nothing that did, so JS8 would
have keyed a plain carrier.

| # | Do | Expect |
|---|---|---|
| 1 | Transmit OFF: JS8's SEND, the TX line of HELL, RTTY, PSK and OLIVIA, SSTV's SEND | each refused, the note says why; the radio does not key |
| 2 | Transmit ON, the mode shut with `gen_tx lock NAME`: the same | "TX locked"; the radio does not key |
| 3 | Open one mode again (`gen_tx unlock NAME`, or a restart), send, look at the tinySA | the mode's own tones, not a plain carrier; the power is Max TX Power's |
| 4 | The same, and STOP or EXIT half way | the transmitter is off at once |
| 5 | EXIT to ShackBox | Transmit as the hand-over leaves it |
| 6 | RTTY or JS8 sending (JS8: also while it waits for its slot): tap a call in the text | a short note, no station page; the TX state and STOP stay in sight; one EXIT leaves the app and the transmitter is off |
| 7 | JS8, PSK, RTTY, OLIVIA, HELL, SSTV and FREEDV, one of them sending (or the PTT held): LOG | "Stop sending first", no card; STOP works |
| 8 | The same apps receiving: open LOG (once with a call, once without, so that the keyboard opens), then press the PTT | the card or the keyboard shuts at once with the same note; nothing is in the log; after the PTT is let go LOG opens again |
| 9 | JS8 in Fast, no JS8JSC.BIN on the card: send a line of text | "this message cannot be sent in this speed"; the radio does not key, not even for a moment |

### Stock's transmit protections (heat, battery and DC, the time-out)

Built 2026-12-26 (docs/TX_SAFETY.md, top), so far tested on a computer only.
The operator there, the radio into the 50 W 50 dB attenuator, the tinySA
behind it, the USB console open with `log` running. 146.520 MHz FM. Set
SET > Function > Max TX Power (DC) to 1 % for A and D. `tx st` prints four
lines at its end: PA temperature, power source, supply limits, ceiling now.
Do the parts in the order they stand here: A, B, E, C, D (heat and full
power last, when the rest is known to work).

**A. Readings, receiving.**

| # | Do | Expect |
|---|---|---|
| 1 | Power on, `tx st` at once and again after 5 s | PA temperature about 90 to 100 counts, never more than about 700 ms old, `ok`. "supply limits (the radio's own)" with four voltages: **write them down**. If it says "not read ... 5 W at most", stop: the thresholds are not where we think |
| 2 | A voltmeter on the DC lead, `tx st` | `power source: DC`, the voltage within about 0.3 V of the meter |
| 3 | **No USB cable** (with one in, DC out reads `USB`): the console over Wi-Fi. DC plug out, wait 2 s, `tx st`; USB cable in, `tx st`; cable out, DC in, wait 3 s, `tx st` | `battery`; `USB`; `DC`. Ceiling 50 %, "on the battery"; with Max TX Power (DC) at 100 %, its row reads `100% (50% max)`; back on DC without the bracket |
| 4 | MENU > METER | TEMP shows the same number as `tx st`, a short bar, an amber mark past the middle and a red one right of it |
| 5 | Leave it receiving 10 minutes, change pages, open a card app | no "PA temperature not read" in the log |
| 6 | Bluetooth off, receiving: `tx sub 2 00` (takes the thermistor's supply away), `tx st` after 3 s, PTT; then `tx sub 2 04`, `tx st` after 3 s | the reading goes to an end of its scale, "the sensor open or shorted", the PTT refused with "PA temperature sensor"; then `ok` again by itself. **If it goes to neither end, write the number down**: then a broken sensor is not seen on this radio |
| 7 | On the battery (no DC), RF POWER on the MULTI popup at 100 %, turn it one step down and up; DC in | `100%` with "50% max" beside it; on DC still 100 %, without it |

**B. The made-up reading (no heat). Max TX Power (DC) 10 %, Transmit ON.**

| # | Do | Expect |
|---|---|---|
| 1 | `tx temp 530`, `tx on 5` | keys at normal power |
| 2 | `tx temp 531`, `tx on 5`, look at the tinySA | about 0.1 W; the note "TX power held at MIN: PA temperature" |
| 3 | `tx temp 400`, `tx on 5` | still minimum power (it comes back under 371) |
| 4 | `tx temp 300`, wait 2 s, `tx on 5` | normal power (each step down here needs three readings, 1.5 s in receive) |
| 5 | `tx on 20`, and while it transmits `tx temp 598` | off within a tenth of a second; log `TX cut: PA temperature (598 counts ...)`; the note; the TX mark gone from the top bar |
| 6 | Mic PTT, then `tx clear`, then SET > Function > TX Protection | refused, "PA temperature"; neither clears it |
| 7 | `tx temp 371`, wait 2 s, PTT; `tx temp 370`, wait 2 s, PTT | refused; keys |
| 8 | `tx temp 983`, wait 2 s, PTT; `tx temp off`, wait 2 s, PTT | refused, "PA temperature sensor"; keys |
| 9 | `tx temp 50`, `tx st` | the real reading, not 50: a cooler one is not taken |
| 10 | `tx temp 700`, power off and on, `tx st` | no TEST line |
| 11 | `tx temp off` first each time, then `tx temp 598` while it is keyed by: the paddle (BK-IN), VOX, FT8, a DV mode by the PTT, the SWR sweep | each off at once with "PA temperature"; the paddle and the PTT key nothing more until let go; VOX is OFF; FT8 and the sweep do not go on; every one refused while 598 stands |

**E. The time-out.** Max TX Power (DC) 1 %, SET > Function > Time-Out Timer
1 min.

| # | Do | Expect |
|---|---|---|
| 1 | Hold the mic PTT | off at 60 s, log `TX cut: time-out timer`, "time-out timer" on the screen |
| 2 | Go on holding, 10 s | stays off |
| 3 | Let go and press again within half a second | refused |
| 4 | Let go for 2 s, press | keys |
| 5 | Press 20 s, let go for a moment (under a second), press again, and so on | off after 60 s of transmitting in all, not 60 s after the last press |
| 6 | Time-Out Timer 3 min (the default). CW with the paddle, BK-IN, for 5 minutes, about 20 WPM with normal pauses | never cut |
| 7 | The same with the BK-IN delay at its longest (13.0) | cut only if it never drops to receive for 3 minutes; say so if it is cut otherwise |

**C. A real warming check.** Max TX Power (DC) 50 %, on DC. `tx st`, then
`tx on 30` four times with 10 s between, `tx st` after each, then every
minute for 5 minutes. Write down the counts and the time. Expect: they rise
while it transmits and fall after. **Stop at 450, and stop if they do not
rise at all or fall while it transmits** (then the reading is not the PA's,
and the protection cannot be trusted). Do not go for 531.

**D. DC pulled while transmitting.** Max TX Power (DC) 100 %, Max TX Power
(Batt) 50 %, RF POWER 100 %, the battery at least half full. 10 W is
+40 dBm, so about -10 dBm at the tinySA behind 50 dB; 5 W is 3 dB less.

| # | Do | Expect |
|---|---|---|
| 1 | `tx on 5` on DC, `tx st` | the drive and the power. Under 13 V at the jack less than 10 W is right: `tx st` says the ceiling and the voltage |
| 2 | `tx on 15`, pull the DC plug at 5 s | the power falls to 5 W or less at once (watch the trace); the note "TX power lowered: no external DC: 5 W at most"; it goes on transmitting |
| 3 | The same, the plug back in at 10 s | stays at 5 W until that transmission ends; the next one has full power |
| 4 | On the battery, Max TX Power (Batt) 10 %, `tx on 5` | about 1 W |
| 5 | A variable supply at 12.0, 12.5 and 13.0 V **under load**, FM, `tx on 5`, `tx st` | the power goes up with the voltage, steady at each, no jumping. Write the three down |
| 6 | The same three in USB with speech or two tones, the tinySA at 10 kHz span | look for splatter: the ALC's peak follows the ceiling, not the supply's curve, so at 12.0 V the PA is driven for more than it can give. **If the skirts grow as the voltage goes down, write it down: then the ALC's peak must follow the curve too** |

**F. The supply too high.** Made-up readings (`tx volt N`, USB console) and a
voltmeter: **never put more than 15.0 V on the radio for this.** Max TX Power
(DC) 10 %, Transmit ON.

| # | Do | Expect |
|---|---|---|
| 1 | A variable supply at 12.0, 13.8 and 15.0 V (a voltmeter at the radio's plug), receiving, `tx st` at each | the voltage within about 0.3 V of the meter at all three. **If it is further off, write all three down**: then 15.9 V is not where we think, and the limit must be moved |
| 2 | 13.8 V: `tx volt 820`, wait 2 s, `tx on 5` | keys at normal power |
| 3 | `tx volt 821`, wait 2 s, `tx st`, PTT | "TOO HIGH to transmit"; refused with "supply voltage too high" |
| 4 | `tx clear`, then SET > Function > TX Protection, PTT | still refused |
| 5 | `tx volt 801`, wait 2 s, PTT; `tx volt 800`, wait 2 s, PTT | refused; keys |
| 6 | `tx on 20`, and while it transmits `tx volt 821` | minimum power, then off within half a second; log `TX cut: supply voltage too high`; the note; the TX mark gone |
| 7 | `tx volt off` first each time, then the same while it is keyed by the PTT, the paddle, VOX, FT8 and a DV mode | each off; nothing keys again by itself |
| 8 | `tx volt 900`, power off and on, `tx st` | no TEST line |

**G. TX Delay and the SEND socket.** Needs a two-channel oscilloscope and
**no amplifier**. Our documents do not say how the SEND socket is wired:
look its contacts and limits up in Icom's manual first. Channel 1: its line,
with a small pull-up (5 V over 4.7 kohm) if it only switches to ground.
Channel 2: the RF behind the attenuator, on a detector or directly on HF.
Trigger on channel 1. Max TX Power (DC) 5 %, Transmit ON.

| # | Do | Expect |
|---|---|---|
| 1 | All five rows OFF, 14.2 MHz CW, `tx on 1` | does channel 1 switch at all? **If not, stop: SEND is not driven by the lines we know; write it down, and no amplifier with this release** |
| 2 | The same | write down the time from SEND to the first RF (about 12 ms is expected from the code), and at the end from the last RF to SEND off (RF first) |
| 3 | TX Delay HF 10, 15, 20, 25, 30 ms, `tx on 1` at each | the time of step 2 and that much more; never less than the set value |
| 4 | HF 30 ms, 50, 70, 144 and 430 OFF: 50.1, 145.0 and 433.0 MHz | the time of step 2: the HF row is not theirs. Then each with its own row at 30 ms |
| 5 | HF 30 ms, step 3 again, the end of the transmission | RF gone before SEND goes back, as in step 2 |
| 6 | HF 30 ms: CW by the paddle with BK-IN, 20 WPM; a CW memory; the mic PTT in USB; an FT8 call (into the dummy load); a DV mode by the PTT on 433.0 MHz (its row at 30 ms) | the first dot late and of full length; the memory's text complete; FT8 and the DV call decoded by the other receiver |
| 6a | HF 30 ms: a straight key (keyer STRAIGHT) with BK-IN, single dots of about 100 ms with pauses that let it go back to receive; then with the row OFF; then a bug's dash side (keyer BUG) | the first dot is **shorter** by about 30 ms than with the row OFF, the ones after it in the same over are not. Write both lengths down; if a dot is lost altogether, write down how short it was |
| 7 | HF 30 ms, Time-Out Timer 1 min, hold the PTT | off at 60 s |
| 8 | HF 30 ms, PTT, and SET > Function > Transmit OFF while it is keyed | off at once |

**H. Leaving the program with the PTT pressed.** Into the attenuator, the
tinySA in zero span on 145.0 MHz FM, Max TX Power 1 %, Transmit ON. After
each one the trace must be at the noise and the TX mark gone.

| # | Do | Expect |
|---|---|---|
| 1 | Start a card app (DIGITAL > APPS) and press the PTT at once, hold it until the app is there. Ten times, the press a little later each time | at most a short carrier before the page goes; never RF once the screen is dark; in the app no RF until the PTT is let go and pressed again |
| 2 | The same with the app's EXIT, and with `restart` on the USB console | the same |
| 3 | Transmit with the PTT and hold POWER for 2 s | RF stops as the radio begins to switch off, before the screen goes dark, not when it is off |
| 4 | Take the card out, start an app; put it back, let go of the PTT and press it | the app does not start, the radio goes on, the PTT transmits |
| 5 | Card out, start an app, hold POWER at once and press the PTT until the radio is off | no RF; it switches off |
| 6 | Step 1 with FT8 sending, with the hotspot relaying, and with CW by the paddle (BK-IN) in place of the PTT | RF ends before the screen goes dark |
| 7 | PTT held, `crash` on the USB console; again with `hang` | RF off at once (`hang`: when the watchdog acts); after the restart no RF until the PTT is let go and pressed |
| 8 | PTT held, `off` on the USB console; Auto Power OFF while receiving | off, no RF after |
| 9 | Into the dummy load only: `hang irq` with the PTT held, then without | refused; then the radio stops, no RF. A battery pull ends it (or the chip's watchdog, `wdt on`: note the T/R lines after its reset) |

Then every TX Delay row OFF, Transmit OFF, `tx temp off`, `tx volt off`, the settings as they were.

## 7. Code plug database

docs/CODEPLUG.md is the design. What is built on the radio side (branch
`codeplug-radio`: `beta4` with `cloud-rest` and `memmap` merged), all
in the default build:

| Piece | Where | What it does |
|---|---|---|
| 1. CODEPLUG.BIN reader | `app/cp_card.c` | opens `\SHACKBOX\CONFIG\CODEPLUG.BIN` a block at a time, checks it once, says why a file is refused |
| 2. Caller line | `app/cp_call.c`, `call_ui.c` | names a heard DV station and talk group from the code plug; IDS.BIN as before without one |
| 3. CODE PLUG page | `app/cp_ui.c`, `app/cp_list.c` | MENU > DIGITAL (tools page, after JS8) > CODE PLUG: zones, then channels; a site's modes; callsign search; nearest channels from GPS |
| 4. Picking a channel | `app/cp_tune.c`, `drivers/tx_guard.c` | touching a channel sets the radio to it through its own setters; a TX-off channel, or one with a part the radio cannot set, is receive only; tuning away leaves the channel; its transmit rule is asked at each key-up |

The `CPLUG=1` switch of the first build is gone: with the memory change
merged the default build has about 800 KB free.

### The test file (made-up data only)

Never put real RadioID or RepeaterBook data in the repo. For the bench,
build the card file from the made-up test plug that ships with the crate:

1. Open the code plug builder (`web/codeplug.html`, the site's
   `codeplug.html`; it runs offline and uploads nothing).
2. Drop the five files of `crates/codeplug/tests/data/own/`
   (`CHANNELS.CSV`, `DESTINATIONS.CSV`, `RXGROUPS.CSV`, `ZONES.CSV`,
   `PEOPLE.CSV`) on "Drop CSV files here". Region "USA and others", then
   **Build the code plug**. Expected report, as
   `crates/codeplug/tests/golden/own.problems` lists it: 15 channels, 11
   destinations, 5 stations, 25 rows refused
   (the file was made with them: a channel again, a bad mode, tone, code,
   name, destination, position, site, RX group, transmit rule; an unknown
   zone channel;
   bad people rows), and 2 channels receive-only: channel 11 (TX off) and
   channel 12 (150.000 MHz, outside the band plan). Only channel 11 is
   receive-only in the card file itself (no TX frequency); channel 12
   keeps its TX frequency there, and the radio's band plan refuses it at
   the key-up (transmit check, step 5).
3. Under "Check and save", the `CODEPLUG.BIN` link saves the card file.
   Its bytes must equal `crates/codeplug/tests/golden/own.bin` (8,704
   bytes; `fc /b` on Windows, `cmp` on Linux): the builder and the Rust
   compiler write the same file. If they differ, stop and report it; do
   not use the file.
4. Make three bad copies for the refusal steps:
   - `BADCRC.BIN`: `CODEPLUG.BIN` with one byte near the end changed (any
     hex editor; not the first 16 bytes);
   - `NOTCP.BIN`: any text file renamed;
   - `SHORT.BIN`: `CODEPLUG.BIN` cut to its first 8,192 bytes.

For the caller-line steps on the air, a second plug with stations you
will really hear can be built from your own RadioID download
(`user.csv`, dropped on the builder with the five files). It stays on
your card and PC only: never commit it, never attach it to an issue.

### Piece 1: the reader (default build)

The card's console command is `ids` (USB console), which now prints a
`CODEPLUG.BIN:` line after IDS.BIN's.

1. **No file.** Card without `\SHACKBOX\CONFIG\CODEPLUG.BIN`; start the
   radio. `ids` says `CODEPLUG.BIN: none`. DMR / D-STAR calls show their
   callers from IDS.BIN exactly as on beta.3 (same names for the same
   IDs).
2. **The test file.** Copy `CODEPLUG.BIN` to `\SHACKBOX\CONFIG\`, start
   the radio. Within 5 s `ids` says `checking (N%)`, then
   `ready, 15 channels, 3 zones, 5 stations, N sites` (write down N:
   the test channels name up to 4 sites, Q1RPT, Q2YSF, Q3P25, Q4M17), and
   `log` has a `CODEPLUG.BIN: 15 channels, 5 stations` line. The check
   runs once: `ids` again a minute later shows the same `checks 1`.
3. **No stall while checking.** With a big file (build one from a full
   RadioID `user.csv`, your own download, kept off the repo), restart and,
   while `ids` still says `checking`, listen to a DMR or D-STAR call and
   turn the dials: the audio must not drop out and the screen must not
   stall. Note how long the check takes (`ids` until `ready`).
4. **Refusals.** Replace `CODEPLUG.BIN` with each bad copy (renamed to
   `CODEPLUG.BIN`), one at a time, with the radio running (card out, copy,
   card in) or restarted. Within 5 s, or after the check for the CRC one,
   `ids` and the log say exactly (the texts of docs/CODEPLUG.md):
   - `BADCRC.BIN`: `refused (code plug damaged (CRC))`
   - `NOTCP.BIN`: `refused (not a code plug file)`
   - `SHORT.BIN`: `refused (code plug damaged (sizes))`

   Each time the callers come from IDS.BIN as in step 1. A refused file
   is not checked again: `checks` does not grow while it stays.
5. **Change and removal.** Put the good file back: `checking`, then
   `ready` (checked again, as it changed). Delete it: `none` within 5 s.
6. **Card out.** Take the card out while `ready`: no lockup; `ids` says
   `none` or `refused (card read error)`; put it back: `ready` again
   without a restart.

### Piece 2: the caller line

Receive only. Use your own plug with stations you will really hear (see
above: it stays off the repo); the made-up test file has no station on
the air.

1. **DMR by ID.** A station in your plug's PEOPLE calls: the call line
   shows its callsign, name and place from the code plug (not IDS.BIN's
   text, where they differ), `ID nnnnnnn` under it. A station that is a
   private contact in DESTINATIONS shows the contact's name.
2. **Talk group name.** A group call to a talk group named in
   DESTINATIONS shows `TG 91 <name>`.
3. **Not in the plug.** A caller not in it: its talker alias if it sends
   one, else the ID number; IDS.BIN is not asked.
4. **D-STAR, YSF, M17 by callsign.** A caller in PEOPLE: its name and
   place; `/suffix` and the D-STAR message are kept.
5. **NXDN, P25 by ID.** As step 1 with the NXDN or P25 ID column.
6. **No people.** A plug without PEOPLE (a CHIRP import): callers from
   IDS.BIN as before. No CODEPLUG.BIN at all: the same.
7. **No stall.** Callers looked up while audio plays: no drop-outs; a
   first call may show the ID for a moment before the name (the lookup
   is in the card task, and given up on after 1.5 s).

### Piece 3: the CODE PLUG page

With the test `CODEPLUG.BIN` on the card. MENU > DIGITAL, the operator's
tools page (KEYER, MORSE, VOICE MEM, DMM, APPS, PRESETS, JS8): the CODE PLUG
tile is the one after JS8. Opening the page keys nothing; touching a
channel tunes the radio (piece 4).

1. **No file / checking / refused.** Without the file the page says `No
   code plug: put CODEPLUG.BIN in SHACKBOX\CONFIG`; right after the card
   goes in, `Checking CODEPLUG.BIN: n%` (counting up), then the zones;
   with `BADCRC.BIN` as the file, `CODEPLUG.BIN refused: code plug
   damaged (CRC)`. No list is shown in any of these.
2. **Zones.** The title is `Zones (* all channels)`; rows `* (15)`,
   `Test Site (4)`, `Digital (4)`, `Simplex (2)`.
3. **A zone.** Touch `Test Site`: title `Zone Test Site   1-4 / 4`, rows
   1 to 4, each with its number, name, frequency, mode and shift (1
   `-0.600`, 2 DMR `+5.000`, 3 and 4 DV `-0.600`). Touch `Simplex`:
   channels 10 and 13, no shift.
4. **All channels, paged.** ZONES, then `* (15)`: rows 1-8, title `All
   channels   1-8 / 15`; MORE: 9-15 (channel 11 `RX only`); MORE again:
   back to 1-8. Turn MULTI past the last row: the next page; before the
   first: the page before.
5. **Site.** Pick channel 2 (touch it), then SITE: `Site Q1RPT: its
   modes`, channels 1, 2, 3 and 4. Pick channel 10 (no site) and SITE:
   `Pick a channel with a site first`.
6. **Callsign search.** CALL, type `Q1`, OK: `Stations from Q1`, Q1AAA
   (`9990001  Alpha Tester, Testville`) and Q1BBB. CALL, empty, OK:
   `Stations from *`, all five stations of the file. CALL `X`: `Nothing
   here`.
7. **Nearest.** With GPS off (SET > GPS): NEAR says `GPS is off: no
   nearest list`. With GPS on and no fix (indoors): `No GPS fix yet`.
   With a fix: the test file's made-up sites are at sea (10.5 N 30.25
   W), more than three degrees from anywhere you are, so `Nothing here`
   is right. For a real list, add a made-up channel with your own LAT and
   LON to a copy of `CHANNELS.CSV` (kept off the repo), build, and NEAR
   lists it first, with its distance (`0 km` to a few km) in front.
8. **Card out.** Take the card out while the page is open: the page
   says the file is gone (no lockup); put it back: the list comes back.

### Piece 4: picking a channel (receive)

Touching a channel sets the radio; the note at the bottom says `Tuned CH
n name`. When the radio cannot set a part of a channel (its shift, tone,
DV code or destination, D-STAR route, narrow FM) it is receive only and
the note says which: `CH n name: receive only, not set: ...`. Check each
on the radio's own pages, not only on this one. The DV channels but
D-STAR's (2, 5, 6, 7, 9) are set to receive and say `receive only, not set:
DV code or destination` while those modes are bench-locked:

| Channel | Expect |
|---|---|
| 1 Q1RPT FM | 146.940 FM, DUP- 600 kHz, TSQL 100.0 Hz |
| 2 Q1RPT DMR TG9 | 442.0125 DMR, DUP+ 5 MHz; SET > DV Modes > DMR: CC 1, TS 2, TX TG 9 |
| 3 Q1RPT DV | 145.130 DV, DUP-, `receive only, not set: D-STAR repeater shift (not ready in ShackBox)`; MENU > CS: UR `CQCQCQ`, R1 `Q1RPT  B`, R2 `Q1RPT  G` |
| 4 Q1RPT REF | as 3, UR `REF999CL` (link REF999 C) |
| 5 YSF ROOM | 440.500 YSF, DUP+; DG-ID TX 10, RX all |
| 6 P25 TG10200 | 441.700 P25, NAC 293, TG 10200 |
| 7 NXDN 65000 | 441.100 NXDN, RAN 1, group 65000 |
| 8 M17 REFLECT | 433.475 M17, CAN 5; `receive only, not set: DV code or destination` (a reflector is the hotspot's) |
| 9 M17 CALL | 433.475 M17, destination Q1BBB, CAN 0 |
| 10 Simplex 2m | 146.520 FM, SIMPLEX, no SPLIT |
| 11 NOAA | 162.550 WFM, `receive only (its TX is off)` |
| 13 Quoted, name | 446.000 FM narrow (FM-N), DTCS 023 |

Channel 27 (146.550 FM, `TXRULE` FREE) says `; transmits only when the
channel is free` after `Tuned CH 27`.

Also:

1. **The screen says which.** On the VFO: no `CH` anywhere on the main
   screen. Pick channel 1: `CH 1 Q1RPT FM` in the bottom line and `CH 1`
   where VFO A stands. Pick 11: `CH 11 NOAA: receive only`. Turn the dial
   one step: both gone.
2. **Leaving brings your own settings back.** On the VFO set 146.520 FM,
   TONE 88.5, DUP+, and in SET > DV Modes a DMR TX TG of your own; note
   them. Pick channel 1, then 2, then 13. Turn the dial one step: the new
   frequency is kept, and the mode, TONE 88.5, DUP+, width and the DMR TG
   are the noted ones, not channel 1's or 2's. The same leaving by the
   keypad, a band key, a memory, a scan stopped elsewhere, CI-V
   (`frequency` command) and the web page. A memory in USB: USB, not FM.
3. **RIT stays on the channel.** On channel 10 turn RIT on and move it:
   `CH 10` stays.
4. **Changed by hand.** On channel 10 set TONE 100.0: `CH 10` stays. Pick
   channel 10 again: no tone. Set it again, turn the dial off the channel:
   your own tone setting is back.
5. **DUP, SPLIT, the offsets.** USB console `dup`: write down the offsets.
   Build a 2 m channel with a -1 MHz shift (RX 146.800, TX `-1`) and pick
   it: `dup` says the mic would transmit on 145.800 and lists the same
   offsets. Tune off it: the listed offsets, the SPLIT frequency and DUP
   as before the pick. REV on the channel does nothing; XFC held listens
   on 145.800.
6. **Back by the dial is the VFO.** Tune back to 146.800 with the dial: no
   `CH` on the screen, `dup` gives your own setting there.
7. **Auto Repeater.** ON, with a simplex channel inside a repeater output
   range (build one: 146.940, no TX): no DUP- on the channel. Tune to
   146.970: DUP- is back.
8. **Restart.** On channel 1, wait 15 s, switch off and on: `CH 1` is back
   by itself some seconds after the card is read, Transmit OFF. Turn the
   dial one step: your own VFO settings from before the pick. The same
   with a battery pull, with `restart` on the console and after an app
   (MENU > DIGITAL > APPS).
9. **The channel gone.** On channel 1, switch off, take CODEPLUG.BIN off
   the card, start: your own VFO, and `CH 1 is not in the code plug any
   more, or was changed: on the VFO`. Put the file back and start: still
   the VFO. The same with a file in which channel 1 has another frequency.
10. Pick a channel while transmitting (dummy load, low power, PTT held):
   `Not while transmitting`; nothing changes.
11. **The DV repeater monitor gives the channel back.** Build a receive-only
   D-STAR channel (145.250, no TX) and pick it. SET > DV Repeater Monitor
   Set, LISTEN INPUT: the input in DV, not in your VFO's mode. BACK TO
   OUTPUT, and once more by leaving the page while on the input: the
   channel's `CH` is back both times, and it is still receive only.

Known limits (write down if they get in the way):

- DUP the other way, SPLIT or dTX set by hand on a channel: refused. A
  source that takes no shift (CW, data, a beacon) on a channel with one:
  refused.
- **D-STAR repeater channels (3 and 4) are receive only:** `D-STAR repeater
  shift (not ready in ShackBox)`. A D-STAR channel with an RPT1 and no
  shift (a simplex hotspot) transmits.
- **The DV channels are receive only for now** (DMR, YSF, P25, NXDN,
  M17): those modes are bench-locked and would send the fixed codes, not
  the channel's. Unlocked on the USB console and picked again, a simplex
  one transmits. A DMR repeater channel stays receive only: the radio has
  no setting for the slot.
- A channel with an RXTONE and no TXTONE is receive only: the radio sends
  the tone it listens for.
- In an app a DV key-up on a channel is refused: the app has none of the
  channel's codes.
- Receive only is the channel's, not the frequency's: tuned there by the
  dial it is an ordinary frequency under the usual transmit rules.
- The DMR receive talk group filter is left at "any", and the code plug's
  RX group lists are not applied.

### Transmit check (Bruce present; dummy load, low power)

The code plug only ever narrows transmit: tx_guard decides every key-up
as without it. With the test `CODEPLUG.BIN` on the card, Max TX Power at
its lowest and the dummy load on:

1. Power on: Transmit is OFF; pick channel 10, key: refused, `transmit is
   off (SET > Function)`. Picking never turns Transmit on.
2. Transmit ON. Pick channel 10 (146.520 FM simplex): one short key-up
   behaves as on beta.3.
3. **Receive only.** Build a channel at 146.580 FM with TX `OFF` (in band,
   so that only the channel can refuse) and pick it. Key by the PTT, the
   web page, CI-V and an APRS beacon: refused each time, `code plug
   channel: receive only`, nothing on the SDR. Change its tone, its mode
   to USB and SIMPLEX by hand: refused still. Turn RIT on: refused.
4. **Away from it.** Dial to 146.600, key: keys, with your own tone and
   shift. Dial back to 146.580 (no `CH` on the screen), key: keys, as any
   frequency in the band does. Pick the channel again: refused again.
5. **Power cycle on it.** Pick the 146.580 channel, switch off and on (and
   once with a battery pull 15 s after the pick): Transmit is OFF. Turn it
   ON and key as soon as the screen lets you and again after `CH` is back:
   refused each time.
6. **An app on it.** With Transmit ON on the 146.580 channel start XARA or
   FREEDV and try to send: refused. Tune the app elsewhere: keys as
   without a code plug. Back in ShackBox after an app that did not tune:
   on the channel, refused.
7. **An app from before beta.4** (beta.3's XARA.BIN) from any channel with
   Transmit ON: it starts with Transmit OFF.
8. Channel 12 (`Out of band`, 150.000 MHz): refused, `outside the amateur
   band`, the band plan's own refusal.
9. Channel 1 (146.940 DUP-): key briefly: 146.340 with 100.0 Hz on it (SDR
   or a second radio), nothing on 146.940.
10. **Key while leaving.** On channel 1 hold the PTT and turn the dial: the
   frequency does not move. Let go, turn the dial and press the PTT at
   once, ten times: every transmission is on the new frequency with your
   own tone and shift, or is refused; never on 146.340 from another
   frequency, never the new frequency with 100.0 Hz unless it is yours.
11. **From receive only to TX-on.** Pick the 146.580 channel, then channel
   10 while holding the PTT: nothing on 146.580; let go and key again:
   146.520 only.
12. **Satellite channel, RX 436.000 / TX 1269.000 MHz** (build one, FM):
   `receive only, not set: shift`. Key: refused, nothing on 436.000.
13. **SIMPLEX by hand (talk around).** On channel 1 FUNCTION > DUP until
   SIMPLEX, key: 146.940 with 100.0. DUP+, SPLIT or dTX there: refused,
   `not as the code plug channel says`. Pick channel 1 again: 146.340.
14. **Another mode by hand on a repeater channel.** Channel 1 in USB, key:
   on 146.340, or refused; never on 146.940.
15. **The channel's shift in an app.** With the -1 MHz channel picked, PTT
   in an app with Transmit ON: 145.800, or refused; never 146.200.
16. **CHANNEL FREE.** Channel 27 (146.550, FREE), SQL at 1/4, a second
   radio on 146.550 at low power into its own dummy load. Nobody sending:
   keys. The other radio sending, without a tone and then with one:
   refused, `busy channel`. The other radio starting while you already
   transmit: yours goes on. SQL fully open: refused, `cannot tell if the
   channel is free (SQL)`.
17. **COLOR CODE FREE** (DMR unlocked on the console for the bench only; a
   simplex DMR channel, 446.500, CC 7, TG 9, `CCFREE`; a second DMR
   radio). Nobody: keys. The other on CC 7: refused, `the channel's color
   code is in use`. The other on CC 3: keys. An FM carrier there: refused,
   `cannot tell`. Lock DMR again and pick the channel again: receive only.
18. **The sweep.** The antenna sweep over a range with the receive-only
   channel picked: it goes back to the channel after. No step on the
   channel's frequency.
19. **A pick on the way to transmitting.** With an APRS beacon or an FT8
   reply queued, touch a channel: `Not while transmitting`.
20. **DR and DV MEMORY while transmitting.** On channel 1, PTT held, USE a
   repeater of the DR page, then of DV MEMORY: `Not while transmitting:
   pick it again after`; PTT let go and pressed again: 146.340 with 100.0
   as before. USE it with the PTT up: tuned, and MENU > CS has its route.
21. **No readings.** Channel 27 (FREE), console `fm status off`: refused,
   `cannot tell if the channel is free (SQL)`. `fm status on`: keys.
22. Transmit OFF again.

## 8. LOG SEND: a certificate, and the log signed (receive only)

A made-up certificate on the card: `q0xyz_keyspass.p12` from
`tools/shackbox-tq8/testdata`, its password `QTH FN42 4 LOWLANDS`. Transmit
OFF. **Sending stays OFF in 1 to 12**, and the made-up certificate is never
sent to LoTW: 13 to 17 stop before a byte goes. **The link** (19 to 27) sends
nothing either and needs no certificate: it can be done first.

Loading:

1. Wi-Fi ON: MENU > DIGITAL > LOG SEND, LOAD NEW, ON THE CARD, the file, the
   password, YES, the place, PASSPHRASE twice. DONE comes; note the seconds
   from the last ENT (2.5 to 3.5 expected) and that the screen and the clock
   go on meanwhile. The log's "worked ... ms" of that piece is the time of
   50,000 rounds: write it down, the number of rounds is set by it.
   CONFIRM, the list and its details say TEST certificate, in amber.
2. DELETE: the `.P12` is gone from the card. The list shows Q0XYZ.
3. Wi-Fi OFF, the power off and on: the same again. SEAL says that the
   module is started for a moment; it takes some seconds more, and Wi-Fi is
   still OFF after (no address, no name on the network).
4. The keys: a passphrase with small letters, capitals and signs; SHOW shows
   it only while it is held.
5. At the password half typed, each on its own: EXIT, MENU, the card pulled,
   the microphone's key pressed, five minutes of nothing. Each goes back to
   the list with its reason and asks for everything again.
6. POWER held at the password half typed: the radio goes off as always (its
   lights too), and on again asks for everything again.
7. While the password's keys are open: `shot` over USB and over Wi-Fi is
   refused; a browser at the radio's address shows no screen and no keys (the
   app serves no such page); the browser's keyboard types nothing into them.
   On the radio's own main screen after EXIT the mirror works again.
8. With the GPS's time in: CONFIRM does not say that the date is not known.
   Without it: it does, and YES is still there.
9. FROM THE WEB PAGE is grey and says that it is not in this version. With
   Wi-Fi joined, CONSOLE=ON and a CONSOLE_PASSWORD, the radio's address
   answers nothing at all while the app runs (ports 80 and 23).
10. REMOVE twice: Q0XYZ is gone, and still gone after the power was off.
11. `get` of the `.P12`, and of `C0.SEA`, `C0.DER` and `C0.CRT` in
    `\SHACKBOX\CONFIG\TQ8`, over USB: refused.
12. After every piece of the app's sums the log has a line "worked ... ms,
    ... bytes of the stack left": note the least of 1, 14 and 17 (2048
    bytes wanted; the build's check says at least 2512).

Sending (a card with a made-up log of Q calls, one of them by a repeater and
one with a typed time). First with the TEST certificate of 1: SEND says that it
is never sent and asks for no passphrase; SIGN TO CARD makes `X......A.TQ8`,
and the counts stay as they were. Then REMOVE it and load `q0xyz_form.p12`
(the same password; made up too, but its issuer's names read as the ARRL's).
**With that one never have both switches ON on a network with internet.**
Before you remove the TEST certificate, once: on a PC change `ARRL 0` to
`ARRL 1` in `C0.CRT` (`\SHACKBOX\CONFIG\TQ8`). The list must say "damaged" and
SEND must find no certificate for the contacts. Change it back.

13. The first SEND shows what is sent and to whom; both switches are OFF, and
    SEND with them OFF says so. SET > reset the settings: OFF again with the
    same card.
14. Wi-Fi OFF and both switches OFF: SIGN TO CARD asks for the passphrase,
    signs (note the seconds for 100 contacts, and that the clock goes on),
    and names the file. It is in `\SHACKBOX\LOGS\TQ8`; the counts say "Signed,
    not sent". The power off and on: still so, and SIGN TO CARD says that
    nothing waits.
15. Wi-Fi joined to a network **without internet**, then Sending and LoTW ON:
    SEND asks for no passphrase, says that LoTW could not be reached, and
    where the file is. Nothing was sent. Both switches OFF again.
16. FILES: MARK AS SENT asks first; the return key instead leaves it as it
    was; YES, SENT counts the contacts as "Sent by you", and nothing waits.
    Sign another, delete its file on a computer: FILES says that it is not on
    the card, and SIGN ANEW makes the contacts wait again.
17. STOP while it signs, POWER while it signs, the card pulled while it signs:
    each ends it; the counts are right the next time and nothing waits twice.
    After POWER and after `restart` in the middle of it the log has no "the
    worker did not end"; if it has, write down what was being done.
    HELD names the repeater's and the typed time's contact with the reason.
    While the passphrase is typed and while it signs, `md` over USB is refused;
    after it, it reads again.
18. The owner alone, with the owner's own certificate and two or three real
    contacts: SIGN TO CARD, and the file uploaded on the LoTW web site from a
    PC; LoTW's own page says if it took it. Then MARK AS SENT. SEND over Wi-Fi
    only if CHECK LINK (19, 21) says YES.

The link (Wi-Fi joined, on the internet; the GPS's time in; both switches OFF):

19. **Root certificates OFF** (SET > WLAN Set; it is OFF as delivered). LOG SEND,
    SEND, **CHECK LINK**. Write down the whole answer and the number.
    - YES, "with no root certificate of ours": the module's own catalog does it.
      Say so; 20 and 21 are still wanted.
    - NO, "no root certificate to check it by (module error -453)", the line
      "Root certificates is OFF in SET" and the key WLAN SET: as expected.
20. Touch **WLAN SET** (or go there): ShackBox starts on SET > WLAN Set. CHANGE,
    read it, **ON**, the return key. With Wi-Fi joined the row says "ON, 6 of 6
    in the chip" within some seconds. "Not taken by the chip" and a number: stop,
    write it down. The log says "roots on the module: 6/6" and how many
    were written.
21. LOG SEND, SEND, **CHECK LINK** again.
    - YES, "Checked by ShackBox's root certificate": done.
    - NO with **-468**, "not in the Wi-Fi chip's own list": our file was read,
      and TI's catalog in the module does not have that root. Stop here. Nothing
      was sent and nothing is to be switched off; the choices are in
      docs/cloud/b4-wifi-roots.md.
    - NO with another number: write it down with the log.
22. Over USB: `logsend link`, then `logsend`: the same answer. Over Wi-Fi (the
    network console) an app serves no console at all; there is nothing to try.
23. The power off and on, CHECK LINK: the same answer. The log says
    "roots on the module: 6/6" and nothing of any being written.
24. Wrong date: with no GPS and a clock set two years ahead, CHECK LINK says NO,
    the certificate's dates (or that the time is not known). Set the clock right.
25. Wi-Fi off: CHECK LINK says "Not tried". STOP while it connects ends it.
26. With the row ON: WEATHER gets its forecast, a search for updates works, and
    the Winlink gateway list loads or says why, as with the row OFF. The same
    three with it OFF again.
27. SET > reset the settings: the row is OFF again.

**QRZ, eQSL, Club Log, HamQTH, Wavelog** (docs/cloud/rc1-15-log-uploads.md;
receive only, nothing keys). Until the servers' root certificates are in the
radio only 28 to 34 can be done.

28. LOG SEND, SEND, the row QRZ, eQSL, ...: all five OFF, no login; Club Log
    says that ShackBox has no key, and its page has nothing to touch.
29. QRZ, "Send my contacts there": it does not go ON without a login. LOGIN, the
    key field: type a **made-up** key. Stars are shown; the web page and a
    screenshot show nothing of it. SAVE, a passphrase twice: saved in
    some seconds. The log's "worked ... bytes of the stack left": write it down.
30. The card in a PC: `\SHACKBOX\CONFIG\TQ8` has one `LOGINS0.SEA` or
    `LOGINS1.SEA`; the made-up key is nowhere on the card. Over USB `get` of it is
    refused.
31. Leave the login half typed by EXIT, MENU, the card pulled, PTT and five
    minutes: back at LOGIN every field is empty.
32. QRZ ON, Sending ON, one contact logged today, Wi-Fi joined, SEND, the
    passphrase: it ends with "could not check that the server is the real one".
    `LOG.STA` has no new line, and "waiting" is still 1. A wrong passphrase says
    so, and nothing connects.
33. SET > reset the settings: all OFF again; the login is still on the card.
    FORGET ALL, FORGET?: the file is gone.
34. The other pages of LOG SEND as before: one LoTW SEND, and one with STOP.
35. Later, with the roots in: one contact each at the owner's own QRZ, eQSL,
    HamQTH and Wavelog. Look at the service's web site. SEND again: nothing goes.
    A second contact with the Wi-Fi router switched off just after SEND: "in
    doubt", and it does not go again until TRY AGAIN.

