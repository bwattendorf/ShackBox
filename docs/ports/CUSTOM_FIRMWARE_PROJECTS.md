# Who else writes firmware for ham radios

Survey, 2026-12-24 and 2026-12-25, for docs/cloud/port-ic9700.md. Searched in
English, Japanese, Polish, German, Russian and Chinese. All facts are [Comm]
(community) unless tagged; "seen" means the project's own page or a search
engine's copy of it. "Radio-proven" is the author's own claim.

**Licence rule** (CLAUDE.md): MIT, BSD, Apache may be read. GPL, LGPL, AGPL
and **no licence file** mean the public description only. The licence column
is the LICENSE file fetched on 2026-12-25, not the README's word, unless noted.

## What matters most to ShackBox

1. **OpenHamShack-9700 (GM4BRI)** is the IC-9700 port itself. Announced as MIT,
   promised before Christmas, **not public on 2026-12-25** (404).
2. **sq6emm** has the installer route, the flash map and an app interface for
   the IC-9700, all MIT except some apps.
3. **Open9700-Apps (F4JGF)** found the 24 kHz IF stream inside the IC-9700.
   No licence file, and part of it is non-commercial: talk to him, do not copy.
4. **Signed updates are arriving** in Icom's newest radios. This decides which
   ports are possible at all: see the table at the end.

## Icom IC-9700

| Project | What it does | Radio-proven | On the radio, and back | Last activity | Licence | What we could use |
|---|---|---|---|---|---|---|
| **OpenHamShack-9700**, GM4BRI. [Announcement](https://github.com/va3bpf/Open705/issues/30) | Port of Open705: receive on three bands, scope, SUB receiver, D-STAR receive; transmit next | Yes, he says | Not described publicly | 2026-12-17 | MIT stated; **not published** | Everything: the drivers, the FPGA words, the docs |
| [sq6emm/icom-custom-firmware](https://github.com/sq6emm/icom-custom-firmware) | Patches stock 1.50: transverters, A/B boot, apps | Yes, many owners | Icom's own SD update. Back: other slot (POWER while connecting DC), or Icom's package | v14, 2026-11-20 for the 9700; v17 for the 705 | MIT | The install route; proof of it |
| [sq6emm/ic705-ic9700-ic905-...](https://github.com/sq6emm/ic705-ic9700-ic905-bring-your-own-firmware) | Container, flash and band-plan documents, re-packer | Yes | n/a | 2026-12 | MIT | Read in full; used in IC9700.md |
| [sq6emm/icap-sdk](https://github.com/sq6emm/icap-sdk) | App interface for SD-card apps on patched stock | Yes | Copy a file; delete it | 2026-12 | SDK MIT; **several apps GPL-3.0** | The interface as a comparison for our app kit. Never the GPL apps |
| [Sebradio/Open9700-Apps](https://github.com/Sebradio/Open9700-Apps), F4JGF | DMR, NXDN, YSF, P25 receive apps on the above | Audio path yes; decoding still being debugged on 2026-12-20 | Copy a file; delete it | 2026-12-20 | **No licence file**; its notice names non-commercial parts | The fact about the IF stream |

## The rest of the Icom family

| Project | Radio | What it does | Radio-proven | On, and back | Last activity | Licence | What we could use |
|---|---|---|---|---|---|---|---|
| [va3bpf/Open705](https://github.com/va3bpf/Open705) | 705 | Whole new firmware from the card | Yes | Boot hook by SD update; hold POWER for stock | 2026-12-24 | MIT (some vocoder files non-commercial) | Our base |
| [va3bpf/ic-705-emu](https://github.com/va3bpf/ic-705-emu) | 705 | Emulator that runs stock 705 firmware | n/a | n/a | 2026-12 | MIT | The start of an IC-9700 emulator |
| [sq6emm/open705](https://github.com/sq6emm/open705) | 705 | A second open firmware, unrelated to VA3BPF's | Not checked | Not checked | 2026 | **GPL-3.0** | Nothing |
| [BI1BIF/IC-705-Firmware](https://github.com/BI1BIF/IC-705-Firmware) | 705 | Patched stock: FT8, APRS, SSTV, CW, weather, DV receive | Yes | SD update; A/B slots | v1.10.0, 2026-12-18 | **None** | Nothing (CLAUDE.md) |
| [Curium-3391/ic705-backup-firmware](https://github.com/Curium-3391/ic705-backup-firmware) | 705 | EEPROM backup tool | Yes | One-shot | 2026 | MIT | Backup ideas for the 9700's two EEPROMs |
| Apres705, Curium-3391 | 705 | Another open firmware | He says | Not published | 2026-12 | **None** | Nothing (CLAUDE.md) |
| [nemanjan00/ic-705](https://github.com/nemanjan00/ic-705) | 705 | Notes and a SHARC simulator | n/a | n/a | 2026 | **None** | Tool only |
| [jeskko/ic7300-homebrew](https://github.com/jeskko/ic7300-homebrew) | 7300 | Emulator, reverse engineering, own C programs | Emulator; one owner booted it on a radio | Patched update | 2026 | MIT; **QEMU patches GPL** | MIT notes only |
| [zarthur/ic-7300_firmware](https://github.com/zarthur/ic-7300_firmware) | 7300 | Firmware tools | Not checked | n/a | 2026 | MIT | Little |
| [StevPem/HB-7300](https://github.com/StevPem/HB-7300), VK3TR | 7300 | Hardware and format notes; reports CRC and MD5, no signature | Partly | n/a | 2026 | **None** | Public description only |
| [crisemme/IC7300-ICAP-Port](https://github.com/crisemme/IC7300-ICAP-Port), IZ0IEN | 7300 | SD apps on 1.42, with a CW decoder | He says | SD update | 2026-12 | MIT | Shows the app interface moving between radios |
| [sq6emm/ic7610-bring-your-own-firmware](https://github.com/sq6emm/ic7610-bring-your-own-firmware) | 7610 | Package tools | Not claimed | n/a | 2026 | MIT | Little |
| GC0EZQ, D-STAR through a stock 7300 | 7300 | No new firmware: a PC program and the radio's IF or audio | He says | n/a | 2026-12-16 | Not checked | Proof that the "stock radio plus computer" route is worth having |
| 9H1LO's [write-ups](https://www.9h1lo.net/index.php/2026/12/03/icom-signed-firmware-amateur-radio-experimentation/) | 7300, others | Experiments, and the signing report | Bench | n/a | 2026-12-03 | n/a | The signing facts |

**IC-7100, IC-7300MK2, IC-7110:** no custom firmware found in any of the six
languages. **IC-905:** format documented, updates signed, so no way on.

## Other makers

| Project | Radio | What it does | Radio-proven | Last activity | Licence | Note |
|---|---|---|---|---|---|---|
| [SQ9PD FTX-1 mod](https://github.com/sq9pd/Yaesu-FTX-1-mod), and an [FTDX10 one](https://ftdx10-mod.sq9pd.pl) | Yaesu FTX-1, FTDX10 | Patched stock | Yes | 2026-11 | **None found** | Return: write Yaesu's files again |
| [fregster/FT991-A](https://github.com/fregster/FT991-A) | Yaesu FT-991A | Tools and notes for the H8SX main CPU and TI DSP | Early stage | 2026-12-02 | MIT | Ships no Yaesu code, by written policy. A good model |
| [Black Cat](https://github.com/3x1le/Yaesu-FT991a-Black-Cat-custom-firmware), R3NB | Yaesu FT-991A | Replaces the display firmware | Yes, his own radio | 2026 | **None found**; offers a modified maker's image | Read nothing |
| [WG5EEK](https://wg5eek.com/lab/) | FT-991/A | Wider transmit, newer noise reduction | He says | 2026 | Not stated | Opens transmit beyond the bands: the opposite of our rule |
| Open25 ([tylerwatt12](https://github.com/tylerwatt12/Open25-DM32)), WaveX, DM32Mayhem | Baofeng DM-32UV | P25, NXDN; new UI | Yes | 2026-12 | MIT; GPL-3.0; MIT as reported | |
| RadioFoundry | DMR handhelds | One firmware, thin layer per radio, installs from a browser | Yes | 2026-12 | MIT | **Its thin board layer** is what `src/board/` is trying to be |
| OpenRTX, OpenGD77, md380tools | DMR handhelds | Long-lived replacements | Yes | OpenRTX active | GPL; non-commercial; no licence file found | Ideas only |
| UV-K5: DualTachyon, egzumer, F4HWN (armel) | Quansheng | Replacements | Yes, very widely | F4HWN active; egzumer stopped 2024 | Apache-2.0 | Shows how fast a cheap, hard-to-brick radio gathers people |
| x6100_gui, OpenX6x00, g106-open | Xiegu | New UI or firmware | Yes | 2026 | LGPL / GPL | Nothing to read |
| kv4p-ht, Hermes-Lite 2 | Open hardware | Own radios | Yes | active | GPL-3.0; mixed | |

**Kenwood:** nothing found. One GitHub archive collects makers' firmware
packages, Icom's included; it is not linked here and must not be used.

## What stopped people

| What | Where | Effect |
|---|---|---|
| **Signed updates** | IC-905: RSA-2048, documented by sq6emm. IC-7760 1.15 (RSA-2048) and the **Japanese IC-7110 1.02 (ECDSA P-384)**: reported by Craig Magee through 9H1LO, who has not reproduced it. The European 7110 was not checked | No known way to install changed firmware |
| **Bricks** | sq6emm needed to write a 705's and a 9700's flash by hand during development | An A/B loader followed. The boot loader itself still exists once |
| **Losing interest or a key person** | egzumer (2024); OpenGD77's source gone from GitHub | Forks carried on where the licence allowed it |
| **Mixed licences** | OpenDMR's vocoder files, and everything built on them | Free releases only |
| Legal letters | **None found** | One radio's word is not a promise about Icom |

No source says the IC-9700 (1.50) or IC-705 (1.41) checks a signature, and
sq6emm's builds install on both.

## Worth a message (Bruce sends them; nothing was sent)

| Who | Suggested question |
|---|---|
| **GM4BRI** | "ShackBox already uses your board layer, through Open705. When the 9700 port is public, would you rather have us build on it as an upstream, or send you changes? Which FPGA control words are you sure of? Does the 24 kHz IF stream exist for MAIN and SUB at once?" |
| **F4JGF** | "Could you add a licence to your own files in Open9700-Apps? Is the IF inside the radio centred on 6 kHz in every mode, and does it follow MAIN only?" |
| **SQ6EMM** | "Which country is band plan 8 (144-147, 430-440, 1260-1270)? Is CI-V 28 00 really a band recall? Icom's guide lists it as voice memory transmit. Does the 9700 updater check anything beyond the MD5?" |
| **VA3BPF** | "Would a 9700 board in ic-705-emu be welcome?" |
| **9H1LO** | "Can the IC-7110 signature finding be reproduced, and does the European package do the same?" |

## Not searched well

Private groups and Discord servers, video talks (titles only), QQ and WeChat
groups, and Japanese blogs behind logins. GitLab and Codeberg gave nothing
through web search; their own search was not used.
