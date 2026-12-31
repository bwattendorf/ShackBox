# On the laptop: build, emulator, radio

**Changing a radio's firmware is at the owner's risk.** It can leave a radio
that has to go to Icom for repair. Do the steps in order, and do not go on
from one that failed. Nothing here has been done yet with a real firmware
file.

For the original IC-7300, firmware 1.43 only.

## 1. Get the tools

Windows 11, Python 3.14, Git, Rust, and the Arm GNU Toolchain
(`arm-none-eabi-gcc` on the PATH; JJ1BBY uses 14.3.Rel1). In PowerShell:

```powershell
mkdir C:\7300; cd C:\7300
git clone -b cloud/ic7300 https://github.com/bwattendorf/ShackBox shackbox
git clone https://github.com/JJ1BBY/ic_cfw_apps
git clone https://github.com/JJ1BBY/ic705-emulator
git -C ic_cfw_apps checkout 21cd2a48
rustup toolchain install 1.97.0 --target armv7a-none-eabihf
cd ic_cfw_apps
python -m venv .venv
.venv\Scripts\python -m pip install -r requirements.txt -r ..\ic705-emulator\requirements.txt
```

Then build the faster, patched Unicorn (section 6 of the emulator's README).
Without it the emulator can calculate wrongly.

## 2. Get your own firmware file

Download 1.43 for the IC-7300 yourself from
[Icom's page](https://www.icomjapan.com/support/firmware_driver/4800/), under
its terms. Put `7300_143.dat` in both places:

- `C:\7300\ic_cfw_apps\work\firmware\`
- `C:\7300\ic705-emulator\work\ic7300\`

Never commit, upload or pass on this file, or anything made from it:
`mod.dat`, flash and EEPROM images, snapshots.

## 3. Build the apps

In `C:\7300\ic_cfw_apps`:

```powershell
$env:RUSTUP_TOOLCHAIN = "1.97.0"
.venv\Scripts\python ..\shackbox\ic7300\tools\build.py --sdk .
```

It ends with nineteen lines of sizes, close to those in the README. Then, with
your firmware file:

```powershell
$m = "..\shackbox\ic7300\out\mods"
.venv\Scripts\python -m tools.ic705mod build --dat work\firmware\7300_143.dat --mod $m\shackbox_wwv --mod $m\shackbox_hell --mod $m\shackbox_jt9 --mod $m\shackbox_ncdxf --mod $m\shackbox_ale --mod $m\shackbox_skimmer --mod $m\shackbox_jt65 --mod $m\shackbox_navtex --mod $m\shackbox_dsc --mod $m\shackbox_selcal --mod $m\shackbox_rtty --mod $m\shackbox_psk --mod $m\shackbox_wspr --mod $m\shackbox_fax --mod $m\shackbox_olivia --mod $m\shackbox_cw --mod $m\shackbox_sstv --mod $m\shackbox_ft8 --mod $m\shackbox_grayline --split --sd --out work\out\7300
```

`work\out\7300\` now holds `mod.dat` (for the radio), `MODS\` (the apps) and
`report.json`. The two belong together: a new `mod.dat` needs its own new
`MODS\`.

## 4. The emulator

In `C:\7300\ic705-emulator`, with ic_cfw_apps' Python. Once, to make the
radio's memory image:

```powershell
$py = "..\ic_cfw_apps\.venv\Scripts\python"
& $py -m tools.ic7300dat flash work\ic7300\7300_143.dat work\ic7300\7300_143.flash.bin
& $py -m emu_unicorn.bootcheck work\ic7300\7300_143.flash.bin --eeprom empty --save-eeprom work\ic7300\eeprom_after_init.bin
& $py -m emu_unicorn.gui work\ic7300\7300_143.dat --eeprom work\ic7300\eeprom_after_init.bin
```

The last one opens the plain radio. In its Settings, make the SD card image, 1 GB or larger
(`work\emu_gui7300_sd.img`), then close it. Now ours:

```powershell
& $py -m tools.rza1h.fat32 work\emu_gui7300_sd.img put ..\ic_cfw_apps\work\out\7300\MODS IC-7300
& $py -m emu_unicorn.gui ..\ic_cfw_apps\work\out\7300\mod.dat --eeprom work\ic7300\eeprom_after_init.bin --sd work\emu_gui7300_sd.img
```

A long press of QUICK opens the list of apps. For each of the nineteen (five pages of the list),
check:

1. It opens, and the page looks like the pictures `cargo test` makes in
   `ic7300\out\pages\`.
2. HELP opens and closes. Every button answers.
3. WWV's and JT9's band buttons change the frequency. EXIT puts it back.
4. After EXIT the radio's own screen, touch, keys and dial work.
5. Open and close it 20 times: it still opens, with no message about memory.
6. Take the card out in the emulator and touch SAVE: a clear message.
7. MENU, FUNCTION, M.SCOPE and EXIT keys leave the app.

The emulator has no receiver, so it can not show that a signal decodes.

**Stop here if anything failed.**

## 5. The radio, only when section 4 is clean

Before:

- Write down the radio's settings, and save them to the card with the radio's
  own menu.
- Dummy load on the antenna socket, microphone unplugged. Our apps never
  send, but this is changed firmware.
- 13.8 V supply that will not drop out.
- Read section 5 and 6 of
  [JJ1BBY's README](https://github.com/JJ1BBY/ic_cfw_apps#readme).

The radio keeps two copies of its firmware and runs one. An update writes
the other. So:

**Always update from the original firmware, never while the changed one
runs.** Otherwise the original copy is overwritten, and the way back is gone.

1. Format an SD card in the radio.
2. Copy `mod.dat` and the folder `MODS` into the card's `IC-7300` folder.
3. Look at the version screen: Main CPU 1.43, and no "CFW" in it.
4. Update with `mod.dat`, as the radio's manual says. Do not switch off, and
   leave the card in, until the usual screen is back.
5. The version screen now shows "CFW".

Then receive only, with an antenna, for each app: the list in section 4
again, and these:

- **WWV** on 10 MHz, AM, widest filter, at least 5 minutes. Does it find the
  time? If it hears the station well by ear and never finds it, the 100 Hz
  time code is probably filtered out: write that down.
- **HELL** on any Hell signal.
- **JT9** on 14.078 MHz by day, widest USB filter, 15 minutes. How many
  seconds after 50 do messages appear?
- Any WRONG SOUND SPEED message.
- Does a band button change the mode?

Write each result into the table in [README.md](README.md), with the date.

## 6. Back to Icom's firmware

1. Switch the radio off.
2. Hold POWER while switching on. Let go about 3 seconds after the screen
   appears, and within 30 seconds.
3. The radio restarts by itself on the original firmware. The version screen
   no longer shows "CFW".

JJ1BBY reports this checked on a real IC-7300. To use the apps again, update
with `mod.dat` again from the original side.

If the radio misbehaves: switch off, take the card out, switch on. No app
loads without the card. Then do the three steps above.
