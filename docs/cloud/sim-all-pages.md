# cloud/sim-all-pages: every page in the screen simulator

Built by a cloud session on 2026-12-21 with no radio (Bruce's task:
"make the PC screen simulator open every page the radio's `ui open`
list has ... add a test that opens each page and saves a screenshot,
failing if any page crashes or is blank"). Simulator and test tooling
only: nothing here goes into APP.BIN. Not merged; the laptop session
reviews and merges.

## What was built

- **`nav` script line** (`firmware/src/sim/sim_main.c`, simulator only):
  prints, from `app/menu_nav.c`, every name `ui open` takes
  (`menu_nav_open_name`, the same table), the page it opens and where
  EXIT goes from it (`menu_nav_back`), then every page of `enum page`.
  The test reads the list from here, so it keeps no list of its own: a
  page added to the radio is opened at once, and a page that no `ui open`
  name reaches fails the test.
- **`tools/test_sim_all_pages.py`** (`firmware/tools/`): for each of the
  83 names, a cold simulator: `ui open`, 5 s of the radio's time, `ui
  page` must name the page, a PNG must not be blank; the same again (open
  twice); EXIT must go where `menu_nav_back` says, and EXIT again reaches
  the radio's screen within 8; the simulator must end with status 0. Then
  a warm run: every name in one simulator in turn, each opened, checked
  and left with EXIT. It also checks its own blank rule and PNG reader on
  made-up images. Shots, a half-size contact sheet (`sheet.png`), each
  run's script and stderr go to `--out` (not committed). No Python
  packages needed (its PNG reader and writer are its own, with zlib).
- **Blank rule** (documented in `firmware/docs/SIMULATOR.md`, "Every
  page"): below the title bar (y 45..271), fewer than 1500 pixels differ
  from the area's commonest colour, or fewer than 8 colours. Measured: a
  page that draws only its frame 0 pixels, its frame and return key only
  1196, the sparsest real page (APPS with no apps on the card) 9196.
- **`make -C src sim SAN=1`** (`firmware/src/sim/sim.mk`): the simulator
  with AddressSanitizer and UBSan, in `src/build/sim-san/`; reports go on
  (ASan with `halt_on_error=0`, set by the test) so one run lists them
  all. `test_sim_all_pages.py --san` counts each report as a failed check
  on the page it came on.
- **`sim_rtos.c`**: the task's slot is taken before `getcontext` (which
  returns twice), so `-Wclobbered` no longer warns in the SAN build. Same
  order for the tasks (they only run from `sim_tasks_run`).
- **Stand-in card files** (`firmware/sim/card/IC-705/`): `REPEATER.CSV`
  (six made-up repeaters, calls K1ABC..K1ABH, around the simulator's
  default position) for RPT DIR, `RPT.CSV` (two made-up D-STAR repeaters
  and a simplex line) for DV MEMORY, `HOME.CSV` (two codes, PIN 4711 as
  in the docs, an address in 192.0.2.0/24) for HOME. The simulator has no
  network: nothing is sent.

Seams in radio code: **none**. No file outside `src/sim/`, `sim/card/`,
`tools/` and `docs/SIMULATOR.md` changed; the radio's Makefile lists its
own sources and takes nothing from `src/sim/` (only host tests use some
of its `fake_*.c`, none of which changed). APP.BIN was not built here (no
ARM compiler in this container); with no radio file changed it cannot
differ.

Stand-in data that was already there and is used: the made-up FT8/WSPR/
APRS/CW/RTTY/NAVTEX/ACARS/POCSAG/AIS/dPMR/Olivia/Hell decoders
(`src/sim/fake_modes.c`, they fill those pages within the 5 s), the GPS
(3D fix at the default made-up position, FN31pr), Wi-Fi off with three
made-up networks, Bluetooth on, the card's MEMORY/SCANNER/CHIRP/EMNETS/
SAT/POTA/MORSE files. Nothing keys: the simulator has no transmit path,
and every page that offers transmit shows its refusal (Transmit OFF,
"TX locked (bench check first)").

## Results, every page

Plain build: `test_sim_all_pages: 996 checks, 0 failed`. SAN build:
`test_sim_all_pages --san: 1005 checks, 9 failed` (all 9 are the two
firmware findings below: 7 pages and 2 in the warm run; every other check
passes under ASan/UBSan, so no crash, blank page or wrong EXIT there
either).

| `ui open` name | page | opened twice, `ui page` right | shots not blank | EXIT as menu_nav_back, then to the radio screen | ASan/UBSan |
|---|---|---|---|---|---|
| MENU 1 | MENU 1 | yes | yes | yes | clean |
| MENU 2 | MENU 2 | yes | yes | yes | clean |
| SET | SET | yes | yes | yes | clean |
| QUICK MENU | QUICK MENU | yes | yes | yes | clean |
| GPS | GPS | yes | yes | yes | clean |
| TIME SET | TIME SET | yes | yes | yes | clean |
| FUNCTION | FUNCTION | yes | yes | yes | clean |
| REF ADJUST | REF ADJUST | yes | yes | yes | clean |
| WLAN SET | WLAN SET | yes | yes | yes | clean |
| BATTERY | BATTERY | yes | yes | yes | clean |
| MEMORY | MEMORY | yes | yes | yes | clean |
| SCAN | SCAN | yes | yes | yes | clean |
| FT8 | FT8 | yes | yes | yes | clean |
| BLUETOOTH SET | BLUETOOTH SET | yes | yes | yes | clean |
| OTHERS | OTHERS | yes | yes | yes | clean |
| DISPLAY | DISPLAY | yes | yes | yes | clean |
| METER | METER | yes | yes | yes | clean |
| SWR | SWR | yes | yes | yes | clean |
| SD CARD | SD CARD | yes | yes | yes | clean |
| DIGITAL | DIGITAL | yes | yes | yes | clean |
| CW | CW | yes | yes | yes | UBSan: dig_half.c:29 shift of a negative value (Fix 2) |
| RTTY | RTTY | yes | yes | yes | UBSan: dig_half.c:29 shift of a negative value (Fix 2) |
| APRS | APRS | yes | yes | yes | clean |
| MPAD | MPAD | yes | yes | yes | clean |
| QSO/RX LOG | QSO/RX LOG | yes | yes | yes | clean |
| MY STATION | MY STATION | yes | yes | yes | clean |
| TONE CONTROL/TBW | TONE CONTROL/TBW | yes | yes | yes | clean |
| CONNECTORS | CONNECTORS | yes | yes | yes | clean |
| AUDIO | AUDIO | yes | yes | yes | clean |
| RECORD | RECORD | yes | yes | yes | clean |
| DV MODES | DV MODES | yes | yes | yes | clean |
| DV MODE | DV MODE | yes | yes | yes | clean |
| CS | CS | yes | yes | yes | clean |
| DV MEMORY | DV MEMORY | yes | yes | yes | clean |
| DV SET | DV SET | yes | yes | yes | clean |
| DV REPEATER MONITOR | DV REPEATER MONITOR | yes | yes | yes | clean |
| DV AUTO REPLY | DV AUTO REPLY | yes | yes | yes | clean |
| DTMF | DTMF | yes | yes | yes | clean |
| PICTURE | PICTURE | yes | yes | yes | clean |
| HOTSPOT | HOTSPOT | yes | yes | yes | ASan: hotspot.c:412 reads past "" in dxl_want (Fix 1) |
| BBS | BBS | yes | yes | yes | clean |
| HELL | HELL | yes | yes | yes | UBSan: dig_half.c:29 shift of a negative value (Fix 2) |
| SSTV | SSTV | yes | yes | yes | clean |
| HOME | HOME | yes | yes | yes | clean |
| WSPR | WSPR | yes | yes | yes | clean |
| DV MY STATION | DV MY STATION | yes | yes | yes | clean |
| CLOCK | CLOCK | yes | yes | yes | clean |
| DMM | DMM | yes | yes | yes | clean |
| PSK | PSK | yes | yes | yes | UBSan: dig_half.c:29 shift of a negative value (Fix 2) |
| NAVTEX | NAVTEX | yes | yes | yes | UBSan: dig_half.c:29 shift of a negative value (Fix 2) |
| SAT | SAT | yes | yes | yes | clean |
| POTA | POTA | yes | yes | yes | clean |
| SCOUT | SCOUT | yes | yes | yes | clean |
| FOX | FOX | yes | yes | yes | clean |
| ACARS | ACARS | yes | yes | yes | clean |
| CONTEST | CONTEST | yes | yes | yes | clean |
| EMERGENCY | EMERGENCY | yes | yes | yes | clean |
| POCSAG | POCSAG | yes | yes | yes | clean |
| AIS | AIS | yes | yes | yes | clean |
| dPMR | dPMR | yes | yes | yes | clean |
| RPT DIR | RPT DIR | yes | yes | yes | clean |
| VOICE MEM | VOICE MEM | yes | yes | yes | clean |
| DR | DR | yes | yes | yes | clean |
| KEYER | KEYER | yes | yes | yes | clean |
| FIELD DAY | FIELD DAY | yes | yes | yes | clean |
| KEYER SET | KEYER SET | yes | yes | yes | clean |
| OLIVIA | OLIVIA | yes | yes | yes | clean |
| ARDOP | ARDOP | yes | yes | yes | clean |
| PC TX | PC TX | yes | yes | yes | clean |
| WINLINK | WINLINK | yes | yes | yes | clean |
| WL GATEWAYS | WL GATEWAYS | yes | yes | yes | clean |
| APPS | APPS | yes | yes | yes | clean |
| VOICE MODES | VOICE MODES | yes | yes | yes | clean |
| MORSE | MORSE | yes | yes | yes | clean |
| MENU 3 | MENU 3 | yes | yes | yes | clean |
| MENU | MENU 1 | yes | yes | yes | clean |
| DV A-RPLY | DV AUTO REPLY | yes | yes | yes | clean |
| DV GW | HOTSPOT | yes | yes | yes | ASan: hotspot.c:412 reads past "" in dxl_want (Fix 1) |
| WL GW | WL GATEWAYS | yes | yes | yes | clean |
| DIGITAL 1 | DIGITAL | yes | yes | yes | clean |
| DIGITAL 2 | DIGITAL | yes | yes | yes | clean |
| DIGITAL 3 | DIGITAL | yes | yes | yes | clean |
| DIGITAL 4 | DIGITAL | yes | yes | yes | clean |

The warm run (all 83 in one simulator, then the SAN warm run) opened
every page and went back where `menu_nav_back` says; under SAN it shows
the same two findings once each.

## Fix items for the laptop (real firmware bugs, not fixed here)

Both found by the SAN run; both are in radio code, which this task may
not change. The failing test is `python3 tools/test_sim_all_pages.py
--san` (after `make -C src sim SAN=1`); it passes once both are fixed.

1. **Fix: HOTSPOT reads 7 bytes past a string literal** (found
   2026-12-21 in the simulator's ASan build, not on a radio). Opening
   MENU > HOTSPOT (or `ui open DV GW`) with no call in SET > My Station
   (`ok_call`, hotspot.c:351):
   `app/hotspot.c:412` calls `dxl_want(&lk, want, ok_call ? call8 : "",
   mod)`, and `dxl_want` (`app/dextra.c:246`) copies `DEXTRA_CALL_LEN`
   (8) bytes from it: 1 byte is the `""`, 7 are whatever follows it in
   .rodata (ASan: global-buffer-overflow, READ of size 1 in lib_memcpy
   from dxl_want). On the radio (MMU off) it does not fault; `want` is 0
   there, so no link is tried, but `want_call` holds stray bytes. Fix:
   copy only up to the string's end in `dxl_want` (or pass an 8-space
   call), with a host test of `dxl_want(l, 0, "", 'B')`.
2. **Fix: undefined behaviour in the digital modes' half-band filter**
   (same run). `app/dig_half.c:29` `acc = (int32_t)w[MID] << 14;` shifts
   a negative sample left, which C leaves undefined (UBSan: "left shift
   of negative value -1830"). Every page that runs the dig task's
   decimator reports it: CW, RTTY, HELL, PSK, NAVTEX. GCC on ARM gives the
   expected product today, so it is not known to change the audio, but a
   compiler may optimise on it. Fix: `w[MID] * 16384` (or `* (1 << 14)`),
   with `test_dig_half` checking a negative sample's output.

Also noticed, not this task's: `python3 tools/test_sim_filters.py`
fails 6 of 15 on master too (ec8f993, checked by stashing this branch's
changes): it still expects USB's FIL list of three filters, while the
simulator (since the eSSB 5.0k/4.0k presets) lists five. The test, not
the firmware, looks out of date; left for the laptop.

## What ran, what did not

Ran (in this container, 2026-12-21):
- `make -C src sim` (no SDL2 here, so without the window): builds with no
  warnings. `make -C src sim SAN=1`: no warnings.
- `python3 tools/test_sim_all_pages.py`: 996 checks, 0 failed (about
  30 s). `--san`: 1005 checks, 9 failed (the two Fix items above).
- The test's own sensitivity, by breaking things for a run and putting
  them back (not committed): APPS drawing only its frame -> "shot blank"
  twice; APPS with only its return key -> blank (1196 px); a crash
  (SIGSEGV) on opening APPS -> status -11 and every later APPS check
  fails; EXIT from APPS going to MENU 1 -> "EXIT goes to 'MENU 1',
  menu_nav_back says 'DIGITAL'".
- `make -C src test` (the firmware host tests): all 2,375,487 checks, 0
  failed.
- `tools/test_sim_link.py` 1/0, `test_sim_fit.py` 25/0 (RPT DIR now has
  rows and still fits), `test_sim_theme_style.py` 23/0;
  `test_sim_filters.py` 15/6 as on master (above).

Did not run:
- No radio. Nothing here is checked against the real screen.
- No ARM build of APP.BIN (no ARM compiler in the container); no radio
  file changed.
- `cargo test --workspace --release`: no Rust changed, not run.
- The SDL window (no SDL2 in the container); the test does not need it.
- LeakSanitizer is off (`detect_leaks=0`): the simulator never frees its
  pages' memory at exit, by design, so leaks there would be noise.
- ASan warns that it does not fully support the simulator's
  makecontext/swapcontext tasks ("false positives may follow"); none of
  the two findings is in task switching, and both were read in the code.

## Not done (pages that open fine but show an empty state)

These pass the test (not blank: frame, notes, keys), but show "nothing
yet" because the simulator has no stand-in for what fills them:
WL GATEWAYS / WL GW (the stand-in Winlink library reads no gateway list),
MY STATION, CS and DV MY STATION (fresh settings: no call set; a cold
start shows a fresh install by intent), DMM (no Bluetooth meter), BBS
(no connections), HOTSPOT / DV GW (Wi-Fi never connects), PICTURE,
RECORD and VOICE MEM (no recordings), APPS (no `\IC-705\APPS\*.BIN`),
SWR (nothing transmitted), dPMR (no call), FIELD DAY (no network
stations). Stand-ins for these would be a next step; none needs radio
code.
