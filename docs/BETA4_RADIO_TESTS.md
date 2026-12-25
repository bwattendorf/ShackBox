# Beta.4 radio tests: the app kit and the moved pages

What the PC tests cannot show. Nothing here has run on a radio yet. Every
app below is receive only: do all of it with **Transmit OFF** (SET > Function
> Transmit) and stop if a step keys the radio.

You need APP.BIN, BOOT.BIN and the `APPS` folder from the same build on the
card. "Back" means EXIT, then ShackBox's screen within about 10 s.

## 1. Starting and coming back

| # | Do | Expect |
|---|---|---|
| 1 | MENU > DIGITAL > NAVTEX | "Starting", then the page, in about 10 s. Note the time |
| 2 | EXIT | DIGITAL, on the page with the NAVTEX tile. Transmit OFF |
| 3 | Take NAVTEX.BIN off the card, touch the tile | the page says it is not on the card; EXIT works |
| 4 | MENU > DIGITAL > APPS | XARA, HAMCLOCK and the others listed, no NAVTEX. MULTI moves the pick and the list |
| 5 | Start JT9 from APPS, EXIT | APPS again |
| 6 | In NAVTEX, turn AF, RF/SQL and MAIN | the level box as in ShackBox; the frequency moves. The knobs keep their places after EXIT |
| 7 | In NAVTEX, hold POWER 1 s | the radio turns off, and starts ShackBox next time |
| 8 | SET > Display: another theme and language, then NAVTEX | the same theme and language there |
| 9 | Start and leave an app ten times | ShackBox every time, nothing slower or lost |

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

## 4. Self-test

The nightly self-test touches tiles that now start an app. It needs the patch
handed over with this change before it runs on a radio.
