# Icom firmware downloads (for the laptop)

Where to get the official Icom firmware for each radio ShackBox targets, so it
can be downloaded on the laptop and copied to the radio. Compiled 2026-12-27.

**ShackBox does not host or redistribute Icom firmware.** Download each file
straight from Icom to your own laptop. The build needs your own radio's file;
nothing here is committed to this repo.

## How to be sure you have the current file

Icom's download URLs are numbered **per version**, so a direct link can go
stale. The reliable way is each vendor's model search, which always shows the
current release:

- **Icom Japan** (primary): https://www.icomjapan.com/support/ -> Firmware/Software -> search the model
- **Icom America**: https://www.icomamerica.com/en/support/ -> Firmware/Driver -> search the model

You must accept Icom's download terms before the file downloads. The direct
links below are a shortcut — **check the version shown on the page** before you
download, because a newer one may have replaced it.

## Per radio

| Radio | Latest known | Format | Direct page (confirm the version on it) |
|---|---|---|---|
| IC-705 | v1.40 (Aug 2025) | SD `.dat` -> `IC-705` folder | https://www.icomamerica.com/support/firmware_driver/4478/ |
| IC-7300 | ~v1.42 (May 2024) | SD `.dat` -> `IC-7300` folder | https://www.icomamerica.com/support/firmware_driver/3339/ |
| IC-7300MK2 | v1.03 | SD `.dat` -> `IC-7300MK2` folder | US https://icomamerica.com/support/firmware_driver/4519/ · JP https://www.icomjapan.com/support/firmware_driver/4493/ |
| IC-7610 | v1.44 (Sep 2025) | SD/USB `.dat` -> `IC-7610` folder | https://www.icomamerica.com/support/firmware_driver/3952/ |
| IC-9700 | v1.50 | SD `.dat` -> `IC-9700` folder | https://www.icomamerica.com/support/firmware_driver/4407/ |
| IC-7100 | Release E6 (Dec 2024) | **Windows `.exe`** over mini-USB (not a `.dat`) | https://icomamerica.com/support/firmware_driver/4150/ |
| IC-7110 | none yet | — | announced at JARL Ham Fair Aug 2026, in FCC testing; check icomjapan.com later |

## Before you download or update

- **IC-7100 is the odd one out:** its update is a Windows program you run with
  the radio in update mode over the mini-B USB cable (install the CP210x USB
  driver first). There is no SD `.dat` to copy.
- **IC-7110** has no downloadable firmware yet (only just announced/certified).
- **Stepping-stone rules — do not skip versions:** e.g. the IC-705 needs 1.06
  before certain jumps; the IC-7610 needs 1.06 installed before going to 1.11.
  Each page lists its own. Back up settings to SD first, and never power off
  mid-update (an interrupted update can need a factory repair).
- **IC-7300 apps (branch `cloud/ic7300`):** the homebrew loader targets one
  *specific* firmware version — see `ic7300/LAPTOP.md` for exactly which `.dat`
  to use, rather than grabbing the newest.
- **IC-7300MK2 is signed** — only use Icom's official `.dat`; do not attempt the
  original IC-7300's mod on it.

## Suggested layout on the laptop

```
firmware/
  ic705/      705E140.dat ...
  ic7300/     <the version the loader supports>
  ic7300mk2/  ...
  ic7610/     ...
  ic9700/     ...
  ic7100/     7100_fu_release_e6.exe (+ CP210x driver)
```

## Sources (2026-12-27)

Icom America and Icom Japan firmware/driver pages per model (links above);
IC-7110 FCC filing https://fccid.io/AFJ455900 . Version numbers are the latest
seen on 2026-12-27 and should be re-checked on Icom's pages.
