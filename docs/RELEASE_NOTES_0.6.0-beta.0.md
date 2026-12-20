# ShackBox v0.6.0-beta.0 (DRAFT, not published)

Draft for Bruce. Items marked **[bench]** are filled in after the
release-candidate bench session (docs/BENCH_RC.md); items marked
**[decide]** are Bruce's. Only features that ran on a radio are listed as
working; the rest are under "Coming".

ShackBox is replacement firmware for the Icom IC-705, built on VA3BPF's
Open705 (MIT). Thank you to VA3BPF and the Open705 project: ShackBox would
not exist without it. This is a free open beta.

## Read this first

- **Back up first.** Make the EEPROM backup (docs/INSTALL.md) before you
  install anything.
- **Stock firmware is always one press away.** ShackBox starts on a short
  press of POWER; hold POWER to start Icom's own firmware. Nothing is
  written to the radio's flash or EEPROM.
- **Transmit starts OFF.** Turn it on at SET > Function > Transmit. It goes
  OFF again after a fresh install or a settings reset.
- **Max TX Power starts at 1 %.** No feature or knob goes above it. You can
  raise it in the same menu, but power above 1 % has not been checked with
  a power meter yet: test into a dummy load first.
- **Your band plan comes from your radio.** A US radio uses the US plan.
  A radio whose region ShackBox does not know gets the narrowest plan;
  the owner can change it from the USB console. **[bench]** European and UK
  plans: say here whether they are in this build.
- **4 m (70 MHz)** is only for radios on the UK plan, and stays locked
  until it is checked on the bench. 4 m is not a US amateur band.
  **[bench]**
- **The Open705 FPGA (FPGATEST.BIN) receives, but transmit on it is
  refused** in this build. Its transmit path puts out the opposite sideband
  only 14–34 dB down on SSB and data. Transmit on SET > Function > FPGA:
  Stock. **[bench]** If the fixed FPGA build passes, replace this with the
  pinned build's name and SHA-256 (and update make_release.py's pin).
- **Wi-Fi updates need a console password** (CONSOLE_PASSWORD in
  WIFI.TXT); without one, updates go over USB only.

## What's new since v0.5.0-beta.2

Tested on a radio (receive unless it says otherwise):
- Bluetooth search and pair from SET > Bluetooth Set (partly tested:
  headsets and data devices; Bluetooth keyboards cannot connect, a limit
  of the radio's Bluetooth module).
- Many new pages on the DIGITAL menu (list from the UI self-test).
- Cold-start fixes: the DSP and V/UHF receive come up after a battery-off
  start.
- KEYER memories SEND keys CW (checked into a dummy load at 1 %).
- Console fixes: commands past the 24th, answers of exactly 64/128/192
  bytes.
- The holiday greeting: "HAPPY HOLIDAYS DE <your call>" in Morse on the
  speaker at start-up, on December 24 and 25 only. It never transmits.
  **[bench]** after the radio check.
- **[bench]** KEYER, FPGA-choice and start-up order fixes, once checked.

Built and host-tested, not yet tried on a real network or phone:
- Network Terminal mode for DV (no RF).
- The phone/web keyboard (/kbd).

## Coming

Everything else on shackbox.app's workbench list: HF data-mode transmit
beyond what is listed, the hotspot's RF side, online updates, weather,
PSKReporter, the browser tools (Morse audiobook maker, theme editor, map
maker) on the site.

## Known issues

- The V/UHF FM S-meter reads high on an empty channel (it measures noise).
- `log all` sometimes gives no answer after hours of running.
- The console's `rx800` test commands sometimes don't answer (test build
  only).
- Japanese radios and Icom firmware 1.41 have not been tested on a radio.

## Licences

MIT, with VA3BPF's notices kept. Some digital-voice files carry VA3BPF's
non-commercial clause (fine for this free release; see LICENSES).
**[decide]** The SHARC runtime files' licence question (see
RELEASE_CHECKLIST.md).

## Files

ShackBox-0.6.0-beta.0.zip, SHA-256: **[filled at release]**. No Icom
files are included; shackbox-setup builds what it needs from your own Icom
package.

Report bugs with the Beta bug report form (never paste WIFI.TXT or
passwords).
