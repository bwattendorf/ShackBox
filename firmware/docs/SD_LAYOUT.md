# The SD card's layout

ShackBox keeps what you see, swap or keep in one folder tree on the card,
`\SHACKBOX\`, one folder a kind, so a map, a picture or (later) a pack is
just dropped in. The programs, the settings and what the tools put on the
card stay in `\IC-705\`, where they always were. Phase 1 made the tree,
the reading and writing rules, and the pack manifest's format and parser.
Phase 2 (so far) adds `CONFIG\` for the files you edit on a PC, moved
there once from `\IC-705` (*Moving the files*, below), and `LOGS\` for
the logs; what loads packs is still to come (below).

All names come from one place, `src/fs/sd_paths.h`; where each kind lives
is decided in `src/fs/sd_paths.c`. No other source spells a card name
(`tools/test_sd_paths.py`, run with the host tests, checks it).

## The tree

```
\IC-705\                    kept as it is (below)
\SHACKBOX\
    MAPS\                   WORLD.MAP (the world map page); street maps later
    SPLASH\                 SPLASH.BMP (the start screen)
    SSTV\                   SSTV's saved pictures, SSTV0001.BMP ..
    RECORD\                 RECORD's recordings, REC00001.WAV ..
    PICTURE\                PICTURE's D-STAR captures: RAW00001.BIN and its .TXT, .JPG
    NAVTEX\                 NAVTEX messages, OA01.TXT ..
    BBS\                    the BBS's mail, MSG00001.TXT ..
    ACARS\                  ACARS messages heard: ACARS.TXT, ACARS1.TXT the older part
    POCSAG\                 POCSAG paging heard: POCSAG.TXT, POCSAG1.TXT the older part
    AIS\                    AIS ship messages heard: AIS.TXT, AIS1.TXT the older part
    CONFIG\                 the files you edit on a PC: MEMORY.CSV, MPAD.CSV, DTMF.CSV,
                            CALLLOG.BIN, CHIRP.CSV, HOME.CSV, RPT.CSV, DMM.TXT,
                            SCANNER.CSV, LAYOUT.JSN, REPEATER.CSV (moved from \IC-705 once;
                            SCANNER.CSV's and REPEATER.CSV's .OLD is the list before the radio's ADD or SAVE TO REPEATERS, .TMP a new one being written);
                            MEMEXT.CSV (the memory channels' extras from a CHIRP import:
                            tones, offsets, the receive-only mark; docs/CHIRP.md), new here;
                            MEMORY.OLD and MEMEXT.OLD (the two as they were before the
                            last CHIRP import)
                            MEMORY.705 (Open705's own MEMORY.CSV, as it came)
                            KEYER.TXT (the CW keyer's memories, new here);
                            MENU.TXT (your own MENU, written by its EDIT key; MENU.TMP while
                            it is written: docs/MENU_EDIT.md), new here;
                            SKIMCALL.TXT (CWSKIM.BIN's watch list: the calls the CW
                            skimmer alerts on, one or more a line, # comments; new here,
                            written by you; \IC-705 is also looked in);
                            WINLINK.TXT (Winlink's settings and your own API key, private),
                            WLGW.BIN (the Winlink gateway list; WLGW.TMP while a new one
                            is written; WLGW.JSN a list you copy here), new here
                            PRESETS.TXT (MENU > RADIO > PRESETS' one-tap presets, yours,
                            read only: docs/PRESETS.md), new here
                            WEATHER.BIN (MENU > MAPS > WEATHER's cached forecast, the
                            library's record: docs/WEATHER.md), new here
                            LOOKUP.BIN (the station page's saved online answers, the
                            library's records, written after a LOOK UP), LOOKUP.TXT (your
                            own QRZ and HamQTH logins, private, read only, never logged
                            or sent by "get"), both new here: docs/LOOKUPS.md
                            HEARD.BIN (the Heard Map's last spots, SBHEARD1), new here
                            CODEPLUG.BIN (the code plug, made by the builder on the web
                            site, read only, a block at a time: docs/CODEPLUG.md), new here
                            ALLSTAR.TXT (the AllStar node's config: ON, NODE, SERVER, PORT,
                            PASSWORD; the node password private, never logged: docs/ALLSTAR.md),
                            new here
                            KP.JSN, F107.JSN, XRAY.JSN, DSOLAR.TXT, DGEOMAG.TXT (NOAA SWPC
                            solar files you copy there for the HamClock web page, read only:
                            docs/HAMCLOCK_WEB.md)
                            HOTSPOT.TXT (DMR_PASSWORD=, or DMR_PASSWORD@host= per server; NET1= .. NET3=, HOTSPOT_AUTO.md; private,
                            read only, never logged: docs/NET_TERMINAL.md)
                            REFLECT.CSV (the hotspot's reflector host list, yours, read only:
                            docs/HOTSPOT.md; moved from \IC-705 once)
        SCAN\               SCAN > SCANNER's other lists, NAME.CSV, up to eight, yours, of
                            SCANNER.CSV's format (docs/SCANNER.md): NAME.OLD is the list
                            before the radio's last ADD, or a list it deleted, NAME.TMP one
                            being written; STATE.TXT (STATE.TMP while it is written) is
                            ShackBox's own: which lists and sets are on, their groups and
                            lockouts
    LOGS\                   SCANLOG.CSV, SCANLOG1.CSV the older part (the scanner's heard log);
                            the contest log CONTEST.TXT, older ones CONT0001.TXT ..,
                            its exports FD260627.LOG (Cabrillo) and FD260627.ADI (ADIF)
        DMM\                the meter's day logs, yyyymmdd.CSV, NOTIME.CSV
        POTA\               POTA/SOTA's ADIF logs A/H<yymmdd>.ADI, SPOTQ.TXT, the spot lists,
                            PARKS.CSV (your park list for the names, read only)
        FOX\                fox hunts' tracks, FOX0001.CSV ..
        TRACK\              the GPS track log, TRK0001.GPX or TRK0001.CSV ..
    THEMES\                 colour themes, NAME.THM (docs/THEMES.md)
    WINLINK\                Winlink mail: I0000001.WLM .. (inbox), O.. (outbox), S.. (sent),
                            private (docs/WINLINK.md)
    MORSE\                  the Morse trainer: TRAINER.SET, PROGRESS.BIN, SCORES.TXT,
                            your training files NAME.TXT (docs/MORSE.md)
    APPDATA\                the card apps' own files (kit_file.h, the SDK), a folder an app:
                            APPDATA\COUNTER\.. ; made by an app's first write
    XARA\                   XARA.BIN's card queue: XARA.TXT, SEND.BIN, SENT.BIN, RECV.BIN
```

FAT here has 8.3 names only (`src/fs/fat.c` reads and writes no long
names), so every folder and file name is at most 8 characters, a dot and
3, in capitals. Each folder the start makes is made with room for at
least 256 entries (`SDP_DIR_ENTRIES`; `\SHACKBOX` itself 64), up to 16
clusters (`fat_mkdir_n`): on a card formatted with 32 KB clusters that
is one cluster (1024 entries), with 4 KB clusters two, with 512-byte
clusters 16. A folder already there is used as it is; one copied from a
PC or made by an older version is often one cluster. A folder that is
full grows by one cluster when the next file goes in, up to 65536
entries (the most FAT allows). Only the root folder of a FAT16 card has
a fixed size.

## When the folders are made

So that setting up a card is only copying files, the radio makes every
folder it uses itself: at every start, once the card is open (`main.c`
`card_ready`, after the DSP's files are read and before the start
screen), each of these, where missing, in this order (a folder after
the one it is in):

- `\SHACKBOX` and each folder of the tree above but `APPDATA` and `XARA`;
- `\IC-705\APPS` (the apps, `docs/APPS.md`) and `\IC-705\SAT` (the
  satellites' `TLE.TXT`, `SATS.TXT`, `docs/SAT.md`);
- `\SHACKBOX\XARA`.

`\IC-705` itself is not made: a card without it is not ShackBox's
(`card_open`), and nothing is written to it.

The list is in one place, `src/fs/sd_paths.c` (`sdp_folders`,
`sdp_folder_path`). `tools/card_folders.txt` is the same list for the PC
tools (`src/tests/test_sd_layout.c` checks it line for line), and
`tools/shackbox_setup.py`'s `CARD_FOLDERS` is that file's list
(`tools/test_shackbox_setup.py` checks): shackbox-setup makes the same
folders on the card it lays out. `tools/ic705_update.py --card` sends
files over the cable, so the radio has made the folders already.

A card that has them all is only read: nothing is written, so a
write-protected card set up once works and a second start leaves the card
byte for byte as it was. Nothing on the card is renamed, moved or deleted
by this.

- **A file with a folder's name** (a file `\SHACKBOX\LOGS`, say) is left
  as it is: one W line (`card: \SHACKBOX\LOGS not made: a file has that
  name (left as it is); its files stay in \IC-705`), the folders in it are
  not made (their kinds keep their old places), and every other folder is
  made. The next start says it again until the file is moved.
- **The card full, write-protected, a card error or a time-out:** one W
  line (`card: \SHACKBOX\SSTV not made: card full; it and the folders
  after it stay in \IC-705`), and no further folder is tried, so a
  failing card costs one time-out, not one per folder (as the log's own
  writes do); the kinds without their folder keep using their old place,
  as before. A folder is made whole or not at all: its clusters are
  zeroed and linked before its entry is written, and given back if the
  card fills on the way, so a half-made folder is never left (a power cut
  at the wrong moment leaves at most lost clusters, which a disk check
  gets back). Nothing waits on it and the start goes on.

`src/tests/test_sd_layout.c` checks each of these on FAT16 and FAT32
card images: an empty card gets every folder; a second start writes
nothing; files in the way are left and logged; a full card, a failing
one, a timing-out one and a write-protected one; the card exactly as it
was when a folder did not fit; and 254 files in a new folder of 512-byte
clusters.

## Reading and writing

| Kind | New folder | Old place | Read | New files |
|---|---|---|---|---|
| world map | `\SHACKBOX\MAPS` | `\IC-705` | new, then old | none: the tools put it in `\IC-705` |
| start screen | `\SHACKBOX\SPLASH` | `\IC-705` | new, then old | none: you put it there |
| SSTV pictures | `\SHACKBOX\SSTV` | `\IC-705\SSTV` | both listed | new folder |
| recordings | `\SHACKBOX\RECORD` | `\IC-705\REC` | both listed | new folder |
| D-STAR pictures | `\SHACKBOX\PICTURE` | `\IC-705\PICTURE` | both listed | new folder |
| NAVTEX messages | `\SHACKBOX\NAVTEX` | `\IC-705\NAVTEX` | (only written) | new folder; a name either folder has is not used again |
| BBS mail | `\SHACKBOX\BBS` | `\IC-705\BBS` | both read | new folder; a message is rewritten where it is |
| ACARS messages | `\SHACKBOX\ACARS` | `\IC-705\ACARS` | (only written) | new folder: appended to ACARS.TXT; past 256 KB it becomes ACARS1.TXT (docs/ACARS.md) |
| POCSAG paging | `\SHACKBOX\POCSAG` | `\IC-705\POCSAG` | (only written) | new folder: appended to POCSAG.TXT; past 256 KB it becomes POCSAG1.TXT (docs/POCSAG.md) |
| AIS ship messages | `\SHACKBOX\AIS` | `\IC-705\AIS` | (only written) | new folder: appended to AIS.TXT; past 256 KB it becomes AIS1.TXT (docs/AIS.md) |
| Winlink mail | `\SHACKBOX\WINLINK` | `\IC-705\WINLINK` | both listed | new folder; a message is renamed (outbox to sent) where it is (docs/WINLINK.md) |
| the meter's logs | `\SHACKBOX\LOGS\DMM` | `\IC-705\DMM` | (only written) | new folder; a day's file already in the old one (the day of the update) gets a new one in the new folder |
| POTA/SOTA logs | `\SHACKBOX\LOGS\POTA` | `\IC-705\POTA` | new, then old (the day's logs, the spot lists) | new folder; a file already in the old one (today's log, `SPOTQ.TXT`) is added to where it is, so a day is never split |
| fox tracks | `\SHACKBOX\LOGS\FOX` | `\IC-705\FOX` | (only written) | new folder; numbers go on from the highest in either |
| GPS track log | `\SHACKBOX\LOGS\TRACK` | `\IC-705\TRACK` | the newest file's last bytes, once a start (a GPX file left open is closed) | new folder; numbers go on from the highest in either (docs/TRACK.md) |
| the scanner's heard log | `\SHACKBOX\LOGS` | `\IC-705` | (only written) | new folder: `SCANLOG.CSV` starts afresh there; the old `SCANLOG.CSV`, `SCANLOG1.CSV` stay in `\IC-705` for you |
| colour themes | `\SHACKBOX\THEMES` | `\IC-705` | both listed (a name in both once), new then old | new folder: written as `THEME.TMP`, then renamed `NAME.THM` (docs/THEMES.md) |
| the Morse trainer | `\SHACKBOX\MORSE` | `\IC-705\MORSE` | both listed (a name in both once), new then old | new folder: written as `MORSE.TMP`, then renamed (docs/MORSE.md) |
| the contest log | `\SHACKBOX\LOGS` | `\IC-705` | new, then old | the contest log is appended where it was found, else in the new folder; NEW renames it CONTnnnn.TXT there; exports written beside it (docs/CONTEST.md) |

- **Read:** a file is looked for in the new folder first, then in the old
  place. A list (SSTV's and RECORD's pages, PICTURE's viewer, the BBS's
  mail) shows both folders, the new one first; numbers go on from the
  highest in either, so no new name repeats an old one. A BBS message
  number in both folders (copied by hand) is read once, the new one's.
- **New files** go to the new folder when it is there; if it could not be
  made, to the old place, made if missing, exactly as before. The pages
  name the folder new files go to.
- **These are not moved or renamed.** Files already in `\IC-705` stay
  there and are still found; delete or copy them yourself if you want them
  in the new tree. A file deleted from a page is deleted where it is (a BBS
  message from both folders, so an old copy does not come back). Only the
  files in `CONFIG` are moved (next section).
- The folders are made once a start. A card put in after the start (or
  one whose folders failed) uses the old places until the next start.
- `tools/release.py` and `shackbox_setup.py` know the new folders' files
  as private, as the old ones (`RECORD`, `CONFIG` and `LOGS` the new names),
  and the moved files' `*.OLD` copies and `MOVING.TMP`.

## Moving the files: `\SHACKBOX\CONFIG`

The files you edit on a PC, which the radio also rewrites in place or
reads at start, are moved once, so there is one copy to edit and the
radio never writes one while you edit the other:

| Old | New | Written by the radio |
|---|---|---|
| `\IC-705\MEMORY.CSV` | `\SHACKBOX\CONFIG\MEMORY.CSV` | yes (MENU > RADIO > MEMORY) |
| `\IC-705\MPAD.CSV` | `\SHACKBOX\CONFIG\MPAD.CSV` | yes (MPAD) |
| `\IC-705\DTMF.CSV` | `\SHACKBOX\CONFIG\DTMF.CSV` | yes (MENU > TOOLS > DTMF) |
| `\IC-705\CALLLOG.BIN` | `\SHACKBOX\CONFIG\CALLLOG.BIN` | yes (the RX HISTORY) |
| `\IC-705\CHIRP.CSV` | `\SHACKBOX\CONFIG\CHIRP.CSV` | yes (MEMORY's CHIRP EXPORT) |
| `\IC-705\HOME.CSV` | `\SHACKBOX\CONFIG\HOME.CSV` | no |
| `\IC-705\RPT.CSV` | `\SHACKBOX\CONFIG\RPT.CSV` | no |
| `\IC-705\DMM.TXT` | `\SHACKBOX\CONFIG\DMM.TXT` | no |
| `\IC-705\SCANNER.CSV` | `\SHACKBOX\CONFIG\SCANNER.CSV` | no |
| `\IC-705\LAYOUT.JSN` | `\SHACKBOX\CONFIG\LAYOUT.JSN` | no |
| `\IC-705\REPEATER.CSV` | `\SHACKBOX\CONFIG\REPEATER.CSV` | no (the repeater directory's list: docs/RPTDIR.md) |
| `\IC-705\REFLECT.CSV` | `\SHACKBOX\CONFIG\REFLECT.CSV` | no (the hotspot's reflector host list: docs/HOTSPOT.md) |
| `\IC-705\STATIONS.CSV` | `\SHACKBOX\CONFIG\STATIONS.CSV` | no (where stations are: the hotspot map, HAMCLOCK.BIN) |
| `\IC-705\DVDIR.BIN` | `\SHACKBOX\CONFIG\DVDIR.BIN` | no (DV GW SETUP > LIST, the network directory: docs/HOTSPOT.md) |

At every start, right after the folders are made (`main.c` `card_ready`:
`sdp_start`, then `sdp_move`, `src/fs/sd_move.c`), each of these found in
`\IC-705` is copied into `CONFIG`, in this order:

1. written as `CONFIG\MOVING.TMP` (one a previous start left is deleted
   first); nothing reads that name;
2. read back from the card: its length and CRC-32 must be the old file's,
   else the move stops (`E_VERIFY`);
3. a file of the name already in `CONFIG` is deleted if it has the same
   bytes, else kept as `CONFIG\<name>.OLD` (one is there only after a cut
   between steps 4 and 5, or if you put a copy in `\IC-705` again: then
   yours is used, as it was before `\SHACKBOX`, and the radio's last copy
   is kept);
4. `MOVING.TMP` renamed to the file's name (one directory sector);
5. only then the old file renamed `\IC-705\<name>.OLD` (an older `.OLD`
   of that name deleted first), and an I line in the log says so.

The old file is renamed, not deleted and not left as it was: left under
its name, it would be a second, stale copy for you to edit on a PC and
see ignored; renamed, it is still there if anything went wrong, and no
page reads a `.OLD`. Delete the `.OLD` files when you are happy.

**Which copy is used** (`sdp_file_dir`, at start and at each read or
write): the one in `CONFIG` if it is there; else the one in `\IC-705` if
it is there (not moved: the card was full or failed, or the file is too
big for the heap); else, for a new file, `CONFIG` if it was made, else
`\IC-705`. So a power cut at any write of a move leaves one whole copy in
use, never neither:

- before step 4, `CONFIG` has no file of the name (or the old, kept one
  until step 3): the old file in `\IC-705` is used, whole;
- after step 4, `CONFIG`'s is used: it was read back and checked;
- the FAT writes themselves keep a file whole: a new file is not a file
  until its directory entry is written; a rename is one sector; a delete
  writes the entry before it gives the clusters back.

The next start finishes the move (the old file still in `\IC-705` is
copied again; the bytes are the same, so nothing is kept twice). A power
cut may leave clusters marked used that no file has; a disk check on a
PC gets them back. `src/tests/test_sd_layout.c` cuts the
power after every one of a move's writes, on FAT16 and FAT32, and checks
each file is whole where it is read from, none lost, and the next start
ends as an uncut one.

**A full card or a card error:** the move stops at the first failure (a
failing card costs one time-out, not one per file), with one W line in
the log (`card: \IC-705\MEMORY.CSV not moved: card full; it and the
files after it stay in \IC-705`); those files are read and written in
`\IC-705` as before, and the next start tries again. A file over 256 KB,
or with no room in the heap for it, stays where it is (a W line) and the
others go on. Nothing waits and the start goes on.

**Not moved:** a read-only card keeps everything where it is. The
scanner's heard log is not copied: `SCANLOG.CSV` starts afresh in
`\SHACKBOX\LOGS` and the old one stays in `\IC-705`. The pages say where
each file is (the RX HISTORY's FILE line, CHIRP's and SCANNER's panels,
HOME, DTMF, DV MEMORY).

### Kept where they are

These stay in `\IC-705`, read and written as before:

- `BOOT.BIN`, `APP.BIN`, `DSPPROG.BIN`, `FPGATEST.BIN` (Open705's FPGA,
  the default), `FPGA.BIN` (stock's, optional: the radio's flash has it) and
  Icom's `.dat` packages right in `\IC-705\` (stock's Firmware Update
  lists only those, not a folder below): the hook in the radio's
  flash loads `\IC-705\BOOT.BIN`, the stock updater and
  `tools/ic705_update.py`, `release.py`, `shackbox_setup.py` put them
  there;
- `\IC-705\APPS\` with the apps (`XARA.BIN` first): programs BOOT.BIN
  starts in place of `APP.BIN` when MENU > TOOLS > APPS asks for one,
  read only (`docs/APPS.md`); BOOT.BIN finds them there as it finds
  `APP.BIN`; the folder is made at start if missing (above);
- `SETTINGS.BIN`, `SETTINGS.BAK`, `SETBAK.BIN`; `EEPR705.BIN`,
  `EEPR706.BIN`, the dated `A`/`B<YYMMDD>.BIN`, `EEPROM.TXT`,
  `EECHECK.TXT` (`docs/card.md`, *The EEPROM backup*); `WIFI.TXT`;
- `LOG.TXT` and `LOG1.TXT` .. `LOG3.TXT`: `BOOT.BIN` writes the log too
  (what a crash left in RAM, before `APP.BIN` and `\SHACKBOX` exist), and
  the hook in the radio's flash loads that `BOOT.BIN` from `\IC-705`
  whatever version it is: a new `APP.BIN` writing `\SHACKBOX\LOGS` with an
  older `BOOT.BIN` still writing `\IC-705` would split the log between two
  places, the last thing wanted when something went wrong. It moves only
  with a `BOOT.BIN` that writes the same place, installed together;
- `IDS.BIN`, the DMR ID database, if an older card has it there: read in
  place a sector at a time (`fat_map`), and many megabytes: copying it at
  start is not something a start should wait for. One the radio makes
  (`docs/LOOKUPS.md`, from `CONFIG\USER.CSV`) goes to `\SHACKBOX\CONFIG`
  and is used first;
- `LANG.TXT` and its font `LANG.FNT` (`docs/LANGUAGES.md`): they go to `\SHACKBOX\LANG\` with the
  language packs, not to `CONFIG` first;
- `SAT\TLE.TXT` and `SATS.TXT` (`docs/SAT.md`): read only, and refreshed
  by you from the web; they go with the packs' phase.
- emergency mode's `EMNETS.CSV` and `EMBATT.CSV` and its net log `EMLOG.TXT`,
  `EMLOG.ADI` (`docs/EMERGENCY_MODE.md`): the page came after phase 2 and
  still keeps them in `\IC-705`; they go to `CONFIG` and `LOGS` with a
  migration of their own.

The console's `ls`, `put` and `rm` (and `tools/ic705_update.py`) still
work on `\IC-705` only.

## Pack manifests

A pack is a folder of something swappable: a language, fonts, icons, a
theme. Each carries `PACK.TXT`, read before anything in the folder is
used (`src/fs/pack.h`, `pack.c`):

```
# a comment
NAME=Wires look
VERSION=1.0
AUTHOR=N0CALL
LICENCE=CC-BY-4.0
KIND=icons
```

- One `KEY=VALUE` a line; `NAME`, `VERSION`, `AUTHOR`, `LICENCE` (or
  `LICENSE`) and `KIND` each exactly once; `KIND` one of `lang`, `fonts`,
  `icons`, `themes`. Keys in any case, spaces around keys and values
  dropped, CRLF or LF, a UTF-8 byte order mark skipped, blank and `#`
  lines skipped; other keys skipped (a later version may add some).
- Values: printable ASCII or whole UTF-8 characters (a name in Japanese is
  fine), no tabs; `NAME` and `AUTHOR` up to 31 bytes, `VERSION` 15,
  `LICENCE` 23. A line up to 128 bytes, the file up to 2048.
- Anything else (a key missing or twice, a value empty or too long, a
  control byte, broken UTF-8, binary junk, a cut-off file, the wrong
  `KIND`) and the pack is not used: the built-in default stays, with the
  reason for the log (`pack_error`). The parser never reads past the
  file, allocates nothing and is tested on cut-off files, random bytes and
  random changes to a good file (`src/tests/test_pack.c`).

The parser (`pack.c`) is used through one gate, `fs/pack_card.c`
(`pack_card_read`): it reads a folder's `PACK.TXT` into a small heap block,
checks it for the kind wanted, and leaves the built-in default in place on
anything wrong (no file, bad, oversize, wrong kind, no heap, a card error),
with the reason for the log. `app/card_packs.c` drives it at start for the
font and icon folders (below); a damaged pack never stops the start.

## Phase 2

- `\SHACKBOX\LANG\`: one text file a language (en, ja, fr ..), every UI
  string from it, none hard-coded;
- (done: `\SHACKBOX\FONTS\`, a UI font pack: `PACK.TXT` (`KIND=fonts`) +
  `UI.FNT` (the SBXFONT1 file, `tools/lang_font.py`). Its faces become the
  built-in text fonts' fallback, so the pack adds glyph coverage and the
  built-in Latin faces stay primary. Off with the UI-font setting byte, or
  when a translation's own font is already in use, which wins.
  `app/card_packs.c`, `src/tests/test_card_packs.c`);
- (part done: `\SHACKBOX\ICONS\<pack>\`, icon packs, one subfolder each with
  a `PACK.TXT` (`KIND=icons`). The valid packs are found, listed and logged
  at start (`card_packs_icons_found`, for a later SET row and the renderer);
  drawing a pack's icons is the next step, since the icons are drawn shapes
  in code today. Our own drawings: no Icom or Yaesu artwork);
- (done: `\SHACKBOX\THEMES\`, colour themes from SET > Display's
  editor or a PC, checked on load (docs/THEMES.md); themes of sizes and
  controls, not only colours, are still to come);
- (done: `\SHACKBOX\CONFIG\` and `\SHACKBOX\LOGS\`, above);
- the Wi-Fi page's file browser: list, download, edit and upload these
  files (the logs above all) without taking the card out;
- the console's `ls`/`put`/`rm` on any folder of the tree.

Each pack folder is checked with its `PACK.TXT` first; a bad or missing
pack falls back to the built-in default.
