# cloud/b4-first-steps: a printable quick start

## What this session did

Added `docs/QUICK_START.md`: a plain-language, printable quick-start guide
for a new ShackBox user, covering install, first power-on, the setup
wizard, the SD card folders (with made-up example files), where every app
lives in the menu, and how to go back to the stock firmware. It is a
shorter companion to the full `docs/INSTALL.md` and `docs/MANUAL.md`, and
it points to both for the long detail.

It describes only what is on the `beta4` branch. It does not claim
transmit works: the top of the page and the apps section both say transmit
starts OFF and is unproven, matching `docs/INSTALL.md`.

No code, no settings bytes, no tests, no shared lists (`build.py`,
`pages.mk`, `app_tiles.c`, `menu_nav.c`, icons, page numbers, language
files) were changed. No safety behaviour touched. One new documentation
file only.

## Facts checked against the beta4 source (not invented)

- Install, hook, power-on, going back to stock: `docs/INSTALL.md`.
- Setup wizard (screens WELCOME, STATION, PLAN, WIFI, DONE; runs at first
  start and from SET > Setup Wizard; never turns transmit on, never widens
  the band plan): `firmware/src/app/setup_wiz.h`, `setup_ui.h`,
  `firmware/src/ui/str_id.h` (STR_SETUP_WELCOME_TEXT_EN).
- SD card tree and `\SHACKBOX\CONFIG` file list: `firmware/docs/SD_LAYOUT.md`.
- `WIFI.TXT` contents and the required `CONSOLE_PASSWORD`: `docs/INSTALL.md`.
- The 24 card apps and that they are copied to `\IC-705\APPS\NAME.BIN`:
  `firmware/build.py` (APPS list), `firmware/src/fs/sd_paths.h`
  (SDP_APPS_DIR = "APPS"), `firmware/tools/shackbox_setup.py`
  (writes `\IC-705\APPS\NAME.BIN`).
- The DIGITAL menu sections (Decoders, Data and links, Maps and field,
  Tools, More decoders, Digital voice) and which page each app sits on, and
  the APPS list page in Tools: `firmware/src/app/menu_nav.c`
  (menu_digi_tiles, menu_digi_groups), `firmware/src/app/app_tiles.c`,
  `firmware/src/ui/str_id.h` (group English names).
- Made-up only: calls `N0CALL`, `K1ABC`, repeater `W1ABC`; `MyHomeNetwork`
  / `my-wifi-password`. No real call, name, e-mail, address or password.

## Tested

- Grepped the new file for personal data: no real call sign, e-mail,
  address, password or key; only the made-up examples above.
- Cross-read every claim against the source files listed above; where this
  page and `INSTALL.md` could differ, the page says `INSTALL.md` is the
  fuller word.

## NOT tested / not done

- Not tried on a radio (this is a cloud session with no radio); it is a
  document, so there is nothing on-radio to try.
- Did not build the firmware, run the Rust or host test suites, clippy,
  fmt or the simulator: this change is a single Markdown file with no code,
  so those checks have nothing to act on. A documentation-only change does
  not alter any of them, but to be exact: none of those checks were run in
  this session.
- Did not render or spell-check the Markdown with a tool.
- Not linked from `README.md` or the website on purpose: those are shared
  files other branches touch, and the task was this one document only.
  Linking it from the README can be a one-line follow-up.

## Steps to check it

1. Open `docs/QUICK_START.md` in a Markdown viewer (or on GitHub) and read
   it top to bottom; print it and confirm it reads as one or two pages of
   plain steps.
2. Follow it against a real install alongside `docs/INSTALL.md` and
   confirm nothing in it is wrong for the current `beta4` build (menu
   section names, the `\SHACKBOX\CONFIG` file names, the apps list).
