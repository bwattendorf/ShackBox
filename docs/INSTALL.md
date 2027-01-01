# Installing ShackBox on your IC-705

A step-by-step guide for putting ShackBox on an Icom IC-705 from a release
zip. You do not need to be a programmer. Read it all once before you start.

> **Beta, and not affiliated with Icom.** ShackBox is an independent,
> free, hobby project (a fork of va3bpf's Open705). It is not made,
> supported or endorsed by Icom. You install it at your own risk.
>
> **What has and has not been tried.** The way the boot hook is installed
> (step 3) is Open705's, and Open705 has installed it on real radios with
> `705E140.dat`. The `shackbox-setup` tool in this release makes the same
> files as Open705's build (checked byte for byte on a computer). A card made
> by the web site's card maker started ShackBox on one IC-705 on 2026-12-27
> (a radio that had run ShackBox before). **A card made by the
> `shackbox-setup` program itself has not yet been tried on a radio.**
> Version 1.41 (`705E141.dat`, what Icom offers now) is **untested**:
> `shackbox-setup --untested` builds the card from it (checked on a
> computer), but it has not yet been installed on a radio with ShackBox.
> Nothing has been tried on a Japanese radio: `shackbox-setup --untested`
> also builds the card from `705J140.dat` (version 1.40), but that has
> never been installed on a radio. See
> [What is tested](#what-is-tested-and-what-is-not) and
> [Release blockers](#release-blockers) at the end.
>
> **Transmit starts OFF.** Transmit is OFF until you turn it on, on the
> radio; after that it stays as you left it. When you turn it on the radio can send its full 10 W: Max TX Power is 100 % after a
> fresh install, and power by band is not yet calibrated. See [step 9, Safety](#9-safety-and-the-rules) before you turn it on.

![The ShackBox start screen](images/start-screen.png)

## Contents

- [What you need](#what-you-need)
- [What changes on your radio](#what-changes-on-your-radio)
- [0. Back up first](#0-back-up-first)
- [1. Download and unzip](#1-download-and-unzip)
- [2. Make the card with shackbox-setup](#2-make-the-card-with-shackbox-setup)
- [3. Install the boot hook](#3-install-the-boot-hook)
- [4. First start](#4-first-start)
- [5. Set up](#5-set-up)
- [6. Updating later](#6-updating-later)
- [7. Going back to stock completely](#7-going-back-to-stock-completely)
- [8. Troubleshooting](#8-troubleshooting)
  - [Recovering from a crash or hang](#recovering-from-a-crash-or-hang)
- [9. Safety and the rules](#9-safety-and-the-rules)
  - [Turning transmit on (at your own risk)](#turning-transmit-on-at-your-own-risk)
- [Known issues](#known-issues)
- [What is tested and what is not](#what-is-tested-and-what-is-not)
- [Release blockers](#release-blockers)
- [Doing it by hand](#doing-it-by-hand)
- [Licences](#licences)

## What you need

- **An Icom IC-705**, with a full battery or a steady DC supply.
- **A microSD card of 32 GB or less, formatted FAT32.** The IC-705 takes
  microSD and microSDHC cards up to 32 GB. Cards bigger than 32 GB usually
  come formatted exFAT, which the radio cannot boot from. The simplest way
  to get the right format is to format the card in the radio itself while
  it runs Icom's firmware: MENU > SET > SD Card > Format (this erases the
  card).
- **A computer** (Windows, macOS or Linux) with **Python 3.8 or newer**.
  Windows: install it from python.org and tick "Add python.exe to PATH".
  macOS: from python.org, or `python3` from the Xcode command line tools.
  Linux: it is usually there already (`python3 --version`).
- **Icom's official IC-705 firmware**, downloaded from Icom's website (the
  IC-705 firmware update page). Inside the download is the package file:
  **`705E141.dat`** (version 1.41, export radios, what Icom offers now) or
  **`705E140.dat`** (version 1.40). Check that your radio runs that
  version: MENU > SET > Others > Information > Version. 1.40 is the
  version ShackBox has been installed with; 1.41 works on one
  European radio (a tester's report, December 2026) and is still accepted only
  as **untested**, with `--untested` (step 2). This
  release contains **no Icom code**: the two files on the card that come
  from Icom's firmware are made on your own computer from your own copy.
- **A way to get files onto the card**: a card reader for your computer
  (or the radio's USB cable, see step 6, once ShackBox runs).

## What changes on your radio

Only one thing: a small **boot hook** is added to the radio's bootstrap
(its first-stage loader), using the radio's own firmware update menu.
After that:

| At power-on | Starts |
|---|---|
| short press of POWER, card with ShackBox in the slot | **ShackBox** |
| POWER held down at switch-on (about half a second) | **Icom's stock firmware** (if USB or DC was in when you switched off: take the cable out first, wait 5 seconds) |
| no card, or a card without ShackBox | **Icom's stock firmware** |

Icom's firmware stays on the radio as it is. ShackBox runs from the card
and keeps its settings on the card. It never writes the radio's flash
memory or its EEPROMs (the chips holding your radio's calibration).

The one risky moment is installing the hook (step 3): if the power fails
while the radio writes it, the radio may not start at all, and only a
flash programmer on the opened radio, with a backup, can bring it back.
That is why the backup comes first, and why you use a full battery or a
steady supply.

## 0. Back up first

Do this before anything else. `docs/BACKUP.md` covers backing up and
restoring in full.

1. **Save your stock settings** the stock way: put a card in the radio,
   MENU > SET > SD Card > Save Setting. Copy the saved file to your
   computer.
2. **A full backup of the radio's chips** (main flash, EEPROMs). Open705's
   guide explains why and how: the
   [ic705-backup-firmware](https://github.com/Curium-3391/ic705-backup-firmware)
   tool reads all the chips to the card and writes nothing. **At the time
   of writing it supports only the Japanese package (`705J140.dat`)**; for
   export radios (`705E140.dat`) it needs a port. So for most radios a full
   backup before the install is not yet possible without opening the radio
   and using a flash programmer. Decide whether you accept that.
3. **The EEPROM backup** (your radio's calibration): ShackBox copies both
   EEPROMs to the card by itself at its first start (`\IC-705\EEPR705.BIN`
   and `EEPR706.BIN`; it reads each twice and keeps them only if both reads
   agree, and never overwrites them). Copy them off the card after the
   first start (step 4). `tools/eeprom_backup.py` reads them again over
   USB as a second copy. Both were checked on a real radio and gave the
   same bytes.

Keep backups off the card, in two places, and do not publish them: they
hold your radio's calibration and network settings.

## 1. Download and unzip

1. Download `ShackBox-<version>.zip` from the ShackBox releases page,
   <https://github.com/bwattendorf/ShackBox/releases> (the Downloads
   section of <https://shackbox.app/#get> links it).
2. Check the download: the Downloads section gives its SHA-256. On
   Windows, `certutil -hashfile ShackBox-<version>.zip SHA256` in a command
   prompt, or `Get-FileHash ShackBox-<version>.zip -Algorithm SHA256` in
   PowerShell; on macOS `shasum -a 256 ShackBox-<version>.zip`; on Linux
   `sha256sum ShackBox-<version>.zip`. If it differs, download it again.
3. Unzip it into a folder of its own (for example `Downloads\ShackBox`).
   Inside you find `shackbox-setup.py`, the Windows launchers
   `ShackBox-Setup.bat`, `ShackBox-Update.bat` and
   `ShackBox-EEPROM-Backup.bat` with `README-WINDOWS.txt`, `INSTALL.md`
   (this guide), an `IC-705` folder and a `tools` folder.
   `SHA256SUMS.txt` lists a checksum for every file; the setup tool checks
   the card files against it for you.
4. You need **Python 3.8 or newer**: on Windows from
   <https://www.python.org/downloads/> (tick "Add python.exe to PATH" in its
   installer); macOS and Linux usually have `python3`.
   The update tool and the EEPROM backup also need the Python package
   **pyserial** when they use the **USB cable** (not over Wi-Fi, and
   `shackbox-setup` never does). Install it once, from a command prompt:
   `python -m pip install pyserial`; on Windows, if you start Python with
   `py`, `py -3 -m pip install --user pyserial`; on Debian, Ubuntu and
   Raspberry Pi OS `sudo apt install python3-serial`. Without it the tools
   say so, with the command for your computer.
5. Put Icom's `705E141.dat` or `705E140.dat` somewhere you can find it
   (the same folder is fine). The examples below say `705E140.dat`: use
   your file's name.

## 2. Make the card with shackbox-setup

Put the microSD card in your computer's card reader. Then:

- **Windows:** double-click `ShackBox-Setup.bat`. A window opens and asks
  for the package and the card; it stays open at the end so you can read
  what happened. If Python is missing, it says where to get it and stops.
  It needs no admin rights, downloads nothing and starts nothing but the
  setup tool. Or, in a command prompt in that folder:
  `ShackBox-Setup.bat --package 705E140.dat --card E:\` (the same as
  `py -3 shackbox-setup.py --package 705E140.dat --card E:\`; use your
  card's drive letter).
- **macOS:** in Terminal, in that folder:
  `python3 shackbox-setup.py --package 705E140.dat --card "/Volumes/NO NAME"`
- **Linux:**
  `python3 shackbox-setup.py --package 705E140.dat --card /media/$USER/CARD`
- **With file pickers instead of typing:** add `--gui`.
- **To see what it would do, without writing anything:** add `--dry-run`.
- **With version 1.41 (`705E141.dat`):** add `--untested`, for example
  `py -3 shackbox-setup.py --package 705E141.dat --card E:\ --untested`.
  Without it the tool stops and says why: 1.41 has been checked on a
  computer (its bootstrap, FPGA bitstream and DSP part are the same as
  1.40's, only Icom's main program differs, and its `705SDB40.dat` passes
  every check), but it has not yet been installed on a radio with
  ShackBox. Use it only if you accept that and have a full backup (step 0).
  The hook package keeps its name, `705SDB40.dat`. (`--japanese-untested`,
  the old name, still works.)

What it does (it prints each step):

1. **Checks your package**: that it is an Icom IC-705 package, that its
   own checksums are right (a damaged download is refused), and that it is
   a version ShackBox knows (`705E140.dat`; `705E141.dat` and
   `705J140.dat` only with `--untested`). Any other version is refused
   with a message, because a hook made for the wrong version could stop
   the radio from starting.
2. **Makes the hook package `705SDB40.dat`** from your package with
   Open705's tool, then checks it again on its own: it must differ from
   your package only in the four places the hook changes. This takes a
   minute or two. (It no longer makes `FPGA.BIN`: see below.)
3. **Checks the card**: FAT32, not bigger than 32 GB (a warning), and not
   your computer's own disk.
4. **Writes the card**, asking first if it would replace a different file
   already there. It never touches other files on the card, and never
   writes, replaces or deletes your own ones (EEPROM backups, settings,
   `WIFI.TXT`, logs, recordings). It reads every file back to check it.

The card then holds:

```
\IC-705\BOOT.BIN                    ShackBox's boot stage        (from the release)
\IC-705\APP.BIN                     ShackBox                     (from the release)
\IC-705\DSPPROG.BIN                 ShackBox's DSP program       (from the release)
\IC-705\WORLD.MAP                   the world map                (from the release)
\IC-705\FPGATEST.BIN                the FPGA the radio loads     (from the release; fixed5, MIT)
\IC-705\FPGA\VA3BPF.BIN             VA3BPF's original FPGA       (from the release; a spare for tests)
\IC-705\JS8JSC.BIN                  the JS8 app's word list      (if the release has it; JS8 works without)
\IC-705\SHA256SUMS.txt              checksums of the files above
\IC-705\705SDB40.dat                the hook package             (Icom's + our hook; do not share)
\IC-705\705E140.dat                 your own package, to go back to stock
```

`705SDB40.dat` contains Icom's code: it is for your radio only. Do not
pass it on, and do not use one someone else made.

**The FPGA.** No `FPGA.BIN` is made any more: stock's FPGA is in the
radio's own flash, and the radio loads it from there when it needs it. The
card gets `\IC-705\FPGATEST.BIN` instead, and ShackBox starts on it by
default. It is ShackBox's "fixed5" build of VA3BPF's Open705 FPGA design
(MIT), 334,962 bytes, SHA-256
`30cca942ffe9130e79aa16b7bde6c0697637442d9c1a2e61fe381c67b72e20ec`, which
the setup tool checks. VA3BPF wrote the design. ShackBox changed two files:
`rtl/sport_in.sv` now pairs each transmit I sample with the same frame's
Q, and `rtl/tx.sv` re-phases and clears its CIC filters only while
unkeyed. VA3BPF's original leaves the opposite sideband only 14 to 34 dB
down on SSB and the data modes. With the fix it is -110.1 dB in
simulation (-14.0 dB before), and about 53 to 60 dB down
on the bench (single readings to 39 dB, which we think were the measuring gear), all
measured on earlier builds. Its transmit had not been measured when update 8 came out: its transmit source is fixed4's, but it is a new build, so test into a dummy load first. Its source is on branch `fpga-fixed5` of the
ShackBox repository.

Stock's FPGA is one touch away at SET > Function > FPGA: Stock, and runs
by itself, with a note on screen and in the log, if `FPGATEST.BIN` is
missing or does not start. A Stock choice already saved in your settings
stays Stock, and a `FPGA.BIN` an older release made stays on the card
untouched (it is Icom's: do not pass it on). **Transmit works
on this release's own file** as on stock's. On any other `FPGATEST.BIN` it
is refused unless you allow it (step 9). The web installer on shackbox.app
lays out the same files from the same package.

**VA3BPF's original, for comparison.** The card also gets
`\IC-705\FPGA\VA3BPF.BIN`: VA3BPF's original Open705 FPGA, unchanged (MIT;
the `FPGATEST.BIN` of Open705 v0.3.0, 332,684 bytes, SHA-256
`64aeef0a5acb592c26932a5cd38c5859d08ac113ad4afdc9a50e7f5200005f65`, which
the setup tool checks). The radio never loads it from there: it only ever
loads `\IC-705\FPGATEST.BIN`. To test VA3BPF's, put it in as
`FPGATEST.BIN` and restart:

- over USB, from the release folder:
  `python3 tools/ic705_update.py IC-705/FPGA/VA3BPF.BIN=FPGATEST.BIN --restart`
- or with a card reader: copy `\IC-705\FPGA\VA3BPF.BIN` to
  `\IC-705\FPGATEST.BIN` (replace it), then put the card back.

To go back to fixed5, do the same with the release's own
`IC-705/FPGATEST.BIN`
(`python3 tools/ic705_update.py IC-705/FPGATEST.BIN --restart`, or copy it
back with the card reader). Running the setup tool again also puts fixed5
back (it asks before it replaces a file).

Optional: `--splash MYPIC.BMP` puts your own 480 x 272 BMP on the card as
the start screen picture.

Eject the card safely before you take it out.

## 3. Install the boot hook

This is Open705's procedure, unchanged.

1. **Power:** a full battery or a steady DC supply. Do not touch the radio,
   its power or the card while it updates.
2. Put the card in the radio and switch it on normally (Icom's firmware).
3. **MENU > SET > SD Card > Firmware Update**, choose **`705SDB40.dat`**,
   and confirm. The radio writes the package and restarts into Icom's
   stock firmware. It looks exactly as before; that is expected.
4. **Now power down fully** (step 4). The restart after the update does
   not start ShackBox: the hook starts the card only after a switch-on
   with POWER.

## 4. First start

### Power down fully, then power up into ShackBox

Do this after installing the hook, after every update by card reader or
`shackbox-setup`, and whenever a tap of POWER starts Icom's firmware.

1. **Switch the radio off.**
2. **Unplug the USB cable and the DC supply.** Icom's firmware never fully
   switches off while either is plugged in, and then the next switch-on
   does not go through the hook.
3. **Tap POWER** (a short press; do not hold it). ShackBox starts: its
   start screen, then the ShackBox radio.
4. **If Icom's firmware starts instead, do a cold start:** switch off, take
   the battery off for about 30 seconds (USB and DC still unplugged), put
   it back, and tap POWER again.
5. **Plug the USB cable in only after ShackBox is running.** With USB
   plugged into a radio that is switched off, the next tap of POWER can
   start Icom's firmware instead (see [Known issues](#known-issues)).

**Holding POWER for about half a second at switch-on starts Icom's
firmware instead.** That is your way back; Icom's firmware is never
removed. If you switched ShackBox off with the USB cable or the DC supply
in, take the cable out and wait 5 seconds first: with a cable in, holding
POWER starts ShackBox again (see [Known issues](#known-issues)). The
normal hook shows nothing on the POWER LED; the diagnostic hook (step 8)
blinks why it did not start the card.

### The first time

1. Power down fully and tap POWER, as above. ShackBox starts.
2. **Check your way back once:** switch off, then switch on holding POWER
   for about half a second: Icom's firmware starts. Then power down fully
   and tap POWER again to return to ShackBox.
3. **Transmit is OFF** (SET > Function > Transmit); Max TX Power is
   100 % (full power). Leave Transmit OFF until you have read step 9.
4. **Copy your EEPROM backup off the card** (step 0, point 3):
   `\IC-705\EEPR705.BIN` and `EEPR706.BIN`, made at this first start.
   Optional second copy over USB (pyserial installed, step 1), with
   ShackBox running and the USB cable in: `python3 tools/eeprom_backup.py --serial COM5` (Windows, or
   `ShackBox-EEPROM-Backup.bat --serial COM5`; your COM port) or `--serial /dev/ttyACM0` (Linux), or over Wi-Fi once set up,
   `python3 tools/eeprom_backup.py --tcp ic705.local --password PW` (PW: your `CONSOLE_PASSWORD`).

![SET, the last tile of the ShackBox MENU](images/menu-folders.png)

## 5. Set up

All on the radio: MENU, then SET (MENU's last tile).

- **Time offset:** SET > Time Set. Set your UTC offset (quarter-hour
  steps), and the date and time if there is no GPS fix. Daylight saving is
  not automatic yet: change the offset by hand when the clocks change.

  ![SET > Time Set](images/time-set.png)

- **Callsign:** SET > My Station (callsign and grid locator, used by FT8,
  APRS, the BBS and the CLOCK page), and SET > DV My Station for the
  digital-voice identity (callsign, D-STAR note, DMR, NXDN and P25 IDs).
  Use your own callsign; examples here use N0CALL.
- **Wi-Fi:** SET > WLAN Set on the radio, or edit `\IC-705\WIFI.TXT` on
  the card with a text editor:

  ```
  WLAN=ON
  SSID=MyHomeNetwork
  PASSWORD=my-wifi-password
  NAME=IC705
  CONSOLE_PASSWORD=pick-one
  ```

  **`CONSOLE_PASSWORD` is required.** Without it the radio's web page
  only says it is closed, and the network console (port 7050) and the
  update tool over Wi-Fi are refused. Why: anyone on the same network (an
  RV park's or a hotel's Wi-Fi, say) could otherwise see the radio's
  screen, hear its audio and drive it. Pick a password of your own, not
  the Wi-Fi one.

  The radio is then found as `ic705.local`, and a browser at
  `http://ic705.local/` asks for the console password, then shows the
  radio's front panel, screen, receive audio and console. The passwords
  are stored in plain text on the card: never share `WIFI.TXT` or paste
  it into a bug report.

## 6. Updating later

New ShackBox versions only change files on the card; the hook stays.
Copy the card's `\IC-705` and `\SHACKBOX` folders to
your computer first.

- **With a card reader:** switch the radio off and take the card out. Run
  the new release's `shackbox-setup` again with the same package and card
  (it replaces the changed files, asking first, and leaves the rest), or
  copy `BOOT.BIN`, `APP.BIN`, `DSPPROG.BIN`, `WORLD.MAP` and
  `FPGATEST.BIN` from the new release's `IC-705` folder to `\IC-705\` on
  the card. Put the card back,
  then [power down fully and tap POWER](#power-down-fully-then-power-up-into-shackbox).
- **Over USB, card in the radio** (needs pyserial, see
  [step 1](#1-download-and-unzip)), with ShackBox running
  and the USB cable in (on Windows, `ShackBox-Update.bat` takes the same
  options as `python3 tools/ic705_update.py`):
  `python3 tools/ic705_update.py IC-705/BOOT.BIN IC-705/APP.BIN IC-705/DSPPROG.BIN --restart`
  The tool sends the files, then restarts ShackBox with them.
- **Over Wi-Fi:**
  `python3 tools/ic705_update.py --host ic705.local IC-705/BOOT.BIN IC-705/APP.BIN IC-705/DSPPROG.BIN --restart`
  (add `--password` followed by your `CONSOLE_PASSWORD`, or set the
  `IC705_CONSOLE_PASSWORD` environment variable). Over USB no password is
  needed.

After a USB or Wi-Fi update the radio restarts by itself. If it then
shows Icom's firmware, or nothing,
[power down fully and tap POWER](#power-down-fully-then-power-up-into-shackbox).

The tool checks every file (name, header, checksum, size) before it sends
any, so a refusal leaves the card as it was. A file reaches the card only
if its checksum is right, and `BOOT.BIN` and `APP.BIN` only with a valid
header. A `BOOT.BIN` or `APP.BIN` from before 2026-12-17 takes at most
1.5 MB over USB or Wi-Fi, so the first update to a bigger build goes by
card reader.

## 7. Going back to stock completely

- **For one session:** switch on holding POWER, or take the card out.
- **To remove the hook:** with Icom's firmware running, MENU > SET > SD
  Card > Firmware Update, and choose **`705E141.dat`** or
  **`705E140.dat`** (your own copy,
  which `shackbox-setup` put in `\IC-705\`), or any newer official
  package from Icom. It writes the stock bootstrap back and the hook is
  gone. Your radio's calibration and stock settings were never changed.

## 8. Troubleshooting

| What you see | What to do |
|---|---|
| SET > SD Card > Firmware Update shows no file | The `.dat` files must be right in `\IC-705\`, not in a folder below it (older setups and the site put them in `\IC-705\Firmware\`): move `705SDB40.dat` and `705E140.dat` up into `\IC-705\`, or make the card again. The card must be FAT32, best formatted in the radio first. |
| A short press starts the stock firmware, though the card is in | Stock ran last and was switched off with DC or USB plugged in, the USB cable was plugged in while the radio was off (plug it in after switching on), or the radio restarted by itself (after an update, say). [Power down fully and tap POWER](#power-down-fully-then-power-up-into-shackbox); if stock still starts, the cold start there (battery off for about 30 seconds). |
| Still only stock after a cold start | Check the card: `\IC-705\BOOT.BIN` at the top level of a FAT32 card (run `shackbox-setup` again; it checks the card and re-reads every file). Then try the **diagnostic hook** (below). || `shackbox-setup` says the card is exFAT or NTFS | Format it FAT32, best in the radio: MENU > SET > SD Card > Format (stock firmware). Cards over 32 GB: use a 32 GB or smaller card. |
| `shackbox-setup` refuses the package | Use `705E140.dat` or `705E141.dat` straight from Icom's download (not changed). For `705E141.dat` (1.41) add `--untested`: it is accepted as untested, not yet installed on a radio with ShackBox. A damaged download: download it again. Another version: wait for a ShackBox release that lists it. |
| "read back differs" or card errors | The card may be failing or was pulled out. Format it, or use another card. |
| ShackBox crashes or hangs | It goes back to its boot stage by itself and shows why on the screen. Switch on holding POWER for stock. See [Recovering from a crash or hang](#recovering-from-a-crash-or-hang), and report it (below). |
| ShackBox does not switch off | Hold POWER for 1 s; if that fails, take the battery off. |
| Settings look wrong | ShackBox keeps its own settings on the card (`\IC-705\SETTINGS.BIN`); the stock settings are untouched. |
| The radio does not start at all, with or without card or POWER held | The bootstrap is damaged (power cut during step 3). Only a flash programmer on the opened radio with a full backup can fix it: Open705's docs/install.md, "If the radio does not start". This has not happened or been tried so far. |

### The diagnostic hook and its LED codes

The normal hook (`705SDB40.dat`) shows nothing on the POWER LED. To see
why a tap of POWER does not start ShackBox, run `shackbox-setup` with
`--diag` and install the diagnostic hook, `705SDB4D.dat`, the same way as
in step 3. Then, at each switch-on:

- **A tap of POWER:** the POWER LED stays on for about 3 seconds, then
  ShackBox starts. If it cannot start the card, it blinks a code instead
  (a group of flashes for each number, the code shown twice), then starts
  Icom's firmware.
- **Two short flashes:** a restart that was not a POWER switch-on (right
  after an update, say). Icom's firmware starts.
  [Power down fully and tap POWER](#power-down-fully-then-power-up-into-shackbox).
- **POWER held for half a second:** Icom's firmware at once, no flashes.

| Code | Meaning |
|---|---|
| 1, 1 | No card found |
| 2, s, e | The card would not start, at step s (1 card detect, 2 clock, 3 CMD0, 4 ACMD41, 5 CMD2, 6 CMD3, 7 CMD7, 8 CMD16, 9 transfer clock), error e (1 no card, 2 time-out, 3 card error, 4 busy, 5 unusable) |
| 3, e | No FAT16/FAT32 file system (6 none, 7 FAT12) |
| 4, 8 | No `\IC-705` folder |
| 5, 8 | No `BOOT.BIN` |
| 6, n | `BOOT.BIN` header: 1 size, 2 read, 3 magic or CRC, 4 load range |
| 7, n | Loading failed: 1 read, 2 image CRC |
| 8 | An exception |

The codes come from `firmware/hook/README.md` (Open705's hook). Install
`705SDB40.dat` again afterwards.

### Recovering from a crash or hang

**What you may see**

- The screen is frozen, and the keys and POWER do nothing.
- ShackBox's boot screen with the reason it stopped. After most crashes
  ShackBox goes back to its boot stage (`BOOT.BIN`) by itself and shows
  why. Take a photo of that screen.
- Icom's own screen appears by itself. A restart of the chip (for
  example the hardware watchdog, which is off unless you turned it on)
  starts Icom's firmware, because the hook starts ShackBox only after a
  switch-on with POWER.
- ShackBox will not start again after a hang: a tap of POWER starts
  Icom's firmware, or nothing.
- With the diagnostic hook installed: an LED code
  ([the codes](#the-diagnostic-hook-and-its-led-codes)).

**What to do**

1. **Remove all power.** Unplug the USB cable and the DC supply, take the
   battery off, and wait about 30 seconds. (Only this clears a part that
   stays powered while the radio is "off".)
2. **Save the evidence before anything else.** Take the card out and copy
   `\IC-705\LOG.TXT` (and `LOG1.TXT` to `LOG3.TXT`, the older ones) to your
   computer. ShackBox writes its log to the card as it runs, and after a
   crash its boot stage saves what was still in memory first, so the log
   keeps what led up to it. A battery pull loses only the last few
   seconds.
3. **Put the card and the battery back, and tap POWER.** ShackBox starts.
4. **If ShackBox still will not start:**
   - Hold POWER for about half a second at switch-on: Icom's firmware
     starts. Check that the radio itself works.
   - Power down fully again, then take the card out and push it back in
     firmly.
   - Check `BOOT.BIN`, `APP.BIN` and `DSPPROG.BIN` in `\IC-705\` against
     the release (`SHA256SUMS.txt`, or run `shackbox-setup` again, which
     re-reads every file), or copy them again from the release.
   - Install the diagnostic hook and read its LED code
     ([the codes](#the-diagnostic-hook-and-its-led-codes)).

**If the settings look reset or wrong**

ShackBox keeps two copies of its settings on the card, `SETTINGS.BIN` and
`SETTINGS.BAK`, written in turn. At start it reads both and uses the
newer good one; if neither is good, it starts with the defaults
(Transmit OFF, Max TX Power 100 %). It saves the settings only when it
switches off normally, so a crash or a battery pull loses the changes
made since the last switch-off, not the file. To restore:

- **SET > SD Card > Load copy**, if you made one with **Save copy**
  (`\IC-705\SETBAK.BIN`). Then switch off and on.
- Or, with the radio off, copy `SETTINGS.BIN` and `SETTINGS.BAK` back to
  `\IC-705\` from your own copy of the card.

**Report it**

Use the **Beta bug report** form:
<https://github.com/bwattendorf/ShackBox/issues/new?template=beta-bug.yml>.
Say which build, what you were doing and what you saw, and add the photo.
**Read the log before you attach it, and remove anything private:** the
log can hold your Wi-Fi network name and IP addresses, and may hold call
signs, grid squares or places you would rather not publish. Remove serial
numbers too. **Never attach `WIFI.TXT`, the EEPROM files (`EEPR705.BIN`,
`EEPR706.BIN` and their dated copies) or a settings backup.**

**Last resort: back to stock for good**

Under Icom's firmware: MENU > SET > SD Card > Firmware Update, and choose
your own Icom package (`705E140.dat` or `705E141.dat`; `shackbox-setup` put
a copy in `\IC-705\`) or a newer official one. It writes the stock
bootstrap back and the hook is gone. ShackBox never changed your
calibration or Icom's settings. Keep the EEPROM backups made at the first
start (`EEPR705.BIN`, `EEPR706.BIN` and the dated copies) safe and
private: they are your radio's own calibration.

### Where the logs are

ShackBox writes its log to the card as it runs (`\IC-705\LOG.TXT`, and
`LOG1.TXT` to `LOG3.TXT` before it) and to its console: on the web
page (`http://ic705.local/`, console under the front panel) or the USB
serial port (`python3 tools/ic705_update.py --cmd "log on"`, or any serial
terminal). After a crash, the reason is on the radio's screen. When you
report a problem, say which release, which radio version, what you did,
what you saw, and include the log and a screenshot
(`python3 tools/ic705_update.py --shot screen.png`). Use the **Beta bug
report** form on GitHub: <https://github.com/bwattendorf/ShackBox/issues/new?template=beta-bug.yml>.
Leave out personal details (grid squares, Bluetooth addresses, serial
numbers, EEPROM files) and never paste WIFI.TXT or a password.

## 9. Safety and the rules

- **Transmit starts OFF in this beta.** No ShackBox build has been
  bench-checked for transmit (low power into a dummy load, deviation and
  spectrum measured). SET > Function > Transmit is OFF on a new install,
  after a settings reset and after an update from an older version, until
  you turn it on, on the radio. Then it stays as you left it. After each
  power-on whatever keys by itself, or from away, waits for a touch on the
  radio and must be started again by hand. While Transmit is OFF nothing
  keys the radio. Max TX Power starts at 100 % (full
  power, 10 W) on a new install; a saved value is kept. PTT Lock (SET >
  Function) is OFF at every start in the newer test builds and ON at
  every start in older ones. Some of ShackBox's own transmit features
  (FT8 replies, the SWR sweep, the BBS, the hotspot's transmit and others)
  stay locked whatever the switch says. Open705 reports low-power
  transmit into a dummy load working for its digital-voice modes;
  ShackBox builds have not been re-tested.
- **If you do transmit**, you are the control operator and responsible
  for a clean, legal signal (in the US, FCC Part 97). Use a dummy load and
  low power first, and check the signal with a receiver or SDR. The
  README's "Safety and the rules" and docs/PART97.md in the source
  repository say more.

### Turning transmit on (at your own risk)

> **Read this first.** ShackBox is beta test firmware. It is provided as
> is, with no warranty (MIT licence). **You transmit at your own risk.**
> You need an amateur licence, and you must keep to your country's bands
> and power limits. You are the control operator and responsible for your
> signal. This release allows full power (10 W). Power by band is not
> yet calibrated: see [Bench results](MANUAL.md#bench-results-for-this-release). On ShackBox's FPGA, harmonics and spurs
> have not yet been checked against stock's. VA3BPF's original has a known
> sideband fault (the opposite sideband only 14 to 34 dB down on SSB and
> data). The card's default, ShackBox's own build, has the fix.

**Before you go on the air**

- Transmit first into a **dummy load**, at the lowest power: set Max TX
  Power to 1 % (it starts at 100 % on a new install).
- Watch the signal with an SDR or a spectrum analyser: deviation,
  bandwidth and spurs. Keep it attenuated, or far enough away, that its
  front end is not overloaded.
- Never leave the radio transmitting unattended.

**How to turn it on**

1. MENU > SET > Function > **Transmit**: touch the row so it reads ON.
2. SET > Function > **PTT Lock**: OFF at every start in the newer test
   builds, ON at every start in older ones. If it reads ON, touch it to
   OFF to use the microphone's or a Bluetooth headset's PTT.
3. SET > Function > **Max TX Power** starts at 100 % (full power) on a
   new install; a value you saved before is kept. It is a ceiling for
   every feature and for the RF POWER knob. Touch the row to step it: 1,
   2, 5, 10, 25, 50, 100 %, then round to 1 % again.
4. **The FPGA.** The radio starts on ShackBox's own FPGA when `FPGATEST.BIN` is
   on the card. This release's own file (known by its SHA-256) transmits
   without a question, as stock's FPGA does. With any other
   `FPGATEST.BIN` the status bar says "TEST FPGA" and every keying is
   refused until you allow it at SET > Function > **TX on Test FPGA**
   (with a confirm), again at every start: for the bench only.

Transmit stays ON, over a power-off too, until you turn it OFF. A settings
reset, a damaged settings file or no card gives OFF. Max TX Power is kept. Some transmit
features stay locked in this build whatever the switch says; the README's
feature tables mark them **TX LOCKED**.

**What still protects you while it is ON**

- **Band plan:** keying is refused outside an amateur band the IC-705 can
  use (SET > Function > TX Band Plan). Japanese radios get Japan's plan.
  A radio whose country code ShackBox knows (one US code, one from Spain)
  gets that plan. **Every other radio starts on the Narrowest plan**
  (for example 80 m 3.500-3.540 MHz, 2 m 144-146 MHz). To choose
  your own country's plan, touch SET > Function > TX Band Plan with Transmit
  OFF (or, also with Transmit OFF, type `tx region us|ca|uk|eu|jp` on the USB
  console); it is kept for the next start. Keep to your
  own licence. 4 m (UK plan) stays locked until it is bench-checked.
- **SWR trip:** over 3:1 the drive folds back to minimum for the rest of
  the transmission; over 5:1 the transmitter is cut and stays off until
  you let go of the PTT and clear it at SET > Function > TX Protection.
- **PA protection** (Open705's): reflected power over 1 W folds the drive
  back (over 2 W it is halved at once); PA current over 2.6 A folds it
  back, over 3.2 A ends the transmission.
- **Time-out timer:** 3 minutes by default (1 to 30 minutes at SET >
  Function > Time-Out Timer).
- **Heartbeat:** if the radio's task stops while keyed, the transmitter
  is off within about 0.4 s.
- **Automatic sources** (FT8, the CW keyer, RTTY, the web page's PTT)
  have their own limits on key-down time and key-ups an hour. No touch on
  the radio is needed to keep transmitting
  (`firmware/docs/TX_WATCHDOG.md`).
- When a keying is refused, the screen says why: for example "transmit is
  off (SET > Function)", "PTT Lock is on", "high SWR (latched)", "outside
  the amateur band" or "test FPGA, not allowed yet".

**Turning it off again**

SET > Function > Transmit: touch the row so it reads OFF. Turning it off
during a transmission ends the transmission. For bench work, step Max
TX Power round to 1 % again.

If anything looks wrong (the power, spurs, a refusal you did not expect,
a transmission that did not stop), turn Transmit OFF and report it with
the **Beta bug report** form:
<https://github.com/bwattendorf/ShackBox/issues/new?template=beta-bug.yml>.

## Known issues

- **Plug the USB cable in after switching the radio on.** If the USB cable
  is plugged into a radio that ShackBox has switched off, the next tap of
  POWER can start Icom's stock firmware instead of ShackBox. If stock comes
  up: switch off, unplug USB and DC, and tap POWER again
  ([Power down fully](#power-down-fully-then-power-up-into-shackbox)). A
  fix is being worked on.
- **With a cable in, holding POWER does not start Icom's firmware** (our
  bug, #271). Switched off by ShackBox with USB or DC plugged in, the
  radio stays awake to charge, and holding POWER then starts ShackBox
  again. Take the cable out, wait 5 seconds, then hold POWER. The fix
  needs a new hook, so it comes with a later release.
- **Band plan:** every radio but a Japanese one starts on the Narrowest
  plan until you choose your country (see above). Not yet checked
  on a radio.
- **Transmit on any other `FPGATEST.BIN`** than this release's is refused
  unless you allow it at every start.
- **KEYER SEND** 6 to 48 WPM: fixed, radio check pending.
- **Web PTT:** locked for bench checks (its login is refused); leave it
  OFF.

The README has the full list:
[Known issues](../README.md#known-issues).

## What is tested and what is not

| Step | Status |
|---|---|
| Hook install through MENU > SET > SD Card > Firmware Update, `705E140.dat` | Done on real radios by Open705 (and its diagnostic hook `705SDB4D.dat`). |
| `shackbox-setup`'s `705SDB40.dat` | Byte-identical to the file Open705's build makes from the same `705E140.dat` (checked on a computer). |
| `FPGATEST.BIN` (ShackBox's own FPGA, from VA3BPF's design) | Receive and transmit checked on a radio, transmit on the bench only. |
| The Windows launchers (`.bat`) | Run by hand on Windows: Python found, missing Python and missing pyserial reported, usage shown; their content checked by the release tests. |
| A card made by `shackbox-setup`, on a radio | **Not tried yet.** |
| `shackbox-setup` on Windows, macOS, Linux | Unit tests on Windows and Linux with made-up files; one real run on Linux into a folder. Not run against a real SD card or on macOS yet. |
| `705E141.dat` 1.41 (export radios) | **Untested: checked on a computer, not yet installed on a radio with ShackBox.** Refused unless you add `--untested`. Known by SHA-256 (`707d4010...74c6`); its bootstrap is the stock one and its `FPGA.BIN`, aux, DSP and WLAN parts are byte-identical to 1.40's, only Icom's main program differs; its `705SDB40.dat` passes the hook package check, and the web installer's files are byte-identical to `shackbox-setup`'s. Other 1.41 files are refused. |
| `705J140.dat` 1.40 (Japanese radios) | **Never tried on a radio.** Refused unless you add `--untested` (or its old name `--japanese-untested`). With it, `shackbox-setup` builds the card on a computer (known by SHA-256; its `705SDB40.dat` differs from `705J140.dat` only at the hook's places, checked; its `FPGA.BIN` is the same as from `705E140.dat`). Other Japanese versions are refused. |
| EEPROM backup tool | Run on a real radio over USB (2026-12-16): both chips read, the same bytes as ShackBox's own backup on the card. |
| Transmit on ShackBox builds | **Partly checked on the bench** (December 2026, into a dummy load at 1 %): the switch, the 1 % cap and the time-out timer held. The signal was measured on a tinySA ([Bench results](MANUAL.md#bench-results-for-this-release)). OFF until you turn it on, then kept as you left it; Max TX Power 100 % (full power) on a new install; power by band not yet calibrated. |

## Release blockers

These must be settled before a public release. They are listed here, not
solved.

1. **SHARC runtime files without a licence.** `DSPPROG.BIN` contains small
   start-up and division routines from va3bpf's sharc-toolchain whose
   files state no licence (firmware/docs/LICENSES.md, "Open questions").
2. **VA3BPF's non-commercial clause.** 21 OpenDMR files in `APP.BIN` carry
   a clause forbidding commercial use without written permission. A free
   hobby release is allowed; a written word from VA3BPF for ShackBox would
   remove any doubt (firmware/docs/LICENSES.md).
3. **Japanese radios are untested.** A card can now be built from
   `705J140.dat` 1.40 (with `--untested`), but it has never been
   installed on a radio: the hook, FPGA, band limits and menus need a
   Japanese beta tester with a backup.
4. **Bench transmit tests:** dummy-load transmit tests, the SWR trip and
   the transmit watchdog checked on the bench.
5. **The opposite sideband is to be measured again** with better gear: the
   original design's fault is fixed in ShackBox's own FPGA, the default.
6. **A card made by the `shackbox-setup` program has not been tried on a
   radio yet.** One made by the web site was (one IC-705, 2026-12-27).

(Settled since earlier releases: the EEPROM backup passed on a real radio
on 2026-12-16; `FPGA.BIN` no longer has to be made, since ShackBox's FPGA
ships and stock's loads from the radio. The hook package is still made by
the user from Icom's package, with Python or the web installer.)

## Doing it by hand

`shackbox-setup` runs these steps; you can run them yourself in the
unzipped folder (Python 3):

```
python3 tools/decoder/ic705_decode.py 705E140.dat dec
python3 tools/dsp_split.py dec/dsp.image.bin split
python3 tools/hook/make_dat.py 705E140.dat tools/hook/hook.bin 705SDB40.dat
```

Copy `705SDB40.dat` and the files from `IC-705` (including
`FPGATEST.BIN`) to `\IC-705\`, not into a folder below it. The first two commands are only
needed if you want stock's `FPGA.BIN` on the card as well (you do not: the
radio loads stock's from its own flash); if you run them, copy only
`split/FPGA.BIN` (the `DSPPROG.BIN` next to it is Icom's own).
Delete `dec` and `split` afterwards. `make_dat.py` refuses anything but the
stock 1.40/1.41 bootstrap; if it stops with an error, nothing was written:
install nothing.

## Licences

`THIRD_PARTY_NOTICES.txt` has the notices of every part inside the card
files; `LICENSE.txt` is ShackBox's and Open705's MIT licence;
`tools/decoder/LICENSE` is the package decoder's (sq6emm, MIT). ShackBox is
free for hobby use. `APP.BIN` contains files whose licence forbids
commercial use without their author's written permission, so it may not be
sold, or used or passed on for commercial purposes.
