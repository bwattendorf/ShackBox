# Other projects building custom radio firmware

Collected 2026-12-24 by a cloud session (branch `port-ic7110`), for the IC-7110
port and useful to the IC-9700 one.

**How to read it.** Names, licences and "last push" dates come from GitHub's own
search results on 2026-12-24 (UTC dates, so some say 12-25). "What it does" is
the project's own description unless a source is named. **Proven** says what the
project claims, not what we tested. "not stated" means we did not find it in the
public description; we did not open code to look.

**Licence rule** (CLAUDE.md): GPL, LGPL, AGPL and "none" are **description only,
never the code**. "Other" means GitHub could not name the licence: read the
licence file first and treat it as none until then. MIT, Apache and BSD may be
read, and are listed in docs/PROVENANCE.md if used. **No code of any project
here was opened for this list.**

## For the IC-7110 itself

**No custom firmware exists for it in public.** Three things do:

| Project | What it is | Proven | Last push | Licence |
|---|---|---|---|---|
| [M9XDT Icom-Reader](https://github.com/Craig-M-M9XDT/Icom-Reader) | Windows tool: reads the radio's ID over CI-V and records chip markings from a photo | No: its page says no live IC-7110 was used | 2026-12-22 | none |
| Craig Magee's signature check, told by [9H1LO](https://www.9h1lo.net/index.php/2026/12/03/icom-signed-firmware-amateur-radio-experimentation/) | Report that the Japanese 1.02 package is signed (ECDSA P-384) | Offline check only; 9H1LO did not reproduce it | article 2026-12-03 | text only |
| M9XDT, IC-7110 research Part 2 (R17), summed up in `M9XDT_R17.md` | Research on the 1.02 packages and the hardware: signatures, regional structures, backup battery. Names a repository, Icom-Research, that the cloud session could not read | Offline only; the firmware findings are not confirmed on a radio | December 2026 | not known |

## Icom radios

| Project | Radio | What it does | Proven on a radio | Gets on / goes back | Last push | Licence | What we could use |
|---|---|---|---|---|---|---|---|
| [va3bpf/Open705](https://github.com/va3bpf/Open705) | IC-705 | Whole open firmware from the SD card | yes (our upstream) | Hook in Icom's updater / hold POWER | 2026-12-25 | MIT | Already our base |
| [va3bpf/ic-705-emu](https://github.com/va3bpf/ic-705-emu) | IC-705 | Runs stock firmware in QEMU | emulator | n/a | 2026-12-12 | MIT | Method for any RZ/A1 radio |
| [Billytech-org/bicat-ic705-emulator](https://github.com/Billytech-org/bicat-ic705-emulator) | IC-705 | Another QEMU machine | emulator | n/a | 2026-12-23 | MIT | A second opinion on peripherals |
| [sq6emm/icom-custom-firmware](https://github.com/sq6emm/icom-custom-firmware) | IC-705, IC-9700 | Patches stock: transverters, A/B boot, SD-card apps | yes: E 705 and 9700; its Japanese 705 build was emulator-only | Patched package through Icom's updater / switch to the other slot | 2026-12-05 | MIT | Safest known pattern: keep the old firmware in the second slot |
| [sq6emm/ic705-ic9700-ic905-bring-your-own-firmware](https://github.com/sq6emm/ic705-ic9700-ic905-bring-your-own-firmware) | 705, 9700, 905 | Format and flash notes | 705 and 9700 repack; 905 signed | n/a | 2026-11-13 | MIT | Already used |
| [sq6emm/ic7610-bring-your-own-firmware](https://github.com/sq6emm/ic7610-bring-your-own-firmware) | IC-7610 | The same for the 7610 | Repack not tried on a radio (9H1LO, 2026-12-03) | not stated | 2026-11-05 | MIT | A **two-receiver** Icom with an open-able package |
| [sq6emm/icap-sdk](https://github.com/sq6emm/icap-sdk) | 705, 9700 | App interface for his firmware | yes | SD card | 2026-12-05 | Other (its apps are GPL-3: CLAUDE.md) | Interface ideas from the text only |
| [sq6emm/open705](https://github.com/sq6emm/open705) | IC-705 | Open firmware | not stated | not stated | 2026-12-24 | GPL-3.0 | Nothing: description only |
| [ea5jlj/skim-ic705](https://github.com/ea5jlj/skim-ic705), [francescocozzi/cw-icap](https://github.com/francescocozzi/cw-icap), [DanielBausset/ic705-dxspots](https://github.com/DanielBausset/ic705-dxspots) | 705, 9700 | CW skimmer, CW decoder, DX spots as SD apps | not stated | SD card, on sq6emm's firmware | 2026-12-06, 11-21, 11-30 | MIT | Possible decoder comparison |
| [JJ1BBY/ic_cfw_apps](https://github.com/JJ1BBY/ic_cfw_apps) | 705, 7300 | Apps and a package builder (Japan) | not stated | The user's own package | 2026-12-21 | none | Description only |
| [BI1BIF/IC-705-Firmware](https://github.com/BI1BIF/IC-705-Firmware) | IC-705 | FT8, APRS maps, weather (China) | yes, many users | Browser converter | 2026-12-18 | none | Description only (CLAUDE.md) |
| [Curium-3391/ic705-backup-firmware](https://github.com/Curium-3391/ic705-backup-firmware) | IC-705 (J) | Reads the whole storage for a backup | yes, J 1.40 | Patched package | 2026-12-16 | MIT | **The idea to copy first on any new radio: back up before anything else** |
| [Dfinitski/IC-705-Main-CPU-Firmware](https://github.com/Dfinitski/IC-705-Main-CPU-Firmware) | IC-705 | FreeDV receive, wider ranges | not stated | not stated | 2026-12-08 | none | Description only |
| [VK6BX JA-to-VK tool](https://github.com/VK6BX/IC-705-JA-to-VK-Firmware-Tool) | IC-705 | Change a Japanese radio's region | **no: "not working"**, its own words | n/a | 2026-12-24 | Other | A lesson: region is not one byte |
| [jeskko/ic7300-homebrew](https://github.com/jeskko/ic7300-homebrew) | IC-7300 | QEMU machine and homebrew kit | emulator | n/a | 2026-10-02 | MIT (its QEMU patches are GPL) | RZ/A1 device knowledge |
| [crisemme/IC7300-ICAP-Port](https://github.com/crisemme/IC7300-ICAP-Port) | IC-7300 | SD apps, CW decoder | not stated | not stated | 2026-12-15 | MIT | Worth reading for the 7300 family |
| [zarthur/ic-7300_firmware](https://github.com/zarthur/ic-7300_firmware) | IC-7300 | Package rebuilt byte for byte | no | n/a | 2026-10-08 | MIT | Format notes |
| [VK3TR/HB-7300](https://github.com/VK3TR/HB-7300) | IC-7300 | Reverse-engineering notes | not stated | not stated | 2026-11-20 | none | Description only |
| [EA2OY/LINCE-7300](https://github.com/EA2OY/LINCE-7300) | IC-7300 | FT8, SSTV, CW from the card (Spain) | **no: "beta, untested"** | SD card | 2026-12-25 | GPL-3.0 | Description only |
| [PatchworkHam/7300MK2_Firmware_Tools](https://github.com/PatchworkHam/7300MK2_Firmware_Tools) | IC-7300MK2 | Unpacks and packs; says it can replace the certificate to pass the check (China) | not stated | not stated | 2026-12-10 | GPL-3.0 | **Only the fact** that the MK2 checks a certificate. We do not use or point users to a bypass |
| [lw7dfm/ic9700-qemu](https://github.com/lw7dfm/ic9700-qemu) | IC-9700 | Emulator from one package file | emulator | n/a | 2026-11-22 | MIT | For the IC-9700 port |
| [Sebradio/Open9700-Apps](https://github.com/Sebradio/Open9700-Apps), [zs6iix/ic9700-cw](https://github.com/zs6iix/ic9700-cw) | IC-9700 | DMR test, CW decoder | not stated | SD card, on sq6emm's | 2026-12-20, 12-03 | none | Description only |
| [liuweiasia-sketch/icom-ic7610J-flash-recovery](https://github.com/liuweiasia-sketch/icom-ic7610J-flash-recovery) | IC-7610 | Notes on reviving a radio that would not start **after an update** | yes, a repair | Flash chip | 2026-12-09 | Other | Shows what a bad update costs |
| [mcdaniel67/id5100-cfw](https://github.com/mcdaniel67/id5100-cfw) | ID-5100 | Analog APRS in the main unit | yes: bench and driving; one packet heard by a gateway | Own Linux installer / Icom's updater brought it back | 2026-12-23 | MIT | **Closest in shape**: a mobile with a separate head and two processors. Read it |
| [grayhex/ID52Mod](https://github.com/grayhex/ID52Mod), [magicguide-debug/ID-52AE-aprs](https://github.com/magicguide-debug/ID-52AE-aprs) | ID-52 | Mods; APRS and offline maps | not stated | not stated | 2026-12-23, 12-21 | none | Description only |
| [bellx2/icr30_emulator](https://github.com/bellx2/icr30_emulator) | IC-R30 | Runs its CPU and DSP code | simulator | n/a | 2026-11-30 | GPL-3.0 | Description only |

Nothing was found for the **IC-7100** or, beyond the notes above, the **IC-905**.

## Other makers

| Project | Radio | What it does | Proven | Gets on / goes back | Last push | Licence | What we could use |
|---|---|---|---|---|---|---|---|
| [OpenRTX](https://github.com/OpenRTX/OpenRTX) | MD-380 family, others | Modular open firmware, M17 | yes, long-standing | Maker's boot loader | 2026-12-22 | none shown by GitHub | Its split of core, board and driver, from its public docs |
| [open-ham/OpenGD77](https://github.com/open-ham/OpenGD77) and [TA8BMO's version](https://github.com/TA8BMO/OpenGD77-TA8BMO) | GD-77, MD-UV380, DM-1701 | DMR; the newer one adds P25 | yes, long-standing | USB loader | 2022-12-08; 2026-12-23 | GPL-2.0; none | Description only |
| [RadioFoundry](https://github.com/RadioFoundry/RadioFoundry) | Several DMR handhelds | "One codebase, many models": DMR, P25, NXDN, trunking | not stated | not stated | 2026-12-25 | MIT | **How one codebase serves many radios**: the same problem as ours |
| [limehawk/td-h3-fw](https://github.com/limehawk/td-h3-fw) | TD-H3 | Open firmware | not stated | not stated | 2026-12-22 | MIT | Small, readable |
| [Open25-DM32](https://github.com/tylerwatt12/Open25-DM32), [va3bpf/OpenDMR](https://github.com/va3bpf/OpenDMR), [RadioWorks](https://github.com/w2wfp/radioworks) | DM-32UV | P25, DMR | not stated | not stated | 2026-11-30, 12-25, 12-22 | MIT, Other, MIT | P25 and DMR checks |
| [anytone878_kitchen](https://github.com/madcamel/anytone878_kitchen), [d878uvii-patcher](https://github.com/ratzori/d878uvii-patcher) | AT-D878UV | Selectable patches to stock | not stated | Patched maker's file | 2026-12-18, 10-14 | MIT | Bruce owns this radio |
| [egzumer](https://github.com/egzumer/uv-k5-firmware-custom), [armel](https://github.com/armel/uv-k1-k5v3-firmware-custom), [losehu (China)](https://github.com/losehu/uv-k5-firmware-custom) | Quansheng UV-K5 and family | Open firmware with very many users | yes | Maker's USB loader, both ways | 2024-08-20, 2026-12-24, 2026-10-05 | Apache-2.0 | **Why it took off**: easy in, easy out |
| [DualTachyon/uv-k5-firmware](https://github.com/DualTachyon/uv-k5-firmware) | UV-K5 | The first open rewrite | yes | same | 2023-11-07, archived | Apache-2.0 | Ended, but its licence let others carry on |
| [md380tools](https://github.com/travisgoodspeed/md380tools) | MD-380 | Early patches | yes | Maker's loader | 2026-11-02 | none | History |
| [IU1WXY](https://github.com/IU1WXY/X6100-IU1WXY), [fventuri baseband](https://github.com/fventuri/x6100-oem-but-not-quite) | Xiegu X6100 | New firmware for the Linux side and the baseband | not stated | not stated | 2026-11-20, 11-24 | Other; MIT | A radio with **two processors where each half was replaced on its own** |
| [Guru-RF/X6200-Baseband](https://github.com/Guru-RF/X6200-Baseband) | Xiegu X6200 | New baseband | not stated | not stated | 2026-12-22 | GPL-3.0 | Description only |
| [UHSDR](https://github.com/df8oe/UHSDR), [EA2OY's mcHF version](https://github.com/EA2OY/mchf-firmware-ea2oy) | mcHF, OVI40 | Open HF set | yes, long-standing | Own boot loader | 2023-05-14; 2026-12-25 | Other; GPL-3.0 | Description only |
| [uSDXOpen](https://github.com/GW8RDI/uSDXOpen) | uSDX | Open QRP firmware | not stated | Programmer | 2025-08-31 | GPL-3.0 | Description only |
| [FT-710 custom](https://github.com/Reid-n0rc/FT-710_Custom_Firmware), [FT-991A R3NB (Russia)](https://github.com/3x1le/Yaesu-FT991a-Black-Cat-custom-firmware), [FT991-A fregster](https://github.com/fregster/FT991-A), [FTX-1 notes](https://github.com/Reid-n0rc/FTX-1_Firmware) | Yaesu | Changes to stock | not stated | not stated | 2026-12-17, 12-21, 12-22, 10-28 | none, none, MIT, none | Mostly description only |
| [K5HDM/OpenD74](https://github.com/K5HDM/OpenD74) | Kenwood TH-D74 | Experimental, adds DV modes | not stated | not stated | 2026-12-25 | GPL-2.0 | Description only |
| [trigpoint-radio/c62 (GitLab)](https://gitlab.com/trigpoint-radio/c62) | Retevis C62 | Experimental firmware | not stated | not stated | 2026-12-24 | not checked | Description only |

**Beside the radio, not inside it** (the second way in IC7110.md):
[rigplane-core](https://github.com/rigplane/rigplane-core), MIT, 2026-12-25: a
Python library and web page for Icom radios over USB and network, with
two-receiver screens for the IC-7610. It does **not** list the IC-7110. Before
reading its network code, find out where the author learnt the protocol: the best
known other program, wfview, is GPL.

## Stopped, failed or limited, and why

| What | Why |
|---|---|
| IC-905 | Signed. sq6emm decodes the package but cannot make one the radio should accept |
| IC-7760, IC-7110 | Reported signed (one source, not reproduced) |
| IC-705 region change (VK6BX) | Does not work, by its own description |
| IC-7610 that would not start after an update | Needed the flash chip; the field notes are public |
| UV-K5 original | The author archived it in 2023; Apache-2.0 let others continue |
| UV-K5 collection (Tunas1337) | Archived 2024-04-10; reason not stated |
| **Legal letters** | **None found.** That is a gap in what was searched, not proof there were none |

**What the ones that worked share:** a way back that does not need a soldering
iron, the user's own copy of the maker's file, and a licence that lets others
carry on. The IC-7110 has the first only through Icom's own updater.

## Worth contacting (Bruce sends any message himself)

| Who | Why | Suggested question |
|---|---|---|
| **Craig Magee, M9XDT** | The only source on the 7110's signing | "9H1LO wrote that you verified ECDSA P-384 signatures on the Japanese IC-7110 1.02 package. Could you publish how you checked, and have you since looked at the European package or seen a radio refuse a changed one?" |
| **sq6emm (Dawid)** | Knows the family best | "Have you looked at the IC-7110 package? Is it the IC-905 scheme or something new, and do you plan to work on it?" |
| **mcdaniel67** (ID-5100) | Separate head, two processors, MIT | "What did you learn about the head-to-main link and about recovering the head that you would tell someone starting on another Icom mobile?" |
| **RadioFoundry** | One codebase, many radios, MIT | "How do you keep one set of features across different radios without it splitting? What would you do differently?" |
| **rigplane-core (morozsm)** | MIT, two-receiver web page | "Is IC-7110 support planned, and where did your knowledge of Icom's network protocol come from? We can only use sources free of GPL code." |
| **Icom** (through Icom America) | The straight question | "Will the IC-7110 have any supported way for owners to run their own software on it, or will the network protocol be documented?" |

## What was and was not searched

Searched: GitHub's repository search (about 45 queries, including Russian,
Chinese and Japanese words), GitLab's project search (8 queries), web searches in
English, German and Japanese, one Polish forum thread
([mikrofale.cafe](https://mikrofale.cafe/showthread.php?tid=1296), which confirms
the IC-905's signature), and the 9H1LO articles.

Not done: **Codeberg** (its search did not answer this session), Facebook,
Discord, Telegram, QQ and closed groups.io lists, conference talks, and the
Russian and Chinese forums themselves. The Russian, Chinese and Japanese firmware
words found little on GitHub, so work shared only on those forums is **probably
missing here**. Dates and licences change: check again before relying on a row.
