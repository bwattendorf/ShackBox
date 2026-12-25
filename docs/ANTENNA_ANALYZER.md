# Antenna analyzer for ShackBox

Added 2026-12-15 at Bruce's request ("add antenna analyzer to the list, and
look at the latest NanoVNA third-party firmware"). Planning notes only: no
code yet, nothing tested on a radio.

## What the NanoVNA third-party firmware scene looks like (Dec 2026)

From web search; check each repo before relying on it.

- **DiSlord/NanoVNA-D**: the fastest-moving line and the base of most H4
  firmware. A September 2026 firmware manual documents v1.2.46.
- **hugen79/NanoVNA-H**: more conservative; says it syncs to DiSlord's
  versions.
- **HamRadioDude/NanoVNA-DipStick**: "easy handheld antenna analyzer
  firmware for the NanoVNA-H4", built on NanoVNA-D. Current DT-1.16 per its
  README (one blog still said DT-1.13). Pick a band, read the SWR; guided
  OPEN/SHORT/LOAD calibration. Its LICENSE is GPL-3.0. Flashing it over
  stock erases factory calibration (their issue #127), and the H4 and H
  files are different.
- I could not confirm the licence files of NanoVNA-D or NanoVNA-H (not at
  the usual paths). They descend from edy555's NanoVNA; treat them as GPL
  until someone reads the LICENSE files.

## What this means for us

- **Clean room.** This repo is MIT and its working rules forbid reading or
  copying GPL source. We use the NanoVNA firmwares only as a feature
  survey (what the UI offers) and design from the maths and the radio's
  hardware. Do not read their code.
- The NanoVNA's USB text interface is documented in user manuals; a client
  could be written from that documentation alone, but check the licence
  position of the documentation before copying its wording.

## What Open705 already has (Open705 `develop`, read 2026-12-15)

- An SWR meter from the radio's own reflection bridge:
  `radio_tx_swr_x10()` and the calibration in `src/drivers/radio.c`
  (CAL_SWR, read from EEPROM), shown by `src/ui/meter.c`. That gives SWR
  at one frequency while transmitting.
- A USB serial port (`src/drivers/usb.c`, CDC-ACM) with the radio as the
  *device*. It cannot host a NanoVNA over USB.
- A spectrum scope (`src/ui/scope.c`) that can draw a swept trace.

## Decision

Bruce chose option 1 (radio-only SWR sweep) on 2026-12-15. Built in the
firmware (src/app/sweep_tx.c and swr_ui.c, firmware/docs/ANTENNA_SWEEP.md),
bench-locked. The first library version, `crates/antenna`, was removed as a
duplicate on 2026-12-24 (in git history). Option 2 stays on the list for full R+jX.

## Options

1. **Radio-only SWR sweep.** Step the transmitter through a band at very
   low power into the antenna, read `radio_tx_swr_x10()` at each step, draw
   SWR against frequency on the scope. Gives SWR only (no R+jX, no
   phase) and puts a carrier on the air at each step. V/UHF first, because
   V/UHF transmit works; HF waits for HF transmit and power control.
   FCC: short low-power carriers are still transmissions; sweep inside the
   band the licensee may use and ID as required. Needs the maintainers'
   agreement (it changes transmit behaviour) and a bench check into a
   dummy load before any antenna.
2. **External NanoVNA as a measurement head.** The radio shows the data;
   the NanoVNA measures (full complex S11, calibrated, 50 kHz to a few
   GHz). The link cannot be USB host, so use a small Wi-Fi or Bluetooth
   bridge (ESP32-class) on the NanoVNA's serial port, or let the radio
   take a file from the SD card. UI: band picker, SWR plot, Smith chart,
   R+jX, return loss, cable length and loss, saved traces with ADIF-style
   notes per antenna, as the survey of the NanoVNA UIs shows.
3. **Our own measurement hardware.** A directional coupler plus a detector
   on a cheap board is out of scope for the radio itself; only worth it if
   1 and 2 fall short.

Recommended order: 2 for full data (no transmit, no regulatory question),
and 1 for a quick on-the-radio SWR check.

## Code plan (Rust, `no_std`, host-tested, like the other crates)

For option 2, a new crate, no floats across the C interface:

- Maths: reflection coefficient to SWR, return loss, mismatch loss, R+jX
  from S11, series/parallel equivalents, resonance finding, bandwidth at
  SWR 2:1 and 1.5:1, cable length and loss from a sweep. All from first
  principles, with known-answer tests (50 ohm, short, open, a known
  impedance).
- Sweep model: frequency list, per-point result, band presets from the
  amateur bands.
- Smith chart and SWR plot geometry (points in screen pixels) so the
  C/LVGL side only draws.
- A link layer for option 2, written from the NanoVNA user documentation
  once its licence is checked.
- C interface and a `dv`-style hook for option 1, after the maintainers
  agree.

## Open questions for Bruce

- Which NanoVNA do you own or want (H4, V2, LiteVNA)? It decides the link
  and the file format.
- Is a small ESP32 bridge acceptable, or should the radio take SD files?
- Do you want the on-radio sweep (option 1) at all, given it transmits?
