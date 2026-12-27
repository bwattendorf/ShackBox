# IC-7110: research and port plan

Branch `port-ic7110`, from beta4. Bruce asked on 2026-12-24: "start 2 new
branches one for the ic 9700 and the other for the ic7110 work ... do a lot
of research on migrating this software to be [compatible] with these radios".
The IC-7110 is new and little is public, so this one is mostly research and
getting our code ready for a radio with two receivers.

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

- Bruce's own copy of the 7110 firmware stays on his laptop and its format
  study is on hold (his decision, 2026-12-21). Do not ask for it or build on
  guesses about it.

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

## Part 1: research, into docs/ports/IC7110.md

1. **What has changed since 2026-12-21:** has it shipped, where; new firmware
   versions and their public notes; Icom's basic and advanced manuals; the
   CI-V reference; an FCC grant with internal photos; teardowns, reviews.
2. **The question that decides the port:** are its update packages signed?
   Look for public evidence only (the IC-905's are, the IC-705's and
   IC-9700's are not). If nobody knows, say so and say what would show it.
3. **Board:** CPU, DSP, FPGA, memory, Wi-Fi and Bluetooth chip, and the link
   between the control head and the main unit.
4. **RF:** two receivers and what they can do at once, direct sampling below
   74.8 MHz and the 38.85 MHz IF above it, 100 W on HF and 50 W on VHF/UHF,
   and what higher power changes for every ShackBox transmit limit.
5. **Remote and network:** Icom's Wi-Fi remote, online update, two USB-C
   ports, CI-V over each.
6. **CI-V:** the commands in Icom's public manual, compared with what
   crates/civ covers, and the ones to refuse (crates/civ guard rules).
7. **If the radio cannot take our firmware:** a second way, with the same
   ShackBox features run beside a stock IC-7110 over CI-V, USB audio or
   Wi-Fi (on a computer, a small Linux box or a phone browser). Compare what
   each could do, and recommend one.

## Part 2: compare with our code, into docs/ports/IC7110_GAP.md

8. A table of every firmware module and page: works as it is, needs a setting,
   needs a new driver, or cannot work, with the reason and the file.
9. The same for the card apps: which need only the app kit.
10. Features two receivers make possible (APRS on 2 m while working HF, two
    decoders at once), with what each needs from the app kit.
11. An honest plan with both outcomes, signed and not signed: stages, what
    each proves, what stops it, a size estimate with its assumptions.

## Part 3: code that can be tested on a PC

12. The two-receiver rules of the app kit (docs/APP_PLATFORM_PLAN.md and
    CLAUDE.md: every call names a receiver, 0 is the main one) as a small
    tested model: tuning, S-meter, audio, which one transmits. The app kit
    itself is being built on the laptop: propose changes, do not edit
    firmware/src/apps/kit.
13. If part 1 recommends the second way: the CI-V client pieces it needs in
    crates/civ, tested against made-up frames from the public manual, with
    every command that keys or writes settings refused by default.
14. The transmit band tables per region from published rules, with edge
    tests, compiled out of every current build.

## Finish with

A status section at the end of this file: what was done, what was tested
(with counts), what was not, the questions for Bruce, and the next three
steps. Commit and push often. Keep going down the list until it is done.

## Status (2026-12-25)

All 14 items are done as far as they can be without a radio. **Nothing here has
run on an IC-7110**, and nothing here can key one.

### Done

| Items | Result |
|---|---|
| 1-7, research | `docs/ports/IC7110.md`; `FIRMWARE_NOTES.md` brought up to date |
| Other projects | `docs/ports/CUSTOM_FIRMWARE_PROJECTS.md`, with whom to contact and what to ask |
| 8-11, our code | `docs/ports/IC7110_GAP.md`: 548 firmware files, card apps, two-receiver features, both plans |
| 12, two receivers | `crates/receivers`, a model; `docs/ports/APP_KIT_TWO_RECEIVERS.md`, the proposal for the kit |
| 13, CI-V client | `crates/civ/src/ic7110.rs` and `ic7110/{meter,visit,scope}.rs`: an allow-list; reads the Sub band and goes back |
| 14, band tables | `crates/civ/src/ic7110/bands.rs`: legal segment and power by region, and what the radio covers |

**The headline:** one researcher reports that the Japanese update package is
signed (ECDSA P-384). Nobody has confirmed it, and nobody has checked the
European one. Until that changes, the port is a program **beside** a stock radio,
over USB.

### Tested (on a PC)

| Check | Result |
|---|---|
| `cargo test --workspace --release` | 3,148 passed, 0 failed, 43 ignored |
| New tests among them | 56: receivers 20, CI-V client 18, scope 9, bands 9 |
| Deliberate faults in the new `civ` code | 10 tried; 7 caught at first, 3 more after tests were added |
| `cargo fmt --all --check`; clippy, all targets, warnings as errors | clean |
| `libshackbox_modes.a`, before and after, PC and ARM | same size, same section sizes, same symbols; no new code in it |
| `make test` in `firmware/src` | 2,986,196 checks; see below |
| `firmware/`, `site/`, `CLAUDE.md` | not changed |

`make test` ended with 2 failures, `test_meter_draw` and `test_layout_mem`: this
cloud machine preloads a library that the address checker refuses to start
under. Run alone with that start-up check off, both pass (18 and 33 checks).
A second run against the real PC library (3,152,728 checks) also failed 3 checks
of `test_relink`, because that run names another library path on the command
line, which is what the test looks for.

### Not done, or not known

- No test on a radio. The CI-V frames are made up from Icom's guide.
- The USB audio and serial part of the program beside the radio: not started.
- The ARM firmware was not built (no ARM C compiler here), only our library.
- CPU, DSP, FPGA, the head-to-body link, the Wi-Fi remote's protocol and the
  Japanese radio's transmit ranges are not public.
- Not known: whether USB audio carries both receivers, whether Sub hears while
  Main transmits, and which side airband counts on.
- UK power limits come from a wiki that quotes Ofcom; Ofcom's site refuses
  automated reads. The edges match the firmware's own UK table.
- Codeberg, closed groups and conference talks were not searched.

### Questions for Bruce

1. Build the program beside the radio first, whatever happens with signing?
2. Will you buy or borrow an IC-7110, and about when?
3. First home for that program: a laptop, or a small Linux box for the RV?
4. Will you write to Craig Magee, M9XDT, about the signature? The question is in
   `CUSTOM_FIRMWARE_PROJECTS.md`.
5. Keep the study of your own firmware copy on hold? Suggested: yes, until 4 is
   answered.
6. Which starting power for a 100 W radio? Suggested: 5 %, about 5 W, with
   Transmit OFF as always.
7. Where the limit depends on the antenna or the country (UK 430-431 MHz, all of
   Europe), the tables give no power until the operator enters one. Right?
8. Leave 60 m refused on this radio too? Suggested: yes.
9. Could the laptop session check IC-705 CI-V guide p. 18? Its memory record
   probably has a second block for split, which `crates/civ/src/mem.rs` lacks.

### Next three steps

1. Laptop session: take `APP_KIT_TWO_RECEIVERS.md` into the kit before the first
   app uses a tune or audio call.
2. Cloud: the PC program's serial and audio layer, against a made-up radio.
3. With a radio, receive only, about ten minutes (stage S1 in `IC7110_GAP.md`):
   read the ID and both bands, take one scope line, and record USB audio with a
   different signal on each receiver.

### After the list (2026-12-25)

- Bruce lifted the hold on the firmware format study (10:06 ET). Nothing was
  started on it in this cloud session.
- Started: `tools/shackbox-beside` (`docs/ports/BESIDE.md`), against a made-up
  radio only. 15 tests.

### WWV, Hell, JT65 and JT9 (2026-12-27)

- `tools/shackbox-beside` receives all four from USB sound, a WAV file or
  another program. Receive only. How to run it and what is proven:
  `docs/ports/BESIDE.md`. Not tested on a real radio or a real sound device.
- `crates/wwv` was brought over unchanged from `cloud/b4-rc-next`.
- JT65/JT9 instead of Q65: our Q65 crate uses its own code and sync, so it
  cannot read other stations' Q65.
- Not possible today: these modes on the radio itself. No loader for the
  IC-7110 is known.
