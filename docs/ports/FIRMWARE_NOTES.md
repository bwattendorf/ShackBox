# IC-9700 firmware: what we already know

Collected 2026-12-24 from this repository's own notes. Check each point
against its source before building on it.

- Main CPU: Renesas RZ/A1 family (Cortex-A9), as in the IC-705 [Comm].
- Package: the 705 family's container and codec, with the 9700's key `0x2b`
  and start `0x38`; an unkeyed MD5 per part, no signature. sq6emm's decoder
  repacks it unchanged [Comm].
- Parts in 1.50: Main CPU 1.50, Sub CPU 1.00, Front CPU 1.00, FPGA Program
  1.08, FPGA Data 1.00, DV DSP 1.10 [Icom].
- Flash: S25FL127S SPI NOR, two firmware slots (A/B), a slot marker, and a
  graphics pack behind the main image [Comm].
- Boot: sq6emm's build replaces the bootstrap through a normal card update;
  holding POWER while connecting DC starts the other slot [Comm].
- Recovery: a failed bootstrap write can need a flash programmer (CH341A,
  in-circuit) [Comm].
- Not known: where demodulation runs, the FPGA's words, the sub and front CPU
  protocols, the exact CPU part.
- We have no IC-9700 firmware file and no radio to test on.

## Where our own tools and notes are

| What | Where |
|---|---|
| Decoder for the 705 family's package (sq6emm's, MIT) and its notes | `firmware/decoder/` (README.md, IC705_DAT_FORMAT.md, IC705_FLASH_LAYOUT.md) |
| Our boot hook, and how the user's own package is changed | `firmware/hook/` (README.md, hook.c, decide.h, make_dat.py) |
| Setup tool and its checks | `firmware/tools/shackbox_setup.py` |
| The 705's board, sub CPU, DSP, FPGA and transmit notes | `firmware/docs/ic705/`, `firmware/docs/fpga/` |
| What is public about other Icom radios | `docs/RADIO_RESEARCH.md` |
| What a new radio needs from the code | `docs/PORTING.md`, `docs/APP_PLATFORM_PLAN.md` |

## Files that are not here

Icom's firmware packages are Icom's copyright, and this repository is public,
so no package, decoded image, service manual or schematic is ever committed
or hosted (CLAUDE.md). Steps that need one run on the owner's own computer
with the owner's own copy: write such a step as a small tool plus
instructions, tested on made-up data.

Our `firmware/decoder/` is a cut-down copy (IC-705 files only, commit a91231f).
The IC-9700 parts (family decoder, repacker, IC9700_FLASH_LAYOUT.md, the TRV
patch) are in the full project, MIT:
https://github.com/sq6emm/ic705-ic9700-ic905-bring-your-own-firmware
