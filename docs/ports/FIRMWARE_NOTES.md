# IC-7110 firmware: what we already know

Collected 2026-12-24 from this repository's own notes. Check each point
against its source before building on it.

- Icom Japan's page lists 1.02 (2026-12-10, "first release"): Main CPU 1.02,
  RF DSP Program 1.02, Wi-Fi 1.7.348.2, Bluetooth 2.02, GPS 20158, others
  1.00. The download is a zip with `7110E102.dat` [Icom].
- It is NOT the 705's container (a first look at the owner's own copy,
  2026-12-21): the file starts `44 55 55 99` (the 705's: `44 00 77 55`), has
  a longer version text, 32-bit little-endian fields from 0x41 and data from
  0x79. Five large sections (0x7f0973, 0xffe70, 0x1428a1, 0x1db661 and
  0xce465 bytes) nearly fill its 13,488,853 bytes. The MD5s are not where the
  705 keeps them, and the 705's codec does not give start-up vectors.
- So `make_dat.py`, the decoder and the hook do not apply as they are.
- **Signing (added 2026-12-24):** reported signed, ECDSA P-384 over SHA-384,
  for the Japanese 1.02 package. One researcher (Craig Magee), told by one
  blog (9H1LO, 2026-12-03) that did not reproduce it; the European package not
  checked [Comm]. Not confirmed, but plan as if it is true. Details and what
  would settle it: `IC7110.md` section 2.
- **M9XDT's Part 2 (added 2026-12-27):** the same researcher reports five
  component signatures and the Japanese package signature good offline, separate
  Main CPU and RF CPU programs, regional structures, and a CR2032 backup battery
  inside [Comm]. The same source as above, so still not confirmed:
  `M9XDT_R17.md`.
- **Parts of 1.02 (added 2026-12-24, Icom's page):** Main CPU 1.02, Front CPU
  1.00, Main DSP Program and Data 1.00, RF CPU 1.00, RF DSP Program 1.02 and
  Data 1.00, RF FPGA 1.00, RF DV DSP 1.00, GPS, Bluetooth, Wi-Fi [Icom]. So
  the package serves two computers, the controller and the RF unit. This may
  explain the five large sections, but that is a guess [Inf].
- **Update rules (added 2026-12-24, Icom's Advanced manual):** the online check
  is ON by default, at power-on and every 24 hours. A failed update means
  sending the radio to Icom, out of warranty; no recovery key is described.
- Not known: the CPU, the DSP and FPGA parts, the memory, the head-to-unit
  link, and whether the radio itself refuses a changed package. The FCC's
  internal photos open on 2027-03-06 (AFJ455900).
- That format study is on hold by the owner's decision (2026-12-21).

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
