# cloud/b4-wizard — first-time setup wizard (issue #85), beta.4

Branch `cloud/b4-wizard` from `origin/beta4`. Extends the setup wizard
already in beta.4 (`app/setup_wiz.c` the rules, `app/setup_ui.c` the page,
SET > Setup Wizard) so it covers Bruce's whole list for item 9: **language,
callsign, grid or GPS, clock, region, Wi-Fi, card check**, with Skip, Back
and run-again-from-SET. Not a card app: the wizard is a SET page in
APP.BIN, as before. **PC-tested only; not tried on a radio.**

Last commit on this branch: see `git log -1` (authored `local <local@localhost>`).

## What it does

The wizard opens by itself once, at the first power-up with a settings
file that has not seen it (settings byte 939 `setup_done`; also once after
an update from a build without it), after the radio is up and its region
is decided; SET > Setup Wizard runs it again. What the radio holds is
filled in and only what needs attention gets a screen. The step order and
when each shows:

| Screen | Shown | What it does |
|---|---|---|
| WELCOME | always | what the wizard is for; Transmit stays OFF |
| **LANG** (new) | a card translation is there to choose (`lang_card_state() != LANG_C_NONE`) | **English** or the card's `\IC-705\LANG.TXT`, the SET > Display > Language byte (`lang_card_pick`); used from the next start; the choice in force is the bright key. No text field, no password |
| STATION | call or grid missing | Use GPS grid, Use *call* (DV MY CALL), EDIT → SET > My Station |
| **CLOCK** (new) | UTC offset is still Manual (`!tz_clock_auto()`) | the GPS's UTC and local time and the offset in force; **Auto (GPS)** turns on `tz_clock_set_auto(1)` in one key; **TIME SET** → SET > Time Set and back |
| PLAN | always | region, band plan and why; NARROWER only (never wider) |
| WIFI | no network chosen | WLAN SET → SET > WLAN Set and back; or WIFI.TXT |
| **CARD** (new) | always | the card is in (`sd_card_present`), settings save (`settings_ready`), and the size (`fat_size`, no scan); a plain line and no key when there is none or it could not be saved |
| DONE | always | a summary; Transmit is OFF |

LANG and CLOCK are gated so most radios see a short wizard: an English-only
radio with a readable card and Auto (GPS) already on never sees LANG or
CLOCK; a fresh install sees them.

## Safety (unchanged from the wizard's rules)

The wizard **never turns Transmit on, never changes Max TX Power or RF
POWER, and never widens the band plan**. `test_tx_paths.py` stays strict
(52203 checks, 0 failed). NARROWER is SET > Function > TX Band Plan's own
step (`menu_nav_region`, `tx_guard_set_region(r, 0)`); a wider plan is the
USB console's (`tx region`, Transmit OFF). AUTO (GPS) and TIME SET only
touch the clock's UTC offset; CARD only reads. The Wi-Fi password is typed
in SET > WLAN Set (masked), never here; the wizard has no text field and
reads no WIFI.TXT.

## Files

- `app/setup_wiz.h`, `app/setup_wiz.c` — the rules: `enum setup_step` gains
  `SW_LANG`, `SW_CLOCK`, `SW_CARD`; `SW_ALWAYS` gains `SW_CARD`; `struct
  setup_have` gains `lang_avail` and `clock_manual`; `setup_wiz_steps()`
  adds LANG and CLOCK from those. No LVGL, no card: host-tested.
- `app/setup_ui.c` — the page: the three new screens and their keys
  (`ACT_LANG_EN`, `ACT_LANG_CARD`, `ACT_AUTO_TZ`, `ACT_TIME`), `put_lang`,
  `card_size()` (MB/GB from `fat_size`, no 64-bit divide), `lang_card_label()`.
  `read_have()` fills the two new fields.
- `tests/test_setup_wiz.c` — the rules' tests, extended (failing first).
- `ui/lang/en.txt`, `ui/lang/ja.txt` — the new screens' text (English and
  Japanese; Japanese machine-drafted, as the wizard's other rows), with the
  regenerated `ui/str_id.h`, `ui/str_en.c`, `ui/lang/str_en_base.c`
  (`tools/lang.py gen`). One "Register" commit (added lines only).
- `docs/MANUAL.md`, `docs/IDEAS.md` — the new screens documented.

The wizard is handed over to SET > Time Set the same way it already hands
over to My Station and WLAN Set: `wiz_open(P_TIME)` through the existing
`pg.wiz_to` return in `menu_ui.c`, which brings EXIT back to the wizard's
CLOCK screen. **No change to `menu_ui.c` was needed** (verified in the
simulator).

## Kit calls and settings added

- **Kit calls: none.** The wizard is not a card app; it uses the firmware
  directly (`lang_card.h`, `tz_clock.h`, `timeset.h`, `fat.h`, `sd.h`).
- **New settings bytes: none.** LANG reuses byte 933 `lang_card`
  (SET > Display > Language); CLOCK reuses `utc_auto` (set via
  `tz_clock_set_auto`); PLAN reuses `tx_region`; the seen flag is byte 939
  `setup_done`, all already in `firmware/docs/SETTINGS_MAP.md`. Nothing to
  add there.

## Screens (simulator, no SDL, PNGs)

`src/build/sim/shackbox-sim sim/scripts/…` with no card available in this
environment (`mkfs.fat`/`mtools` could not be installed), so the walk shows
the cardless path — **WELCOME (1 of 7), STATION, CLOCK (3 of 7), PLAN,
WIFI, SD card (none, 6 of 7), DONE (7 of 7)** — and the hand-over. All text
fits and the keys are fully on the screen. Checked by eye:

- CLOCK: "Clock", UTC and Local time, "Offset: manual UTC+0", the keys
  **Auto (GPS)** and **TIME SET**; touching Auto (GPS) shows "UTC offset:
  Auto (GPS)", dims the key and switches the offset line.
- TIME SET: `ui page` reads "TIME SET" after the touch and "SETUP WIZARD"
  after EXIT — the hand-over returns to the CLOCK screen.
- SD card (no card): "Card: none", "Settings saved: no", the no-card line,
  no action key.

**Not rendered in the simulator** (no FAT card image here): the LANG screen
(needs `\IC-705\LANG.TXT`), the SD card screen's "in / settings saved: yes
/ size" path, and the card-present-but-settings-not-saved warning. The LANG
screen reuses the exact logic of the shipped SET > Display > Language row
(`display_ui.c`), which is already tested. These three are in the radio
test steps below.

## Test results (exact)

Host (gcc), run in this cloud environment:

- `test_setup_wiz` — **664 checks, 0 failed** (was 208; the LANG/CLOCK/CARD
  rules and the new step order). Confirmed failing first against the
  unchanged `setup_wiz.c` (3 of 664 failed).
- `test_tx_paths.py` — **52203 checks, 0 failed** (the wizard adds no
  transmit path).
- `tools/test_sim_all_pages.py` — **1150 checks, 0 failed**; SETUP WIZARD
  opened and ok.
- `tools/test_sim_all_pages.py --san` (AddressSanitizer + UBSan) — **1150
  checks, 0 failed**; no sanitizer report (the `card_size` 64-bit shift and
  the new switch cases are clean).
- `test_lang` (ASan) — **11096 checks, 0 failed**.
- `test_menu_nav` 6590/0, `test_tz` 3194/0, `test_timeset` 14652/0,
  `test_display` 351/0, `test_meters` 99/0, `test_others` 16/0,
  `test_radio_region` 32968/0.
- `python3 tools/lang.py gen --check` — **0 failed** (the generated tables
  match the sources).
- `python3 tools/lang.py check src/ui/lang/ja.txt` — **2721 of 2721
  strings translated, 0 lines skipped, 69433 of 90112 bytes** of the
  translation arena (room to spare).
- `cargo fmt --check` — pass (no Rust files were changed).

## Checks that did NOT run here (not a pass)

- **The ARM build** (`python3 firmware/build.py`): `arm-none-eabi-gcc` is
  not installed in this cloud environment. So APP.BIN was not built,
  `RAM_MARGIN`/code-size and **`test_stack_depth`** (needs the `.elf`) did
  not run. `fill()` grew by about 100 bytes of stack locals (`sz`, `tu`,
  `tl`, `off` plus `kdim[3]`); the ARM build and `test_stack_depth` must be
  run before the merge to confirm the gui task's margin.
- **`test_settings`**: failed only because `mkfs.vfat` is not installed
  here (it builds a FAT image); the test does not reach any wizard change,
  and `settings.*` was not edited.
- **`cargo test --workspace --release`** and **clippy -D warnings**: the
  93-crate workspace did not finish compiling and testing within the time
  available in this environment. No Rust files were changed, so no Rust
  behaviour is affected; `cargo fmt --check` passed.
- The full `make -C firmware/src test` run was not completed here (it needs
  `arm-none-eabi-gcc`, `mkfs.vfat` and a long time); the host tests most
  related to this change were run individually (above).

## What is not done

- No radio run of any kind (no radio on this cloud session).
- The ARM build, `test_stack_depth`, the full `make test`, the full
  `cargo test`/clippy, and the simulator renders of LANG and the card-OK /
  card-bad paths (needs `arm-none-eabi-gcc`, `mkfs.fat`/`mtools`,
  `mkfs.vfat`): to be run where those tools exist, before merge.

## Radio test steps (Bruce)

1. **Fresh card**: install, power up; the wizard opens by itself. Walk it:
   WELCOME → STATION → CLOCK → PLAN → WIFI → SD card → DONE. Check BACK,
   SKIP, and the step count ("n of N").
2. **Language**: put a `\IC-705\LANG.TXT` on the card (e.g. Japanese) and
   reset the settings; the LANG screen appears. Pick the card's language,
   then English; a note says it takes effect at the next start; confirm the
   SET > Display > Language row matches and the next start uses the choice.
3. **Clock**: on the CLOCK screen, **Auto (GPS)** switches the offset to
   Auto and the key dims; **TIME SET** opens SET > Time Set and EXIT comes
   back to the CLOCK screen; the UTC and local times track the GPS.
4. **SD card**: on a good card the screen reads "Card: in / Settings saved:
   yes / Size: …". Pull the card (or use a known-bad one) and open SET >
   Setup Wizard: the SD card screen says there is none or settings could
   not be saved. Confirm no crash and the size is sensible.
5. **Station / plan / Wi-Fi**: unchanged — Use GPS grid, Use *call*, EDIT
   round-trip; NARROWER only narrows and never touches Transmit or power;
   WLAN SET round-trip.
6. **Seen**: FINISH, SKIP or EXIT mark it seen (byte 939); it does not open
   again at the next start; SET > Setup Wizard still runs it.
7. Throughout, confirm **Transmit stays OFF**, Max TX Power and RF POWER
   are unchanged, and the band plan never widens.
