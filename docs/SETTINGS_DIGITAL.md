# Settings for the data modes and pages

Branch `cloud/settings-digital` (cloud session, 2026-12-18), part of the
"Settings pass for every mode" in CLAUDE.md. The voice modes (SSB, AM, FM,
WFM, digital voice) are a separate branch and file
(`cloud/settings-voice`, `docs/SETTINGS_VOICE.md`). Read from the firmware
source on master at the start of this branch; **nothing here ran on a
radio** (the simulator and host tests only).

Status words used below:

- **saved**: in `SETTINGS.BIN`, so it survives a restart;
- **run**: kept while the radio is on, lost at a restart;
- **file**: kept in the page's own file on the card;
- **read**: the code uses the value (a saved value nothing reads is a bug);
- **NEW**: made saved on this branch (bytes 600..687, `app/dig_cfg.c`).

## How the data pages' settings work

The firmware's data pages do not have separate SET pages: each page's own
keys (SHIFT, BAUD, REV, MODE, AFC, CHAN, SAVE ...) are its settings, and
the page's return key goes back to the DIGITAL list. That layout is kept.
What was missing was that almost none of those choices were saved: the
pages said "kept while the radio is on (not saved)", so every start put
RTTY back to 170 Hz / 45.45 Bd, PSK back to PSK31, the NAVTEX filter back
to everything, POTA back to no park, and so on.

On this branch every such choice goes into the settings file through one
module, `firmware/src/app/dig_cfg.c` (`dig_cfg.h`):

- each page reads its choices when it opens (`dig_cfg_load`) and writes
  them when one changes (`dig_cfg_store`); the settings code saves the file
  5 s after the last change, as for every other setting;
- 0 in every new byte means "the page's default as before", so a file from
  an older build (400 bytes) and a settings reset give exactly the old
  behaviour;
- any value out of range (a damaged byte) reads as the default, so a page
  can never be given a setting it cannot take;
- writing changes bytes 600..687 only. Transmit (byte 344), Max TX Power
  (345) and Web PTT (399) cannot be touched by it; a test checks every
  byte outside 600..687 after 200 random writes.

Nothing on this branch keys the radio or changes any transmit setting.
RTTY's TX line still goes through `rtty_tx.c` and `tx_guard`.

## Settings bytes taken (for the laptop session's merge)

`struct settings` (`firmware/src/rtos/settings.h`) was 400 bytes. This
branch adds:

| Bytes | Field | Meaning (0 = the old default) |
|---|---|---|
| 400..599 | `pad400[200]` | room for the voice branch's bytes 450..599 (named padding, saved as 0) |
| 600..601 | `rtty_mark` | RTTY mark tone, Hz, 300..3000; 0 = 2125 |
| 602 | `rtty_shift` | `dig_shift_hz[]` index + 1 (170/200/425/850); 0 = 170 |
| 603 | `rtty_baud` | `dig_baud_name[]` index + 1 (45.45/50/75); 0 = 45.45 |
| 604 | `rtty_rev` | tri-state (0 default OFF, 1 OFF, 2 ON) |
| 605 | `rtty_usos` | tri-state, default ON |
| 606..607 | `cwd_pitch` | CW decoder pitch, Hz, 200..1400; 0 = SET's CW pitch (MULTI), else 600 |
| 608 | `cwd_auto` | CW decoder PITCH AUTO/LOCK, tri-state, default AUTO |
| 609 | `psk_mode` | 1 PSK31, 2 PSK63; 0 = PSK31 |
| 610..611 | `psk_hz` | PSK carrier, Hz, 200..3000; 0 = 1000 |
| 612 | `psk_afc` | tri-state, default ON |
| 613 | `psk_sql` | squelch step + 1 (5 steps); 0 = the decoder's own |
| 614..615 | `hell_tone` | Hell ink tone, Hz, 300..2945; 0 = 980 |
| 616 | `hell_mode` | `HELL_FELD` 1, `HELL_FSK` 2, `HELL_FSKR` 3; 0 = Feld |
| 617 | `hell_contrast` | contrast + 1 (4 steps); 0 = 1 |
| 618 | `hell_auto` | Hell AUTO alignment, tri-state, default ON |
| 619 | `navtex_auto` | NAVTEX AUTO SAVE, tri-state; 0 = as the receiver starts |
| 620..623 | `navtex_st_off` | NAVTEX stations hidden (bit 0 = A); 0 none |
| 624..627 | `navtex_su_off` | NAVTEX subjects hidden; 0 none (A, B, D, L stay shown anyway) |
| 628 | `sstv_auto` | SSTV AUTO SAVE, tri-state; 0 = as the receiver starts |
| 629 | `acars_chan` | ACARS channel index + 1 (6); 0 = the first |
| 630 | `acars_save` | ACARS SAVE, tri-state |
| 631 | `ais_chan` | 2 = channel B; anything else A |
| 632 | `ais_save` | AIS SAVE, tri-state |
| 633 | `pocsag_baud` | POCSAG baud index + 1 (4); 0 = the first |
| 634 | `pocsag_save` | POCSAG SAVE, tri-state |
| 635 | `pad635` | padding, saved as 0 |
| 636..639 | `pocsag_ric` | POCSAG RIC filter, 1..2097151; 0 every page |
| 640 | `pota_prog` | 2 = SOTA; anything else POTA |
| 641 | `pota_side` | 2 = hunter; anything else activator |
| 642..658 | `pota_park` | our park, NUL-ended, kept only if `pota_ref_valid` |
| 659..675 | `pota_summit` | our summit, same |
| 676..679 | `pad676` | padding, saved as 0 |
| 680 | `rptdir_range` | RPT DIR RANGE index + 1 (25/50/100/250 km/any); 0 = 50 km |
| 681 | `rptdir_band` | RPT DIR BAND index + 1 (all/2 m/70 cm/6 m/10 m); 0 = all |
| 682 | `rptdir_ahead` | RPT DIR AHEAD, tri-state, default OFF |
| 683 | `scout_slots` | SCOUT slots a band, 1..4; 0 = its default (2) |
| 684..685 | `scout_off` | SCOUT bands not ticked (bit i = band i); 0 = all ticked |
| 686 | `kmem_cut` | KEYER cut numbers + 1 (none, T/N, all); 0 = none |
| 687 | `pad687` | padding, saved as 0 |

The struct is now 688 bytes. **Merge notes:**

1. `rtos/settings.c` read and wrote the file through a 512-byte buffer, so
   a struct over 492 bytes could not be saved at all (the test
   `test_dig_bytes` fails that way without the fix). It is 1024 bytes now,
   with a `_Static_assert` that the struct fits. The voice branch needs the
   same change; keep one of them.
2. An **older build refuses a newer, longer file** (its 512-byte buffer):
   going back from a build with this layout to int14 or older resets that
   build to the defaults (Transmit OFF, so safe), and if it then saves, the
   newer fields are lost at the next upgrade. Say so in the beta notes, or
   keep a copy (SET > SD Card) before going back.
3. Stack: every `struct settings s;` on a task's stack grows by 288 bytes.
   The gui task (8192 words) and the remote task (2048 words) have room;
   the dsp task (1024 words) and refcal (1024 words) take one copy each.
   Not measured on the radio.
4. The voice branch (as pushed at 16:5x ET, 45c58ec) ends its struct at
   byte 472: `pad400[50]`, its fields 450..468, `pad469[3]`. On merge keep
   its fields and replace this branch's `pad400[200]` with its
   `pad400[50]` ... `pad469[3]` plus `uint8_t pad472[128]` (472..599), so
   ours still start at 600; the offsets checked in `tests/test_dig_cfg.c`
   and `tests/test_settings.c` then pass unchanged. Its 512-byte buffer is
   fine for 472 bytes but not for 688: keep this branch's buffer change.
   A trial merge of 45c58ec (not pushed) conflicts in four files, all
   expected: `firmware/src/Makefile` (both add a test and a source),
   `rtos/settings.h` (the padding above), `tests/test_settings.c` and
   `tests/test_fpga_choice.c` (both change the struct-size checks: the
   merged size is 688).

## The table: every data mode and page

Menu paths are MENU > DIGITAL > page unless said. "Key" means a key on the
page itself.

### RTTY (DIGITAL > RTTY)

| Setting | Where | Default | Saved | Read | Notes |
|---|---|---|---|---|---|
| Mark tone | touch the waterfall, MULTI | 2125 Hz | NEW (600) | yes | |
| Shift | SHIFT key | 170 Hz | NEW (602) | yes | 170/200/425/850 |
| Baud | BAUD key | 45.45 | NEW (603) | yes | 45.45/50/75; 100 baud is in the library, not on the page |
| Polarity | REV key | OFF | NEW (604) | yes | |
| Unshift on space | USOS key | ON | NEW (605) | yes | |
| TX line | TX key | - | - | - | uses the page's tones and speed; behind `tx_guard` (Transmit OFF refuses) |
| RTTY TPF | MAIN MULTI menu | OFF | yes (`tpf`) | **no** | **bug: saved and shown, nothing reads it** (DSP filter not wired) |

### CW

| Setting | Where | Default | Saved | Read | Notes |
|---|---|---|---|---|---|
| Decoder pitch | touch waterfall, MULTI | SET's CW pitch, else 600 | NEW (606) | yes | AUTO's own moves are saved when the page closes, not each move (spares the card) |
| PITCH AUTO / LOCK | key | AUTO | NEW (608) | yes | |
| CW pitch (radio) | MULTI menu | 600 | yes (`cw_pitch`) | **now yes** | before this branch nothing read it (bug); now the decoder starts on it. The SHARC's CW tone is still not set from it |
| Key speed (WPM) | MULTI menu | 20 | yes (`key_wpm`) | yes | the keyer memories (KEYER page) send at it |
| Keyer memories | DIGITAL > KEYER | - | file | yes | `kmem_file.c` |
| Decoder WPM | - | follows the signal | - | - | no setting (adaptive) |
| Keyer type (straight/iambic), weight, Farnsworth | - | - | - | - | **missing**: in `crates/cw`, no firmware setting |

### PSK

| Setting | Where | Default | Saved | Read |
|---|---|---|---|---|
| Mode PSK31/PSK63 | MODE key | PSK31 | NEW (609) | yes |
| Carrier | touch, MULTI | 1000 Hz | NEW (610) | yes |
| AFC | AFC key | ON | NEW (612) | yes |
| Squelch | SQL key | the decoder's | NEW (613) | yes |
| PSK125, transmit | - | - | - | **missing** (library has them; page receive-only) |

### Hell (DIGITAL > HELL)

| Setting | Where | Default | Saved | Read |
|---|---|---|---|---|
| Mode Feld / FSK / FSK-R | MODE key | Feld | NEW (616) | yes |
| Ink tone | touch, MULTI | 980 Hz | NEW (614) | yes |
| AUTO alignment | AUTO key (SLIP turns it off) | ON | NEW (618) | yes |
| Contrast | CONTRAST key | 1 | NEW (617) | yes |

### SSTV

| Setting | Where | Default | Saved | Read | Notes |
|---|---|---|---|---|---|
| AUTO SAVE | key | ON | NEW (628) | yes | |
| Mode | - | from the VIS code | - | - | no setting needed |
| Transmit picture, mode | - | - | - | - | **missing**: needs SSB audio out |

### Olivia, WEFAX

No firmware page yet (library crates only). **Missing**: pages and their
settings (Olivia tones/bandwidth, WEFAX IOC/LPM).

### APRS (DIGITAL > APRS)

| Setting | Where | Default | Saved | Read | Notes |
|---|---|---|---|---|---|
| Callsign | SET > My Station (`ft8_call`) | "" | yes | yes | shared with FT8, BBS, POTA, contest |
| Map scale, radar view | IN/OUT, view key | - | run | yes | view state, not worth saving |
| SSID, path, beacon rate, symbol, SmartBeaconing | - | - | - | - | **missing**: no APRS transmit in the firmware yet (the beacon is the laptop session's transmit work) |
| Digipeater ON/OFF, aliases | - | - | - | - | **missing**: the digipeater is library-only (`shackbox_digi.h`), not wired |

### Packet / BBS (DIGITAL > BBS)

| Setting | Where | Default | Saved | Read |
|---|---|---|---|---|
| BBS SSID | BBS page | -1 | yes (`bbs_ssid`) | yes |
| Callsign | SET > My Station | "" | yes | yes |
| View | keys | HEARD | run | yes |
| AUTO limits | (Ideas list) | - | - | **missing on master** (BBS.CFG work is on a firmware branch) |
| Packet terminal (path, MAXFRAME, PACLEN) | - | - | - | **missing**: no terminal page |

### FT8 / FT4 / WSPR

| Setting | Where | Default | Saved | Read | Notes |
|---|---|---|---|---|---|
| My call | SET > My Station | "" | yes (`ft8_call`) | yes | |
| My grid (no GPS fix) | SET > My Station | "" | yes (`ft8_grid`) | yes | also WSPR, CLOCK, SAT, contest |
| FT8 in background | SET > Function | OFF | yes (`ft8_bg`) | yes | |
| FT8 / FT4 | MODE key | FT8 | **run** | yes | **missing**: not saved. Not done here because autoid and FT8 in background also set it; needs a start-up hook in main.c |
| TX offset (audio Hz), even/odd slot | - | - | - | - | **missing**: the page has no offset or slot choice (sequencer replies in the other slot) |
| WSPR TX percentage, band hopping | - | - | - | - | **missing**: WSPR page is receive-only |

### ARDOP / Winlink

No firmware page (library crates only; `cloud/winlink`). **Missing**: call,
grid, gateway, password (to be masked and never logged), ARDOP bandwidth.

### Scanner (SCAN > SCANNER)

| Setting | Where | Saved | Read |
|---|---|---|---|
| Groups off, lockouts | SCANNER keys | yes (352..381) | yes |
| Channel list | `SCANNER.CSV` | file | yes |
| Hold on signal | SCAN page | yes (`scan_hold`) | yes |

### ACARS, POCSAG, AIS, NAVTEX

| Page | Setting | Default | Saved | Read |
|---|---|---|---|---|
| ACARS | channel (CHAN) | the list's first | NEW (629) | yes |
| ACARS | SAVE to card | as the receiver starts | NEW (630) | yes |
| POCSAG | BAUD | the first | NEW (633) | yes |
| POCSAG | RIC filter | every page | NEW (636) | yes |
| POCSAG | SAVE | as the receiver starts | NEW (634) | yes |
| POCSAG | CHAN (DAPNET or the channel found) | found | run | yes (depends on the radio's frequency when opened, so not saved) |
| AIS | channel A/B | A | NEW (631) | yes |
| AIS | SAVE | as the receiver starts | NEW (632) | yes |
| AIS | radar scale/view | - | run | yes |
| NAVTEX | station and subject filter | all | NEW (620, 624) | yes |
| NAVTEX | AUTO SAVE | ON | NEW (619) | yes |
| NAVTEX | TUNE channel, centre | 518 / 1000 Hz | run | yes (TUNE retunes the radio; the radio's own frequency is saved) |

### POTA / SOTA (DIGITAL > POTA)

| Setting | Default | Saved | Read |
|---|---|---|---|
| POTA / SOTA | POTA | NEW (640) | yes |
| Activator / hunter | activator | NEW (641) | yes |
| My park | "" | NEW (642) | yes (only a valid reference is kept) |
| My summit | "" | NEW (659) | yes |
| Callsign | SET > My Station | yes | yes |

### Contest (DIGITAL > CONTEST)

Preset (contest), my exchange: **file** (the contest journal on the card,
`contest.c`/`contest_card.c`), read. Mode pick: run. Nothing missing found.

### Emergency (DIGITAL > EMERGENCY)

| Setting | Where | Saved | Read |
|---|---|---|---|
| Emergency key (quick presses) | SET > Function > Emergency Key | yes (`emg_key`) | yes |
| Net frequencies | `EMNETS.CSV` | file | yes |
| Battery profile | `EMBATT.CSV` | file | yes |

## Audit of every other non-voice page and system screen

Bruce (16:00): every page gets an area for the settings it needs. For each:
what it needs set, where that is, saved, read. "Laptop" marks what this
branch could not finish (firmware that needs the radio, or a page that
does not exist yet).

| Page | What it needs set | Where today | Saved / read | Missing (who) |
|---|---|---|---|---|
| CLOCK / HamClock | our place, UTC offset, grey line on | GPS or `ft8_grid`; SET > Time Set (`utc_offset_q`, `utc_auto`) | saved, read | layer choices (DX spots, sun, grid lines), the HamClock web page and its feed: laptop / later |
| SCOUT | bands, slots a band | page keys | **NEW** (683..685), read once a start before the first scan | the bands and slots are applied when the page first opens after a start; a scan started another way before that uses the defaults |
| SAT | elements file, our place, minimum elevation, which satellites | `\IC-705\SAT\TLE.TXT`, `SATS.TXT`; GPS/`ft8_grid` | file, read | minimum elevation for the pass list, Doppler step: not settable (laptop) |
| FOX | ATT, RF gain, map scale, bearing | page keys | run | ATT/RF are the radio's own; scale/bearing are view state; nothing missing |
| Instant replay | length | SET > Function > Instant Replay | saved (`replay_len`), read | - |
| CHIRP import/export | file name | `\IC-705\CHIRP.CSV` | file | - |
| RPT DIR | range, band, ahead | page keys | **NEW** (680..682), read | the repeater list file (`REPEATER.CSV`) is the user's |
| GPS logger | on, interval, format | SET > Function | saved (396..398), read | - |
| Voice memories | (none beyond the clips) | page | file | recording from the microphone is on the Ideas list (laptop) |
| KEYER | memories, cut numbers, speed | KEYER page; MULTI KEY SPEED | file; cut **NEW** (686); `key_wpm` saved | keyer type, weight (laptop) |
| DV GW / hotspot | reflector, module, host | MENU > DV GW | saved (`hs_ref`, `hs_mod`, `hs_host`), read | see MMDVM |
| MMDVM / hotspot (full) | per DV mode on/off, RX/TX frequencies and offset, colour code, DMR ID, YSF/P25/NXDN/M17 network IDs and rooms, talkgroups and static groups, network server, port, password (masked, never logged), callsign and location, timeouts, RF relay (receive-only) on/off, Wi-Fi network | only the D-STAR DExtra fields above; DMR ID, P25 ID, NXDN ID, `my_call` in SET > My Station | partly | **all the rest missing: laptop** (no MMDVM modem or multi-mode hotspot in the firmware yet; the settings need that code to read them, else they would be settings nothing reads). Bytes: take them from 688 up, in one block, with the password kept out of `SETTINGS.BIN` (a separate masked file, as `WIFI.TXT`) |
| CI-V / USB audio | CI-V on, address; USB audio on | SET > Function | saved (384..386), read | baud/echo not applicable over USB |
| Wi-Fi / web page | network, password, console password | `WIFI.TXT` on the card | file, read | a Wi-Fi network choice on the radio (laptop) |
| Themes and display | theme, card theme, backlight, saver, start screen | SET > Display | saved (`theme`, `theme_card`, `lcd_light`, `saver_min`, `splash_off`), read | - |
| SD layout / logs | none (folders fixed) | `sd_paths.c` | - | log rotation size is fixed; fine |
| FPGA choice | Stock / Open705 (test); TX on test FPGA | SET > Function | `fpga_choice` saved; TX-on-test-FPGA reset at every start by design | - |
| Transmit switch, power cap | ON/OFF, Max TX Power %, time-out timer | SET > Function | saved (344, 345, `tx_tot_min`), read by `tx_guard` | not touched here; test checks this branch never writes them |
| Antenna sweep | ranges, 5 % sweep cap | SWR page | - | sweep transmit work is on the laptop's branches (tx-sweep) |
| D-STAR DR | UR/R1/R2, MY | MENU > CS / DR page | saved (`dv_ur`, `dv_r1`, `dv_r2`, `dv_my`), read | voice side: cloud/settings-voice |
| Awards / log sync | services, keys, sync on/off, paired PC | - | - | no firmware page yet (laptop / later); keys never in `SETTINGS.BIN` or logs |
| Winlink | call, grid, gateway, password (masked), route order | - | - | library merged (`crates/winlink`, gateway list); no firmware page yet (laptop) |

### Start-up Morse (SET > Display > Start-up Morse)

**Missing in the firmware.** The sidetone is in the library
(`cloud/xmas-morse`, `sbx_cw_sidetone_*`) but nothing in the firmware plays
it at start-up, so no setting was added here (a setting nothing reads
would be a bug). When the start-up code is wired, it needs an OFF/ON byte
and a text field: take them from 688 up.

## Bugs found (settings nothing reads, or not saved)

1. `tpf` (RTTY TPF, MULTI menu): saved and shown, nothing reads it.
2. `cw_pitch` (MULTI CW PITCH): saved and shown, nothing read it. Now the
   CW decoder starts on it; the SHARC's CW receive pitch/sidetone still
   ignores it (a DSP change, not done here).
3. Every data page above marked NEW: its choices were lost at each start.
4. FT8/FT4 choice: still lost at each start. (SCOUT's bands and slots,
   RPT DIR's filters and KEYER's cut numbers: fixed here, NEW.)
5. `settings.c`'s 512-byte buffer would have made any struct over 492
   bytes unsavable (fixed here; see the merge notes).

## Tests

- `firmware/src/tests/test_dig_cfg.c` (new): the byte layout; defaults
  from a zeroed (older) file; every page's every choice round-trips; every
  single byte value 0..255 in 600..687 and 2000 random fills read in range;
  out-of-range writes stored as the default; 200 random structs written
  with no byte outside 600..687 changed (Transmit stays OFF); load/store
  through `settings_get`/`settings_set`; POTA references (wrong form, no
  NUL, lower case); RPT DIR, SCOUT and KEYER choices.
- `firmware/src/tests/test_settings.c`: new layout offsets; old files of
  0, 344, 399 and 400 bytes read 0 in 600..687 with Transmit OFF; a full
  688-byte file saves to both files and reads back (fails without the
  buffer fix).
- `firmware/src/tests/test_fpga_choice.c`: struct size updated (688).
- Simulator: `sim/scripts/dig_settings.txt` with a card from
  `firmware/tools/mk_dig_settings.py` opens CW, RTTY, PSK, HELL, NAVTEX,
  POTA, SCOUT, ACARS, POCSAG, AIS, RPT DIR and KEYER and each shows the
  saved choices; the same
  script with the plain `sim/card` shows the old defaults; EXIT returns to
  the DIGITAL list from each.
