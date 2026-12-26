# cloud/update-radio: the online update on the radio's side

Built by a cloud session on 2026-12-21/22 (Bruce's task of 2026-12-21:
"the radio-side planner using the merged signed-manifest library ...
check, download to a temp file, verify, rename into place, keep the old
APP.BIN for rollback. Never touch the radio's flash or EEPROM, only card
files. A host test for every failure path, including power loss at each
step"). **PC-tested only: nothing ran on a radio, no Wi-Fi traffic, no
real release key.** Not merged. Firmware edits were allowed for this task
only: a new module, its tests and tooling, a console command, sd_paths
entries. Not wired into start-up, menus or the Wi-Fi task; built only
with `make UPDATE=1` (see RAM below).

## 2026-12-24: built in, over Wi-Fi (branch online-update)

The laptop session of 2026-12-24 (Bruce: "lets fix the online upgrade")
did items 1 to 7 below. **PC-tested and ARM-built only; nothing ran on a
radio.**

- **In every build** (no `UPDATE=1` any more). RAM: the web server's
  connections (28.9 KB) and the update's own state moved to the unused
  RAM between the hand-over block and the log (`MID`, 0x209C0400, rtos/app.ld
  `.midbss`, cleared by start.S), and the heap's BOOT-gap part starts
  16 KB lower (0x20748000; `HEAP_LOW_BYTES` 288 KB, the heap's size the
  same; BOOT.BIN keeps ~12 KB to grow, boot_gap.py checks it). The build:
  34848 bytes free (32768 needed).
- **Wi-Fi transport** `app/upd_net.c`: `struct upd_io` over the module's
  TLS stream (tcp_stream.h), docs/UPDATE_MANIFEST.md "Where the radio
  looks". It runs in the `updnet` task (24 KB stack) while the remote
  task, which owns the card, waits and feeds the watchdog; nothing at
  interrupt time.
- **Start-up** `app/upd_run.c`: `upd_run_start()` in main.c's card_ready,
  right after `sdp_start()` and before the settings, logs and moves use
  the card: a cut update is mended (and the radio restarts) or a broken
  card reported. `upd_run_poll()` in card_poll runs the page's jobs.
- **The page** SET > Online Update (`app/upd_ui.c`, its words and keys
  from `app/upd_view.c`): the running version, release and channel;
  CHECK (manual only); the offer (version, release, files, size, newer /
  same / older / other channel / cannot update) and its signed notes line;
  DOWNLOAD with progress (files to temporary names, each checked); INSTALL
  (restarts); GO BACK (the kept version; restarts); a status line that
  always says why, and a hint (Transmit ON, Wi-Fi not joined, the battery
  low, a mended start). DOWNLOAD, INSTALL and GO BACK are refused while
  keyed, while Transmit is ON (SET > Function > Transmit) or on a low
  battery; CHECK writes nothing and is allowed.
- **Keys**: `app/update_keys.h` holds only Bruce's release public key
  (34cc2203...cf8007); `tools/test_update_keys.py` fails if it is not
  exactly that key or if the tests' TEST key is there.
- **Release number and channel**: `make UPD_SEQ=N UPD_CHANNEL=0|1`
  (0 release, 1 beta; default 0 and beta: any signed beta release is
  newer).
- **Release side**: `tools/site_update.py` lays a release zip out as
  `site/update/<channel>/` with an UNSIGNED `MANIFEST.TXT`
  (`shackbox-sign manifest`); docs/RELEASE_CHECKLIST.md "Online update"
  has Bruce's sign, verify and publish steps. The manifest gained an
  optional signed `notes` line (`shackbox-sign manifest --notes`).

Tests (2026-12-24, WSL): test_upd_net 193/0 (good, redirects, every
failure; 7 failed before a fix of its carry length), test_update 16008/0
with the new Wi-Fi cases (a good install; a manifest changed after
signing: refused before any file, nothing written; a file not matching its
SHA-256: reason 1; cut short and Wi-Fi lost mid-file: reason 3; each time
R1 kept, no leftovers, the card clean and the next start with nothing to
mend; the notes line; a download left at power-off seen at start),
test_upd_view 187/0, test_menu_nav 5529/0, test_update_keys 8/0 (3
failed on the old empty table), test_upd_start 3/0 (3 failed on the old
main.c), test_site_update 15/0, cargo test for update and shackbox-sign.

### Still needs a radio

- A CHECK, DOWNLOAD, INSTALL and GO BACK against a real signed manifest
  on shackbox.app (none is published yet), over the module's TLS.
- Wi-Fi switched off, and the battery pulled, in the middle of a
  download and of an install; the start after it.
- The page's layout and words on the screen (the Japanese ones too).
- Other card writers (log_card, the power task's settings save) are not
  paused while an update runs: only the remote task's card work is.
  Not seen to clash on the PC; watch for it on the radio.

### Must be seen on a radio before a release is signed

`BOOT.BIN` is card-only now, so it is not part of this. Use a dummy load
and Transmit OFF, and have a card reader and a full copy of the card ready.

1. **The remote task's free stack.** The start's work with the card runs
   there. The build computes at most 5752 of its 8192 bytes. Type
   `update status` on the console: its second line gives the fewest bytes of
   that stack ever free since power-on. Read it after (a) a start with
   nothing to do, (b) a start on trial, (c) a start after the one that mended
   a cut update (the mending start restarts the radio by itself, so its own
   figure is in LOG.TXT: "the remote task's stack: ... bytes never used").
   By the build's count 2440 are left, less the registers a task switch
   saves there. Under 2048 the count is wrong: do not sign.
2. **The whole cycle**: CHECK, DOWNLOAD, INSTALL, the restart, the new
   version confirmed after 60 s (`TRIAL.TXT` gone from the card), GO BACK.
3. **Three bad starts in a row** of a version on trial; the fourth start
   puts the old version back.
4. **A real power cut during the swap**: the next start mends the card and
   the page says so.
5. **The card out, or bad, at a start**: the time until the screen comes
   (reckoned: about 6 s, 11 s at worst; with a version on trial about 10 s,
   21 s at worst), the page says that the card could
   not be read, and the radio does not restart over and over. Also whether
   the second read works right after a real card error: the driver abandons
   the transfer, then waits 50 ms (`upd_card_pause`).
6. **POWER held during a DOWNLOAD and during an INSTALL**, Transmit OFF: the
   radio goes off (27.5 s at the very worst) and the next start is good. If
   the 15 s wait for the card runs out, the settings, the memories and the
   log are not saved, and a start on trial counts as a bad one.
7. **POWER with the card out, on trial**: with a version on trial, take the
   card out within 60 s of the start and hold POWER. The radio must go off,
   and must not start the loader. (The update's start count is taken back
   there with the tasks held: a FreeRTOS wait would stop the program.)

The format and the planner are `docs/UPDATE_MANIFEST.md` and
`crates/update` (cloud/online-update, merged). **No change to
crates/update or the ffi** was needed.

## What was built

| File | What |
|------|------|
| `firmware/src/app/update.h`, `update.c` | the driver: the planner's card actions through `fs/fat.c`, the transport and the radio's conditions from callbacks (`struct upd_io`), `upd_init / upd_check / upd_get / upd_install / upd_rollback / upd_recover / upd_status`, the C-side allow-list `upd_path_allowed` |
| `firmware/src/app/upd_sweep.c` | the lost-cluster sweep `upd_sweep` (below) |
| `firmware/src/app/update_cmd.c`, `.h` | console `update [status\|check\|get\|install\|rollback\|recover] [older] [channel]`, with a card transport: a release copied to `\SHACKBOX\UPDATE\IN` (its `MANIFEST.TXT`, each file under its card path, e.g. `IN\IC-705\APP.BIN`) stands in for the server. The work runs in an `upd` task (24 KB stack) while the remote task waits |
| `firmware/src/app/update_keys.h` | the trusted release public keys: **none** (`UPD_NKEYS 0`: the console refuses to start); the installed release number and channel (0, beta) until APP.BIN carries its own |
| `firmware/src/include/shackbox_update.h` | copy of the library's header (as the firmware keeps the others) |
| `firmware/src/fs/sd_paths.h` | `SDP_UPD_BUSY` (`\SHACKBOX\UPDBUSY.TXT`), `SDP_D_UPDATE`, `SDP_UPD_DL` (`DOWNLOAD.TXT`), `SDP_UPD_PENDING/INSTALL/PREV` (the planner's names, checked against its actions by the test), `SDP_D_UPD_IN`, `SDP_UPD_IN_MF`, `SDP_D_LANG` |
| `firmware/src/app/ui_cmd.c` | the `update` console entry, inside `#ifdef SBX_UPDATE` |
| `firmware/src/Makefile` | `UPDATE ?= 0`; `UPDATE=1` adds the three sources and `-DSBX_UPDATE` for ui_cmd.o (`make clean` when switching); `TESTS += update` |
| `firmware/src/tests/test_update.c` | the host test (below) |
| `firmware/tools/upd_testsign.py` | signs made-up manifests for the test with a TEST ONLY key (secret = SHA-256 of a public sentence; plain-Python Ed25519 from RFC 8032, checked against RFC 8032 TEST 1 and Python's `cryptography`). Never a release key |

### How it keeps the card safe at every write

- **Marker first, with no cluster.** `\SHACKBOX\UPDBUSY.TXT` is made
  empty (`fat_append` of nothing: one directory sector, no FAT write)
  before an update, rollback or recovery writes anything, and deleted
  when it ends. While it is there a cut may have left lost clusters.
- **`DOWNLOAD.TXT`** (the signed manifest) is written next: at the next
  start the temporary files it names are deleted.
- **Downloads** stream into an unnamed chain (`fat_stream_add`, whole
  clusters of the work buffer) and are named once, in one directory
  sector (`fat_stream_end`: big-app-put's way); the planner checks size
  and SHA-256 as the bytes arrive, a bad file is deleted with the rest.
- **Never missing.** fat.c's rename refuses an existing target, so a
  "move over" would leave a moment with no APP.BIN. Instead: a file is
  replaced only by `fat_stream_end` (one directory sector: old or new),
  and an *installed* file (not `.N??`, not `.P??`, not the update's own
  manifests) is **copied** to its kept name and stays. So APP.BIN,
  BOOT.BIN and DSPPROG.BIN are on the card, whole, at every write (the
  test checks this at every cut). Cost: every replaced file is written
  once more (copies), and the room check asks for 2 x new + old + 16
  clusters free before anything is written.
- **Recovery at the next start** (`upd_recover`): if UPDBUSY, DOWNLOAD
  or PENDING is there: the sweep, then the planner's recovery when
  PENDING is there (the old files back, the bookkeeping mended, restart),
  then DOWNLOAD's temporary files deleted, then the marker. A cut during
  recovery is mended by the next one. The old release wins whenever the
  swap's last write (PENDING -> INSTALLD) had not happened.
- **A card error in the session** (anything but full / no file / too
  big ...) or a chain not given back (`E_NOTFREED`) keeps the marker:
  the next start sweeps. `upd_check` and `upd_rollback` refuse
  (`UPD_E_RECOVER`) until it has.
- **The sweep** (`upd_sweep.c`): reads the volume itself (as fat_mount),
  makes the other FAT copies equal to the first (fat.c reads and writes
  the first first, so it is the newest), marks every cluster some other
  cluster points at and every directory entry's first cluster (the tree
  walked, read only, at most 16 folders deep), then gives back each chain
  nothing reaches, through `fat_stream_cancel()`, unless a cluster of it
  is also reached another way (left for a disk check). Anything that
  does not add up (an out-of-range cluster, a folder loop, a tree too
  deep, a folder over 4096 sectors) stops it before it frees anything.
  Memory: 2 bits a cluster + 1.5 KB (`upd_sweep_need()`), from the lent
  work buffer. Bad-cluster marks are never touched. It frees what fsck
  calls lost clusters, whoever left them (a cut fat_delete elsewhere
  too). **It must run when no other task is in the middle of a card
  write** (an unnamed stream of another task's would look lost).
- The FSInfo free count: the marker's deletion at the end (fat_delete)
  sets it to "unknown", as fat.c does after every write.
- **Allow-list in C too**: every action's path is checked again
  (`upd_path_allowed`): `IC-705/{APP,BOOT,DSPPROG,FPGATEST}.BIN`,
  `IC-705/WORLD.MAP`, `IC-705/APPS/*.BIN`, `SHACKBOX/MAPS/*.MAP`,
  `SHACKBOX/LANG/*.TXT|*.FNT` (and their `.N??`/`.P??`), and
  `SHACKBOX/UPDATE/*.TXT`, `SHACKBOX/UPDBUSY.TXT`; never `.DAT`,
  settings, EEPROM backups, WIFI.TXT, logs, IDS.BIN, FPGA.BIN.

## Tests that ran (2026-12-22, Linux x86_64)

`make test` in firmware/src (with `SBX_MODES_LIB` set so the library's
PC build is found): **all: 2541248 checks, 0 failed** (every C host test
and the Python checks, test_sd_paths, test_cmd_table, test_stack_depth,
test_tx_paths among them).
`tests/test_update.c`: **15744 checks, 0 failed**, about 90 s; on two
`mkfs.vfat` images (FAT16 8 MB and FAT32 34 MB, 512-byte clusters), with
the library's real planner, a card holding the user's own files
(SETTINGS.BIN, WIFI.TXT, LOG.TXT, EEPR705.BIN, a contest log: checked
byte for byte after every case) and made-up releases R1 (3 files), R2
and R3 (4 files: XARA.BIN is new in R2).

Every failure path and its check:

| Path | Result checked |
|------|----------------|
| names | the C temporary name equals the planner's Download path for every file; PREVIOUS, PENDING, INSTALLD equal its actions' paths; 12 allowed and 24 forbidden paths |
| clean update R1 -> R2 | installed, one restart, INSTALLD = R2, PREVIOUS = R1, `.PBI` = R1's files, no temporary or bookkeeping file, fsck clean, next start does nothing |
| rollback after it | R1 back, XARA.BIN removed, no `.PBI`, PREVIOUS gone, fsck clean; a second rollback refused (-8) |
| second update after the rollback; third (R2 -> R3) on top; its rollback (to R2) | each as above |
| bad signature, text changed, wrong key | -22, nothing offered, **0 card writes** |
| below min-seq | verdict 4, install -3; 0 writes |
| other channel | verdict 3, install without consent -5; 0 writes |
| older, same | verdict 2 / 1, install without consent -4; 0 writes |
| low battery, transmitting at the touch | -6 / -7; 0 writes |
| transport fails to fetch | `UPD_E_FETCH`; 0 writes |
| bad hash (middle, first byte), short by one, one byte long, connection cut (middle, at 0), transmitting mid-file, card filled by another writer as the file opens - **each for each of the 4 files** | `UPD_E_FAILED` with the planner's reason (1, 3, 2, 3, 5; full: "cut" with `upd_card_error() == E_FULL`), installed files and INSTALLD as before, no temporary file, marker and DOWNLOAD gone, free clusters as before (but for the IC-705\APPS folder XARA's download made), fsck clean |
| too little room before anything | `UPD_E_FULL`, **0 writes**, image byte-identical |
| retry after a failure | installs |
| get, then install later; get, then a restart | installed / temporary files deleted at the start, R1 kept |
| an unfinished update on the card | check and rollback refused (`UPD_E_RECOVER`); a start mends it |
| console (card transport) | `update check`, `install` (restart message), `rollback`, `status`, a wrong word (usage); each operation in the task |
| sweep | clean card: 0 freed, 0 mended, image byte-identical; a never-named 20-cluster chain + a 6-cluster chain left by a cut delete + a differing FAT sector: 26 freed, 1 mended, fsck clean, free count back to before; too little memory: refused, unchanged; a lost chain running into a file's chain: left, the file whole; 17 folders deep: refused (E_CHAIN), image unchanged |

**Power cuts** (the card's writes from the cut on never happen; then the
radio starts again with nothing in RAM: `upd_recover` until it has
nothing to do). At each cut: APP.BIN, BOOT.BIN, DSPPROG.BIN present and
whole (old or new); after the start: exactly the old set or the new set,
INSTALLD.TXT saying which, no temporary/PENDING/DOWNLOAD/marker file,
user files intact, **fsck.fat -n clean** (no lost or doubly used
clusters, FATs equal).

| Cut at every write of | FAT16 | FAT32 |
|---|---|---|
| an update (download + swap) | 101 writes: old 97, new 5 | 128 writes: old 122, new 7 |
| a card write error (that write only, in session) at every write, then a start | old 83, new 19 | old 89, new 40 |
| a rollback (R2 -> R1) | 42 writes: old 41, new 2 | 60 writes: old 58, new 3 |
| the recovery itself, at each of its writes, after 20 / 22 of the update's cut points | 364 starts | 554 starts |

All ended in one whole release and a clean fsck. (The counts add a run
the power outlasts, hence one more than the writes.)

Mutants tried (each restored after): installed files renamed instead of
copied: 6 checks failed; sweep a no-op: 848 failed; marker deleted after
a card error: 6 failed.

### ARM build (not the pinned toolchain)

This container had no pinned ARM toolchain; Ubuntu's `gcc-arm-none-eabi`
13.2 was installed. With it **master itself** stops at `stack_depth`
(LVGL's `refr_obj` recursion, "gui ... recursion, no bound"), so no
APP.BIN was made either way; the steps before it ran:

- default build (`UPDATE=0`): RAM 51964 bytes free, the same as master.
- `UPDATE=1`: links, no warnings from the new files; RAM **11660 bytes
  free, under the 32768 floor** (`ram_margin` stops it): the update costs
  ~40 KB (library code ~34 KB at its opt level, the planner's 5.5 KB of
  `.data`, our C). With `RAM_MARGIN=0` to go on: `stack_depth: upd
  (app/update_cmd.c): task upd_task at most 17772 bytes of 24576`.
  Through the remote task it would have been ~20 KB of its 8 KB:
  the reason for the task.
- `cargo build --release -p shackbox-ffi` (PC) and
  `--target armv7a-none-eabihf`: built; `cargo test -p update --release`:
  47 passed. **No Rust changed**, so the workspace tests and clippy were
  not rerun.

## For the laptop (wiring, in order)

1. **RAM**: make ~40 KB room (or lend the library's planner state from
   the heap, a library change) before `UPDATE=1` can build.
2. **Start-up recovery**: once the card is mounted and `sdp_start` made
   `\SHACKBOX`, before anything else writes the card (before
   `log_card`'s first write, settings saves, eebackup), call
   `upd_init(...)` then `upd_recover()` **from a task with >= 20 KB of
   stack** (as `update_cmd.c`'s `upd` task; the remote task has 8 KB),
   with a work buffer from the heap (12 KB + max(64 KB, `upd_sweep_need()`);
   a card of over ~1.2M clusters needs more than the console's 320 KB cap:
   then the sweep refuses and says to run a disk check). On 1: say "an
   update was cut off; the card is mended" and restart (`io.restart`).
   Free the buffer after.
3. **One card user at a time**: nothing else may write the card while an
   update, rollback or recovery runs (log_card, power task's
   settings_save, BBS ...). Today the remote task owns the card but other
   tasks write it too; a card lock or a pause is needed. Also refuse
   keying while UPDBUSY is there (the planner only checks at the start
   and during downloads).
4. **Wi-Fi transport**: `struct upd_io` over the NWP's HTTPS
   (fetch the manifest, open file N by its card path, read pieces),
   shared with Winlink/POTA/HamClock; where the manifest and files live on
   shackbox.app is Bruce's call (nothing published).
5. **Keys and release number**: the real public key(s) in
   `update_keys.h` (Bruce, offline); each APP.BIN's own release number
   and channel instead of `UPD_INSTALLED_SEQ`/`UPD_CHANNEL`.
6. **The SET page**: check (and the daily switch: `sbx_upd_set_auto`,
   `sbx_upd_check_due`, not used by this module yet), the offer with its
   verdict and the older/other-channel consents, INSTALL, progress
   (`sbx_upd_progress`), why it stopped (`upd_reason`, `upd_card_error`),
   ROLLBACK, the "card mended" note, the BROKEN screen (copy the card;
   hold POWER for stock).
7. **Battery and transmit inputs**: the console uses `radio_vd_mv >=
   BATT_CLEAR_MV` and `radio_tx.on`; decide the real threshold (on DC the
   VD reading is the supply).
8. `ic705_update.py` cannot `put` into `\SHACKBOX\UPDATE\IN`: copy a
   release there with a card reader to try the console on the radio.
9. On the radio: a full `update install` and `rollback` from IN, a battery
   pull in the middle of each, BOOT.BIN replaced (whether the hook is
   happy with a new BOOT.BIN is still unchecked), the sweep's time on a
   big card (it reads the whole FAT twice), the `upd` task's real stack.

## Not done

- Anything on a radio; the HTTPS transport; the SET page; start-up
  wiring; the release key.
- fat.c itself was not changed (not allowed here). Two wishes for it: an
  atomic "rename over" (one directory sector) would spare the copies;
  a stream's chain is lost clusters until named, which is why the sweep
  exists.
- The planner reports a full card during a download as "cut" (reason 3);
  `upd_card_error()` gives `E_FULL`. A planner reason for card errors in
  downloads would be a small library change.
- Concurrency with other card writers (item 3) is untested: the host
  test has one task.
