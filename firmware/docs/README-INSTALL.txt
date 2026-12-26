ShackBox {version} for the Icom IC-705: installing from this archive
====================================================================

ShackBox is replacement firmware for the IC-705 that runs from the SD
card. It is a fork of Open705. It is not made, supported or endorsed by
Icom. You install it at your own risk. The full guide, with the backup
and what to do if something goes wrong, is docs/install.md in the source
repository; read it before you start.

What changes on the radio
-------------------------

Only the radio's bootstrap: a small hook is added to it, so that a short
press of POWER starts ShackBox from the card. Icom's firmware stays on the
radio as it is:

  At power-on                                   Starts
  short press, card with ShackBox's BOOT.BIN    ShackBox
  POWER held for 0.5 s                          Icom's stock firmware
  no card, or no valid BOOT.BIN                 Icom's stock firmware

ShackBox never writes the radio's flash or EEPROMs.

This archive holds no Icom code. One file on the card comes from Icom's
official update package, and you make it yourself, on your own computer,
from your own copy of it: the hook package 705SDB40.dat. Do not pass it
on, and do not use one someone else made. FPGA.BIN is no longer needed
(step 1).

You need
--------

- Icom's official firmware for the IC-705, from Icom's website: the .dat
  file in it, for example 705E140.dat. E is the export version, J the
  Japanese one; it must be the version your radio runs (SET > Others >
  Information > Version). Only 705E140.dat has been installed this way.
  705E141.dat (1.41) is UNTESTED: checked on a computer, not yet
  installed on a radio with ShackBox; shackbox-setup takes it only with
  --untested. The hook package is still called 705SDB40.dat.
- Python 3 on Linux, macOS or Windows.
- A FAT32 SD card.
- A backup of the radio first (docs/install.md, "1. Back up the radio").

1. FPGA.BIN: no longer needed
-----------------------------

ShackBox starts on IC-705/FPGATEST.BIN in this archive, when the archive
has it: ShackBox's "fixed2" build of VA3BPF's Open705 FPGA design (MIT
licence). VA3BPF's original puts out the opposite sideband only 14 to 34 dB
down on SSB and data; fixed2 fixes that, and was measured on the
bench. Transmit works on it with no question: ShackBox knows the file by its
SHA-256. On any other FPGATEST.BIN transmit is refused until you allow it at
SET > Function > TX on Test FPGA, at every start. VA3BPF's original is in
the archive too, as IC-705/FPGA/VA3BPF.BIN, for comparison: the radio
only loads FPGATEST.BIN, so to test it copy it over \IC-705\FPGATEST.BIN
and restart (INSTALL.md says how, and how to go back). Stock's FPGA is in the radio's own flash: choose
SET > Function > FPGA: Stock (and restart) to use it, and the radio falls
back to it by itself, and says so, if FPGATEST.BIN is missing or does not
start. Only if you want stock's FPGA.BIN on the card anyway, make it from
your own package, in the folder of this archive:

    python3 tools/decoder/ic705_decode.py 705E140.dat dec
    python3 tools/dsp_split.py dec/dsp.image.bin split

Copy only split/FPGA.BIN to the card. The DSPPROG.BIN next to it is
Icom's own DSP program, not ShackBox's: use the one in IC-705/ of this
archive. Delete dec/ and split/ afterwards.

2. Make the hook package, 705SDB40.dat
--------------------------------------

Only if you want ShackBox to start from the card, and only from your own
official package:

    python3 tools/hook/make_dat.py 705E140.dat tools/hook/hook.bin 705SDB40.dat

It checks the package and refuses anything but the stock 1.40/1.41
bootstrap (a damaged or already patched package, for example). It changes
only the bootstrap; the rest of the package is Icom's, so 705SDB40.dat is
for your radio only. If it stops with an error, no package was written:
do not install anything.

3. Prepare the card
-------------------

    \IC-705\BOOT.BIN                  from IC-705/ in this archive
    \IC-705\APP.BIN                   from IC-705/ in this archive
    \IC-705\DSPPROG.BIN               from IC-705/ in this archive
    \IC-705\WORLD.MAP                 from IC-705/ in this archive
    \IC-705\FPGATEST.BIN              from IC-705/ in this archive (fixed2, the FPGA it loads)
    \IC-705\FPGA\VA3BPF.BIN           from IC-705/FPGA/ in this archive (VA3BPF's original, a spare)
    \IC-705\JS8JSC.BIN               from IC-705/ in this archive, if it is there (the JS8 app's word list)
    \IC-705\FPGA.BIN                  optional: only if you made it in step 1
    \IC-705\705SDB40.dat              the one you made in step 2
    \IC-705\705E140.dat               Icom's official package, to go back

4. Install the hook
-------------------

Use a full battery or a steady DC supply and do not touch the radio while
it updates. A power cut during the update can leave a radio that only a
flash programmer can recover (docs/install.md).

1. MENU > SET > SD Card > Firmware Update, choose 705SDB40.dat,
   confirm. The radio writes it and restarts into the stock firmware.
2. Power down fully and tap POWER (below): ShackBox starts.
3. Check your way back once: switch off, then switch on holding POWER for
   about half a second: the stock firmware starts. Then power down fully
   and tap POWER again.
4. Copy the EEPROM backup ShackBox made at its first start
   (\IC-705\EEPR705.BIN and EEPR706.BIN) off the card. Keep it private.

Power down fully, then power up into ShackBox
---------------------------------------------

Do this after installing the hook, after every update by card reader,
and whenever a tap of POWER starts the stock firmware.

1. Switch the radio off.
2. Unplug the USB cable and the DC supply. The stock firmware never
   fully switches off while either is plugged in, and then the next
   switch-on does not go through the hook.
3. Tap POWER (a short press; do not hold it). ShackBox starts.
4. If the stock firmware starts instead, do a cold start: switch off,
   take the battery off for about 30 seconds (USB and DC still
   unplugged), put it back, and tap POWER again.

Holding POWER for about half a second at switch-on starts the stock
firmware instead: your way back. The stock firmware is never removed.

5. Transmit starts OFF
----------------------

ShackBox starts with transmit turned OFF, after a fresh install and
again whenever its settings are reset. While it is OFF nothing keys the
radio: not the microphone's or a headset's PTT, the console, FT8 or any
other feature. The screen says "transmit is off" instead.

To transmit, turn it on at the radio: SET > Function > Transmit, touch
the row so it reads ON. From then on the radio
remembers it: it stays ON, over a power-off too, until you turn it OFF.
Turn it OFF when you are done testing. After every start only the PTT
and the CW key work at once (one already held down while the radio starts
does nothing until you let it go); everything that keys by itself or from
away waits until you touch the radio. A new install, a settings reset or
a damaged settings file is OFF. Max TX Power is kept.

Next to it, SET > Function > Max TX Power is a ceiling on the output
for every feature and for the RF POWER knob. It starts at 100 % (full
power, the radio's 10 W) on a new install or a settings reset; a value
you set before is kept. Touch the row to step it (1, 2, 5, 10, 25, 50,
100 %). For a first test on the bench, set 1 %: just enough for an SDR
to hear the signal. Earlier betas held every transmission to 10 %; this
build does not. Power by band is not yet calibrated. Test into a dummy
load first, and keep an SDR far enough away (or attenuated) that its
front end is not overloaded.

Transmit is OFF by default: ShackBox never turns it on by itself.

Turning transmit on (at your own risk)
--------------------------------------

ShackBox is beta test firmware, provided as is with no warranty (MIT
licence). You transmit at your own risk. You need an amateur licence and
must keep to your country's bands and power limits; you are responsible
for your signal. This build allows full power (10 W); power by band is
not yet calibrated.

1. Test first into a dummy load at 1 %, with an SDR or spectrum analyser
   (attenuated) watching. Never leave it transmitting unattended.
2. SET > Function > Transmit: touch the row so it reads ON.
3. SET > Function > PTT Lock is OFF at every power-up (since int16.1);
   touch it to ON to keep the microphone's PTT from keying. Transmit OFF
   (step 2) is still the master switch.
4. SET > Function > Max TX Power starts at 100 % (see above); set it to
   1 % for a first bench test. With an FPGATEST.BIN that is not the
   release's, also allow SET > Function > TX on Test FPGA (asked again at
   every start).
5. To stop: SET > Function > Transmit back to OFF.

While it is ON the band plan, the SWR trip (fold-back over 3:1, latched
off over 5:1; clear it at SET > Function > TX Protection), the PA
protection, the 3-minute time-out timer and the watchdogs still hold.
When a keying is refused the screen says why. Report anything odd with
the Beta bug report form:
https://github.com/bwattendorf/ShackBox/issues/new?template=beta-bug.yml
The full steps: docs/install.md, "Turning transmit on".

Going back to stock
-------------------

Install Icom's official package (705E140.dat, or a newer one) with
SET > SD Card > Firmware Update. It writes the stock bootstrap back.

Updating ShackBox
-----------------

Copy the new BOOT.BIN, APP.BIN, DSPPROG.BIN and WORLD.MAP to \IC-705\.
FPGA.BIN and the hook stay. Then power down fully and tap POWER (above).
Over USB, with ShackBox running and the USB cable in:

    python3 tools/ic705_update.py BOOT.BIN APP.BIN DSPPROG.BIN --restart

If the radio then shows the stock firmware, power down fully and tap
POWER.

If it crashes or hangs
----------------------

1. Remove all power: USB, DC and the battery, for about 30 seconds.
2. Put the battery back and tap POWER.
3. Save the evidence first: with the USB cable in,
       python3 tools/ic705_update.py --get LOG.TXT
   (and --get LOG1.TXT to LOG3.TXT, the older ones). They keep what led
   up to the crash. If the tool cannot reach the radio, switch off and
   copy \IC-705\LOG.TXT (and LOG1.TXT to LOG3.TXT) off the card with a
   card reader. If ShackBox still will not start, hold POWER for half a
   second to check the radio under the stock firmware, then reseat the
   card and check its files against SHA256SUMS.txt.
4. Report it with the Beta bug report form (link above). Read the log
   first and remove anything private: it can hold IP addresses (the
   Wi-Fi network's name only as its first letter and length). Never
   attach WIFI.TXT, EEPROM files or a settings backup.

The full steps, with settings recovery: docs/install.md, "Recovering
from a crash or hang".

Licences
--------

THIRD_PARTY_NOTICES.txt has the notices of every part inside these files.
ShackBox is free for hobby use. APP.BIN contains files whose licence
forbids commercial use without their author's written permission, so it
may not be sold, or used or passed on for commercial purposes.
SHA256SUMS.txt lists the checksum of every file in this archive.
