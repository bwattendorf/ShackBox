# ShackBox quick start

A one-page-at-a-time guide to get going: install, first power-on, the
setup wizard, where files go on the SD card, where every app is, and how
to go back to the stock firmware. Print it and keep it by the radio.

For the full install (backups, checksums, every option, troubleshooting)
read [`INSTALL.md`](INSTALL.md); for how each screen works read
[`MANUAL.md`](MANUAL.md). Where this page and `INSTALL.md` differ,
`INSTALL.md` is the fuller word.

> **Beta, not from Icom, at your own risk.** ShackBox is a free hobby
> project, a fork of va3bpf's Open705. It is not made or supported by
> Icom. It runs from the SD card and never writes the radio's flash or
> its calibration chips.
>
> **Transmit starts OFF, and transmit is not proven.** Transmit is
> OFF until you turn it on, on the radio; after that it stays as you left it. The transmit features are built but have
> not been checked on the air, and power by band is not calibrated, so do
> not treat transmit as working. Leave Transmit OFF until you have read
> the safety section of [`INSTALL.md`](INSTALL.md) and you accept the
> risk. Nothing on this page claims transmit works.

## What you need

- An **Icom IC-705** with a full battery or a steady DC supply.
- A **microSD card, 32 GB or smaller, formatted FAT32**. The easiest way
  to get FAT32 is to format it in the radio under Icom's firmware:
  MENU > SET > SD Card > Format (this erases the card).
- A **computer** with **Python 3.8 or newer**.
- **Your own copy of Icom's IC-705 firmware** (the `705E140.dat` or
  `705E141.dat` file from Icom's website). ShackBox ships **no Icom code**;
  the setup tool makes the two Icom-derived files on your own computer from
  your own copy.
- The **ShackBox release zip** from
  <https://github.com/bwattendorf/ShackBox/releases>.
- A **card reader** (or the radio's USB cable, once ShackBox runs).

## 1. Back up first

Before anything, save what you can (full details in
[`BACKUP.md`](BACKUP.md)):

1. Stock settings, the stock way: MENU > SET > SD Card > Save Setting,
   then copy that file off the card.
2. ShackBox copies your radio's two calibration chips to the card by
   itself at its first start (`\IC-705\EEPR705.BIN` and `EEPR706.BIN`).
   Copy those off the card after step 4 and keep them safe, in two places,
   and never publish them.

## 2. Make the card

Put the card in your computer. Unzip the release into its own folder and
run the setup tool (use your own package name and card path):

- **Windows:** double-click `ShackBox-Setup.bat`, or in a command prompt
  `ShackBox-Setup.bat --package 705E140.dat --card E:\`
- **macOS:** `python3 shackbox-setup.py --package 705E140.dat --card "/Volumes/NO NAME"`
- **Linux:** `python3 shackbox-setup.py --package 705E140.dat --card /media/$USER/CARD`

Add `--untested` for version 1.41 (`705E141.dat`) or a Japanese package
(`705J140.dat`); add `--dry-run` to see what it would do without writing;
add `--gui` for file pickers. The tool checks your package, builds the
boot-hook package and the files, checks the card, writes them, and reads
them back. It never touches files you put on the card yourself.

## 3. Install the boot hook

With a full battery or steady supply (do not interrupt the power):

1. Put the card in the radio and switch it on normally (Icom's firmware).
2. MENU > SET > SD Card > Firmware Update, choose **`705SDB40.dat`**, and
   confirm. The radio writes it and restarts into Icom's firmware. It
   looks the same as before; that is expected.
3. Power down fully (step 4). The restart after the update does not start
   ShackBox.

## 4. First power-on

Do this after installing the hook, after every card-reader update, and
any time a tap of POWER starts Icom's firmware:

1. Switch the radio **off**.
2. **Unplug the USB cable and the DC supply.** With either plugged in the
   radio never fully switches off, and the next switch-on skips the hook.
3. **Tap POWER** (a short press, do not hold). ShackBox starts.
4. If Icom's firmware starts instead, do a **cold start**: switch off,
   take the battery off for about 30 seconds (USB and DC unplugged), put
   it back, and tap POWER again.
5. Plug the USB cable back in **only after ShackBox is running**.

**Holding POWER for about half a second at switch-on starts Icom's stock
firmware instead.** That is always your way back; Icom's firmware is never
removed. Check it once now: switch off, switch on holding POWER (stock
starts), then power down fully and tap POWER to return to ShackBox.

## 5. The setup wizard

The first time ShackBox starts (and once more after an update from a
build that had no wizard), a short **setup wizard** opens by itself. It
fills in what the radio already holds and only asks for what is missing.
Run it again any time from **SET > Setup Wizard**. Its screens:

- **Welcome** — what it is for, and that Transmit stays OFF. The wizard
  never turns transmit on, never changes the power, and never widens the
  band plan.
- **Station** (only if your call or grid is not set) — offers the GPS's
  grid square and your DV call sign; **EDIT** hands over to
  SET > My Station to type them.
- **Band plan** — shows the transmit band plan in force and why (your
  radio's region, or your own choice), with a **NARROWER** key. A *wider*
  plan is never set here; that is the USB console's `tx region` (with
  Transmit OFF), and the screen says so.
- **Wi-Fi** (only if no network is chosen) — hands over to SET > WLAN Set,
  or names `WIFI.TXT` on the card.
- **Done** — what is set, and that Transmit is OFF.

You can **SKIP** or **EXIT** at any screen; the wizard then does not open
again on its own. A hand-over to another page does not count as done, so
it comes back to the wizard afterwards.

What you still set by hand (all under MENU > SET, MENU's last tile):

- **Time:** SET > Time Set (your UTC offset in quarter-hour steps; set the
  clock if there is no GPS fix). Daylight saving is not automatic yet.
- **Call sign and grid:** SET > My Station (used by FT8, APRS, the BBS and
  the CLOCK page) and SET > DV My Station (the digital-voice identity).
  Use your own call; examples here are made-up (`N0CALL`, `K1ABC`).
- **Wi-Fi:** SET > WLAN Set, or edit `\IC-705\WIFI.TXT` (see below). A
  `CONSOLE_PASSWORD` is required before the web page or network tools
  work.

## 6. Which files go in which folder

ShackBox keeps the programs and the Icom-derived files in `\IC-705\`, and
everything you see, swap or keep in `\SHACKBOX\`, one folder per kind. The
setup tool writes `\IC-705\`; the apps make their own folders at the first
start. You add only a few files yourself. Names are FAT **8.3** (capitals,
up to 8 characters, a dot, 3 more).

```
\IC-705\
    BOOT.BIN            ShackBox's boot stage      (from the release)
    APP.BIN             ShackBox itself            (from the release)
    DSPPROG.BIN         the DSP program            (from the release)
    WORLD.MAP           the world map              (from the release)
    FPGATEST.BIN        the FPGA the radio loads   (from the release)
    FPGA\VA3BPF.BIN     a spare FPGA, for tests    (from the release)
    JS8JSC.BIN          the JS8 app's word list    (if the release has it; optional)
    705SDB40.dat        the boot-hook package      (your radio only; do not share)
    705E140.dat         your own Icom package, to go back to stock
    WIFI.TXT            your Wi-Fi settings        (you make it; see below)
    EEPR705.BIN         your calibration backup    (ShackBox writes it once)
    EEPR706.BIN         your calibration backup    (ShackBox writes it once)
    SETTINGS.BIN        ShackBox's settings        (ShackBox keeps it)
\SHACKBOX\
    MAPS\               street maps you add later
    SPLASH\             SPLASH.BMP, a 480x272 start picture you choose
    SSTV\               pictures SSTV saved
    RECORD\             WAV recordings
    PICTURE\            D-STAR pictures received
    NAVTEX\ ACARS\ AIS\ POCSAG\   messages those decoders heard
    BBS\ WINLINK\       mail
    MORSE\              Morse-trainer files and scores
    CONFIG\             the files you edit on a PC (see the list below)
    LOGS\               ADIF and other logs
        POTA\ FOX\ TRACK\ DMM\   logs by activity
    THEMES\             colour themes (NAME.THM)
```

**`WIFI.TXT`** goes in `\IC-705\`. A made-up example (use your own
network and passwords; the file is plain text on the card, so never share
it or paste it into a bug report):

```
WLAN=ON
SSID=MyHomeNetwork
PASSWORD=my-wifi-password
NAME=IC705
CONSOLE_PASSWORD=pick-one
```

Files you may drop into **`\SHACKBOX\CONFIG\`** (each optional; a missing
one just means the feature has nothing yet). Made-up examples:

- **`MEMORY.CSV`** — memory channels (also imports a CHIRP-style
  `CHIRP.CSV`), e.g. one row `146.520,FM,2M CALL,`.
- **`SCANNER.CSV`** — scanner channels, e.g.
  `162.550000,FM,WX,WEATHER,0,0` (frequency, mode, name, group, priority,
  lockout).
- **`PRESETS.TXT`** — one-tap presets, e.g.
  `40m FT8;7.074;USB;FT8;FT8` (name; frequency; mode; filter; page).
- **`REPEATER.CSV`** / **`RPT.CSV`** — your repeater list for the
  directory. `REPEATER.CSV` starts with a line naming its columns, e.g.
  `Frequency,Offset,Tone,Mode,Call,Name,Lat,Lon`, then one repeater a line;
  MEMORY > SAVE TO REPEATERS adds to it from the radio.
- **`KEYER.TXT`** — CW keyer memories.
- **`PARKS.CSV`** (in `\SHACKBOX\LOGS\POTA\`) — park names for POTA, e.g.
  `US-0001,Example State Park`.

Network features ship OFF and need you to turn them on and enter your own
account details; nothing contacts an outside service on its own.

## 7. Where every app is

From the main radio screen press **MENU**. MENU is one page of folders;
touch a folder for its tiles. Each mode, app and tool is in one folder, and
nowhere else. **EXIT** goes back a step (a page to its folder, the folder to
MENU). **MENU > TOOLS > APPS** lists every card app that is installed. A
card app whose `\IC-705\APPS\NAME.BIN` file is missing shows its tile as
not installed, never a dead key.

- **RADIO** — SCOPE, AUDIO, Voice memories, METER, SWR, MEMORY, SCAN,
  MPAD, RECORD, Presets
- **DV** (digital voice) — CS, CD, D-STAR DR, DV MEMORY, Repeater
  directory, DV GW (the hotspot), NET VOICE, DV A-RPLY, PICTURE, SETTINGS;
  on its second page Code plug, FreeDV, dPMR, P25 TRUNK
- **DIGITAL** — FT8, JS8, JT9, WSPR, RTTY, PSK, Olivia, Hell, SSTV, WEFAX
- **CW** — DECODER, CW MEM (the keyer's memories), CW Skimmer, Morse
  trainer, KEY SET (the keyer's settings)
- **PACKET** — APRS, MONITOR (packet), BBS, MESSAGES, MESHCORE, Winlink,
  WL Gateways, ARDOP, XARA, PC TX
- **LISTEN** (receive only) — NAVTEX, ACARS, AIS, POCSAG, DSC, SELCAL,
  NWR SAME, ALE, WWV, CUBESAT
- **FIELD** — POTA, Contest, Field Day, Emergency, FOX, SAT, NETS
- **MAPS** — CLOCK (world map), HAMCLOCK, MAP, ROUTE, GPS, Weather, PROP,
  DX CLUSTER, SCOUT, BEACONS
- **TOOLS** — LOG, LOG SEND, AWARDS, APPS, DMM (meter), HOME, TUNER, DTMF
- **SET** — every settings page; **SET > App Settings** lists the settings
  that apps keep behind their own SETUP key (DV GW, AllStar, EchoLink,
  Morse, BBS, MESHCORE, WL Gateways, DX CLUSTER) and opens each one on them

Most of these are **card apps**: their program files live in
**`\IC-705\APPS\`** (for example `\IC-705\APPS\NAVTEX.BIN`) and the setup
tool copies them there. They open from their tile in the folder above and
return to that folder on EXIT. Beta.3 shipped seven (JS8, JT9, CWSKIM,
WEFAX, XARA, HAMCLOCK, FREEDV); v1.0.0-rc.1 makes card
apps of the rest (NAVTEX, ACARS, FOX, SAT, MORSE, POCSAG, AIS, DPMR, HELL,
ARDOP, WINLINK, WLGW, WEATHER, OLIVIA, PSK, RTTY, SSTV, DSC, SELCAL,
NWRSAME, ALE, CUBESAT, PACKET, WWV, P25TRUNK, MAP, ROUTE, PROP, DXC,
AWARDS, MESSAGES, NETS, BEACONS). As card apps, none has run on a radio
yet in this build.

Most apps receive or are tools only. Apps that can transmit go only
through the one guarded transmit path, and transmit stays OFF and
unproven as noted at the top; do not rely on it.

## 8. Going back to the stock firmware

- **Just for now:** switch on **holding POWER** for about half a second,
  or take the card out. Icom's firmware starts.
- **Remove the hook for good:** under Icom's firmware, MENU > SET > SD
  Card > Firmware Update, and choose your own Icom package
  (`705E140.dat` or `705E141.dat`, which the setup tool left in
  `\IC-705\`) or any newer official package from Icom. It writes the
  stock bootstrap back and the hook is gone. Your radio's calibration and
  stock settings were never changed.

## If something goes wrong

- **A tap of POWER keeps starting Icom's firmware:** power down fully
  (off, unplug USB and DC) and tap POWER; if it still does, cold start
  (battery off ~30 s).
- **ShackBox crashes or hangs:** remove all power (USB, DC and the
  battery) for about 30 seconds, then put the battery back and tap POWER.
  Copy `\IC-705\LOG.TXT` off the card first if you want to report it.
- **Report a bug** with the Beta bug report form,
  <https://github.com/bwattendorf/ShackBox/issues/new?template=beta-bug.yml>.
  Read the log first and remove anything private; **never attach
  `WIFI.TXT`, the EEPROM files or a settings backup.**

Full troubleshooting, the diagnostic-hook LED codes and recovery steps are
in [`INSTALL.md`](INSTALL.md).
