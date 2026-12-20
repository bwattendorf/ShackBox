# SETTINGS.BIN: int16's byte map

`\IC-705\SETTINGS.BIN` and `SETTINGS.BAK` (`src/rtos/settings.c`): a
20-byte header (`"IC705SET"`, u16 version, u16 size, u32 count, u32
CRC-32), then `struct settings` (`src/rtos/settings.h`). int16 writes
**version 2**, 760 bytes of data (780 with the header; the file buffer is
1024 bytes, checked at build time).

| Bytes | What | Where it came from | Older file / reset reads |
|---|---|---|---|
| 0..399 | the common layout (radio, screen, Transmit 344, FPGA 348 (default Open705's, 1; a file's own byte kept), watchdog 349, Web PTT 399 ...) | master | as before |
| 400..411 | FIELD DAY node and last entry (400..407), FUNCTION > COMP (408), padding | master | 0: none, COMP OFF |
| 412..423 | upstream's CW keyer and battery bars (va3bpf 9bd89ef), padding 422..423 | upstream-1218, renumbered past ours | 0: the keyer's defaults, battery as % |
| 424..463 | SET > DV Modes' transmit settings (DMR TG/contact/CC, YSF DG-ID/destination, P25 NAC/TG, NXDN RAN/group, M17 CAN/destination) | tx-dv (412..451 there) | 0: the values upstream always sent |
| 464..615 | MENU > DV GW, the hotspot: network, RF modes, RELAY, RF TX, frequency, TG, CC, ESSID, TX mode, time-out, server, port, module, slot, password (524, never logged or shown), options, hang time 612, POSITION 613 (exactly 1: GPS), padding 614..615 | hotspot (412..563 there) | 0: DExtra, nothing answered, RELAY and RF TX off, no position |
| 616..639 | SET > Voice Modes: each mode's AGC (616..621) and filter (622..629), NB/NR/notch as left (630), at start (631), dPMR voice/polarity/channel (632..634), padding 635..639 | cloud/settings-voice (450..468 there) | 0: each mode's default |
| 640..727 | the data pages' own choices (RTTY, CW decoder, PSK, Hell, NAVTEX, SSTV, ACARS, AIS, POCSAG, POTA, RPT DIR, SCOUT, KEYER cut), app/dig_cfg.h | cloud/settings-digital (600..687 there) | 0: each page's default |
| 728..759 | SET > Display > Start-up Morse: 728 OFF (1) / ON (2; 0, the default, ON too), 729..759 its text (30 characters, NUL-ended, {MYCALL} kept as a token; "" the default "HAPPY HOLIDAYS DE {MYCALL}"), app/startup_cw.h | xmas-morse | 0: ON, the default text (plays on Dec 24-25 only) |
| 760..775 | SET > Voice Modes, second pass: WFM mono (760, exactly 1), SSB TX bandwidth (761, TBW + 1; 0 MID), padding 762..763, DMR RX group list (764..775, three more talk groups) | cloud/settings-voice2 (appended; renumber at the merge) | 0: stereo, MID, no extra talk groups |

The cloud branches' named padding (their `pad400`) is not taken: their
fields follow the hotspot's directly.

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
- **Version 2**: int16's layout, read whole. A later, longer layout is
  read up to our own size.
- **Older builds and int16's file**: the size is 760 (728 before SET > Display > Start-up Morse); builds whose
  buffer was 512 bytes refuse it (too big) and start on their defaults,
  Transmit OFF. Going back to an older build after int16 loses its
  saved settings once.

Tests: `src/tests/test_settings.c` (every offset; old files of 0, 116,
344, 399, 400, 408, 412, 424, 464, 616, 640 and 728 bytes read with the new
fields 0 and Transmit not ON; `test_versions`: a voice-branch and a
hotspot-branch version 1 file, a version 2 file, and the version saved),
`test_dig_cfg`, `test_voice_set`, `test_hs_set`, `test_fpga_choice`
(the struct's size).
