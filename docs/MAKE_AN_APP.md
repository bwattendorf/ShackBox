# Make a ShackBox app

Make your own page for the IC-705. You need a PC and the ShackBox SDK (one zip).
You do not need the ShackBox source.

An app is one file, `NAME.BIN`, on the radio's SD card. You start it from the
radio's menu. It gets the screen, the dials and the receiver. EXIT brings
ShackBox back. Nothing is written into the radio itself.

| ![The page the template makes: frequency, S-meter and audio level](images/sdk/start.png) | ![The APPS page with three apps of other people](images/sdk/apps.png) |
|---|---|
| The first app you will build | Your app in the radio's APPS list |

**Tried on a radio** (2026-12-27): the template, built on Windows with this
guide, ran on an IC-705 and went back to ShackBox. The examples are PC-tested
only. The pictures are from the PC simulator.

## Before you start: two things to know

1. **The SDK is receive only.** It has no way to transmit, and it refuses to
   build an app that tries to.
2. **That is not a lock.** An app is a program with full control of the radio's
   hardware. There is no sandbox. A bad app could transmit, or worse. So only
   run apps from people you trust, and read the source if you can.

## 1. Get ready (once)

You need:

- The ShackBox SDK: `ShackBox-SDK-1.0.0-rc.3.zip`. Unpack it anywhere.
- Python 3.8 or later, from [python.org](https://www.python.org/downloads/).
  Linux and macOS often have it already.

Open a terminal in the unpacked folder. Get the compiler, a free download of
about 100 MB (it stays in this folder):

```
python3 sdk.py compiler
```

**On Windows, type `py` where this guide says `python3`.**

## 2. Make your app

Think of a name: 1 to 8 capital letters or digits. `--maker` is you. The radio
shows it next to the app; a call sign is fine.

```
python3 sdk.py new MYAPP --maker "W1BAW"
```

You now have a folder `MYAPP` with a small app that works: it shows the
frequency, the S-meter and how loud the audio is.

## 3. Build it

```
python3 sdk.py build MYAPP
```

This makes `MYAPP/build/MYAPP.BIN`. If something is wrong, it says what and
where, and makes no file.

## 4. See it on your PC

```
python3 sdk.py test MYAPP
```

The app runs on the PC with a made-up radio. The file `MYAPP/test.txt` says what
to touch and turn, and when to take a picture. The pictures are in
`MYAPP/build/test`.

This step needs Linux with `gcc` (`sudo apt install gcc`). On Windows, use
[WSL](https://learn.microsoft.com/windows/wsl/install) (Linux inside Windows).
It does not work on a Mac. The other steps work without it.

## 5. Put it on the radio

Switch the radio off, take the SD card out and put it in your PC. Use your
card's own place:

| | |
|---|---|
| Windows | `py sdk.py copy MYAPP E:\` |
| macOS | `python3 sdk.py copy MYAPP /Volumes/CARD` |
| Linux | `python3 sdk.py copy MYAPP /media/you/CARD` |

Eject the card, put it back and start ShackBox. Set **Transmit to OFF**. Then
MENU > TOOLS > APPS, touch your app, and START. The page says "by" and your
name, and "Not a ShackBox app". EXIT brings ShackBox back.

If the radio does not come back, hold POWER to switch it off, and start again.
If it still does not, delete the file from `\IC-705\APPS` on the card.

## 6. Change it

Open `MYAPP/template_app.c` in any text editor. Change a text, then build and
test again. Four examples show the rest. Copy one to start from it:

```
python3 sdk.py new MYRX --maker "W1BAW" --like rtty_rx
```

| Example | What it teaches | |
|---|---|---|
| `counter` | touch keys, the MAIN and MULTI dials | ![The counter example](images/sdk/counter.png) |
| `rtty_rx` | a receiver: the audio goes to a decoder, its text to the screen | ![The RTTY example with a made-up call](images/sdk/rtty.png) |
| `notes` | save a file on the card and read it back | ![The notes example](images/sdk/notes.png) |
| `fmdata` | the raw FM signal, for a decoder of FM data | ![The FMDATA example with made-up data](images/sdk/fmdata.png) |

## How an app works

The kit calls your functions. You never wait for anything; you do a little and
return. This is a whole app:

```c
#include "app_kit.h"
#include "kit_page.h"
#include "theme.h"

static void build(lv_obj_t *root, int top, void (*exit)(void))
{
    (void)exit;                 /* call it for an EXIT key of your own */
    lv_obj_set_pos(ui_text(root, &ui_font_bold_18, UI_FG, "Hello"), 10, top + 10);
}

static const struct kit_page page = { .build = build };

const struct app_def app_def = {
    .name = "MYAPP",
    .shell = &kit_page_shell,
    .page = &page,
};
```

| You want | Use | Header |
|---|---|---|
| Make the page | `build()` in your `struct kit_page` | `kit_page.h` |
| Show what changed | `update()`, called many times a second | `kit_page.h` |
| The dials | `main_dial()`, `multi()`, `push()` | `kit_page.h` |
| Open on your own settings view (`app NAME view=setup`) | `setup()`, `in_setup()` | `kit_page.h` |
| A box, a text, a key | `ui_box`, `ui_text`, `ui_tile_style` | `theme.h` |
| Frequency, mode, S-meter | `kit_rx_get`, `kit_rx_tune` | `kit_radio.h` |
| Sound for a decoder (8, 12 or 16 kHz) | `kit_listen` | `kit_listen.h` |
| The raw FM signal, for FM data (24 kHz) | `kit_listen` with `KIT_LISTEN_DISC` | `kit_listen.h` |
| The time (UTC, for a mode in time slots) | `kit_clock` | `kit_clock.h` |
| A file on the card | `kit_file_read`, `kit_file_write` | `kit_file.h` |
| A part of a big file | `kit_file_read_at`, `kit_file_size` | `kit_file.h` |
| Work that never ends, or calls itself | `kit_task`, code in `own/` | `kit_task.h` |
| A decoder that is ready | acars, ale, cw, dsc, hell, navtex, nwrsame, psk, rtty, selcal, sstv, wefax, wwv | `shackbox_NAME.h` |

Each header explains its functions. The screen is 480 x 272 and is drawn with
[LVGL 9.2](https://docs.lvgl.io/9.2/).

### Rules that save you trouble

- Never wait or loop for long in a function the kit calls. The screen stands
  still until you return.
- Big arrays must be `static`. There is no `malloc`.
- Text goes together with `format()`, not `printf()`. `say()` writes to the USB
  console.
- The decoder's `push()` and `turn()` run beside the page. They must not touch
  the screen. Use `kit_lock()` and `kit_unlock()` around what both sides use.
- Work that runs in a loop of its own, or a function that calls itself, goes
  in a folder `own/` in your app's. It gets a task and a stack of its own
  (`kit_task.h`), and `sdk.py` checks that the page and `own/` do not call each
  other: they share variables, between `kit_lock()` and `kit_unlock()`.
- Give your page an EXIT key as the examples do. The radio's EXIT key works too.
- A file on the card can be missing, empty or damaged. Say so on the page.

### The test script

One step a line in `test.txt`; `#` starts a comment.

| Step | What it does |
|---|---|
| `wait 1000` | lets the radio run for 1000 ms |
| `shot name.png` | takes a picture |
| `fit` | stops if a text or key is off the screen or covered |
| `ui touch 100 200 80` | touches x 100, y 200 for 80 ms |
| `ui dial MAIN 40` | turns a dial (4 counts are one step) |
| `ui key EXIT` | presses a key |
| `audio cq.wav` | plays a sound to the app (16,000 samples a second, mono, 16 bits) |
| `disc data.wav` | the raw FM signal for an app that asks for it (24,000 samples a second, mono, 16 bits) |
| `card out`, `card in` | takes the SD card out, puts it in |
| any other word | your app's own word for the USB console |

The card's files stay from one test to the next. `--new-card` starts empty.

## Which version?

An app says which SDK version it was built for: `1.0` now.

- A newer ShackBox runs your app as it is, as long as the first number is the
  same.
- If your app is too new or too old for a radio's ShackBox, the APPS page says
  so and does not start it.
- Some functions may still change. [SDK_PLAN.md](SDK_PLAN.md) lists what is
  stable, what may change and what is private.

## Share your app

Give people the `.BIN` file, your source and the SDK's `licenses` folder (your
file has parts of LVGL, FreeRTOS and ShackBox in it, all free to share). Say what
you tested on a radio and what not.

The name after "by" is only what the maker typed. It proves nothing.

Your app needs something the SDK does not have? Work in ShackBox's own source
tree instead: [APP_SPEC.md](APP_SPEC.md).

## What was tried, and where

| | Linux (x86-64) | Windows | macOS |
|---|---|---|---|
| `compiler` | yes | yes (Windows 11) | not tried |
| `new`, `build`, `copy` | yes, in an automatic test | yes (Windows 11), `copy` to a folder | not tried |
| `test` | yes, in an automatic test | WSL: not tried | does not work |
| On a radio | not yet | the template, sent over USB | not yet |

## Prompt for Claude

Open Claude Code in the unpacked SDK folder, fill in the first four lines, and
paste:

```text
Build a ShackBox card app for the Icom IC-705 with the ShackBox SDK in this
folder.

App name (1 to 8 capital letters or digits): MYAPP
Who makes it (shown on the radio): ...
What it does: ...
What it needs (audio, frequency, dials, card files): ...

Read these first: docs/MAKE_AN_APP.md, the headers in include/ (app_kit.h,
kit_page.h, kit_radio.h, kit_listen.h, kit_file.h, theme.h), and the example
in examples/ closest to my app. docs/SDK_PLAN.md says what is stable.

Before writing code, show me a short plan in plain words: the screen with
its keys, what each dial does, the files it reads or writes, the published
specifications you will work from, and anything the SDK cannot do. Wait for
my OK.

Then build it:
1. Make it with "python3 sdk.py new MYAPP --maker NAME", with
   "--like EXAMPLE" if an example fits.
2. Put the logic in a C file of its own, with no screen or radio calls.
3. Write test.txt so that it uses every key and dial, checks "fit", and takes
   a picture of each state. Try a missing, an empty and a damaged file.
4. Run "python3 sdk.py build MYAPP" and "python3 sdk.py test MYAPP". Fix
   what fails, and look at the pictures. No compiler warnings. Do not skip
   or weaken a test, and do not change the SDK's own files.

Limits:
- Receive only. Include no transmit code, and do not go around the SDK to
  reach the radio's hardware, its flash or its settings. If my idea needs
  transmit, stop and tell me.
- Use only what is in include/. Do not declare other functions yourself.
- Do not read or copy GPL, LGPL or AGPL source, or code with no licence. Work
  from published specifications, and list each one in the app's README.
- Do not copy anything to a card, publish or push unless I ask.

When you finish, tell me what you built, what the test showed, how much
memory it uses, how to put it on the card, what to check on the radio with
Transmit OFF, and what is untested.
```

For a second round, tell Claude what you saw on the radio: the app's name and
version, what you pressed and what the screen showed. Leave out Wi-Fi names,
passwords, serial numbers and your exact position.
