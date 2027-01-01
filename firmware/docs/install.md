# Installing ShackBox on the radio

[中文](install.zh.md)

ShackBox is a fork of va3bpf's [Open705](https://github.com/va3bpf/Open705)
(MIT licence): the SD-card start, the hook, the DSP program and the
drivers are Open705's work. "Open705" on this page means that
upstream project (its test FPGA, its notes); the firmware you install is
ShackBox.

Read all of this before you start. You install it at your own risk.

## What changes on the radio

Only the **bootstrap**, the first 64 KiB of the radio's main flash. The
hook (`hook/`) goes in there, installed by the radio's own firmware
updater as part of a patched official package. Everything else stays as
it is:

- the stock firmware stays in flash and starts as before when you hold
  POWER, or when no card with `BOOT.BIN` is in the slot;
- ShackBox's programs (`BOOT.BIN`, `APP.BIN`, `DSPPROG.BIN`) and Open705's
  FPGA (`FPGATEST.BIN`)
  live only on the SD card;
- ShackBox never writes the radio's flash or EEPROMs. It reads the EEPROM,
  and keeps its own settings in `\IC-705\SETTINGS.BIN` on the card.

The risky moment is the install itself. The updater rewrites the
bootstrap, and nothing on the radio can recover a damaged bootstrap.
If the power fails while it is written, or the hook faults before it can
hand over, the radio does not start at all. Then the only fix is a flash
programmer on the opened radio (see "If the radio does not start"). That
is why the backup comes first.

## 1. Back up the radio

Back up before you install anything. These are the radio's own data, and
some of it you cannot get anywhere else:

| What | Chip | Why you need it |
|---|---|---|
| Main flash, 16 MiB (`IC704_ARM.bin`) | IS25LP128 | the bootstrap and the firmware: what a programmer writes back to a radio that does not start |
| EEPROM, 2 × 128 KiB (`IC705_EEPROM.bin`, `IC706_EEPROM.bin`) | I²C EEPROMs | this radio's calibration (RF, touch screen) and its settings. No Icom package has them |
| DSP/FPGA flash, 2 MiB (`IC553_DSP_FPGA.bin`) | IS25LP016D | for completeness |
| WLAN flash, 4 MiB (`WLAN_FLASH.bin`) | Macronix SPI NOR | for completeness; may hold Wi-Fi settings and the MAC address |

Make the backup with
[ic705-backup-firmware](https://github.com/Curium-3391/ic705-backup-firmware):
it turns your official package into a firmware that reads all five chips
to the SD card, twice, checks both reads with SHA-256, and writes nothing.
At the time of writing it supports `705J140.dat` (Japanese radios); for
the export version (`705E140.dat`) it needs a port to that version's
addresses. Follow its README, check the files with its
`tools/verify_b5_backup.py`, then install your official package again.

Also save the settings the stock way: SET > SD Card > Save Setting.

Once it runs, `APP.BIN` also copies the two EEPROMs to the card by itself
(`EEPR705.BIN`, `EEPR706.BIN`; `docs/card.md`, The EEPROM backup): a
second copy, not a replacement for the one above.

Keep the backup off the card, in two places. It is private: the EEPROM
holds this radio's calibration and the WLAN flash may hold network
settings. Do not publish it.

## 2. Make the patched package, 705SDB40.dat

**The short way:** put `705E140.dat` in `firmware/` (point 2 below) and
run `python3 build.py` (`README.en.md`, Building). It does this step and
the next one, compilers included, and puts every file for the card in
`build/card/IC-705/`. What follows is what it does, step by step.

This repository holds no Icom firmware. You make the package that the
radio installs yourself, from Icom's official one, on your own computer.

You need Linux, macOS or WSL on Windows, with `arm-none-eabi-gcc`
(Debian and Ubuntu: `sudo apt install gcc-arm-none-eabi`) and
`python3`. Nothing else: the decoder in `decoder/` uses only Python's
standard library.

1. Download the official firmware for the IC-705 from Icom's website, and
   take `705E140.dat` out of the download. `E` is the export version (US,
   Europe and others), `J` the Japanese one; it must be the one your radio
   runs (SET > Others > Information > Version).
2. Put it in `firmware/` at the top of this repository. Git ignores that
   folder, so it never ends up in a commit:

   ```
   firmware/705E140.dat
   ```

3. Build the hook and the package:

   ```sh
   sh hook/build.sh firmware/705E140.dat
   ```

   This compiles the hook (`hook/hook.bin`, about 8 KB) and writes
   `hook/705SDB40.dat`, the same size as the official package. It ends
   with a line like

   ```
   705SDB40.dat: hook 8476 bytes, md5 45b0eccb..., sha256 f656f60a...
   ```

   (`SDB` for "SD boot", `40` for the firmware it was made from, 1.40.
   Made from `705E141.dat`, version 1.41, it has the same name.)

What `hook/make_dat.py`, which `build.sh` runs, does with your package:

- it checks the package's own MD5 and refuses a damaged one;
- it decodes the package and checks that its bootstrap is exactly the
  stock one of 1.40/1.41 (by MD5). Any other bootstrap, for example a
  package that is already patched, is refused;
- it changes the bootstrap in three places and puts the hook in its free
  space at `0x5000`. The firmware itself, the DSP/FPGA image and the rest
  of the package stay as they are;
- it encodes the package again with a new MD5, then decodes the result
  and checks that the bootstrap in it is the one it meant to write.

If it stops with an error, no package was written: do not install
anything. Only `705E140.dat` has been installed on a real radio this way.
`705E141.dat` (version 1.41, what Icom's site offers now) is **untested**:
checked on a computer, not yet installed on a radio with the hook. Its
bootstrap is the stock one, its FPGA bitstream, DSP and WLAN parts are
the same as 1.40's (only Icom's main program differs), and `make_dat.py`
makes and checks its `705SDB40.dat`. `shackbox-setup` accepts it only
with `--untested`.

## 3. Build the card's programs

See "Building" in the `README.en.md`. You end up with:

| File | From |
|---|---|
| `BOOT.BIN` | `src/build/BOOT.BIN` |
| `APP.BIN` | `src/build/app/APP.BIN` |
| `DSPPROG.BIN` | `src/build/dsp/DSPPROG.BIN` |
| `FPGATEST.BIN` | the FPGA the radio loads, the default: ShackBox's "fixed5" build of VA3BPF's Open705 FPGA design (MIT), SHA-256 `30cca942ffe9130e79aa16b7bde6c0697637442d9c1a2e61fe381c67b72e20ec`; source on branch `fpga-fixed5` (ShackBox changed `rtl/sport_in.sv`, each transmit I paired with the same frame's Q, and `rtl/tx.sv`, its CIC re-phased only while unkeyed; the sideband fix is checked in simulation, bench measurement pending), or `fpga/build/trx/FPGA.BIN` built yourself |
| `FPGA/VA3BPF.BIN` | optional spare for comparison testing: VA3BPF's original, the `FPGATEST.BIN` of [Open705 v0.3.0](https://github.com/va3bpf/Open705/releases/tag/v0.3.0) (also in 0.4.0 to 0.6.0), SHA-256 `64aeef0a5acb592c26932a5cd38c5859d08ac113ad4afdc9a50e7f5200005f65`. The radio never loads it from `FPGA\`: to test it, copy it over `\IC-705\FPGATEST.BIN` and restart (or `python3 tools/ic705_update.py IC-705/FPGA/VA3BPF.BIN=FPGATEST.BIN --restart`); copy fixed5 back the same way |
| `JS8JSC.BIN` | optional: the JS8 app's dictionary, made by `tools/js8jsc` (docs/JS8.md of the repository) |
| `FPGA.BIN` | optional: stock's FPGA, from your official package, below |

### FPGA.BIN (optional)

ShackBox starts on Open705's FPGA, `FPGATEST.BIN`, by default. Stock's
FPGA (Icom's) is still there for when you choose SET > Function > FPGA:
Stock, or when `FPGATEST.BIN` is missing or does not start: the screen
and the log then say so, and stock's loads from `FPGA.BIN` on the card if
it is there, else from the radio's own DSP/FPGA flash, which already holds
it. So `FPGA.BIN` is no longer needed. If you want it on the card anyway,
it is not in this repository; you take it from the same official package:

```sh
python3 decoder/ic705_decode.py firmware/705E140.dat /tmp/dec
python3 tools/dsp_split.py /tmp/dec/dsp.image.bin /tmp/card
```

1. `ic705_decode.py` decodes the whole package into `/tmp/dec`. Among
   its files is `dsp.image.bin`, 2 MiB: the image of the DSP/FPGA flash
   (IC553), as the updater writes it to the radio.
2. `dsp_split.py` cuts the two programs out of that image. It prints

   ```
   DSPPROG.BIN  tag 30601120, 144348 bytes
   FPGA.BIN     tag 30001010, 348812 bytes
   ```

   (the numbers for `705E140.dat`).

Copy only `/tmp/card/FPGA.BIN` to the card. The `DSPPROG.BIN` next to it
is Icom's own SHARC program, not ShackBox's: use
`src/build/dsp/DSPPROG.BIN` instead.

The `IC553_DSP_FPGA.bin` from your backup (step 1) is the same 2 MiB
image read from the radio itself, so `dsp_split.py` takes it as well.

Both files are Icom's code: keep them out of the repository and do not
pass them on. `/tmp/dec` can be deleted afterwards.

## 4. Prepare the card

On a FAT32 card:

```
\IC-705\BOOT.BIN
\IC-705\APP.BIN
\IC-705\DSPPROG.BIN
\IC-705\FPGATEST.BIN              Open705's FPGA, the default
\IC-705\705SDB40.dat              the patched package, where the updater looks
\IC-705\705E140.dat               the official package, to go back
```

## 5. Install the hook

1. Use a full battery or a steady DC supply. Do not touch the radio while
   it updates.
2. MENU > SET > SD Card > Firmware Update, choose `705SDB40.dat`,
   confirm. The radio writes the package and restarts into the stock
   firmware. That restart does not start the card: the hook starts it
   only after a switch-on with POWER.
3. Power down fully and tap POWER (below): ShackBox starts from the card.
4. Check your way back once: switch off, then switch on holding POWER for
   about half a second: the stock firmware starts. Then power down fully
   and tap POWER again.
5. Copy the EEPROM backup that ShackBox made at this first start
   (`\IC-705\EEPR705.BIN`, `EEPR706.BIN`) off the card.

### Power down fully, then power up into ShackBox

Do this after installing the hook, after every update by card reader, and
whenever a tap of POWER starts the stock firmware.

1. **Switch the radio off.**
2. **Unplug the USB cable and the DC supply.** The stock firmware never
   fully switches off while either is plugged in, and then the next
   switch-on does not go through the hook.
3. **Tap POWER** (a short press; do not hold it). ShackBox starts: its
   start screen, then the radio.
4. **If the stock firmware starts instead, do a cold start:** switch off,
   take the battery off for about 30 seconds (USB and DC still unplugged),
   put it back, and tap POWER again.

**Holding POWER for about half a second at switch-on starts the stock
firmware instead.** That is your way back; the stock firmware is never
removed. The normal hook shows nothing on the POWER LED; the
[diagnostic hook](#the-diagnostic-hook-and-its-led-codes) blinks why it
did not start the card.

From now on:

| At power-on | Starts |
|---|---|
| short press, card with a valid `BOOT.BIN` | ShackBox |
| POWER held for 0.5 s | stock firmware |
| no card, or no valid `BOOT.BIN` | stock firmware |

**After the stock firmware, mind the cables.** If the stock firmware was
running and you switch off while a DC supply or a USB cable is plugged
in, the next switch-on starts the stock firmware again, even with a
short press. The stock firmware does not switch fully off while external
power is there, so that switch-on does not go through the hook. To start
ShackBox, unplug both the DC supply and the USB cable, then switch off
and on again with a short press.

If ShackBox was running last time, a short press starts it again, with
or without cables. But with a DC supply or a USB cable in, ShackBox does
not switch fully off either: it stays awake to charge the battery and
run the CHARGE light. Holding POWER then starts ShackBox again, not the
stock firmware (our bug, #271). To start the stock firmware, unplug both
cables, wait 5 seconds, then switch on holding POWER.

### Transmit starts OFF

ShackBox comes with transmit turned **OFF**: on a new install, after a
settings reset, after an update from an older version, and when the
settings on the card are damaged. While it is OFF nothing keys the radio:
not the microphone's or a Bluetooth headset's PTT, the console's
`tx on`, FT8 or any other feature (WSPR, CW, RTTY, APRS, the BBS and the
digipeater too, as they come). The screen says "transmit is off"
instead, and the console's raw register and DAC writes (`mw`, `dsp w`,
`dsp dac`, `dsp f40`/`f24`, `tx sub`, `tx subcmd`) are refused.

To transmit, turn it on at the radio: **SET > Function > Transmit**,
touch the row so it reads ON. The radio remembers it from then on, ON or
OFF. After every start, whatever keys by itself or from away still waits
for a touch on the radio and must be started again by hand. Max TX Power
is kept. The SWR trip, the heartbeat watchdog, the band plan,
the time-out timer and the rest of docs/TX_WATCHDOG.md still hold.

Next to it, **SET > Function > Max TX Power** is a ceiling on the output
that no feature, console word or knob goes above, RF POWER included. It
starts at **100 %** (full power, the radio's 10 W) on a new install or a
settings reset (Bruce's decision, 2026-12-24); a value you set before is
kept. Touch the row to step it (1, 2, 5, 10, 25, 50, 100 %). For a first
test on the bench, set 1 %: just enough for an SDR to hear the signal and
check its deviation and spectrum. Earlier betas held every transmission to
10 %; this release does not. Power by band is not yet calibrated (the
radio's Po meter reads high at low power). Test into a dummy load first,
and keep the SDR far enough away, or attenuated, that its front end is not
overloaded.

(Transmit is remembered since 2026-12-26; builds from 2026-12-22 to then had
it OFF at every start.)

### Turning transmit on (at your own risk)

> **Read this first.** ShackBox is beta test firmware. It is provided as
> is, with no warranty (MIT licence). **You transmit at your own risk.**
> You need an amateur licence, and you must keep to your country's bands
> and power limits. You are the control operator and responsible for your
> signal. This release allows full power (10 W). Power by band is not yet
> calibrated.

**Before you go on the air**

- Transmit first into a **dummy load**, at the lowest power: set Max TX
  Power to 1 % (it starts at 100 % on a new install).
- Watch the signal with an SDR or a spectrum analyser: deviation,
  bandwidth and spurs. Keep it attenuated, or far enough away, that its
  front end is not overloaded.
- Never leave the radio transmitting unattended.

**How to turn it on**

1. MENU > SET > Function > **Transmit**: touch the row so it reads ON.
2. SET > Function > **PTT Lock** is OFF at every power-up (since int16.1).
   Touch it to ON to keep the microphone's and a Bluetooth headset's PTT
   from keying; Transmit OFF stays the master switch.
3. SET > Function > **Max TX Power** starts at 100 % (full power) on a
   new install; a value you saved before is kept. It is a ceiling for
   every feature and for the RF POWER knob. Touch the row to step it: 1,
   2, 5, 10, 25, 50, 100 %, then round to 1 % again.
4. On the release's own Open705 FPGA (SET > Function > FPGA: Open705, the
   default; known by its SHA-256) transmit works with no question. On any
   other `FPGATEST.BIN` ("Open705 (test)", TEST FPGA in the status bar)
   every keying is refused until you allow it at SET > Function > **TX on
   Test FPGA** (with a confirm), again at every start. To transmit on stock's FPGA instead, choose SET > Function > FPGA: Stock and
   restart.

Transmit stays as you left it, and so does Max TX Power. Some transmit
features stay locked in this build whatever the switch says
(`docs/TX_WATCHDOG.md` lists every path).

**What still protects you while it is ON**

- **Band plan:** keying is refused outside an amateur band the IC-705 can
  use (SET > Function > TX Band Plan).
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
  have their own limits on key-down time, tries and key-ups an hour, and
  stop after 10 minutes with no touch on the radio
  (`docs/TX_WATCHDOG.md`).
- When a keying is refused, the screen says why: for example "transmit is
  off (SET > Function)", "PTT Lock is on", "high SWR (latched)", "outside
  the amateur band" or "test FPGA, not allowed yet".

**Turning it off again**

SET > Function > Transmit: touch the row so it reads OFF. Turning it off
during a transmission ends the transmission. Step Max TX Power round to
1 % again.

If anything looks wrong (the power, spurs, a refusal you did not expect,
a transmission that did not stop), turn Transmit OFF and report it with
the **Beta bug report** form:
<https://github.com/bwattendorf/ShackBox/issues/new?template=beta-bug.yml>.

## 6. Updating ShackBox

New versions only change files on the card; the hook and `FPGA.BIN`
stay, and the radio's flash is not touched again. Copy the card's
`\IC-705` and `\SHACKBOX` folders to your computer first.

- **With a card reader:** switch off, take the card out, copy `BOOT.BIN`,
  `APP.BIN` and `DSPPROG.BIN` (and `WORLD.MAP` from a release) to
  `\IC-705`, put the card back, then
  [power down fully and tap POWER](#power-down-fully-then-power-up-into-shackbox).
- **Over USB**, card in the radio, with ShackBox running and the USB
  cable in: the tool sends the files, then restarts ShackBox with them.

```sh
python3 tools/ic705_update.py BOOT.BIN APP.BIN DSPPROG.BIN --restart
```

(Or start the tool with `--run` first, then switch the radio on with the
USB cable in: `BOOT.BIN`'s remote mode, `docs/card.md`.) After a USB or
Wi-Fi update the radio restarts by itself. If it then shows the stock
firmware, or nothing,
[power down fully and tap POWER](#power-down-fully-then-power-up-into-shackbox).

Once the radio is on Wi-Fi (MENU > SET > WLAN Set, or `wifi join SSID
PASSWORD` on the USB console), the same goes over the network, with no
cable: `--host` takes the radio's name, `ic705.local` (mDNS; `NAME` in
`WIFI.TXT`), or the address shown on the WLAN Set page, and `--restart`
starts the new `APP.BIN` at once.

```sh
python3 tools/ic705_update.py --host ic705.local src/build/app/APP.BIN --restart
```

Add `--password` with the `CONSOLE_PASSWORD` from `WIFI.TXT`. It is
required: with none set, port 7050 sends the tool away and the web page
below is closed, so that nobody else on the network can see or drive the
radio.

A browser opened at `http://ic705.local/` asks for the console password,
then shows the radio's own page: its
front panel laid out as the IC-705's: its screen as it changes, to be
touched and dragged with the mouse (the wheel turns the main dial), its keys
and knobs (drag or wheel to turn, click to push), the receive audio (AUDIO,
in the speaker grille), and below it the console (the log, then commands as
on USB).

With `TCI=ON` in `WIFI.TXT` (or `wifi tci on` on the console), programs that
speak TCI reach the radio at `ws://ic705.local:40001/`: they can read and
set the frequency and mode, read the S-meter and take the receive audio.
It is receive only: a command that would transmit is refused. TCI has no
password, so anyone on the network can tune the radio and listen; leave it
off on a network you do not trust. To check it from a PC:

```sh
python3 tools/tci_rxcap.py --host ic705.local --seconds 10 rx.wav
```

## Going back to stock

Install the official package (`705E140.dat`, or a newer one from Icom)
with SET > SD Card > Firmware Update. It writes the stock bootstrap back
and the hook is gone. Installing any later official update does the same.

## If something goes wrong

| What you see | What to do |
|---|---|
| ShackBox crashes or hangs | It goes back to `BOOT.BIN` in remote mode by itself and shows why. Send a fixed `APP.BIN` with `--run`, or switch on holding POWER for the stock firmware. See [Recovering from a crash or hang](#recovering-from-a-crash-or-hang) |
| ShackBox does not switch off | Hold POWER for 1 s; if that does not work either, take the battery off |
| A short press starts the stock firmware, though the card is in | The stock firmware ran last and was switched off with DC or USB plugged in, or the radio restarted by itself (after an update, say). With a hook older than `hook-usb-wake`, plugging USB into a radio ShackBox switched off does it too ([BOOT_USB.md](BOOT_USB.md)). [Power down fully and tap POWER](#power-down-fully-then-power-up-into-shackbox); if the stock firmware still starts, the cold start there (battery off for about 30 seconds) |
| ShackBox starts but you want stock now | Switch on holding POWER, or take the card out |
| The stock firmware behaves oddly | Install the official package again |
| Settings or calibration are wrong | ShackBox does not write the EEPROM. Try SET > SD Card > Load Setting with your saved settings first. For the calibration, the only way back is to write `IC705_EEPROM.bin` and `IC706_EEPROM.bin` to the two EEPROM chips with a programmer (not tried yet) |
| The radio does not start at all, with or without card, with or without holding POWER | See below |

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
2. **Put the battery back and tap POWER.** ShackBox starts.
3. **Save the evidence before anything else.** With the USB cable in,
   copy the log off the card:

   ```sh
   python3 tools/ic705_update.py --get LOG.TXT
   python3 tools/ic705_update.py --get LOG1.TXT     # and LOG2.TXT, LOG3.TXT, the older ones, if there
   ```

   ShackBox writes its log to the card as it runs, and after a crash its
   boot stage saves what was still in memory first, so the log keeps what
   led up to it. A battery pull loses only the last few seconds. `get`
   works in BOOT.BIN's remote mode too ([card.md](card.md), *The log for a
   bug report*). If the tool cannot reach the radio, switch off, take the
   card out and copy `\IC-705\LOG.TXT` (and `LOG1.TXT` to `LOG3.TXT`) with
   a card reader.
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
(Transmit OFF, Max TX Power 100 %). It saves a change about 5 s after the last one, and
SET > Function > Transmit at once, so a crash or a battery pull loses only
the last seconds' changes, not the file. **Transmit starts ON only if both
files are there, good, and say ON**; turned OFF, it is written to both. To
restore:

- **SET > SD Card > Load copy**, if you made one with **Save copy**
  (`\IC-705\SETBAK.BIN`). Then switch off and on.
- Or, with the radio off, copy `SETTINGS.BIN` and `SETTINGS.BAK` back to
  `\IC-705\` from your own copy of the card.
  The two from another radio, or an old copy of both, bring their own
  Transmit with them: look at SET > Function > Transmit after the first
  start. (One of the two alone starts OFF; sent with the console's `put`
  instead of a card reader, a file always arrives OFF.)

**Report it**

Use the **Beta bug report** form:
<https://github.com/bwattendorf/ShackBox/issues/new?template=beta-bug.yml>.
Say which build, what you were doing and what you saw, and add the photo.
**Read the log before you attach it, and remove anything private:** the
log can hold IP addresses (never the Wi-Fi network's name: only its
first letter and length), and may hold call signs, grid squares or places
you would rather not publish. Remove serial numbers too. **Never attach `WIFI.TXT`, the EEPROM files (`EEPR705.BIN`,
`EEPR706.BIN` and their dated copies) or a settings backup.**

**Last resort: back to stock for good**

Under Icom's firmware: MENU > SET > SD Card > Firmware Update, and choose
your own Icom package (`705E140.dat` or `705E141.dat`; `shackbox-setup` put
a copy in `\IC-705\`) or a newer official one. It writes the stock
bootstrap back and the hook is gone. ShackBox never changed your
calibration or Icom's settings. Keep the EEPROM backups made at the first
start (`EEPR705.BIN`, `EEPR706.BIN` and the dated copies) safe and
private: they are your radio's own calibration.

### If the radio does not start

The bootstrap is damaged: the install was cut off, or the hook faults
before it can start anything. No firmware runs, so no updater either.

1. Open the radio and find the main flash, IS25LP128 (SOIC-8) on the main
   unit.
2. Write `IC704_ARM.bin` from your backup to it with an SPI flash
   programmer (3.3 V). With a test clip in circuit, the CPU may need to
   be held in reset; otherwise take the chip off the board.
3. The radio starts as it was when you made the backup. Install the
   official package if you want stock.

JTAG, or the RZ/A1H's boot mode pins, are other ways in. None of these
has been needed or tried on a radio so far.

### The diagnostic hook and its LED codes

The normal hook (`705SDB40.dat`) shows nothing on the POWER LED. To see
why a tap of POWER does not start the card, build the diagnostic hook
(`DIAG=1 sh hook/build.sh firmware/705E140.dat`, or `shackbox-setup
--diag`) and install `705SDB4D.dat` the same way. Then, at each switch-on:

- **A tap of POWER:** the POWER LED stays on for about 3 seconds, then the
  card's program starts. If it cannot start one, it blinks a code instead
  (a group of flashes for each number, the code shown twice), then starts
  the stock firmware.
- **Two short flashes:** a restart that was not a POWER switch-on (right
  after an update, say). The stock firmware starts:
  [power down fully and tap POWER](#power-down-fully-then-power-up-into-shackbox).
- **POWER held for half a second:** the stock firmware at once, no
  flashes.

The codes are in `hook/README.md`. Install `705SDB40.dat` again
afterwards.
