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
