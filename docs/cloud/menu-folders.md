# MENU as folders, EXIT back where you came from, and SET > App Settings

Branch `cloud/menu-folders` from master `cf86802f` (v1.0.0-rc.3.4). Built
by a cloud session from Bruce's phone chat: host tests and the PC simulator
only. **Not built for ARM (no toolchain here) and not on a radio.**

## For the laptop session: the steps, in order

Bruce asked for these on 2027-01-01 (his prompt points here). Commit and
push as you go. CLAUDE.md's rules hold throughout; nothing here keys the
radio.

1. Review the five code commits (`d27aec9d` to `923cd442`), then merge
   `cloud/menu-folders` into the branch the next test build comes from.
   Not master, no release and no online update until Bruce says so. A
   conflict is likeliest in `app/menu_nav.c`, `app/menu_ui.c`,
   `tests/test_menu_nav.c` and the language files: keep both sides, then
   run `python3 tools/lang.py gen` (in `firmware/`) and
   `python3 tools/manual_render.py` (repo root) again. No settings byte
   was added.
2. Add the item to the Ideas list in CLAUDE.md, to the site's workbench
   (In progress) and as a GitHub issue, as CLAUDE.md says for every idea.
   A cloud session touches neither CLAUDE.md nor the workbench.
3. Build for ARM with the host tests (`python3 build.py --test` in
   `firmware/`). Report the RAM left against the 32,768 floor and the
   stack check. Run `tools/test_sdk.py` and `tools/test_site_update.py`
   (repo root), which could not run here, and the simulator's tests
   (`firmware/tools/test_sim_*.py`; `call_alert` and `qso` fail on master
   too).
4. Build every card app again: the kit changed, and MORSE, MESHCORE, WLGW
   and DXC must be the new files for App Settings to open them on their
   settings. Put them on the card with the build.
5. On the radio, receive only, Transmit OFF: the radio checklist below,
   item by item, each passed or failed.
6. The nightly self-test: make the changes listed below, run all of it,
   report the counts.
7. Whatever is broken: retested once on its own, then a "Fix:" item and a
   test that fails without the fix, as CLAUDE.md says.
8. Once it has passed on the radio: the workbench item to Added;
   `build/site/manual/index.html` moved to `site/manual/`; pictures of
   MENU and a folder from the radio for `site/index.html`; a line in the
   manual's "New in this release" and in the release notes.
9. Report to Bruce, a line each: merged (into which branch), the ARM
   build and RAM, the apps, the checklist item by item, the self-test's
   counts, what broke, and the questions for him. Ask him about "Changed
   on purpose" below too: he has not confirmed that list.

## What Bruce asked (2027-01-01)

> I need you to go thru and clean up the menus so everything is not
> duplicated but is more folder like. For example, DV for digital voice has
> all of the digital voice modes and apps. Then all setting pages for any
> app is also a field in the settings page and make sure the settings page
> back goes back to the last page you were on. So if you went to the
> settings page from the dv screen it goes there but if you were in the
> settings menu then it goes back there, in the end I want less but more
> organized menus that are easy to navigate and understand

## What was built

Five commits, each one concern:

1. **MENU is folders** (`d27aec9d`). MENU's three pages and DIGITAL's seven
   are one page of ten tiles: RADIO, DV, DIGITAL, CW, PACKET, LISTEN, FIELD,
   MAPS, TOOLS and SET. Every mode, app and tool has one tile in one folder
   (`menu_tiles` in `app/menu_nav.c`); nothing is in the menu twice. DV has
   all of digital voice, on two pages. **EXIT and the return keys go back to
   the page this one was opened from** (`struct menu_hist`, eight steps), on
   the row or the page of tiles it was left on; a table is the fallback when
   that is not known (`ui open`, back from a card app).
2. **The paths everywhere follow the folders** (`2ed8ca09`): the screens'
   own words, the comments, `firmware/docs`, the manual's menu chapter (now
   by folder), README, the quick start.
3. **The simulator's `nav` line names a folder's second page**
   (`bad3ffeb`): the all-pages test failed for the four tiles of DV's
   second page after commit 1 (`menu_nav_back_at`).
4. **WL GW: EXIT on its SETUP goes a step back** (`83ee5846`), to its
   list, as its own return key does and as DX CLUSTER and MESHCORE do. It
   left the app.
5. **SET > App Settings** (`923cd442`): the settings that a page or an app
   keeps behind its own SETUP key are rows of one list in SET, and a row
   opens the page straight on those settings. Closing them goes back to
   the list.

The map, as built:

| Folder | Tiles |
|---|---|
| RADIO | SCOPE, AUDIO, VOICE MEM, METER, SWR / MEMORY, SCAN, MPAD, RECORD, PRESETS |
| DV | CS, CD, DR, DV MEMORY, RPT DIR / DV GW, NET VOICE, DV A-RPLY, PICTURE, SETTINGS; page 2: CODE PLUG, FREEDV, dPMR, P25 TRUNK |
| DIGITAL | FT8, JS8, JT9, WSPR, RTTY / PSK, OLIVIA, HELL, SSTV, WEFAX |
| CW | DECODER, CW MEM, CW SKIM, MORSE, KEY SET |
| PACKET | APRS, MONITOR, BBS, MESSAGES, MESHCORE / WINLINK, WL GW, ARDOP, XARA, PC TX |
| LISTEN | NAVTEX, ACARS, AIS, POCSAG, DSC / SELCAL, NWR SAME, ALE, WWV, CUBESAT |
| FIELD | POTA, CONTEST, FIELD DAY, EMERGENCY, FOX / SAT, NETS |
| MAPS | CLOCK, HAMCLOCK, MAP, ROUTE, GPS / WEATHER, PROP, DX CLUSTER, SCOUT, BEACONS |
| TOOLS | LOG, LOG SEND, AWARDS, APPS, DMM / HOME, TUNER, DTMF |
| SET | Tone Control/TBW, Function, My Station, DV Set, DV Repeater Monitor Set, QSO/RX Log, Connectors, Display, Time Set, Bluetooth Set, WLAN Set, SD Card, Others, Battery, DV Modes, DV My Station, Voice Modes, Keyer Set, **App Settings**, Setup Wizard, Online Update, System Check |

SET > App Settings: DV GW, AllStar, EchoLink, MORSE, BBS, MESHCORE, WL GW,
DX CLUSTER. MENU > DV > SETTINGS: DV Set, DV Modes, DV My Station, DV
Repeater Monitor Set, DV GW, AllStar, EchoLink.

`firmware/docs/MENUS.md` is the reference; `docs/MANUAL.md` chapter 5 is
the user's text.

### How App Settings works

- `app/menu_nav.c`: `app_sets[]`, a row a page and the view to open it on
  (`MENU_VIEW_SETUP`, `MENU_VIEW_ALLSTAR`, `MENU_VIEW_ECHOLINK`). DV's
  SETTINGS list carries three of the same rows.
- A page of ShackBox's own (`app/menu_ui.c` `view_show`): DV GW's SETUP
  panel (`hotspot_ui_setup`), NET VOICE's AllStar and EchoLink SETUP
  (`net_voice_ui_setup`; they wait until the card's file is read), BBS'
  AUTO LIMITS view (`bbs_ui_setup`). When a SETUP that lies over its page
  closes (EXIT, its return key), the menu leaves the page: back to the
  list. Opened by the page's own key, nothing changed: EXIT closes the
  view and the page stays.
- A card app (MORSE, MESHCORE, WL GW, DX CLUSTER): its page hands it the
  launch argument `view=setup` (`app/app_go.c`). The kit's page
  (`apps/kit/kit_page.h`: two new optional callbacks, `setup` and
  `in_setup`) opens the app's settings view and goes back to ShackBox when
  it closes. Back in ShackBox, App Settings is on the app's row again
  (`menu_ui_back_from_app`).
- A card app whose file is not on the card: its row is grey, "not
  installed", as its tile.
- **APRS is not in the list.** Its TX+ box switches SmartBeaconing and the
  digipeater on only while the APRS page is open (closing the page stops
  both), so it keeps nothing to set. LOG SEND is a tool in TOOLS, not a
  settings view, and is not in the list either.

## Changed on purpose (say if any of these should go back)

- The MENU key is MENU from any page, and closes it on MENU.
- The VOICE tile no longer turns into KEY SET in CW: KEY SET is a tile of
  the CW folder (and SET > Keyer Set).
- A page opened by a key or a popup on the radio's screen (SCAN, MPAD,
  FUNCTION's FILTERS and WX, the mode detector's offer) EXITs back to the
  radio's screen.
- A preset's page EXITs back to PRESETS.
- Tile names: DECODER (the CW page), MONITOR (the PACKET page), VOICE MEM.
- SCAN's note is "no channels: RADIO > MEMORY" (the old text was cut off
  on its key).
- `ui page` names: `MENU`, `MENU DV`, `MENU DV 2` ...; `MENU 1/2/3` and
  `DIGITAL n` are refused; `ui open DIGITAL` opens the DIGITAL folder.
- Your own menu file is `SHACKBOX-MENU 2` (pages by name). A version 1
  `MENU.TXT` is not used and not deleted. In EDIT, a tile placed again
  moves; SET and the folders stay on MENU.
- SET has a 19th row, App Settings: Setup Wizard, Online Update and System
  Check are each one row further down.
- WL GW: EXIT on its SETUP, or with its key's keyboard open, goes one step
  back instead of leaving the app.
- Page numbers kept (a card app hands `P_WLAN` back by number): the old
  MENU 2, MENU 3 and DIGITAL are DV, RADIO and DIGITAL; new pages are at
  the end of `enum page`.

## Transmit safety

Nothing here keys the radio or touches `drivers/tx_guard.*`, the keying in
`radio.c`, Transmit's default, the power cap, the SWR trip, the watchdog or
a bench lock. A row of App Settings opens a page, or starts an app with an
argument that only chooses the view it opens on; no argument can turn
Transmit on or key (`tests/test_launch_tx.c`, unchanged and passing).
Opening BBS, DV GW or NET VOICE from the list starts what opening them
from their tile starts (the BBS monitor, the hotspot's link task), nothing
more.

## Tested here

On the last commit's tree, all of it:

- **The host suite** (`make test` in `firmware/src`, with the PC build of
  the library): 52,277,877 checks, 0 failed. In it: `test_menu_nav`
  267,881, `app_tiles` 2,455, `test_menu_lay` 6,937,143, `test_ui_open` 18,
  `test_menu_tiles` 1,080, `test_tx_paths` 100,338, `test_tx_guard`
  2,054,753, `launch_tx` 43, the language tests, and the site's and the
  browser pages' tests (`test_site` 220, `test_ideas` 1442,
  `test_make_app` 53, `test_tools` 92, `test_release_json` 50,
  `test_services` 139).
- **The simulator** (`make -C src sim`), all 19 `tools/test_sim_*.py`
  (they are not part of `make test`). 17 with 0 failed: `all_pages` 1515,
  `apps` 916, `card_faults` 3776, `filters` 15, `fit` 233, `hamclock` 31,
  `hotspot_keys` 309, `link` 1, `logsend` 227, `menu_back` 54, `monitor`
  17, `multi` 4, `picture` 12, `sat_dial` 7, `station` 146, `theme_style`
  23, `ui_deep` 709. `call_alert` (3 of 27) and `qso` (2 of 28) fail, with
  the same lines as on master `cf86802f`.
- **The sanitizer build** (`make -C src sim SAN=1`): `all_pages`, `apps`,
  `card_faults` and `ui_deep` with `--san`, 0 failed; `menu_back.txt` run
  in it, 54 checks, no report.
- Translations (`tools/lang.py check`): ja 4362 of 4362, 0 lines skipped;
  de 2244, es 2237, fr 2237 (15 lines skipped in each, as on master).
- The manual: `tools/manual_render.py --check`,
  `tools/test_manual_render.py`; all 177 links inside the page resolve.

Commits 3 and 4 were each built and tested alone, in a second checkout,
before the next: commit 3 `test_menu_nav` and `test_sim_all_pages` (1503
checks, 0 failed; 8 failed before it); commit 4 `test_sim_apps.py --only
WLGW` (27 checks, 0 failed; 2 failed before the fix), DXC and MESHCORE.

Tests tried against a broken tree (and the tree put back): a row taken
out of `app_sets`, an app's `setup` taken out, a case out of `view_show`,
a row out of DV's SETTINGS (each fails `tools/test_menu_tiles.py`); the
row not picked again after an app (fails `tools/test_sim_menu_back.py`).

`test_menu_nav`'s count falls from 269,745 (commit 3) to 267,881 though
commit 5 adds checks: its random walk over the pages takes other steps
with one page more.

## Not tested, and what the laptop has to do

- **ARM build**: `python3 build.py --test` (RAM margin: `app_go.c` has a
  new static `struct launch_in`, about 700 bytes; two new strings; the
  stack check). `tools/test_sdk.py` and `tools/test_site_update.py` could
  not run here (no ARM toolchain, no `shackbox-sign`).
- **Card apps rebuilt**: every page app carries the kit; MORSE, MESHCORE,
  WLGW and DXC have `setup` now. An older app file on the card ignores
  `view=setup` and opens as ever.
- **Radio**: the checklist below.
- Changed files that only the ARM build compiles: `app/main.c` (the one
  call on the way back from an app; read by the PC compiler for syntax
  only), `wifi/web.c` (a variable renamed, two texts), and comments in
  `wifi/wifi.c`, `rtos/remote_task.c` and four apps' `*_app.c` (ALE, JS8,
  NWR SAME, WEAK).
- `site/manual/index.html` was not touched: the rendered manual is
  `build/site/manual/index.html` (`tools/manual_render.py`), to be moved
  as usual. `site/index.html` still shows the old MENU 2 and DIGITAL
  pictures (`menu-page2.png`, `digital-list.png`).
- The manual's "New in this release" table and the release notes have no
  line for this yet.
- No SDK version change: `view=setup` is only handed to ShackBox's own
  apps that have a row. Say if it should be a minor step.
- `cargo test` and clippy were not run: one doc comment changed in
  `crates/dvdir` and two in the ffi's headers, nothing else in the crates.

### Radio checklist (receive only, Transmit OFF)

1. MENU key: one page, nine folders and SET. Each folder opens; DV's
   second page by the MAIN dial and by a touch on "2".
2. MENU > DV > SETTINGS > DV Modes, EXIT: DV's list, then the DV folder.
   MENU > SET > DV Modes, EXIT: SET, on the DV Modes row.
3. SCAN key, EXIT: the radio's screen. MENU > MAPS > CLOCK, EXIT: the
   radio's screen.
4. MENU > SET > App Settings > DV GW: the hotspot's SETUP. EXIT: App
   Settings. The same with SETUP's own return key. MENU > DV > DV GW >
   SETUP, EXIT: the hotspot page stays.
5. App Settings > AllStar and > EchoLink: each SETUP, EXIT back to the
   list. App Settings > BBS: AUTO LIMITS.
6. App Settings > DX CLUSTER (and MESHCORE, WL GW, MORSE) with the new app
   files on the card: the app opens on its SETUP (MORSE: its SET tab).
   DONE or EXIT: back in App Settings, on that row. From its tile the app
   opens as before and EXIT comes back to its folder.
7. With an app's file taken off the card: its tile and its App Settings
   row say "not installed".
8. MENU > PACKET > WL GW > SETUP, EXIT: its list; EXIT again: PACKET.
9. An old `MENU.TXT` on the card: the folders show as they come, the file
   is still there.
10. EDIT on MENU and in a folder: a tile moved to another folder, renamed,
    taken off; restart; still so.

### Self-test changes, for its owner (I did not edit the file)

`C:\open705\nightly\ui_selftest.py` is not in the repo. It will need:

- page names: `MENU 1`, `MENU 2`, `MENU 3`, `DIGITAL 1..7` are gone; a
  folder is `MENU DV`, its second page `MENU DV 2`; a check for "the menu
  is open" should look for `MENU`;
- `ui open` for pages rather than tile coordinates: every tile moved;
- SET's rows: Keyer Set is row 18, App Settings 19, Setup Wizard 20,
  Online Update 21, System Check 22 (counted from 1);
- SCAN opened by its key EXITs to the radio's screen (one EXIT less);
- new pages to walk: `DV SETTINGS`, `APP SETTINGS`, `KEYER SET`;
- WL GW's `ui page` says `WLGW SETUP` on its SETUP.

## Found on the way, not changed

- `tools/test_sim_call_alert.py` (3 of 27 fail) and `tools/test_sim_qso.py`
  (2 of 28 fail) fail the same way on master `cf86802f`.
- `de.txt`, `es.txt` and `fr.txt` each have 15 lines the firmware skips
  (keys it no longer has), on master too. `ja.txt` has none.
- `firmware/docs/MENUS.md` calls Setup Wizard "the last group" of SET;
  Online Update and System Check came after it before this branch.
- An app started from its tile or a list's row (`app/app_go.c`) is
  handed the launch block's "who asked" as none: only the console's `app
  start` sets its own (`LAUNCH_SRC_CONSOLE`), and only the simulators say
  `LAUNCH_SRC_MENU`. Left as it was.
- `app_tile_back()` and the new `menu_nav_back_at()` work out the same
  page of tiles; one could use the other.
