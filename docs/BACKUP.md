# Backing up and restoring your IC-705

What to keep, how ShackBox helps, and how to get back to where you
started. Read this before you install, and keep the backups safe.

**Your backups are private.** They hold your radio's own calibration, and
some hold network settings. Keep them on your computer in two places (for
example the computer and a USB stick), not only on the radio's card, and
never post them in a bug report, a forum or a repository.

## What there is to back up

| What | Where it lives | Can you get it again? | How to back it up |
|---|---|---|---|
| Stock settings (memories, menu choices) | the radio's EEPROMs | No | Icom's own Save Setting, before you install |
| **Calibration** (RF, power, S-meter, touch screen) | the radio's two EEPROMs | **No: made for your radio at the factory** | ShackBox copies them to the card by itself (below); also `tools/eeprom_backup.py` |
| Bootstrap and stock firmware | the 16 MiB main flash | The firmware yes (from Icom); a damaged bootstrap only with a programmer | A full chip backup (below), if your radio is supported |
| ShackBox's own settings and data | the SD card, `\IC-705\` | No | Copy the `\IC-705\` folder to your computer now and then |
| Logbook certificates for the ARRL's logbook | the SD card, `\SHACKBOX\CONFIG\TQ8\` | Yes, from TQSL on your computer | Copy the folder if you like, but keep it as private as the `.p12` (see below) |

ShackBox never writes the radio's flash (except the boot hook, which the
stock updater installs once) and never writes its EEPROMs. It only reads
them.

## Before you install

1. **Stock settings:** card in the radio, MENU > SET > SD Card > Save
   Setting. Copy the saved file (in `\IC-705\Setting\`) to your computer.
2. **A full chip backup, if you can:** the
   [ic705-backup-firmware](https://github.com/Curium-3391/ic705-backup-firmware)
   tool reads every chip (main flash, both EEPROMs, the DSP/FPGA and WLAN
   flash) to the card and writes nothing. At the time of writing it
   supports only Japanese radios (`705J140.dat`); export radios need a port
   of it. Without it, the only way to save the main flash is a flash
   programmer on the opened radio. `docs/INSTALL.md` step 0 explains the
   choice.

## What ShackBox backs up by itself

At every start, ShackBox looks after your EEPROMs on the card:

- **First start:** it reads each EEPROM twice and, if both reads agree,
  saves `\IC-705\EEPR705.BIN` and `\IC-705\EEPR706.BIN` (128 KiB each). It
  never overwrites them afterwards.
- **Once a week** (when the GPS has given it the date): it reads them again
  and, if a chip has changed since the first copy, saves a dated copy such
  as `A261217.BIN` (chip 705) or `B261217.BIN` (chip 706). The date of the
  last check is in `\IC-705\EECHECK.TXT`.
- The console's `info` line says what happened, for example
  `EEPROM backup: EEPR705.BIN kept, EEPR706.BIN kept; weekly check ...`.

The stock firmware changes the EEPROMs as you use it (settings, memories),
so dated copies are normal. Copy these files to your computer: they are
your calibration. `shackbox-setup` and the release tools never delete or
replace them, or any other file of yours on the card.

**Tested on a real IC-705** (export model, beta.1, 2026-12-16): the first
copies were already on the card, and the weekly check made both dated
copies. The same night `eeprom_backup.py` read both chips over USB (both
reads matched), and its two chip images had exactly the same CRC-32 as the
dated copies the radio had written to its card: two different methods,
byte for byte the same.

## A second EEPROM copy over USB or Wi-Fi

`firmware/tools/eeprom_backup/eeprom_backup.py` reads both EEPROMs through
ShackBox's read-only console, twice, keeps them only if both reads match,
and writes the two chip images and their SHA-256 sums to a folder on your
computer. Over USB it needs the Python package pyserial (`python -m pip
install pyserial`, once); over Wi-Fi it does not.

    python3 eeprom_backup.py --serial COM4 --out my-705-backup        # Windows; /dev/ttyACM0 on Linux
    python3 eeprom_backup.py --tcp ic705.local --out my-705-backup    # over Wi-Fi

ShackBox must be running on the radio.
Over USB it takes a few minutes. Run on a real IC-705 on 2026-12-16 (see above).

## Your ShackBox data on the card

Everything ShackBox keeps is in `\IC-705\` on the card: `SETTINGS.BIN`
(and its `SETTINGS.BAK`), `MEMORY.CSV`, `WIFI.TXT`, the logs, and the
folders for pictures, recordings and messages (`SSTV`, `REC`, `BBS`,
`NAVTEX`, `SAT` and others). Copy the whole `\IC-705\` folder to your
computer from time to time, for example before every update. Updates only
replace the program files (`BOOT.BIN`, `APP.BIN`, `DSPPROG.BIN`,
`WORLD.MAP`).

## Your logbook certificate (for the ARRL's logbook)

If you load a certificate onto the radio (LOG SEND > CERTIFICATES), it is
kept in `\SHACKBOX\CONFIG\TQ8\` as two files per certificate: a `.CRT` with
the public details and a `.SEA` with your **private key, sealed** under the
passphrase or PIN you chose on the radio. A copy of the card therefore holds
your sealed key: **keep that copy as private as the original `.p12`.** The
seal protects it if the card or a backup is lost, but a weak PIN can be
guessed off a stolen card, so prefer a passphrase. ShackBox never puts this
folder in a bug report or any backup it makes; it never leaves the radio over
USB or Wi-Fi. You do not have to back it up at all: if the card is lost you
load the `.p12` from TQSL again. If you believe a copy was taken, write to
LoTW-help@arrl.org and ask for a new certificate in TQSL.

Your logins for QRZ, eQSL, HamQTH and Wavelog, if you typed any (LOG SEND), are
in the same folder in `LOGINS0.SEA` or `LOGINS1.SEA`, all sealed under one
passphrase of yours. The same holds for them. If you believe a copy was taken,
make a new key or password at each service.

## Restoring

- **ShackBox settings:** copy your saved `SETTINGS.BIN` and `SETTINGS.BAK`
  (or `MEMORY.CSV`) back into `\IC-705\` with the radio off. A settings file
  from an older ShackBox is read as it is; settings added since start at
  their defaults. **SET > Function > Transmit comes back with the two of
  them** (one alone starts OFF): the files do not know which radio they
  came from, so a card or both files from another radio with Transmit ON
  turn it ON here too (nothing keys by
  itself before you touch the radio, but the PTT and the key work). Look
  at that row after the first start. A settings file sent over USB or the
  network (`put`, `ic705_update.py`), and SET > SD Card > Load copy, always
  arrive with Transmit OFF; the rest of the file is kept.
- **Stock settings:** with Icom's firmware running, MENU > SET > SD Card >
  Load Setting, and pick the file you saved before the install.
- **Calibration (EEPROMs):** ShackBox cannot write them, on purpose, and
  nothing has had to be restored so far. If a radio ever lost its
  calibration, the chip images would be written back with a programmer
  (untried); keep them for that day, or for a repair shop.
- **Main flash:** see "If the radio does not start" in
  `firmware/docs/install.md` (a flash programmer and the full backup).

## Going back to stock

- **For one session:** switch on holding POWER, or take the card out.
- **For good:** with Icom's firmware running, MENU > SET > SD Card >
  Firmware Update, and choose the official `705E140.dat` (or
  `705J140.dat`). It writes the stock bootstrap back and the hook is gone.
  Your calibration and stock settings were never changed.

See also `docs/INSTALL.md` (steps 0 and 7) and the bug report form if
something goes wrong.
