# Apps in ShackBox's own source tree

For an app that is to come with ShackBox, and for one that needs what the SDK
does not offer. **To make an app of your own, start with
[MAKE_AN_APP.md](MAKE_AN_APP.md)**: the SDK is one zip, needs no source tree and
is much shorter.

This page has the steps, the integration spec (what an app must do to be
merged) and the prompt for Claude for work in this repository. The format in
full detail, byte by byte, is in
[firmware/docs/APPS.md](../firmware/docs/APPS.md).

This is the interface of v1.0 as it is being built. What v1.0 adds to
v0.6.0-beta.3's is marked "v1.0"; an app that uses it needs a v1.0 ShackBox.
Which part of it is stable, for SDK apps, is in [SDK_PLAN.md](SDK_PLAN.md).

**An app has full control of the radio's hardware.** There is no sandbox.
Read the source, or trust who built it, before you put an app on your card.

## Ways to make one

1. **Start from the template** (recommended). Copy `firmware/src/apps/template`:
   one page with the frequency, the S-meter, the audio's level and an EXIT key,
   and a PC test. The build's tests build it, so it works in every release. Then
   take what you need from the shipped app closest to yours:

   | You want | Look at |
   |---|---|
   | A page with ShackBox's look and settings | `firmware/src/apps/navtex` |
   | A receive decoder with text | `firmware/src/apps/cwskim` |
   | A receive decoder with a picture | `firmware/src/apps/wefax` |
   | Timed slots (UTC) | `firmware/src/apps/weak` (JT9) |
   | A display with no decoder | `firmware/src/apps/hamclock` |
   | Something that transmits | `firmware/src/apps/js8`, after a receive-only version works |

2. **With Claude:** use the [prompt](#prompt-for-claude) below in Claude Code,
   opened in your clone of this repository.
3. **Move a page out of ShackBox** into an app: open an issue first, because
   v1.0 is already moving most of them.

## Steps

1. Get the source: `git clone https://github.com/bwattendorf/ShackBox`, on
   Linux or in WSL on Windows. `firmware/README.en.md` lists what to install.
2. Copy the template to `firmware/src/apps/yourapp/` and rename its files and
   the name in its `app_def`. Keep the logic (decoding,
   parsing, state) in a file with no screen or radio calls, so it can be
   tested on a PC.
3. Add it to `firmware/src/apps/pages.mk`: its name in `PAGE_APPS`, its files
   in `YOURAPP_PAGE` (as `TEMPLATE_PAGE`), and a `YOURAPP_STACK` line if it has a
   task of its own (as `NAVTEX_STACK`). The link rule with the memory checks
   comes with it. Then add its line to `APPS` in `firmware/build.py`, which puts
   it on the card.
   An app for the release also gets a tile in the DIGITAL section it belongs to
   and an icon of its own: [APP_PLATFORM.md, "Tiles"](APP_PLATFORM.md#tiles).
   `tools/test_menu_tiles.py` fails without them. An app of your own on your own
   card needs neither: the APPS page lists it.
4. Add a PC test, `firmware/src/tests/test_yourapp.c`, with its `TESTS +=` and
   `TEST_SRC_` lines in `firmware/src/Makefile` (`test_template` is the example),
   and a simulator script, `firmware/sim/scripts/app_yourapp.txt`. See your
   screen without a radio: `make -C src sim`, then
   `src/build/sim/YOURAPP-sim -o OUT sim/scripts/app_yourapp.txt`.
5. Build and test: `cd firmware && python3 build.py --test`. Your file is
   `firmware/build/card/IC-705/APPS/YOURAPP.BIN`.
6. Copy it to `\IC-705\APPS` on the card, or send it over USB:
   `python3 tools/ic705_update.py "YOURAPP.BIN=APPS\YOURAPP.BIN"`.
7. On the radio, with Transmit OFF: start it, use every key, press EXIT, and
   check that ShackBox returns on the same frequency and mode.
8. To share it, open a pull request with the test results and what you saw
   on the radio.

## Integration spec

MUST means a pull request is not merged without it.

### The file

- The name MUST be 1 to 8 of `A-Z 0-9 _ -`, then `.BIN`. Not `APP.BIN` or
  `BOOT.BIN`.
- The program MUST load at `0x20010400` and carry the app block, both made by
  `tools/mkboot.py --load 0x20010400 --app NAME --app-version X.Y`. Name and
  version are at most 15 printable characters.
- Add `--app-tx` only if the app can transmit. ShackBox refuses a file whose
  header, app block or CRC is wrong.

### The program

- It MUST be built on the app kit (`firmware/src/apps/kit`) and define one
  `const struct app_def app_def`. Any hook may be 0.

  | Hook | Task | Use it for |
  |---|---|---|
  | `start` | before the tasks run | create your own tasks |
  | `card_ready`, `card_poll` | remote | all SD card work |
  | `gui_build`, `gui_tick` (100 ms), `input` | gui | all screen work |
  | `radio_up`, `radio_poll` (10 ms) | dsp | tuning and radio state |
  | `radio_tick` (2 ms) | dsp | the paddle, for practice only |
  | `audio_sample` | radio | take one 16 kHz sample and return at once; use `kit_rx_audio` instead |
  | `card_busy` (v1.0) | remote | 1 while work must end first at EXIT (a file being saved); waited for at most 10 s, or `busy_ms` |
  | `leaving` | remote | stop work and close files before EXIT |
  | `switching_off` (v1.0) | power | POWER held: tell a part that must know first (Wi-Fi), 3 s at most |
  | `commands`, `info` | remote | your USB console words |

- Screen calls MUST be made only from the gui task, and card calls only from
  the remote task.
- What takes the audio (`kit_rx_audio`) MUST NOT block, allocate or decode. Put
  samples in a ring and decode in your own task. `apps/rxkit` does this and
  gives 12 kHz audio.
- A task that uses floating point MUST declare it
  (`portTASK_USES_FLOATING_POINT`).
- It MUST NOT touch radio registers, FPGA words or the sub-CPU directly, nor
  include a driver's header. Ask the kit, so the app can move to other radios:
  `kit_radio.h` (v1.0) tunes, reads the S-meter and knobs, and gives the
  audio. `tools/app_port.py` checks this.
- Every radio call names a receiver, `KIT_RX_MAIN` (0) for the main one. An app
  MUST work on a radio with one receiver and MUST NOT assume that there are two
  (`kit_rx_count()`).
- `.shell = &kit_page_shell` with a `struct kit_page` (v1.0) gives an app
  ShackBox's status line, title, theme, language and dials; the kit then calls
  the page's `build`, `update`, `closed` and dial hooks instead of `gui_build`,
  `gui_tick` and `input`.
- A page with settings in a view of its own (a SETUP key) SHOULD give its
  `struct kit_page` a `setup` and an `in_setup` (v1.0). ShackBox then lists
  the app in SET > App Settings and starts it there with the argument
  `view=setup`: the kit calls `setup` on the page just built, and goes back
  to ShackBox when `in_setup` says the view has closed. Settings that are a
  tab of the page give `setup` alone. An app of the release also needs its
  row in `app_sets` (`firmware/src/app/menu_nav.c`);
  `tools/test_menu_tiles.py` fails without it, and `tools/test_sim_apps.py`
  needs the touch that opens the same view by hand (`SETUP_TOUCH`).
- A callsign on an app's screen SHOULD open its station page (v1.0), as
  everywhere in ShackBox: `.station = &kit_station` and `kit_station_open(call)`,
  or `stn_touch()` on a row (`apps/kit/kit_station.h`), with
  `$(KIT_STATION_SRC)` in the app's sources (`$(KIT_STATION_OWN)` without the
  kit's page). An app MUST NOT write a callsign look-up of its own or fetch one.
- It MUST offer an EXIT key that calls `app_kit_exit()` (a page calls the
  `exit` its `build` was given).
- Wi-Fi in an app (v1.0) is `apps/kit/kit_wifi.h`: it joins the network of
  ShackBox's `WIFI.TXT`, for connections the app makes itself. An app MUST NOT
  serve anything on the network, and MUST NOT write `WIFI.TXT` or show its
  password. Say in your app's notes what it sends and to whom.
- `keep_tune` (v1.0) set to 1 in the `app_def` leaves the radio on the
  frequency and mode the app ends on. 0: ShackBox comes back where it was.
- It MUST fit: the build's `app_room.py` and `stage_mem.py` checks pass
  unchanged. Large buffers come from the app's own `.bss` or `app_kit_spans`.

### Arguments in, results out (v1.0)

ShackBox can start an app with a frequency, a mode and `KEY=VALUE` arguments,
and the app can hand something back when it ends
(`firmware/src/apps/kit/kit_launch.h`). On the USB console:
`app NAME [FREQ [MODE]] [KEY=VALUE ...]`.

| Call | What it does |
|---|---|
| `kit_launch_arg("key")` | the argument's value, 0 if it was not given |
| `kit_launch()` | everything given. The kit has already tuned to the frequency |
| `kit_out_msg(text)` | a line ShackBox shows when it is back |
| `kit_out_log(adif)` | one contact as an ADIF record, added to `\SHACKBOX\LOGS\APPLOG.ADI` |
| `kit_out_tuned(rx, hz, mode)` | where to leave receiver `rx` (0 is the main one) |

- An app MUST work with no arguments, and MUST check each value: anyone can
  type one.
- An argument MUST NOT start a transmission, turn Transmit on or raise power.
  Nothing in the block can do that, and an app must not add a way.

### Settings, files and privacy

- ShackBox's settings are read-only to an app. The kit saves the AF GAIN, RF
  GAIN and SQL knobs as the operator leaves them, and ShackBox's own pages save
  their choices. Anything else needs a file of your own.
- Screen texts: your own app may write them in English. A page of ShackBox's
  takes them from `ui/lang/en.txt`, its prefix listed in `ui/lang/apps.txt`.
- An app's own files go in `\SHACKBOX` on the card, in the folder that fits
  (`CONFIG`, `LOGS`), through `fs/sd_paths.h`.
- A missing, empty, huge or damaged file MUST give a message, never a crash.
- It MUST NOT log or show passwords, or send anything off the radio unless
  the user turned that on. A new outside service needs a row in
  [docs/SERVICES.md](SERVICES.md) first.

### Transmit

- A receive-only app MUST have no transmit code at all, and its test MUST
  show that `tx_guard` saw no request.
- A transmitting app MUST key only through `gen_tx` (`app/gen_tx.h`). That
  path checks the Transmit switch, Max TX Power, the band plan, the SWR trip,
  the time-out timer and the watchdog. It MUST NOT bypass or change any of
  them.
- It MUST have its own `gen_tx` kind with its bench lock (`GEN_TX_BENCH_...`)
  at 0. The lock is changed only after a bench check into a dummy load.
- Tests MUST show that it is refused with Transmit OFF and held to Max TX
  Power. Only the operator starts a transmission.

### Code and licence

- Your code is MIT, or another licence that allows it to be used here. Do not
  copy or port GPL, LGPL or AGPL code, or code with no licence. Write from
  published specifications.
- List every outside table, sample file and specification in
  [docs/PROVENANCE.md](PROVENANCE.md), with its source and licence.
- No compiler warnings. Do not delete, skip or weaken a test to make it pass.

### Checklist for a pull request

- [ ] `python3 build.py --test` passes, with the numbers in the pull request
- [ ] Start, every key, EXIT and return checked on a radio, or stated as not
      done
- [ ] Bad and missing files tried
- [ ] Transmit: none, or bench-locked with the tests above
- [ ] PROVENANCE.md and, if needed, SERVICES.md updated
- [ ] A short section for the manual, saying what is untested

## Prompt for Claude

Open Claude Code in your clone of the repository, fill in the first four
lines, and paste:

```text
Build a ShackBox card app for the Icom IC-705.

App name (up to 8 letters): MYAPP
What it does: ...
What it needs from the radio (audio, frequency, GPS, card files): ...
Receive only, or does it transmit: receive only

Read these first: docs/APP_SPEC.md (its integration spec is the set of
rules), firmware/docs/APPS.md, firmware/src/apps/kit/app_kit.h,
kit_page.h, kit_radio.h and kit_station.h, the template app in
firmware/src/apps/template,
and the shipped app closest to mine. Start from a copy of the template.

Before writing code, show me a short plan: the screen layout with its keys,
the tasks, the memory it needs, the files it reads or writes, the published
specifications you will work from, and anything the app kit cannot do yet.
Wait for my OK.

Then build it:
1. Put the logic in files with no screen or radio calls. Write its PC tests
   first, including bad input, missing files and full buffers.
2. Add the app_def, the screen and an EXIT key.
3. Add its lines to firmware/src/apps/pages.mk and firmware/build.py as the
   template's guide says, keeping the memory and stack checks. Give it a tile
   in its DIGITAL section and an icon of its own (docs/APP_PLATFORM.md, Tiles).
4. Run "python3 build.py --test" in firmware/ and fix what fails. Do not
   skip or weaken a test, and do not change the memory limits.

Limits:
- Do not read or copy GPL, LGPL or AGPL source, or code with no licence. Work
  from published specifications and list each one in docs/PROVENANCE.md.
- If it is receive only, include no transmit code. If it transmits, key only
  through gen_tx, leave its bench lock at 0, and test that it is refused with
  Transmit OFF and held to Max TX Power.
- Do not load anything onto a radio, key a transmitter, push, or open a pull
  request unless I ask.

When you finish, tell me what you built, the test counts, how much memory it
uses, how to install it, what to check on the radio with Transmit OFF, and
what is untested.
```

For a second round, tell Claude what you saw on the radio: the app's name and
version, what you pressed, what the screen showed, and the lines the USB
console's `info` prints. Leave out Wi-Fi names, passwords, serial numbers and
your exact position.
