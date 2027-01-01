ShackBox {version} on Windows
==========================

ShackBox is free replacement firmware for the Icom IC-705 that runs from
the SD card (a fork of VA3BPF's Open705, MIT licence). It is not made,
supported or endorsed by Icom. Read INSTALL.txt in this folder before you
start: back up the radio first.

The easiest way to make the card is the web installer at
https://shackbox.app/install/ (Chrome or Edge; nothing is uploaded). The
tools below do the same and more from this folder.


1. Python 3 first
-----------------

Each tool is a Python program. Install Python 3.8 or newer from
https://www.python.org/downloads/ and tick "Add python.exe to PATH" in its
installer. Nothing else is needed for the setup. Over the USB cable the
update tool and the EEPROM backup also need pyserial (over Wi-Fi they do
not); install it once from a command prompt:

    py -3 -m pip install --user pyserial

The .bat files only find Python and run the tool next to them. They need no
admin rights, download nothing and start nothing else. Each one waits for a
key at the end so you can read what it said.


2. The tools
------------

ShackBox-Setup.bat           Makes the SD card (shackbox-setup.py).
                             Double-click it: it asks for your own Icom
                             package (705E140.dat, from Icom's website
                             only) and the card's drive. From a command
                             prompt: ShackBox-Setup.bat --package
                             705E140.dat --card E:\  (--help for the rest)

ShackBox-Update.bat          Updates the programs on the card over the USB
                             cable or Wi-Fi, takes screenshots, reads the
                             log, talks to the radio's console
                             (tools\ic705_update.py). Run from a command
                             prompt in this folder, for example:
                               ShackBox-Update.bat --card IC-705 --restart
                               ShackBox-Update.bat --shot screen.png
                             Double-clicked, it shows how to use it.
                             Over Wi-Fi (--host), sending files needs a
                             CONSOLE_PASSWORD in WIFI.TXT on the card
                             (--password): without one the radio refuses
                             them. The USB cable needs none.

ShackBox-EEPROM-Backup.bat   Backs up the radio's two settings and
                             calibration EEPROMs (tools\eeprom_backup.py),
                             read only, twice-checked:
                               ShackBox-EEPROM-Backup.bat --serial COM5
                               ShackBox-EEPROM-Backup.bat --tcp 192.168.1.50
                             The backup is private to your radio: keep it
                             safe, never share it or attach it to a report.


3. Check the download
---------------------

SHA256SUMS.txt in this folder lists the SHA-256 of every file in it. The
site lists the zip's own SHA-256. To check a file, in a command prompt:

    certutil -hashfile ShackBox-{version}.zip SHA256

or in PowerShell:

    Get-FileHash ShackBox-{version}.zip -Algorithm SHA256

The two must be the same, letter for letter (upper or lower case does not
matter). If not, download it again.


4. What is on the card
----------------------

BOOT.BIN, APP.BIN, DSPPROG.BIN, WORLD.MAP and the apps are ShackBox's.
FPGATEST.BIN is ShackBox's "fixed5" build of VA3BPF's Open705 FPGA design
(MIT licence); ShackBox starts on it by default. VA3BPF's original, with
its known transmit fault (on SSB and data the opposite sideband is only
14 to 34 dB down), is on the card too as FPGA\VA3BPF.BIN, for comparison.
fixed5 has the fix. Its transmit code is the one measured on the bench in the
build before it; fixed5 itself is not measured yet, so use a dummy load for
your first test. Transmit works on it with no question (ShackBox knows the file by its SHA-256). On any other
FPGATEST.BIN transmit is refused until you allow it at SET > Function >
TX on Test FPGA, at every start. To use stock's FPGA, choose SET >
Function > FPGA: Stock and restart: stock's FPGA is in the radio's own
flash, so no FPGA.BIN is needed.

This folder holds no Icom file. The hook package 705SDB40.dat is made on
your computer from your own Icom package and contains Icom's code: keep it
for your radio, never share it.

Transmit starts OFF, and Max TX Power at 1 %. Turn it on only after the
steps in INSTALL.txt (dummy load first). Hold POWER at switch-on for
Icom's own firmware.

Licences: LICENSE.txt and THIRD_PARTY_NOTICES.txt in this folder.
