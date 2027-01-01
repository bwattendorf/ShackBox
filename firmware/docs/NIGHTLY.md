# Nightly UI checks

The nightly UI self-test drives the radio over the USB console and walks
the screens, looking for a page that does not open, draws nothing, crashes
or does not return. In the simulator the same walk is
`tools/test_sim_all_pages.py` (docs/SIMULATOR.md, "Every page"), which opens
every page the radio's `ui open` knows and shoots each one.

`tools/ui_checks_new.py` adds **extra checks** for the pages and sub-views
added or changed since 2026-12-20 that the all-pages walk does not reach on
its own: the sub-views behind a touch, the MULTI dial popup, and the pages
that carry the rows added in the settings pass.

## What it checks

Each check opens the page or view, confirms with `ui page` that the right
screen is up, takes a screenshot and confirms it drew something (not a
blank frame), then presses EXIT until the radio's own screen is back, so
the next check starts clean. A sub-view check also confirms the view's
screenshot differs from the page it came from, so a touch that drew nothing
or missed its key is caught.

| check | screen | reached by | what to look for on the shot |
|---|---|---|---|
| VOICE MODES | VOICE MODES page | `ui open` | the grey rows: Tones, offset, VOX "FUNCTION > TONE, DUP; the VOX key"; Digital voice "in SET > DV Modes, DV Set" |
| CONNECTORS | CONNECTORS page | `ui open` | the "not yet" rows (phones level, external keypad) |
| DISPLAY | DISPLAY page | `ui open` | the "not yet" rows (Meter Peak Hold, Opening Message) |
| WLAN SET | WLAN SET page | `ui open` | the web/console notes: Console off/on, Password, "once connected" |
| MY STATION | MY STATION page | `ui open` | the call sign FT8/APRS/BBS/ARDOP/sweep/keyer share |
| DV MY STATION | DV MY STATION page | `ui open` | the DV own call (the other "my call" field) |
| SCAN SCANNER | SCANNER view | touch the SCANNER key on SCAN | the channel list / "NO CHANNELS", "receive only" |
| HOTSPOT SETUP | SETUP view | touch the SETUP key on HOTSPOT | the NET fields (password shown "(none)", masked) |
| MULTI popup | the MULTI dial popup | the MULTI push | RF POWER, MIC GAIN, MONITOR over the radio's screen |

## Receive only

Every line the tool sends is `ui open`, `ui touch`, `ui key` (EXIT and the
MULTI push only), `ui page` or `ui main`, plus `wait` and `shot`. No check
turns Transmit on, keys the radio, or changes a setting: the only touches
are on navigation keys (the SCANNER key, the HOTSPOT SETUP key), never on a
toggle, a field, a START/AUTO key or a dial. The tool refuses to emit any
of `tx`, `go`, `md`, `fpga`, `put`, `restart`, `ptt`, a dial, or a `ui key`
other than EXIT or the MULTI push; `tools/test_ui_checks_new.py` fails if a
forbidden command could be sent (part 1 below) and proves the guard still
rejects one.

## What it does not check

There is no `ui text` console command, so these checks read the SCREEN (the
page name from `ui page` and whether the page drew), not the characters on
it. They catch a page that does not open, draws nothing, crashes or does
not return, not a wrong word. Read the exact rows ("not yet", "Console
off", the call sign) by eye on the screenshots the run leaves behind.

The 800 MHz option row is **not** in a release build: it lives only in the
separate receive-only 800 MHz test build (the radio never tunes there in a
release), so there is no check for it here.

## Run it

Against the simulator (build it first; `make -C src sim`, docs/SIMULATOR.md):

    python3 tools/ui_checks_new.py                       # all checks
    python3 tools/ui_checks_new.py --only SCANNER        # one
    python3 tools/ui_checks_new.py --out shots/          # keep the shots

It prints `ui_checks_new: N checks, M failed` and leaves the screenshots
and each run's script and log in `--out` (a temporary folder by default).

Against a radio, through `tools/ic705_update.py` (the tested USB/Wi-Fi
path); each line is one `--cmd`:

    python3 tools/ui_checks_new.py --port COM7           # USB
    python3 tools/ui_checks_new.py --host 192.168.1.50   # Wi-Fi (the console password in IC705_CONSOLE_PASSWORD or --password)

The radio run does the page-answer and EXIT-returns checks, not the
screenshot ones (`ic705_update.py` takes only one `--shot`, at the end). To
look at a page on the radio, shoot it by hand, e.g.
`python3 tools/ic705_update.py --port COM7 --cmd "ui open WLAN SET" --shot wlan.png`.
The radio run is not part of CI (it needs a radio); the simulator run is
what gates a change. The command lines the tool sends are the same either
way.

## The self-test

    python3 tools/test_ui_checks_new.py

Two parts:

1. **The forbidden-command guard (always).** It builds every check's
   console lines and fails if a forbidden command could be sent, then feeds
   the guard lines it must reject (a `tx on`, an `fpga` switch, a `ui dial`,
   a stray `ui key CALL`) and fails if the guard lets any through. This
   part needs no simulator.
2. **The simulator (when it is built).** It runs the checks against
   `src/build/sim/shackbox-sim` and fails if any check failed. When the
   simulator is not built the part is skipped with a note.

> Note (2026-12-22): building the simulator on master currently fails to
> link `sbx_upd_*` — `src/app/update.c` (the online-update radio side,
> merged in c5d7874, PC-tested only) has no stand-in in `src/sim/`, which
> `tools/test_sim_link.py` reports. The simulator part of the self-test is
> skipped until that sim-link gap is filled with a `src/sim/` stand-in
> (as `src/sim/fake_*.c` does for the other library symbols). The checks
> were verified to pass in a locally-linked simulator.
