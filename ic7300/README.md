# ShackBox apps for the Icom IC-7300

Nineteen receive apps for the **original IC-7300 with firmware 1.43** (not the
MK2). They run from the SD card on top of Icom's own firmware, with JJ1BBY's
app loader.

> **Nothing here has run on a real radio.** It has run in the emulator
> (2026-12-30 and 31, below). Nothing here
> transmits.

| App | What it does | Radio set to |
|---|---|---|
| GRAYLINE | World map with day, night and the grayline; next sunrise and sunset at home | any |
| FT8 RX | Decodes FT8 every 15 seconds, logs it to the card, and maps the stations heard | USB, 10 band channels |
| WWV TIME | Reads the time code of WWV and WWVH, and says how far the radio's clock is off | AM, 2.5, 5, 10 or 15 MHz |
| HELL RX | Feld Hell as a picture; SAVE puts it on the card as a BMP | USB |
| JT9 RX | Decodes JT9 after each minute, and logs it to the card | USB, 9 band channels |
| BEACONS | The NCDXF/IARU beacon on each band now; FOLLOW tunes up the bands with one station | CW |
| ALE RX | 2G ALE: the stations heard, logged to the card | USB, 9 channels |
| CW SKIMMER | Many CW signals at once, the call signs listed and logged | CW or USB |
| JT65 RX | Decodes JT65A after each minute, and logs it to the card | USB, 9 band channels |
| NAVTEX RX | Weather and warnings for ships, as text | USB, 518, 490 and 4209.5 kHz |
| DSC RX | The digital calls of ships and coast stations | USB, 6 HF channels |
| SELCAL | The code a ground station rings an aircraft with | USB, 7 air route frequencies |
| RTTY RX | 45.45 baud, 170 Hz shift | LSB, 8 bands |
| PSK RX | PSK31 and PSK63 | USB, 9 bands |
| WSPR RX | Who is heard on WSPR, every two minutes | USB, 9 bands |
| WEFAX RX | Weather charts, drawn as they come, saved as BMP | USB, 12 station frequencies |
| OLIVIA RX | Olivia 8/250, 8/500, 16/500 and 32/1000, as text | USB, 7 calling frequencies |
| CW DECODE | Morse to text, one signal | CW, 9 bands |
| SSTV RX | Slow-scan TV pictures, drawn as they come, saved as BMP | USB (LSB below 10 MHz), 6 channels |

- [PLAN.md](PLAN.md): what the radio gives an app, what fits, what comes later.
- [LAPTOP.md](LAPTOP.md): how to build it with your own firmware file, try it
  in the emulator, then on a radio, and how to go back.

## What is proven, and how

"Host test" is made-up sound and a made-up radio on a PC.

| Item | Host test | Emulator | Real radio |
|---|---|---|---|
| Shared part: opening, leaving, frequency put back, help page, touch, keys | yes, 11 tests | yes (see note) | no |
| Shared part: 48 to 12 kHz, sound buffer, text | yes, 7 tests | no | no |
| Messages for no sound, wrong sample rate, no card, full card | yes | no | no |
| WWV: right time and clock error; nothing from noise or silence | yes, 6 tests | no | no |
| HELL: readable letters, clean and in noise; white paper in silence; the BMP | yes, 7 tests | no | no |
| JT9: right messages, clock correction, nothing from noise or silence, log | yes, 8 tests | no | no |
| JT9 on a real recording (played on the PC, not through a 7300) | yes: 7 messages, the same 7 our library finds | no | no |
| Every page drawn at 480 x 272 and looked at | yes | opening and help pages | no |
| JJ1BBY's build tool takes the apps and they fit | yes, with the real link step, **without** Icom's firmware | yes, with firmware 1.43 | no |
| The finished update file (`mod.dat`) | no | yes: built and started | no |

Emulator note, 2026-12-30: unpatched Unicorn (its calculations can be wrong),
no receiver. All three apps listed and opened; HELP opened and closed; the
WWV and JT9 band buttons tuned and EXIT put the frequency back; dial and touch
worked after EXIT; MENU, FUNCTION, M.SCOPE and EXIT keys left the app; 20
opens and closes in turn. Not shown: the message for SAVE with no card (there
was nothing to save), and any decoding. A small smudge after the frequency was
in the first pictures of WWV and HELL and not in later ones: cause not known.

Later the same day BEACONS, ALE RX and CW SKIMMER were added. Each has host
tests (made-up sound for ALE and the skimmer, so no real signal yet). In the
emulator the list showed all six on two pages, and each opened and left;
their buttons and help pages were looked at, and BEACONS' FOLLOW retuned.
Not measured: the skimmer's load on the radio's processor.
JT65 RX was added after them: host tests with made-up sound, and in the
emulator it opened, tuned and left, also in turn with JT9. How long this
radio takes to decode a minute is not known; its sound buffer is 2.7 s.
NAVTEX, DSC, SELCAL, RTTY and PSK came next: each decodes made-up signals in
its host tests, and in the emulator opened, showed its help, changed band and
left. None has decoded anything on a radio.
WSPR and WEFAX came last, checked the same two ways. In the emulator no sound
comes, so the chart drawing has only run on the host, not on a radio's screen.
Olivia and the CW decoder followed, checked the same two ways; the list then
showed all sixteen on four pages.
SSTV came after: a made-up picture comes through in its host test, and in the
emulator it opened on a fifth page, changed band and left.
FT8 came last: it decodes made-up slots in its host test, and in the emulator
opened, changed band, sat through a slot and left. **How long this radio takes
to decode a full band is not known.** Its sound buffer is 5.5 s.

GRAYLINE and FT8's map came on 2026-12-31. The sun is checked on the PC
against a few known times. The emulator's clock reads the year 2166, which the
app refuses, so the night shading was seen there only with a build that had
the date forced. Its pictures also showed a piece of the app list's heading
left on a newly opened app; every app now draws itself once more after two
seconds. These runs used the emulator with its Unicorn patches: without them a
grayline picture had a false band of night, because the emulated radio did not
keep one thread's floating-point registers from another's.

## Sizes

Measured with JJ1BBY's tool (SDK 0.2.3) and Arm gcc 13.2.1.

| App | Code | of 155,648 | Memory | of 1,042,000 | Thread stack used | of |
|---|---|---|---|---|---|---|
| WWV | 15,988 | 10 % | 33,736 | 3 % | 1,344 | 8,192 |
| HELL | 20,504 | 13 % | 104,184 | 10 % | 2,080 | 8,192 |
| JT9 | 31,000 | 20 % | 954,280 | 92 % | 10,328 | 32,768 |
| BEACONS | 10,500 | 6 % | 9,000 | 1 % | 976 | 8,192 |
| ALE | 18,000 | 12 % | 35,300 | 3 % | 4,912 | 16,384 |
| SKIMMER | 30,500 | 20 % | 130,700 | 13 % | 3,032 | 32,768 |
| JT65 | 32,300 | 21 % | 973,000 | 93 % | 5,360 | 32,768 |
| NAVTEX | 22,400 | 14 % | 41,000 | 4 % | 29,224 | 49,152 |
| DSC | 22,600 | 14 % | 37,000 | 4 % | 16,592 | 32,768 |
| SELCAL | 15,000 | 10 % | 34,000 | 3 % | 3,168 | 32,768 |
| RTTY | 18,300 | 12 % | 34,000 | 3 % | 2,392 | 32,768 |
| PSK | 21,600 | 14 % | 38,000 | 4 % | 14,064 | 32,768 |
| WSPR | 28,600 | 18 % | 979,000 | 94 % | 26,352 | 32,768 |
| WEFAX | 31,000 | 20 % | 383,000 | 37 % | 3,680 | 32,768 |
| OLIVIA | 22,200 | 14 % | 108,000 | 10 % | 2,336 | 32,768 |
| CW | 20,900 | 13 % | 35,000 | 3 % | 4,400 | 32,768 |
| SSTV | 21,200 | 14 % | 310,000 | 30 % | 2,104 | 32,768 |
| FT8 | 40,100 | 26 % | 915,000 | 88 % | 44,632 | 57,344 |
| GRAYLINE | 18,300 | 12 % | 8,800 | 1 % | 2,672 | 8,192 |

The stack figures are worked out from our own code by the build script. What
the radio's functions add is not known; the build keeps 4,096 bytes for them.

## Not known until a radio is on the bench

- Whether the radio's sound to the apps is really 48 kHz. The apps check it
  against the clock and say WRONG SOUND SPEED if not.
- Whether WWV's 100 Hz time code gets through the radio's receive audio. If
  it does not, the WWV app can not work.
- The WWV reader has never been tried on a real recording.
- How long JT9's decoding takes. It took 0.1 to 0.2 s on the PC. There are
  about 10 s until the next minute, and a buffer for 5 s more.
- Whether setting the frequency from an app changes the mode.
- JT9's channels: 1.839, 3.572 and 7.078 MHz were found in a published list.
  The others are the usual ones, from memory: check them.

An app can not read the radio's mode, so it can not put one back. It never
changes the mode; each page says which one to set.

## Folders

| Folder | What |
|---|---|
| `kit/` | The shared part: the SDK's functions as safe Rust, sound, screen, card, world map, an app's life; and the made-up radio for tests |
| `apps/` | The nineteen apps, each with its tests |
| `modules/` | Each app's `module.toml` for the build tool |
| `tools/build.py` | Rust to a folder that the build tool takes, with our own checks |

Tests: `cargo test` in this folder. The pages land in `out/pages/`. The real
recording: set `JT9_SAMPLE` and run
`cargo test -p app-jt9 --release -- --ignored --nocapture`.

What `tools/build.py` refuses: any "tx" permission or transmit function,
floating point in the audio interrupt, registers the radio does not keep, a
panic outside the app's own thread, and a stack that is too small.

The floating-point calling conventions differ: Rust's target is hard-float
and the SDK is softfp. Only whole numbers and addresses pass between the two
(`kit/src/sys.rs`), so the difference never matters.

## Credits

- **JJ1BBY** made the app loader, SDK and build tool
  ([ic_cfw_apps](https://github.com/JJ1BBY/ic_cfw_apps)) and the emulator
  ([ic705-emulator](https://github.com/JJ1BBY/ic705-emulator)). Without them
  there would be nothing here.
- **EA2OY** made [LINCE-7300](https://github.com/EA2OY/LINCE-7300), 18 apps on
  that loader. Their documents gave the real limits, and their radio showed that
  apps work on an IC-7300.

## Licences and sources

ShackBox is MIT. IC-7300 is a trademark of Icom Inc.; ShackBox is not
connected with Icom.

| What | From | Licence |
|---|---|---|
| Function names and numbers in `kit/src/sys.rs` | ic_cfw_apps `sdk/`, commit 21cd2a48 | MIT |
| `kit/font/` (tests only) | the same | MIT, with its licence file |
| `kit/src/land.bin` | Natural Earth 1:110m land (naturalearthdata.com), made into a 240 x 80 grid | Public domain |
| Real JT9 recording | WSJT project sample `JT9+JT65/130610_2343.wav`, SourceForge, fetched 2026-12-27 | Not in this repository |
| LINCE-7300 | Facts from its documents only | GPL-3.0, nothing copied |
| ic705-emulator, `tools/ic705mod` | Outside tools | GPL-2.0, nothing copied |

No Icom file, or anything taken out of one, is or may be in this repository.
