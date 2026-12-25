# IC-9700: research and port plan

Branch `port-ic9700`, from beta4. Bruce asked on 2026-12-24: "start 2 new
branches one for the ic 9700 and the other for the ic7110 work ... do a lot
of research on migrating this software to be [compatible] with these radios".
The IC-9700 is the IC-705's closest relative, so this one can go furthest.

## Rules

- Read CLAUDE.md first (its "Rules for this repo" and "Working rules" apply),
  then docs/RADIO_RESEARCH.md, docs/PORTING.md, docs/APP_PLATFORM_PLAN.md,
  docs/MAKE_AN_APP.md (branch app-guide until it is merged) and section 4 of
  docs/PORTING.md on branch cloud/porting-receivers. Build on them: do not
  repeat what they already answer.
- Every fact gets its source, the date it was read and a tag: [Icom],
  [Comm] (community), [Inf] (inferred) or [?] (unknown). Say plainly when
  something is not public. Two sources for anything a design depends on.
- Never read GPL, LGPL or AGPL source, or code with no licence (Hamlib,
  wfview, flrig, WSJT-X, sq6emm's GPL apps, jeskko's QEMU patches). MIT code
  and docs may be read; list them in docs/PROVENANCE.md.
- Never download, decode, commit, quote or link a copy of an Icom firmware
  package, service manual or schematic. Links to Icom's own public pages are
  fine. If a step needs such a file, write it as a step for Bruce's laptop.
- No radio is attached. Write nothing that flashes, unlocks or keys a radio,
  and never suggest trying an unproven boot change on a real one.
- Work only on this branch. Do not change how the IC-705 build behaves: its
  tests must give the same result. Shared code changes go in small commits
  that say why, so they can be merged to beta4 on their own.
- Transmit on a new radio is designed, never enabled: Transmit OFF, tx_guard
  in front of every key-up, its own band table and bench locks.
- No personal details. Commit as `local <local@localhost>`.
- Do not post to other projects or email anyone. List questions for Bruce.

## Added by Bruce, 2026-12-24: notes and other projects

- Read docs/ports/FIRMWARE_NOTES.md first: what we already know about this
  radio's firmware, and where our tools are. Keep it up to date.
- **Search for other projects building custom firmware**, into
  docs/ports/CUSTOM_FIRMWARE_PROJECTS.md: for this radio, for its Icom family
  (IC-705, IC-7100, IC-7300, IC-7300MK2, IC-7610, IC-905, IC-9700, IC-7110),
  and for other makers' radios where the method could help (for example the
  open firmware projects for DMR handhelds and small HF sets). Search GitHub,
  GitLab, Codeberg, forums, groups, conference talks and blogs, in Japanese,
  Polish, German, Russian and Chinese as well as English.
- One row each: name, link, radio, what it does, proven on a real radio or
  not, how it gets onto the radio, how it goes back to stock, last activity,
  **licence**, and what we could use.
- Check the licence before opening any source. GPL, LGPL, AGPL or no licence:
  use only the project's public description, and never read its code. MIT,
  BSD and Apache: may be read, and are listed in docs/PROVENANCE.md if used.
- Include projects that failed or were stopped, and why (signing, bricked
  radios, legal letters).
- List the projects worth contacting, with a suggested question for each.
  Bruce sends any message himself.

## Part 1: research, into docs/ports/IC9700.md

1. **Board:** main CPU part and memory, flash layout and A/B slots, sub CPU
   and front CPU, FPGA, "DV DSP", audio codecs, LAN chip, display, touch, keys
   and dials, power sequence. Read sq6emm's MIT documents in full, above all
   the 9700 flash layout and the SD app notes.
2. **The question that decides the port:** where demodulation runs (FPGA, DSP
   or main CPU), and whether we could run our own program there as we do on
   the 705's SHARC. Give the evidence for and against each answer.
3. **Boot and recovery:** how a changed bootstrap gets on through Icom's own
   updater, how to get back to stock, the brick risk, what a flash programmer
   can restore. What the 705's hook could reuse.
4. **RF differences:** 2 m, 70 cm and 23 cm; the 23 cm IF chain; two
   receivers (main and sub) and satellite mode; power per band; D-STAR DD.
5. **Remote and network:** wired LAN instead of Wi-Fi, no Bluetooth: what
   each ShackBox network feature needs instead.
6. **CI-V:** the commands in Icom's public manual, compared with what
   crates/civ covers, and the ones to refuse (crates/civ guard rules).
7. **What works without new firmware:** what a computer or a ShackBox
   IC-705 could do with a stock IC-9700 over CI-V or LAN today.

## Part 2: compare with our code, into docs/ports/IC9700_GAP.md

8. A table of every firmware module and page: works as it is, needs a setting,
   needs a new driver, or cannot work, with the reason and the file.
9. The same for the card apps: which need only the app kit.
10. An honest plan: stages, what each proves, what stops it, and a size
    estimate with its assumptions.

## Part 3: code that can be tested on a PC

11. A radio description (bands, receivers, display size, keys, dials, network,
    Bluetooth, GPS) with the IC-705's values and an IC-9700 one, unknown
    values marked, and tests. The IC-705 values must match today's.
12. The IC-9700 transmit band tables per region (2 m, 70 cm, 23 cm) from
    published rules, with edge tests, compiled out of every current build.
13. A simulator profile for a second receiver and the IC-9700's keys, once 11
    is in.

## Finish with

A status section at the end of this file: what was done, what was tested
(with counts), what was not, the questions for Bruce, and the next three
steps. Commit and push often. Keep going down the list until it is done.

## Status, 2026-12-25

All 13 items and the added project survey are done, as far as a session with
no radio can take them.

**The finding that changes the plan:** GM4BRI announced on 2026-12-16 that
Open705 already receives on his IC-9700, on all three bands, with the scope and
the SUB receiver. He promised the source (MIT) before Christmas. It was not
public on 2026-12-25. Our own bring-up would repeat his work.

### Done

| Items | Where |
|---|---|
| 1-7, research | docs/ports/IC9700.md |
| Other projects | docs/ports/CUSTOM_FIRMWARE_PROJECTS.md; FIRMWARE_NOTES.md and RADIO_RESEARCH.md corrected |
| 8-10, comparison and plan | docs/ports/IC9700_GAP.md |
| 11, radio description | `firmware/src/board/radio_desc.*`, `board/ic705/radio_desc.c`, `board/ic9700/radio_desc.c` |
| 12, transmit bands | `firmware/src/board/ic9700/tx_bands.*`, `board_tx_bands_us.h`, `_jp.h` |
| 13, simulator | `shackbox-sim -r ic9700`, `firmware/src/sim/sim_9700.c` |

Main answers: the main CPU is the 705's RZ/A1H. There is no SHARC: the FPGA
demodulates, so our DSP program cannot run there. The main CPU does get a 24
kHz IF stream (one author's report), enough for narrow modes. The flash cannot
be read or written in circuit, which our notes had wrong.

### Tested

| Check | Before (00f916ec) | Now |
|---|---|---|
| C host tests, `make test` | 3,152,728 checks | 3,202,445 checks, 0 failed |
| of which new: `test_ic9700_bands`, `test_radio_desc`, `test_port_ic9700.py` | | 47,020 + 2,253 + 9 |
| Rust, `cargo test --workspace --release` | not run; no Rust file changed | 3,092 passed, 0 failed, 43 ignored |
| `tools/test_sim_ic9700.py` (new, not in `make test`) | | 20 checks, 0 failed |
| The simulator's tour as an IC-705 | 12 screens | the same 12, byte for byte |

- The "before" run showed 2 failures, `test_layout_mem` and `test_meter_draw`.
  They came from this computer (AddressSanitizer refused to start) and pass
  with `ASAN_OPTIONS=verify_asan_link_order=0`, which the second run used.
- Every other IC-705 test gives the same count, except two that scan all source
  files and now read the new ones too: `test_tx_paths` (+378) and
  `test_fpga_link` (+8), both 0 failed.
- Seven errors put in on purpose (a band edge 1 Hz off, SUB not transmitting in
  satellite mode, and so on) were each caught.

### Not tested, not done

- Nothing ran on an IC-9700, or on an IC-705.
- No ARM image was built. The commands `make` would run for BOOT.BIN and
  APP.BIN are the same before and after (140 and 1,651 lines), and no file they
  compile was changed.
- The band tables are a programmer's reading of the rules, not legal advice.
  Several rule pages were read through a search summary.
- Seven facts rest on one source (listed in IC9700.md).
- GitLab, Codeberg, private groups and video talks were not searched well.
- The simulator's SUB line is a stand-in, not a two-receiver screen design.

### Found on the way, not changed

- `ui/freq.c` drops the thousands of MHz: 1296.200 shows as 296.200 (seen in
  the simulator). Five other places stop at 470 MHz or 1 GHz (IC9700_GAP.md).
- `tools/civ_guard.py` lets through seven kinds of frame that matter on a
  9700, satellite mode and the MAIN/SUB swap among them (IC9700.md section 6).
- `tools/test_sim_filters.py` fails 6 of 15 on the untouched branch too: it
  expects three SSB filters, and there are five.
- `tx_guard.c` holds its UK, European and narrow tables itself. A port needs all
  five from the board, and must be told that SUB transmits in satellite mode.

### Questions for Bruce

1. **GM4BRI:** will you write to him? A suggested question is in
   CUSTOM_FIRMWARE_PROJECTS.md, with ones for F4JGF, SQ6EMM, VA3BPF and 9H1LO.
   Build on his port when it appears, or keep our own?
2. **A radio:** do you have, or plan to get, an IC-9700? Is unsoldering its flash
   chip for a backup acceptable? Without that, a bad boot loader has no way back.
3. **70 cm power in the US:** the 9700 makes 75 W, and 47 CFR 97.313(f) allows
   50 W in areas that include Rhode Island and Florida. Cap 70 cm at 50 W
   everywhere, only there by GPS or grid, or warn?
4. **UK:** 430-432 MHz is left out (40 W ERP limit). 23 cm is 1240-1300 for now,
   until Ofcom's answer to ECC Decision (25)01 is known. Agreed?
5. **Europe on 23 cm:** the table allows 1240-1245 and 1296-1298 only, the part
   that holds in Italy too. Agreed?
6. **Japan:** 1260-1270 is satellite only, so it is left out until tx_guard knows
   satellite mode. Agreed?
7. **Unknown region:** 2 m only, no 70 cm or 23 cm. Agreed?
8. **Stock 9700 first:** should the receive-only PC tool (stage 1) come before any
   firmware work?
9. **CI-V guard:** may the seven missing frames be added to `crates/civ` and
   `tools/civ_guard.py`? They would be refused for the 705 too.

### Next three steps

1. Bruce writes to GM4BRI. Then read his repository when it is public, and
   check IC9700.md against it.
2. The receive-only PC tool: a stock 9700's audio and 12 kHz IF into our
   decoders. No risk to a radio.
3. In beta.4's app kit, number the receivers in every call (IC9700_GAP.md
   section 9). The IC-7110 needs the same.

One for the `port-ic7110` branch: the Japanese IC-7110 1.02 package is reported
to be signed (ECDSA P-384), second hand and not reproduced. If true, changed
firmware will not install there.
