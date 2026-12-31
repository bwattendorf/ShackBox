# Licences: what ShackBox is made of, and what a release may carry

The inventory behind a release. `NOTICE.md` lists Open705's sources;
`docs/PROVENANCE.md` the data files; this page covers everything that ends
up in the files on the card, under which licence, and what each licence
asks of a binary release. `THIRD_PARTY_NOTICES.txt` at the top of the
repository holds the notice texts and goes into every release archive
(`tools/release.py`).

Checked on 2026-12-16 against branch `release-lic` (from `merge-v040`
d283ba7), LVGL v9.2.2, FreeRTOS V11.1.0, SimpleLink at `ea2fbe6`, the
Rust library `shackbox-modes` (branch `shackbox`; `cargo metadata
--offline`) and Rust 1.97.0. This is the project's own reading of the
licences, not legal advice.

## What is in each file of a release

| File on the card | Made from | Third-party parts inside |
|---|---|---|
| `BOOT.BIN` | `src/boot`, `src/lib`, `src/drivers`, `src/fs`, `src/remote` | DejaVu Sans Mono Bold glyphs (`src/lib/font.h`); libgcc |
| `APP.BIN` | `src/app`, `src/rtos`, `src/gui`, `src/ui`, `src/modes`, `src/vocoder`, `src/wifi`, the rest of BOOT.BIN's sources, and the Rust library | **the OpenDMR files with the non-commercial clause**; mbelib and DSD tables; FreeRTOS; LVGL with its printf, TLSF, TJpgDec, Montserrat and Font Awesome glyphs; TI SimpleLink; Atkinson Hyperlegible and Saira glyphs; the Rust library with ft8_lib tables, the vara-by-ear port, the XARA port, libm, num-complex, num-traits, miniz_oxide, adler2, Rust `core` and `compiler_builtins`; libgcc |
| `DSPPROG.BIN` | `src/dsp`, with its C runtime `src/dsp/rt` (ours) | none (the sharc-toolchain runtime is no longer linked; see "Open questions" 1) |
| `APPS/FST4.BIN`, `APPS/MSK144.BIN` | their own public repositories, ShackBox-FST4 and ShackBox-MSK144; nothing of them is in this one | **GPL-3.0-only as a whole**, from WSJT-X; linked with the app kit, LVGL, FreeRTOS and the TI Wi-Fi driver (MIT, BSD), never the OpenDMR files. With them the archive carries `GPL-APPS.txt` and `COPYING-GPL-3.txt` (`tools/release.py` refuses it otherwise) |
| `WORLD.MAP` | `card/WORLD.MAP` (`tools/mkworldmap.py`) | Natural Earth, public domain |
| `BBS/ZORK1.Z3`, `ZORK2.Z3`, `ZORK3.Z3`, `ZORK.LIC` | `card/BBS/` (github.com/historicalsource/zork1, zork2, zork3, `COMPILED/`, unchanged) | Infocom, released by Microsoft: MIT, notice in `ZORK.LIC` and `THIRD_PARTY_NOTICES.txt` |
| `JS8JSC.BIN` | optional, only with `--js8-dict`: the JS8 app's JSC dictionary, `tools/js8jsc` from JS8Core `3d9fc41` | JS8Core's dictionary (MIT by its own statement; rights open: the JS8Core row below) |
| `SPLASH.BMP` | not made by the build; optional, the user's own picture | none shipped |
| `FPGATEST.BIN` | **ShackBox's "fixed5" build of VA3BPF's Open705 FPGA design**: VA3BPF's design with ShackBox's changes to `rtl/sport_in.sv` (each transmit I paired with the same frame's Q) and `rtl/tx.sv` (its CIC re-phased and cleared only while unkeyed), built with Quartus Prime Lite 25.1std.0; source on branch `fpga-fixed5`; 334,962 bytes, SHA-256 `30cca942ffe9130e79aa16b7bde6c0697637442d9c1a2e61fe381c67b72e20ec`; the default FPGA (docs/PROVENANCE.md) | the design is MIT (Open705's, with ShackBox's changes under the same licence); the bitstream holds the FPGA's PLL set up through Quartus's `altpll` (Intel/Altera's, no source of theirs in it): see "Open questions" 7 |
| `FPGA/VA3BPF.BIN` | **VA3BPF's original Open705 FPGA bitstream**, a spare for comparison testing: the `FPGATEST.BIN` of Open705 v0.3.0 (built by its author from commit `5c13e93` with `fpga/build.py trx`, Quartus Prime Lite; unchanged in 0.4.0 to 0.6.0), 332,684 bytes, SHA-256 `64aeef0a5acb592c26932a5cd38c5859d08ac113ad4afdc9a50e7f5200005f65`, shipped unchanged (docs/PROVENANCE.md) | the design is MIT (Open705, `fpga/rtl`); the bitstream holds the FPGA's PLL set up through Quartus's `altpll` (Intel/Altera's, no source of theirs in it): see "Open questions" 7 |
| `FPGA.BIN` | **Icom's bitstream**, cut from the user's own official package; optional now (the radio's own flash holds stock's) | never shipped: see "Icom" below |
| fonts, tables | compiled into APP.BIN / BOOT.BIN (`src/ui/fonts`, `src/lib/font.h`, `src/vocoder/*_tables.c`, `src/app/prefix_tab.c`) | as listed above |

The release archive also carries tools to run on a computer:
`tools/dsp_split.py`, `hook/make_dat.py`, `hook/hook.bin` and the decoder
(`decoder/*.py`, MIT, with `decoder/LICENSE`).

## Inventory

"Commercial use OK?" is about the licence of that part alone. Because
APP.BIN contains the OpenDMR files with the non-commercial clause, **APP.BIN
as a whole may not be used commercially**; ShackBox is a free hobby release,
which those terms allow.

| Component | Licence | Where | Obligations for a binary release | Commercial use OK? |
|---|---|---|---|---|
| ShackBox's changes | MIT, "Copyright (c) 2026 The ShackBox authors" (`LICENSE`) | everything changed since the fork | keep the notice | yes |
| Open705 (va3bpf) | MIT, "Copyright (c) 2026 The Open705 authors" (`LICENSE`) | `src/`, `tools/`, `hook/`, `fpga/`, `card/`, `build.py`; files without their own header | keep the notice (kept next to ours in `LICENSE`, `NOTICE.md`) | yes |
| Open705, the Sebradio fork (F4JGF) | MIT, "Copyright (c) 2026 The Open705 authors" (its `LICENSE`) | the parts named in `docs/PROVENANCE.md`: `src/drivers/charger.c`, `src/drivers/call_rx.c`, `src/remote/transfer.c`. None of its GPL parts (TETRA) or parts of unstated origin | as Open705 | yes |
| OpenDMR files by VA3BPF | BSD-style, 3 clauses **plus a 4th: no commercial use** (quoted below) | `src/modes/`: `crc`, `dmr_l2`, `dstar_core`, `dstar_demod`, `fsk4`, `m17_core`, `m17_demod`, `nxdn_core`, `ysf_core` (`.c` and `.h`), `firacc.h`; `src/vocoder/c2dec.c`, `c2dec.h` (21 files) | keep the header in the source; reproduce notice, conditions and disclaimer with the binary; do not use the holder's name to endorse; **no commercial use without written permission** (VA3BPF granted ShackBox's free distribution 2026-12-25; see "Open questions" 2) | **no** (ShackBox's free release: yes, per that permission) |
| Other OpenDMR ports by VA3BPF without a licence header | MIT, as Open705 (`NOTICE.md`: "the licence in each file's header"; with no header, the project's) | the rest of `src/modes/` and `src/vocoder/` (AMBE+2, IMBE, Codec 2 encoder), `src/dsp/armlink.c` | as MIT | yes |
| mbelib | ISC, "Copyright (C) 2010 mbelib Author" | tables and parameter decoding in `src/vocoder/` (`ambe_tables.c`, `ambe_dstar_tables.c`, `ambe_parms.c`, `imbe_tables.c`, `imbe_parms.c`) | notice and permission in all copies | yes (licence); see "Patents" |
| DSD | ISC, "Copyright (C) 2010 DSD Author" | interleave tables in `src/vocoder/ambe_frame.c`, `src/modes/p25_frame.c` | notice and permission in all copies | yes |
| FreeRTOS kernel V11.1.0 | MIT, Amazon.com, Inc. | fetched into `src/third_party/FreeRTOS-Kernel` | keep the notice | yes |
| LVGL v9.2.2 | MIT, LVGL Kft | fetched into `src/third_party/lvgl` | keep the notice | yes |
| LVGL's printf (`lv_sprintf_builtin.c`) | MIT, Marco Paland | inside LVGL | keep the notice | yes |
| LVGL's TLSF allocator (`lv_tlsf.c`) | BSD-3-Clause, Matthew Conte | inside LVGL | notice, conditions, disclaimer with the binary; no endorsement | yes |
| LVGL's TJpgDec (`LV_USE_TJPGD 1`) | ChaN's own: free use, notice kept in source | inside LVGL | none for binaries (we carry it anyway) | yes |
| Montserrat glyphs (`lv_font_montserrat_14/20/28`) | SIL OFL 1.1, The Montserrat Project Authors | inside LVGL | copyright and OFL with the software; not sold by itself | yes |
| Font Awesome Free 5 symbol glyphs (same LVGL fonts) | fonts SIL OFL 1.1, icons CC BY 4.0, Fonticons, Inc. | inside LVGL | attribution, licence | yes |
| TI SimpleLink Wi-Fi host driver 3.0.1.61 | BSD-3-Clause, Texas Instruments | fetched into `src/third_party/simplelink` | notice, conditions, disclaimer with the binary; no endorsement | yes |
| Atkinson Hyperlegible | SIL OFL 1.1, Braille Institute of America | `tools/fonts/`; rendered into `src/ui/fonts/` | copyright and OFL with the software; not sold by itself; a modified font may not use a Reserved Font Name (none declared) | yes |
| Saira | SIL OFL 1.1, The Saira Project Authors | `tools/fonts/`; rendered into `src/ui/fonts/freq_*` | as above | yes |
| DejaVu Sans Mono Bold (8x16 bitmap) | Bitstream Vera licence (DejaVu's changes public domain) | `src/lib/font.h` (BOOT.BIN) | copyright, trademark and permission notice with copies; not sold by itself | yes |
| Natural Earth 1:110m | public domain | `card/WORLD.MAP`, `src/app/prefix_tab.c` (`docs/PROVENANCE.md`) | none ("Made with Natural Earth" as courtesy) | yes |
| Country Files `cty.csv` (its prefixes) | MIT, "Copyright (c) 1994-", Jim Reisert AD1C | `src/app/dxcc_tab.c`, by `tools/mkdxcc.py` (`../docs/PROVENANCE.md`) | keep the notice (`THIRD_PARTY_NOTICES.txt` section 16) | yes |
| ShackBox modes library (`shackbox-modes`, Rust) | MIT (`cargo metadata`: every workspace crate is `MIT`; crates.io dependencies `libm`, and for XARA `num-complex`, `num-traits`, `miniz_oxide`, `adler2`) | linked into APP.BIN (`src/Makefile`, `SBX_MODES_LIB`) | keep its notice | yes |
| ft8_lib-derived tables | MIT, "Copyright (c) 2018 Kārlis Goba" | `crates/ft8/src/tables.rs` (the library's `docs/PROVENANCE.md`) | keep the notice | yes |
| JS8Core-derived code and tables | MIT, "Copyright (c) 2025 js8core contributors", "Copyright (c) 2018 Jordan Sherer", "Copyright (c) 2026 JS8Call (Official)"; JS8Core's NOTICE adds "Copyright (c) 2026 Kelly-Shane Fuller and contributors" | `crates/js8` (github.com/JS8Call-improved/JS8Core at commit 3d9fc41150a8b0225aa2abeca8fe5957cc0def2a; `crates/js8/LICENSE-js8core`, the library's `docs/PROVENANCE.md`). The JSC dictionary is **not** in the library, APP.BIN or JS8.BIN: it is an optional card file, `JS8JSC.BIN` (SHA-256 `174fe64bbdbcad5303ff48b644c06b9e9c1ff42acbbf1d09a1cb2d485535a667`), written by `tools/js8jsc` from that JS8Core checkout and packed only with `--js8-dict`. MIT by JS8Core's own statement ("It is relicensed MIT for this library", its docs/protocol-data-provenance.md); its NOTICE asks that third-party rights in that compilation be reviewed before release, which has not been done | keep the notice (`LICENSE-js8core`, in THIRD_PARTY_NOTICES.txt). The JS8Call team was asked on 2026-12-24, no maintainer's answer yet: included for now, taken out if they object (the library's docs/JS8.md, "Taking it out") | yes (code and tables); dictionary: **open**, MIT by JS8Core's statement only |
| vara-by-ear-derived code | MIT, "Copyright (c) 2026 whatthebaud" | `crates/vara/src/format.rs`, method of `seeds.rs` | keep the notice | yes |
| ardopcf-derived code | MIT | **not present**: no ardopcf code in `shackbox-modes` (searched for it) | none | n/a |
| XARA-derived code (`xara-phy`, `xara-arq`) | MIT, "Copyright (c) 2026 x0rro" | `crates/xara-phy`, `crates/xara-arq` (github.com/VA7DBI/fork-xara at commit 09a9201381b00499ada9d9c816bd05bb8f175705 (XARA 0.1.3, 2026-10-31)); see the library's `docs/XARA_PORT.md`. Paid (registered) speeds not ported | keep the notice (each crate's `LICENSE`) | yes |
| num-complex 0.4.6, num-traits 0.2.19, miniz_oxide 0.8.9, adler2 2.0.1 | MIT OR Apache-2.0 (miniz_oxide also Zlib, adler2 also 0BSD); used under MIT | crates.io dependencies of the XARA crates | keep the notices | yes |
| libm 0.2.16 | MIT (with musl MIT, Sun "freely granted, notice preserved", FreeBSD BSD-2-Clause (D. Schultz), CORE-MATH MIT) | crates.io dependency of the library (its own modes and the XARA crates) | keep the notices | yes |
| Rust `core`, `compiler_builtins` (1.97.0) | MIT OR Apache-2.0 (used under MIT); Unicode tables Unicode-3.0 | linked by the `no_std` staticlib | keep the notices | yes |
| libgcc (arm-none-eabi-gcc 9-2020-q2) | GPL-3.0 with the GCC Runtime Library Exception 3.1 | `-lgcc` in BOOT.BIN, APP.BIN, hook.bin | none for the binaries (the exception) | yes |
| ShackBox's SHARC C runtime (`src/dsp/rt`: `crt0.s`, `start.c`, `exit.c`, `divsi3.c`) | MIT, "Copyright (c) 2026 ShackBox contributors" | linked into DSPPROG.BIN by `tools/sharc/build_dsp.py` (the default, `--runtime ours`) | keep the notice | yes |
| sharc-toolchain runtime start-up (`crt0_21478.s`, `start.c`, `libc/exit.c`, `libgcc/divsi3.c`) | **MIT** since sharc-toolchain `0ceb97b` (VA3BPF rewrote them, 2026-12-25; va3bpf/sharc-toolchain#1); earlier commits state no licence | **not in a release**: linked only by `build_dsp.py --runtime toolchain`, kept for A/B tests; rebuild against `0ceb97b` to pick up the MIT files | keep the notice if ever shipped; our own `src/dsp/rt` ships instead | yes (at `0ceb97b`) |
| package decoder (sq6emm) | MIT (`decoder/LICENSE`) | `decoder/`; tools in the archive only | keep `decoder/LICENSE` with it | yes |
| Open705's FPGA design (VA3BPF) | MIT, "Copyright (c) 2026 The Open705 authors" | `FPGATEST.BIN` (ShackBox's fixed5 build of the design, branch `fpga-fixed5`) and `FPGA/VA3BPF.BIN` (Open705 v0.3.0's bitstream, commit `5c13e93`, unchanged), on the card the website makes | keep the notice | yes |
| OpenStreetMap data | ODbL 1.0 | **not shipped**: the library's map tools read data the user fetches; a map made from it needs "(c) OpenStreetMap contributors" | n/a for the release | n/a |
| Icom's firmware, FPGA bitstream, update packages | Icom's, proprietary | never in the repository or a release | **must not be shipped** | no |

### The non-commercial terms, exactly

Each of the 21 OpenDMR files listed above begins with:

```
Copyright (C) 2026 Junqiang Shi, VA3BPF / BG8AM

Redistribution and use in source and binary forms, with or without modification, are permitted provided that the
following conditions are met:

1. Redistributions of source code must retain the above copyright notice, this list of conditions and the following
   disclaimer.

2. Redistributions in binary form must reproduce the above copyright notice, this list of conditions and the
   following disclaimer in the documentation and/or other materials provided with the distribution.

3. Neither the name of the copyright holder nor the names of its contributors may be used to endorse or promote
   products derived from this software without specific prior written permission.

4. Use of this source code or binary releases for commercial purposes is strictly forbidden without the written
   permission of the copyright holder. This includes, without limitation, incorporation in a commercial product or
   incorporation into a product or project which allows commercial use.
```

followed by the usual BSD disclaimer (`THIRD_PARTY_NOTICES.txt`, section 2).
None of these files has been changed in ShackBox.

What this means for a release:

- A free, hobby release is allowed. Clause 2 is met by
  `THIRD_PARTY_NOTICES.txt` in the archive.
- APP.BIN may not be sold, bundled with a product that is sold, or used
  commercially, without VA3BPF's written permission. The release says so
  in `THIRD_PARTY_NOTICES.txt` and `README-INSTALL.txt`.
- Clause 4 also names "incorporation into a product or project which
  allows commercial use". ShackBox's own files are MIT, which allows
  commercial use; Open705, also MIT, carries the same 21 files the same
  way. Our reading: the MIT grant covers the MIT files, these 21 files
  keep their own terms, and the combined APP.BIN is non-commercial. A
  written word from VA3BPF for ShackBox would settle it.
- Do not use VA3BPF's name to promote ShackBox (clause 3). Crediting the
  source, as `NOTICE.md` does, is not endorsement.

## Icom: what is Icom's, and how a release handles it

| Item | What it is | In the repository? | In a release? |
|---|---|---|---|
| `FPGA.BIN` | Icom's FPGA bitstream, cut out of the official package's DSP/FPGA flash image by `tools/dsp_split.py` (tag `30001010`, 348,812 bytes for 705E140; byte-identical from 705E141 and 705J140) | no; `build.py` makes it in `build/card/` only when the user has put their own `705E140.dat` in `firmware/` (git-ignored) | **no**. The user makes it from their own package; `README-INSTALL.txt` says how |
| Icom's `DSPPROG.BIN` | Icom's SHARC program, the other half of `dsp_split.py`'s output | no | **no**. ShackBox's `DSPPROG.BIN` is our own (`src/dsp`) |
| `705E140.dat` | Icom's official update package | no (`firmware/` is git-ignored) | **no** |
| `705SDB40.dat` | Icom's package with the hook added to its bootstrap: still almost all Icom code | no (`hook/*.dat` ignored) | **no**. The user makes it with `make_dat.py` from their own package |
| `dsp.image.bin`, `bootstrap.bin`, `main.application.bin`, ... | what `decoder/ic705_decode.py` writes from a package | no | **no** |
| Backups (`IC704_ARM.bin`, EEPROM, `IC553_DSP_FPGA.bin`, `WLAN_FLASH.bin`) | the user's own radio, with Icom's code and their calibration | no | **no** |
| Facts read from the stock firmware | register values, addresses, timings, tables of limits (for example the charger's limits in `src/drivers/charger.c`, the GPS UART rate in `src/drivers/gps.c`, the board set-up in `src/dsp/board.c`, `[FW]`/`[stock]` tags in `docs/ic705/`) | yes, as numbers in our own code and docs | yes, as facts in our code; no Icom code or data file |

The radio keeps Icom's firmware; ShackBox starts from the card only after
the hook is installed, and holding POWER at switch-on starts the stock
firmware. `tools/release.py` refuses to build an archive if any input is
one of the files above: by name, by the Icom package header (`D\0wU`), by
the shape of a DSP/FPGA flash image, or by the SHA-256 of Icom's E140
`FPGA.BIN` and `DSPPROG.BIN` (`tools/test_release.py` checks each refusal).

The hook (`hook/`, `hook.bin`) is our own code (MIT). It patches
Icom's loader in three places when the user runs `make_dat.py` on their
own package; the archive carries the tool and `hook.bin`, never a package.

## The AK4951 codec set-up ("the audio fix")

Commit 30e5343 ("dsp: set up AK4951 codecs, picked per codec as the stock
program does") and the commits after it on the same code (28482b2,
8eab54d, `src/dsp/board.c`, `src/dsp/codec_pick.c`) give radios with AKM
AK4951 codecs their audio. How it was made:

- The code was written fresh for ShackBox (the project's own account of
  it): our C, in our structure (`board.c`'s set-up tables, `codec_pick.c`'s
  decision, with a host test). No Icom code was copied, translated or
  included; the SHARC program it runs in is built from `src/dsp` only.
- Icom's update was used only as a reference for facts: which FLAG pins
  say which codec kind, the I2C address (0x12), and the register values
  the stock SHARC program writes to the AK4951. These were found by running
  the stock program's set-up functions in a simulator with the pins high
  and noting the writes (the commit names the functions by address). A
  register address and the value that puts a chip in a given mode are
  facts about the chip and the board, needed to make it work; the main
  ones are named in our comments from AKM's AK4951 brief (register map).
- The values are written as (register, value) pairs in our own tables in
  `board.c`, in the order the stock program writes them; the comments tag
  each such fact `[stock]`, and what was seen on a radio `[HW]`.
- Nothing from Icom's update is in the repository or a release.

## Patents

mbelib's README carries a patent notice: programs built from it may be
covered by patents on the AMBE and IMBE vocoders. This is about using the algorithms, not about the
copyright licences above; ShackBox, like Open705 and mbelib, leaves it to
the user to check what applies where they live.

## GPL code

None is in this repository's sources. Comments in `src/vocoder/imbe_dec.c`
say its gains were tuned by comparing output with `imbe_vocoder` (a GPL
program); only measurements, no code, came from it. `src/app/dextra.h`
and the Rust library's `docs/PROVENANCE.md` (WSPR, Hell, SSTV) record that
no GPL code was read. The SHARC compiler (g21k) and binutils that build
DSPPROG.BIN are GPL tools; compiling with them does not put the GPL on
the program. `libgcc2.c` in the sharc-toolchain runtime carries GCC's
linking exception and is not linked into DSPPROG.BIN today.

## Open questions before a release

1. **sharc-toolchain runtime: resolved (2026-12-16).** DSPPROG.BIN used
   to contain `___sharc_entry` (`crt0_21478.s`), `start.c`, `exit.c` and
   `__divsi3` (`divsi3.c`) from github.com/va3bpf/sharc-toolchain, which
   state no licence. They are replaced by our own clean-room runtime,
   `src/dsp/rt` (MIT), written from Analog Devices' documents only (its
   README lists them) without reading those files; `build_dsp.py` links it
   by default and puts nothing of the toolchain's `runtime/` into the
   program. Still from that unlicensed repository, but used only on the
   build machine and never shipped: the `sharc-cc` driver script and
   `runtime/tools/coff21k.py` (the dump step). The DSP sources include
   none of its `runtime/include` headers. The memory map `src/dsp/ic705.ach`
   is Open705's own (MIT), not the toolchain's `sharc21478.ach`. Not yet
   proven on a radio: that DSPPROG.BIN built this way boots, makes audio
   and decodes as before (see `src/dsp/rt/README.md`).
   Upstream also resolved (VA3BPF, by email/issue #75, 2026-12-25): he
   rewrote `start.c`, `exit.c`, `divsi3.c` and `crt0_21478.s` (plus
   `noctors.c`) anew and relicensed them MIT (sharc-toolchain `0ceb97b`,
   va3bpf/sharc-toolchain#1; Open705 builds its DSP program with it from
   #78), so the A/B `--runtime toolchain` path is MIT too once DSPPROG is
   rebuilt against `0ceb97b`. The rest of that runtime stays upstream and
   unlicensed — `malloc`, the string functions, `putchar`, the `long long`
   helpers and the C++ runtime — but our program links none of them; run
   `coff21k.py syms` to confirm before shipping a toolchain-built DSPPROG.
2. **The non-commercial clause: permission granted (VA3BPF, by email/issue
   #75, 2026-12-25).** Junqiang Shi (VA3BPF), the OpenDMR copyright holder,
   permits ShackBox to distribute binaries that contain the 21 files
   (`APP.BIN`) in its releases, on these terms: free of charge and not
   sold; their copyright notice and licence kept; and ShackBox's notices
   stating these parts are under the OpenDMR licence (incl. its clause 4),
   not MIT. ShackBox-only and non-transferable; anyone else's commercial
   use still needs his written permission. Keep this permission text with
   the clause-4 statement in `THIRD_PARTY_NOTICES.txt`.
3. **mbelib and DSD notices** were not compared with the upstream
   `COPYRIGHT` files (no network in this audit); the ISC text in
   `THIRD_PARTY_NOTICES.txt` is the standard one with the holders as the
   sources' headers name them. Check against upstream and add the
   GPG key line mbelib's notice has, if any.
4. **Which Rust library is linked.** `src/Makefile` links
   `~/shackbox-modes` (`libshackbox_modes.a`) by default (`SBX_MODES_LIB`
   for another checkout); `shackbox-modes` is the one audited and listed.
   Build the release against the one meant.
5. **The library's copyright line** names a person (its `LICENSE`).
   `THIRD_PARTY_NOTICES.txt` repeats it, as the MIT licence asks. If the
   project wants "The ShackBox authors" there instead, change the library's
   `LICENSE` first, then the notice.
6. **FPGA.BIN is no longer needed.** Open705's FPGA (`FPGATEST.BIN`) is
   the default; stock's, when chosen or when ours is missing or does not
   start, loads from `FPGA.BIN` if the user put one on the card, else
   from the radio's own DSP/FPGA flash. The user still makes
   `705SDB40.dat` from their own Icom package for the first install.
7. **The FPGA bitstream and Quartus.** `FPGATEST.BIN` is compiled by
   Intel/Altera's Quartus Prime Lite from Open705's MIT sources. The
   only vendor block it uses is `altpll` (`fpga/rtl/pll_mclk.sv`,
   `pll_dco.sv`): a parameterised primitive for the Cyclone 10 LP's hard
   PLL, with no vendor source or licensed IP core. Quartus's licence lets
   the programming files it makes be passed on for use in Intel/Altera
   devices, and the file only configures the IC-705's Cyclone 10 LP;
   VA3BPF publishes the same file in Open705's releases. Not legal advice:
   the owner confirms before a release.
