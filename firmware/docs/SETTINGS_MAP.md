# SETTINGS.BIN: the byte map (int17)

`\IC-705\SETTINGS.BIN` and `SETTINGS.BAK` (`src/rtos/settings.c`): a
20-byte header (`"IC705SET"`, u16 version, u16 size, u32 count, u32
CRC-32), then `struct settings` (`src/rtos/settings.h`). int17 writes
**version 3**, 864 bytes of data (884 with the header; the file buffer is
1024 bytes, checked at build time; 864 is a multiple of 4). int17 itself
wrote 860 (the same version 3, before WEATHER's byte 860 and PSKReporter's
861 were appended: such a file reads both 0, US units and PSKReporter ON).
int16 wrote version 2, 728 bytes.

| Bytes | What | Where it came from | Older file / reset reads |
|---|---|---|---|
| 0..399 | the common layout (radio, screen, the transmit band plan 313 (below), Transmit 344, Max TX Power 345, FPGA 348 (default Open705's, 1; a file's own byte kept), watchdog 349, Web PTT 399 ...) | master | as before |
| 400..411 | FIELD DAY node and last entry (400..407), FUNCTION > COMP (408), padding | master | 0: none, COMP OFF |
| 412..423 | upstream's CW keyer and battery bars (va3bpf 9bd89ef), padding 422..423 | upstream-1218, renumbered past ours | 0: the keyer's defaults, battery as % |
| 424..463 | SET > DV Modes' transmit settings (DMR TG/contact/CC, YSF DG-ID/destination, P25 NAC/TG, NXDN RAN/group, M17 CAN/destination) | tx-dv (412..451 there) | 0: the values upstream always sent |
| 464..615 | MENU > DV GW, the hotspot: network, RF modes, RELAY, RF TX, frequency, TG, CC, ESSID, TX mode, time-out, server, port, module, slot, password (524, never logged or shown), options, hang time 612, POSITION 613 (exactly 1: GPS), padding 614..615 | hotspot (412..563 there) | 0: DExtra, nothing answered, RELAY and RF TX off, no position |
| 616..639 | SET > Voice Modes: each mode's AGC (616..621) and filter (622..629), NB/NR/notch as left (630), at start (631), dPMR voice/polarity/channel (632..634), padding 635..639 | cloud/settings-voice (450..468 there) | 0: each mode's default |
| 640..727 | the data pages' own choices (RTTY, CW decoder, PSK, Hell, NAVTEX, SSTV, ACARS, AIS, POCSAG, POTA, RPT DIR, SCOUT, KEYER cut), app/dig_cfg.h | cloud/settings-digital (600..687 there) | 0: each page's default |
| 728..759 | SET > Display > Start-up Morse: 728 OFF (1) / ON (2; 0, the default, ON too), 729..759 its text (30 characters, NUL-ended, {MYCALL} kept as a token; "" the default "HAPPY HOLIDAYS DE {MYCALL}"), app/startup_cw.h | xmas-morse | 0: ON, the default text (plays on Dec 24-25 only) |
| 760..775 | SET > Voice Modes, second pass: WFM mono (760, exactly 1), SSB TX bandwidth (761, TBW + 1; 0 MID), padding 762..763, DMR RX group list (764..775, three more talk groups) | cloud/settings-voice2 (728..743 there) | 0: stereo, MID, no extra talk groups |
| 776..811 | the data pages' second pass (app/dig_cfg2.h): FT8 TX offset 776 and mode 778, Olivia mode 779 and centre 780, ARDOP bandwidth 782 and target 784..794, Winlink route 795 and ARDOP gateway 796..806 (never the password), APRS TIMER minutes 807, KEYER NR 808..811 | cloud/settings-digital2 (800..835 there) | 0: each page's default |
| 812..855 | APRS beacon words (console `aprs set`): SSID 812, path 813, symbol 814, padding 815, comment 816..852, padding 853..855 | cloud/settings-digital2 (836..879 there) | 0: the frame as always sent (-7, WIDE1-1,WIDE2-1, `/[`, "ShackBox") |
| 856..859 | NAVTEX tone centre 856, WL GATEWAYS BAND 858 and MODE 859 filters | cloud/settings-digital2 (880..883 there) | 0: 1000 Hz, all bands, all modes |
| 860..863 | MENU > DIGITAL > WEATHER's units 860 (`SBX_WX_UNIT_*` bits, each set metric; docs/WEATHER.md), SET > Function > PSKReporter 861 (app/pskrep.h: 0 ON, 1 OFF, anything else OFF), DV call follows My Station 862 (`dv_call_own`: 0 following, non-zero the operator's own DV call; see below), padding 863 | int17-pages (860) and pskreporter-send (861); cloud/my-call (862, was the first padding byte) | 0: F, mph, inHg, mi; PSKReporter ON (Bruce's default; nothing is sent without our call, a locator and the Wi-Fi); the DV call follows My Station |

The cloud branches' named padding (their `pad400`, and
cloud/settings-digital2's `pad728[72]` left for the voice pass) is not
taken: their fields follow the ones before them directly. Renumbered once,
at the int17 merge; nothing overlaps (`test_settings` checks every
offset and the size).

### Byte 862: the DV call follows My Station (cloud/my-call)

One call for everything (Bruce). DV My Station's call (`my_call`, byte
280, read by every DV mode) follows SET > My Station's call (`ft8_call`)
unless the operator has set a DV call of their own. `dv_call_own` 0 (every
file before it, and a reset): following, so `settings_set` keeps `my_call`
equal to `ft8_call` when that is a DV call (1 to 8 characters; a DV call
is at most 8), else empty. Non-zero: the operator's own DV call, kept in
`my_call` until it is cleared, when it follows again. The DV My Station
page (menu_ui.c MY_CALL) shows which (`from My Station` / `own`), starts
its editor empty while following, and sets the flag from what is entered
(a call is own; cleared, it follows). An older file has no byte 862 (reads
0): `settings_dv_call_migrate` keeps a `my_call` that differs from the
followed `ft8_call` as the operator's own, so a DV call set before this is
not lost; one equal to it, or empty, follows. The byte was the first of
the two padding bytes at 862..863; it is cloud/my-call's, renumbered if it
clashes at the merge. Tests: `test_settings` `test_dv_call` (follow, edit,
clear, own-equals-My-Station, save/read, old file distinct and equal,
empty My Station).

### Byte 313: the transmit band plan

Its meaning changed with tx-region-plans (int17): 0 is now "none chosen,
the radio's own plan from its destination code" (an E radio gets its
code's plan, the narrowest for a code not recognised); 1 Japan, 2 US,
3 UK, 4 EU (CEPT common), 5 the narrowest; anything else none chosen.
Until int17, 0 meant the US plan. Every older file has 0 there (it was
named padding before, and files before it are shorter), so an older file
gives a US radio the US plan as before and never gives any radio a plan
wider than before (`test_tx_guard`: "an old settings file ... never the
US one for a radio whose code says otherwise"). A J radio keeps Japan's
plan whatever the byte says.

## Versions

- **Version 1**: every build before int16 and every test branch. Those
  branches put different fields from byte 412 or 424 on (tx-dv's DV TX,
  the hotspot's, the voice branch's dPMR bytes at 466..468, where int16
  has the hotspot's RELAY and RF TX). So int16 reads a version 1 file
  only to byte 423 (`V1_KEEP`): the common layout and upstream's keyer;
  every field from 424 on starts at its default, Transmit as the file
  has it (OFF unless it was saved ON at 344, exactly as before).
  A hotspot-branch file's own bytes 412..423 do land in the keyer's
  fields (read as the file has them; nothing there keys or turns
  transmit on).
- **Version 2**: int16's layout (728 bytes), and branches that appended
  their own bytes at 728 with other meanings (cloud/settings-voice2 744,
  cloud/settings-digital2 884 bytes). int17 reads a version 2 file only
  to byte 727 (`V2_KEEP`), int16's whole layout, except a file of exactly
  760 bytes (`V2_MORSE`, the xmas-morse branch: its 728..759 are the
  Start-up Morse bytes exactly as here). Every field after that starts at
  its default; Transmit, Max TX Power and byte 313 as the file has them.
- **Version 3**: int17's layout, read whole. A later, longer layout is
  read up to our own size.
- **Older builds and int17's file**: the size is 864 (int17 wrote 860;
  the two bytes after it, WEATHER's units and PSKReporter's, read 0 from
  such a file: US units, ON). int17 reads this file whole up to its own
  860 bytes (a later, longer layout of version 3), so going back keeps
  every setting but those two. The int17-pages and pskreporter-send
  branches each wrote an 864-byte file with their own byte at 860; neither
  was ever loaded on a radio (only int17's 860-byte file was), so int18
  reads such a file as its own layout (their 860 as the units, 861 as
  PSKReporter's; any value there is safe: units only, or a sending switch
  that still needs our call, a locator and the Wi-Fi). int16 reads any
  version from 2 on whole up to its own 728 bytes, which are laid out the
  same, so going back to int16 keeps its settings (the int17-only ones are
  lost). Builds whose buffer was 512 bytes refuse it (too big) and start
  on their defaults, Transmit OFF.

Tests: `src/tests/test_settings.c` (every offset and the size;
`test_pskrep_byte`: int17's 860-byte version 3 file, a full-size file of
0xFF, older files of versions 1 and 2, the reset, OFF saved and read back; old files
of 0, 116, 344, 399, 400, 408, 412, 424, 464, 616, 640, 727, 728, 760
and 776 bytes, version 1 and 2, full of 0xFF where it matters, read with
the new fields 0 and Transmit not ON (`test_startup_cw_bytes`,
`test_voice2_fields`, `test_dig2_bytes`, `test_wx_units_byte`, which
also reads int17's 860-byte version 3 file); `test_versions`: a voice-branch
and a hotspot-branch version 1 file, int16's version 2 file, version 2
files of 729..884 bytes (the cloud branches' among them) read to 728,
the 760-byte one with its Start-up Morse bytes, a version 3 file read
whole, and the version saved), `test_dig_cfg`, `test_dig_cfg2`,
`test_voice_set`, `test_dv_filter`, `test_hs_set`, `test_fpga_choice`
(the struct's size), `test_tx_guard` (byte 313).
