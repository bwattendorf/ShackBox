# The ShackBox SDK: the plan

For v1.0.0-rc.2. One example app, built on Windows 11, ran on a radio on
2026-12-27; the rest is **PC-tested, radio check pending**.

The SDK is one zip, `ShackBox-SDK-VERSION.zip`. With it, Python and one free
compiler, anyone can write a ShackBox card app without our source tree. It is
built on what we have: the app kit (`firmware/src/apps/kit`), the template,
the checked `.BIN` format and the simulator. The guide is
[MAKE_AN_APP.md](MAKE_AN_APP.md); for apps inside our source tree it is
[APP_SPEC.md](APP_SPEC.md).

**Receive only.** The SDK offers no transmit. See "Receive only" and "Transmit,
later" below.

## 1. What our own apps use

Counted from the built programs (`nm` over the objects of the 42 card apps and
the template on this branch, 2026-12-27): how many of those 43 call each part.

| Part | Apps | What they call most |
|---|---|---|
| The app's definition (`app_kit.h`) | 43 | `app_def`, `app_kit_exit`, `app_kit_radio_up` |
| Our small C library (`lib.h`) | 37 | `memset` 32, `memcpy` 30, `format` 19, `strlen` 17 |
| The console (`remote.h`) | 38 | `say` 38, `same_text` 11 |
| The page (`kit_page.h`) | 33 | `kit_page_shell` 33, `kit_note` 16 |
| The look (`theme.h`, `popup.h`) | 28 | `ui_text` 27, `ui_box` 26, `ui_tile_style` 26, `ui_return_icon` 24 |
| LVGL | most | 87 different functions |
| The receiver (`kit_radio.h`) | 27 | `kit_rx_get` 20, `kit_rx_tune` 19, `kit_rx_audio` 14, `kit_rx_can` 11 |
| FreeRTOS, called directly | 29 | critical sections 29, `xTaskGetTickCount` 23, `xTaskCreate` 17 |
| The card, called directly (`fat.h`, `sd_paths.h`) | 16 | `fat_load` 16, `fat_find_in` 16, `fat_write` 8 |
| The settings (`settings.h`) | 15 | `settings_get` 15 |
| GPS (`gps.h`) | 19 | the `gps` record |
| The log (`log.h`) | 30 | `log_write` 30 |
| The station page (`kit_station.h`) | 10 | |
| Wi-Fi (`kit_wifi.h`, `tcp_stream.h`) | 5 | |
| Text entry (`entry.h`) | 5 | `ui_entry_open` 5 |
| The launch block (`kit_launch.h`) | 4 | `kit_launch_arg`, `kit_out_tuned` |

Four apps (XARA, FREEDV, JS8, HAMCLOCK) include the kit's own `app_kit.c` in
their source to change its size. That is why drivers show up in their count; no
outside app may do it.

Two things stand out. Most receivers write the same decoder task by hand (a
ring, a task, critical sections), and most apps with a file call the FAT code
themselves. Those are the two places where a beginner would break the radio's
program, so the SDK gets a small kit part for each: `kit_listen.h` and
`kit_file.h`.

## 2. Which functions an app may use

Three kinds. The first two are in the zip's `include/`. The third is not.

**Stable.** Works the same in every SDK 1.x. We add, we do not change or remove.

| Header | What |
|---|---|
| `app_kit.h` | `struct app_def` (the fields marked public), `app_kit_exit`, `app_kit_exiting`, `app_kit_radio_up` |
| `kit_page.h` | `struct kit_page`, `kit_page_shell`, `kit_note`, `kit_note_in` |
| `kit_radio.h` | `kit_rx_count`, `_get`, `_can`, `_tune`, `_volume`, `_rf_gain`, `_sql`, `_att`, `_audio`, `kit_mode_name`, the modes |
| `kit_clock.h` (new, rc.3) | UTC in milliseconds and where it came from (ShackBox, GPS), from any task |
| `kit_listen.h` (new) | a decoder on a task of the kit's, fed with audio at 8, 12 or 16 kHz, or (rc.3) the raw FM discriminator at 24 kHz, every keying refused meanwhile; `kit_lock`, `kit_unlock` |
| `kit_file.h` (new) | the app's own files in its own folder on the card |
| `kit_task.h` (new, rc.3) | one task of the app's own, its code in the app's folder `own/`, its stack watched as it runs |
| `theme.h`, `popup.h` | `ui_box`, `ui_text`, `ui_tile_style`, `ui_panel_style`, `ui_c`, `ui_return_icon`, the colours and fonts |
| `remote.h` | `struct remote_command`, `say`, `same_text`, `parse_number` |
| `lib.h` | the memory and text functions |
| `input.h`, `keys.h` | the names of the keys and dials |

**May change.** It works, but a later 1.x may change it. Rebuild with the new
SDK if you use it.

| Part | Why it is not stable yet |
|---|---|
| `lvgl.h` and all of LVGL | not ours: a newer LVGL may rename things |
| `shackbox_*.h`, the receivers of our Rust library | the library is version 0.1 |
| `kit_launch.h`: `kit_launch_arg`, `kit_out_msg` | only four of our apps use it |
| `kit_radio.h`: `kit_rx_scope` | one line of the band scope; its size may change |

**Private.** Not in the zip's headers, and the build tool refuses a program that
calls it by name.

- Everything that transmits: `gen_tx*`, `radio_tx*`, `radio_want_tx`,
  `tx_guard*`, `tx_enable*`, `kit_tx*`, the `_tx_` half of the library.
- The board: `radio.*`, drivers, registers, FPGA and DSP words, RAM addresses.
- FreeRTOS, the FAT code, `sd_paths.h`, the settings file, the log.
- `kit_voice` and the vocoders (OpenDMR's licence covers ShackBox only),
  codec2 (LGPL).
- Wi-Fi, GPS, the station page, the paddle, the logbook, the keyboard,
  `app_kit_spans`: useful, but not ready to promise. See "What is missing".

How it is kept: the public headers are cut from the real ones, not copied by
hand. `/* SDK: private */` ... `/* SDK: public */` marks in our headers say what
is left out. The list of names an app may call (`symbols.txt` in the zip) is
made from the cut headers by the compiler.

## 3. What an outside app needs today and cannot get

Before the SDK:

1. **The whole tree.** An app is built by our 1,800-line Makefile, with
   FreeRTOS, LVGL and TI's Wi-Fi code fetched first.
2. **The Rust library.** Rust and a 130 MB build, for one decoder.
3. **A build on Windows or macOS.** `build.py` finds the ARM compiler for Linux
   only.
4. **A list of what is safe to call.** Every function was in reach.
5. **A decoder task and a file** without FreeRTOS and FAT code.
6. **A version.** An app could not say what it was built for.
7. **A maker.** The APPS page could not say who made an app.

With the SDK, 1 to 7 are answered. What is still missing:

- transmit (below)
- Wi-Fi, GPS position, the operator's call and locator, the logbook, the
  on-screen keyboard: each needs a small, safe kit call first
- the page on macOS, and on Windows without WSL (the simulator needs Linux)
- a picture of the app's own on the APPS page
- text in more than one language

## 4. The version rule

There are two numbers.

- **The package's version**, `1.0.0-rc.2`: which zip it is.
- **The SDK version**, `1.0`: what an app and a radio must agree on.

An app carries the kit inside itself. So the SDK version is not about the kit's
functions. It is about what the app meets on the radio: how BOOT.BIN starts it,
the hand-over in RAM, the RAM map, the settings file and the DSP program.

- **Minor** goes up when ShackBox gives apps something more. An app for 1.0
  runs on 1.3.
- **Major** goes up when an old app would no longer work.

`firmware/src/lib/sdk_version.h` holds the SDK version and the oldest major this
ShackBox still starts.

The build tool writes an **SDK block** into the app's 512-byte header at byte
128, where every file so far has zeros:

| Byte | Size | What |
|---|---|---|
| 128 | 8 | `SBXSDK1` and a zero |
| 136 | 2 | SDK major |
| 138 | 2 | SDK minor |
| 140 | 32 | who made the app, 1 to 31 printable ASCII characters, zeros after |
| 172 | 4 | CRC-32 of the 44 bytes before |

What the radio does:

| The app's header | What the radio does |
|---|---|
| no SDK block (zeros) | one of our own, or an old file: as before |
| SDK version this ShackBox knows | starts it |
| newer | refuses: "needs a newer ShackBox" |
| major too old | refuses: "too old for this ShackBox: get a newer one" |
| block damaged | refuses, and says so |
| SDK block and the transmit mark | refuses: an SDK app is receive only |

A ShackBox from before this change does not read the block. It starts the app as
it starts any other.

## 5. Apps from other people

Built, because it is small: the SDK block carries the maker, and the APPS page
shows it.

- The app's line on the page: `0.1  by NAME`, in place of the size.
- With the app picked, the top line says: "Made by NAME. Not a ShackBox app."
- The build tool asks for a maker and refuses names that look like ours.

This is a **label, not proof**. Someone can leave the block out, or write a
false name. Proof needs a signature: later, a maker could sign the file with
their own key, and the page would say "signed by" only for keys the operator
has accepted. Not built.

## 6. Receive only

- The public headers have no transmit call.
- The build tool refuses a program that calls anything private, transmit
  first, and never writes the transmit mark.
- The kit in the SDK is built with `APP_KIT_RX_ONLY`: it does not take over
  ShackBox's "Transmit ON". Transmit is OFF for as long as the app runs, so the
  microphone's PTT does nothing either. ShackBox has its own setting back
  afterwards. `tx_guard` is not changed.

**This is not a lock.** An app is a program with full control of the radio's
hardware, like ShackBox itself. Someone who wants to can write to the
hardware directly and get around all of this. The rules stop mistakes, not bad
intent. So: only run apps from people you trust.

## 7. Transmit, later (not built)

How it could be offered safely. The rule: the app never keys the radio. It
hands over what to send, and the kit decides.

1. **One call**, for example `kit_tx_offer(kind, samples, length)`. No key-down
   call, no power call, no way to skip a check. It goes to `gen_tx` and so
   through `tx_guard`, as our own apps do.
2. **The operator starts each one**: a touch on a SEND key that the *kit*
   draws, never an app's own key, and never the console. The kit shows the
   frequency, mode, power and length first.
3. **Band plan**: `tx_guard`'s table for the radio's region, checked for the
   whole width of the signal, not only the dial.
4. **Power**: never above Max TX Power, with a lower limit of its own for
   outside apps at first (for example 1 W).
5. **SWR**: the trip and the latch in `tx_guard`, as today. After a trip, no
   app can clear it; the operator does, in ShackBox.
6. **Heat**: a limit on the duty cycle (for example 30 s in any 2 minutes), and
   stop on the PA's own temperature or current reading.
7. **Key-down time**: a limit for each kind, shorter than the time-out timer.
   The kit ends the transmission if the app stops feeding it for 100 ms.
8. **Identification**: the kit sends the call sign, not the app.
9. **A new header mark**, "asks to transmit", shown on the APPS page, and a
   switch in SET, OFF by default, for each app.
10. **Bench check first**: each kind on a dummy load, as every mode of ours.

Even then a bad program could go around the kit. Real protection needs the
transmit checks outside the app, in the DSP or the FPGA. That is the step to
take before this is offered to everyone.

## 8. The package

`tools/make_sdk.py` makes it. What is in it:

| Folder | What | Licence |
|---|---|---|
| `sdk.py` | the one tool: `new`, `build`, `test`, `copy`, `compiler` | MIT |
| `include/` | the public headers: the kit's and the 13 receivers' that need only the radio's audio | MIT |
| `include/lvgl/` | LVGL's headers | MIT |
| `lib/arm/` | the kit and shackbox-modes, compiled for the radio; `app.ld`; `symbols.txt` | see `licenses/` |
| `kit/` | the kit's source, to read | MIT |
| `template/`, `examples/` | the app to copy, three examples | MIT |
| `lib/linux-x64/` | the simulator and shackbox-modes, compiled for a Linux PC | see `licenses/` |
| `tools/` | what `sdk.py` uses: `mkboot.py` (the checked `.BIN`), `stack_depth.py`, `mkfat.py` | MIT |
| `docs/` | the guide, its pictures, the reference | MIT |
| `licenses/` | the licence of every part | |

Left out: OpenDMR's vocoders (allowed in ShackBox only), codec2 (LGPL), TI's
Wi-Fi code (not needed), anything from Icom, every key.

The library is not whole: only the functions the headers offer, and what they
need, are in it. The simulator is compiled, not source: its source is in the
repository (`firmware/src/sim/sdk_sim.c`).

Receivers left out: pocsag, ais and aprs (written for ShackBox's own page kit; the
FM discriminator they need is in since rc.3), olivia
and detect (they need memory the kit does not hand out yet), and the digital
voice ones.

**Same input, same zip.** Files in a fixed order, one fixed date, no build
paths in the libraries. The test makes the zip twice and compares. "Same input"
includes the compiled Rust library: another Rust compiler makes another one.

**The compiler** is not in the zip (it is GPL, and large). `sdk.py compiler`
fetches xPack's GNU Arm Embedded GCC 9.3.1 for the PC it runs on, and checks
its SHA-256. Arm's own 9-2020-q2 works too.

| | Windows | macOS | Linux |
|---|---|---|---|
| `new`, `build`, `copy` | yes | yes | yes |
| `test` (the page on the PC) | in WSL | no | yes, x86-64 |

What of this was really tried is in
[cloud/rc2-sdk.md](cloud/rc2-sdk.md).

## 9. The three examples

1. `counter`: a page with touch keys and the dial.
2. `rtty_rx`: audio in, the library's RTTY receiver, text on the screen.
3. `notes`: saves a file on the card and reads it back.

`tools/test_sdk.py` unpacks the zip in an empty folder outside the repo, builds
all three and the template there, checks each `.BIN`, and runs each page on the
PC. It also puts Icom files, keys, addresses and transmit calls into a copy to
see that the check finds them, and tries what `sdk.py` must refuse.
