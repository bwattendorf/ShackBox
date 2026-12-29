# USB plugged into a switched-off radio starts the stock firmware

Found by Bruce on 2026-12-20 (int16.3, FPGA fixed2): with the USB cable
plugged into a radio that ShackBox had switched off, the next tap of POWER
started the stock firmware, though the card was in. The same evening a
switch-off with the cable already in did the same. Fixed in the hook
(branch `hook-usb-wake`); not yet installed on a radio.

Sources: the hook (`hook/`), `src/drivers/power.c`, `src/drivers/usb.c`,
`src/drivers/charger.c`, [ic705/BOARD.md](ic705/BOARD.md),
[ic705/IO_MAP.md](ic705/IO_MAP.md), [install.md](install.md), and the
emulator notes in `hook/README.md`. No new reading of Icom code was done.

## How a start is decided

1. Every start of the chip, a reset or a wake from deep standby, runs the
   stock loader from flash, and the loader calls the hook.
2. The hook starts `\IC-705\BOOT.BIN` only on a POWER wake: DSFR bit 10
   (PWRK, P8_7) set. Anything else went straight to the stock firmware.
3. ShackBox switches off as the stock firmware does (`power_off()`): the
   rails off, DSSSR = PWRK alone (only POWER may wake the chip), falling
   edge, DSFR cleared, STBCR1 = deep standby, WFI. A tap of POWER then
   wakes the chip with DSFR bit 10, the hook runs, and ShackBox starts.
   This works on every normal switch-off.

## What the stock firmware does with USB power

- [install.md](install.md) already says it, from use: "The stock firmware
  never fully switches off while either [USB or DC] is plugged in, and
  then the next switch-on does not go through the hook."
- The stock firmware switches the USB hub's supply (UPWS) on when P3_9
  (the socket's VBUS) goes low, and P3_9 is one of the chip's
  deep-standby cancel sources (IO_MAP.md).
- Its charger code has a second column of charge currents "while off"
  (192..960 mA; IO_MAP.md, Battery charger): it charges with the radio
  "off", the CPU running and the screen dark.
- On a start without any wake factor and without power, it goes straight
  back to deep standby (BOARD.md, Cold start). With USB power it stays up.

So once the stock firmware is running on USB power, a tap of POWER goes to
that running program: there is no reset, the loader and the hook never
run, and the stock firmware simply switches itself "on".

## The cause

**Proven (from the code):** any start of the chip that is not a POWER wake
hands over to the stock firmware (hook.c, before this fix). With USB in,
the stock firmware stays running and takes the next tap of POWER. Both of
Bruce's observations need nothing more than one start without DSFR bit 10
while the cable is in.

**Suspected, not measured:** what makes that start. ShackBox's switch-off
arms only POWER, so a plain VBUS cancel of deep standby should not happen.
The likely candidates:

- a chip reset (DSFR 0) when the cable goes in: the BQ25713 changes its
  power path as the adapter appears (battery to VBUS through its
  converter), and a dip on the always-on H3R3V that feeds the CPU would
  trip the reset supervisor (IC111);
- the same reset happening during or right after a switch-off with the
  cable already in (Bruce's second case), while the charger is charging;
- a deep-standby cancel source we do not know is active.

Either way the hook saw a start that was not a POWER wake. The fix below
does not depend on which.

How to tell on the bench, with the diagnostic hook from this branch
(`705SDB4D.dat`): after plugging the cable into a switched-off radio, three
short flashes of the POWER LED mean the chip did start (and the new hook
put it back to sleep). No flashes means nothing woke the chip, and the
cause must be elsewhere.

## "Wake sources armed at the last switch-off: none"

ShackBox's start log (`src/app/start_why.c`) printed DSSSR, as read when
APP.BIN starts, as "wake sources armed at the last switch-off". On the
radio it read "none" even after a normal ShackBox switch-off and a POWER
wake.

- `power_off()` is right: a POWER wake (DSFR bit 10) can only happen if
  PWRK was armed in DSSSR when the chip went into deep standby. The start
  that logged "none" after a POWER wake is itself the proof that it was
  armed.
- The log line was wrong. DSSSR is cleared somewhere between the
  switch-off and APP.BIN: by the chip as it leaves deep standby, or by the
  stock loader as it handles the wake (it runs before the hook). Which one
  is not known; the emulator keeps it (BOARD.md, Deep standby in the
  model), so it would show "POWER" there.
- Fixed: the line now reads "wake sources left set (DSSSR)" (the header
  says it is not what was armed), with a test that the longest usual line still
  fits main.c's 256-byte buffer, register values included.

## The fix: the hook (decide.h, hook.c)

On a start that is **not** a POWER wake, the hook now reads P3_9 (VBUS)
as a GPIO, the way `drivers/usb.c` does: its input buffer on, five reads
1 ms apart.

| Start | USB cable | Before | Now |
|---|---|---|---|
| POWER wake | any | the card (hold 0.5 s or no card: stock) | the same, unchanged |
| not a POWER wake | in (5 of 5 reads low) | stock, which stays up on USB | deep standby, POWER armed |
| not a POWER wake | out | stock | stock, unchanged |

The way into deep standby is ShackBox's own `power_off()`, register for
register (`hook_standby_steps` in `decide.h`): POWER's input buffer, L2
cache standby, DSCTR 0, DSSSR = PWRK, DSESR falling edge for PWRK, DSFR
read then 0, the chip's watchdog stopped (WRCSR.WOVF kept for BOOT.BIN's
log), GIC CPU interface off, STBCR1 = 0xC0, WFI. It runs through the
hook's existing `start_program()`, as a program from the card would: the
data cache cleaned, the MMU and caches off (the loader's map covers
neither the L2 controller nor the GIC). The diagnostic hook flashes three
times before it sleeps.

Why only with the cable in: a start that is not a POWER wake also happens
after a firmware update, after a watchdog reset and when a battery goes
in. Without the cable those keep their old behaviour, so the update path
and the recovery paths are unchanged. A one-line change in `hook_decide()`
would sleep on every such start (and would also cover DC, below), at the
cost of the stock firmware's own power-up after those starts.

Tests: `sh hook/test.sh` (run by `hook/build.sh` first) checks the
decision for every DSFR value with the cable in and out, and runs the
standby steps on a register file: the values written, that only POWER is
left armed, the order (sources armed before DSFR is cleared, STBCR1 last)
and that nothing else is touched. 131098 checks.

Size: `hook.bin` 8476 -> 9152 bytes, `hook_diag.bin` 9508 -> 10216 bytes,
in the 44800 bytes from bootstrap `0x5000` to `0xFF00`. `make_dat.py`
puts it in the package as before (`705SDB40.dat`, `705SDB4D.dat`); it
installs with SET > SD Card > Firmware Update, as in install.md, section 5.

## What it costs, and what it does not fix

- **Charging while off.** The stock firmware's "off" charging (up to
  960 mA, the CPU running) no longer starts by itself when a cable goes
  into a radio ShackBox switched off. The BQ25713 keeps charging on its
  own with what was last written to it: ShackBox leaves it as it ran,
  charging allowed at its small current (64/192 mA, charger.c and
  IO_MAP.md), and it ends the charge itself when full. That is the same as
  before this fix whenever nothing woke the chip. After a battery change
  with the cable in, the charger has its power-on defaults and the stock
  boot that would set it up does not run until POWER is pressed. For a
  fast charge, start the stock firmware (hold POWER) and switch it off
  with the cable in, as with stock.
  **Since 2026-12-28 (#143, `src/drivers/charge_off.h`; not yet tried on a
  radio):** switched off with USB or DC in, ShackBox keeps the CPU awake with
  everything else off, looks at the charger once a second and keeps the
  CHARGE LED right, at the same small currents. A press of POWER puts the
  chip into deep standby with the key's release (a rising edge, DSESR) as the
  wake, so the hook sees an ordinary short press. So with the cable in a held
  POWER starts ShackBox too: for the stock firmware take the cable out first.
  A cable put in after the switch-off still wakes nothing.
- **DC supply.** The DC jack feeds the charger, not P3_9, so the hook
  cannot see it. If plugging DC into a switched-off radio does the same as
  USB, it is not fixed by this; the "sleep on every non-POWER start"
  variant above would fix it. To check on the bench.
- **A missed press.** If something keeps restarting the chip while the
  cable is in, each start sleeps again within about 10 ms; a press that
  lands in that window is lost: press again.

## Tested in the emulator (2026-12-21)

ic-705-emu (github.com/va3bpf/ic-705-emu, commit `07a5c37`, QEMU v11.1.1
built with its `build-qemu.sh`), in WSL, with `hook/705SDB40.dat` from
this branch (md5 `00392628625e7102bdc507c237d8f545`, rebuilt from the branch: the same
bytes) and a 64 MB card holding only `\IC-705\BOOT.BIN` (`make -C src
boot`). Every case is a fresh emulator with a fresh EEPROM, the cable out
at power-on (`RZA1H_USB_CABLE=0`) and a short POWER press first: the hook
starts BOOT.BIN (PC `0x2070CEB8`, DSFR `0x0400`). The cable is the
emulator's USB model, `qom-set /machine/usbf cable true`, which drives
P3_9 low (PPR3 bit 9 read 0). Then `system_reset` (DSFR 0 after it):

| Case | Result |
|---|---|
| cable in, `system_reset` | **pass**: at once and still 5 s later PC `0x180051D0` (the WFI in `hook_standby`, `0x180051CC`), STBCR1 `0xC0`, DSSSR `0x0400`, DSESR `0`, DSCTR `0`, DSFR `0` |
| then POWER 0.05 s | **pass**: wake with DSFR bit 10, the hook (PC `0x18005xxx`), BOOT.BIN in about 2 s (PC `0x207xxxxx`; its screen: "IC-705 SD boot", USB port open, card SD FAT32) |
| cable in, `system_reset`, POWER held 15 s | **pass**: the hook's WFI as above, then the stock firmware (PC `0x2001A354`, 60 s later `0x201255A4`), not BOOT.BIN. Its screen was dark: as the stock firmware with USB power |
| cable out (and `3_9=1`), `system_reset` | **pass**: the stock firmware (PC `0x202D5BF0`), which then went to its own deep standby: PC `0x2007848C`, STBCR1 `0xC0`, DSSSR `0x2418` (the stock firmware's sources) |

The stock 705E140 alone, in the same emulator, reaches its main screen.

What the emulator does not show:

- Why the radio restarts when the cable goes in. `system_reset` stands in
  for that start; the emulator models neither the supply dip nor the reset
  supervisor. Only the hook's answer to such a start is tested.
- The VBUS pin is modelled as a level (usbf.c drives P3_9 with the cable).
  The hook's five reads 1 ms apart see a clean level; a bouncing VBUS is
  not modelled.
- A VBUS deep-standby cancel in the emulator sets DSFR bit 10, the same as
  POWER (`ic705_emu.py` sets `RZA1H_DSWAKE_BIT=10`). Not used here: the
  cable went in while BOOT.BIN ran, and the hook arms only PWRK, so the
  model would not wake on P3_9 anyway (it checks DSSSR).
- The hold time. A 0.3 s QMP press is on the edge here: of three, one
  started BOOT.BIN and two the stock firmware (DSFR bit 10 each time, so
  most likely the hook's 0.5 s escape: in the emulator its cycle counter
  runs at 1 GHz and emulated time runs slower while it polls). 0.05 s was
  a short press every time. On the radio the threshold is 0.5 s.
- APP.BIN: not on the card (not built for this run), so BOOT.BIN stops
  at "no APP.BIN". The hook's part ends when BOOT.BIN runs.
- Charging while off, DC, the 3 LED flashes of the diagnostic hook.

An EEPROM left "on" by a run that ended in the stock firmware makes the
next cold start switch the stock firmware on by itself (the launcher then
skips its POWER press); delete the state directory's `eeprom.bin` between
runs.

## Not tested yet

- Run on the radio: see "On the radio" below. Not yet: the diagnostic
  hook's three flashes, a radio left switched off on USB for hours.

## On the radio

On the radio 2026-12-23 (Bruce present; hook 9152 bytes, 705SDB40.dat
sha256 502f781e..., installed with stock's Firmware Update; card int16.3):
ShackBox switched off with the USB cable in, 30 s, a tap of POWER:
ShackBox, 3 times of 3; the cable plugged in AFTER ShackBox switched
off, 30 s, a tap: ShackBox (the case first found on 12-20). POWER held:
the stock firmware. The stock
firmware switched off with the cable in still keeps the next press
(it never fully switches off on USB power; the hook cannot run until
the cable is out once), as expected. The deep-standby path has not
hung once.

## Bench procedure (Bruce, at the radio)

Nothing here transmits. Full battery or DC.

**Before:** a full flash backup (`IC704_ARM.bin`) and the EEPROM backups
exist, and the official `705E140.dat` and the current `705SDB40.dat` are
on the card in `\IC-705\Firmware\` (the way back).

**Install** (install.md, section 5): copy the new `705SDB40.dat` (or the
diagnostic `705SDB4D.dat`, recommended for the first run) to
`\IC-705\Firmware\`, unplug USB, MENU > SET > SD Card > Firmware Update,
choose it, confirm, do not touch the radio while it writes. It restarts
into the stock firmware (no cable: unchanged). Switch off, unplug
everything, tap POWER: ShackBox.

**Checks**, each from ShackBox switched off normally:

1. USB in while off, then tap POWER: ShackBox. (Diagnostic hook: three
   flashes when the cable goes in, if the chip restarted.) Repeat 3 times.
2. Switch off with USB already in; wait 30 s; tap POWER: ShackBox.
3. USB in, hold POWER for half a second: the stock firmware.
4. USB in, card out, tap POWER: the stock firmware.
5. No USB: tap POWER: ShackBox; hold POWER: stock (unchanged paths).
6. Battery pull: with USB out, battery off 30 s and back, tap POWER:
   ShackBox. Then the same with USB in during the battery change: the
   radio stays dark until POWER, then ShackBox.
7. Charging while off: USB in, radio off, 30 minutes; note whether the
   CHARGE LED is lit and the battery voltage before and after on
   ShackBox's battery page. If it does not charge enough while off, say
   so: the trade-off above then needs a different fix.
8. DC instead of USB, as in 1: write down which firmware comes up.
9. The start log (`--get LOG.TXT`): the start line reads "switched on with
   POWER" and "wake sources left set (DSSSR): ...".

**If it goes wrong:**

- Radio dark, POWER does nothing, USB in: unplug USB, battery off 30 s,
  back on: without the cable a start goes to the stock firmware. Then
  install the old `705SDB40.dat` or the official `705E140.dat` with SET >
  SD Card > Firmware Update.
- The stock firmware with a short press: as before this fix (install.md).
- The radio does not start at all with or without card and holding POWER:
  the bootstrap is damaged; flash programmer and `IC704_ARM.bin`
  (install.md, If the radio does not start).
