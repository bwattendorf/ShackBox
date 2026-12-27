# RC1 job 13 — Microphone equalizer

Branch `cloud/rc1-13-mic-eq` from `cloud/b4-rc-next`. The transmit
microphone EQ (`sbx_eq`) put on the transmit-audio settings page with
neutral names, Flat by default, the level never above what goes in, and
the CPU time measured.

PC work only: the cloud cannot build for ARM or run a radio. Everything
below is host tests, `cargo test` and the screen simulator.

## What is built

### Library — crates/eq (`design_mic`)
A microphone curve must never raise the level at any frequency, so it
cannot overdrive the modulator or widen the signal. The existing
whole-curve lowering (the "no gain above 3 kHz" rule) is generalised to a
cap that can run from any frequency, and `design_mic` caps from 20 Hz, so
**no frequency is above 0 dB**. A preset that would lift a band (the
presence or low-shelf curves) becomes that shape cut down, never a boost.
`design` keeps its exact old behaviour (used by the receive-side curves).

### FFI — crates/shackbox-ffi (`sbx_eq_design_mic`)
`sbx_eq_design_mic` (declared in `include/shackbox_eq.h`) designs the
microphone curve into a `struct sbx_eq`; `sbx_eq_run` / `sbx_eq_reset`
are unchanged. The shared body is `design_into`.

### Firmware — app/mic_eq.c + mic_eq.h
A small module that owns the chosen preset and its curve:
- **Neutral names** on the screen (no product name — that permission is
  still being asked): **Flat**, **Presence**, **Warm**, **Custom**. The
  library's own internal names never reach the page.
- **Flat is the default and an identity.** Preset 0 is Flat; a damaged
  value is Flat.
- The float **design runs only on the voc task** (which has a
  floating-point context and already runs the library): `mic_eq_set`
  records the choice on any task, `mic_eq_run` builds it on the voc task
  the first block after a change. So no task without a FP context runs
  the float design (passes `test_task_fp`).
- `mic_eq_sections()` is the CPU-cost proxy (sections × five
  multiply-accumulates a sample).

### Where the EQ runs (the transmit audio path)
`app/voc_cmd.c`: the **digital-voice transmit microphone block** (24 kHz,
the vocoder's `ring_mic`) runs through `mic_eq_run` before the vocoder;
the filter memory is cleared at each new transmission. **Nothing when
Flat/off — an identity by default.** The SSB/FM voice RF audio is shaped
on the SHARC, not the ARM, so that EQ is the laptop's DSP work and is not
in this job (said on the page and in the manual).

**Transmit safety:** no change to `drivers/tx_guard.*`, `drivers/radio.c`
keying, the watchdog, the time-out, the SWR, PA, heat, battery or voltage
protections, the band plans or any lock. `tools/test_tx_paths.py` passes
with its meaning unchanged (81180 checks, 0 failed). The EQ only shapes
audio while a transmission the operator already started is going out; it
keys nothing and changes no power.

### Settings and the page
- Byte **1020** (`mic_eq`) holds the preset (0 Flat .. 3 Custom); 0
  default, a damaged value is Flat. `firmware/docs/SETTINGS_MAP.md`
  updated. No other bytes used; Custom's five band gains are not an
  on-radio setting in this release (they would be a card file and a band
  editor — the library and module already carry them for a later one).
- **SET > Voice Modes** (`app/voice_ui.c`): a **Mic EQ** button on the
  "NB/NR/Notch at start" row cycles Flat → Presence → Warm, saves byte
  1020 (that byte alone, `settings_update`) and applies it live. The
  saved preset is applied at start by `voice_radio_keep`. The "EQ" is
  dropped from the "Tones, offset, VOX" not-yet line.
- Words in English and Japanese (`tools/lang.py`): `VOICE_MIC_EQ` and the
  four preset names; `str_id.h`, `str_en.c`, `lang/str_en_base.c`
  regenerated; `ja.txt` fully translated (0 skipped).
- Simulator: `sim/fake_mic_eq.c` stands in for `sbx_eq_*` (the sim links
  no Rust library); the FFI include path added to `sim/sim.mk`.

## Test results (counts)

- `cargo test -p eq`: **14 passed, 0 failed** (was 12; new:
  `a_mic_curve_never_raises_the_level_at_any_frequency` over every preset
  and 400+ user curves per rate on a 1 Hz grid, and a guard that the plain
  presets do rise above 0 dB so the cap is real).
- FFI `c/test_eq.c` (linked against `libshackbox_modes.a`): **ok** — every
  rate's mic curve has no frequency above 0 dB from 20 Hz up, the shape is
  kept, a boosting user curve is cut to 0.
- `cargo test -p shackbox-ffi --lib eq_if`: **1 passed** (struct layout).
- `test_mic_eq` (host, links the host library): **683 checks, 0 failed**.
  Cost line: **8 sections worst case, ~32 ns/sample host gcc -O2
  (0.77 ms for one second of 24 kHz microphone, host)**.
- `test_voice_set`: **792958 checks, 0 failed** (now links `app/mic_eq.c`
  + `sim/fake_mic_eq.c`).
- `test_cp_tune`: **19142780 checks, 0 failed** (now links
  `app/mic_eq.c`; already had the host library).
- `test_settings_bytes`: **300 / 0** (byte map still agrees;
  `test_job_block` checks `mic_eq` at 1020 and the 3 reserved bytes after it).
- `test_tx_paths`: **81180 / 0** (meaning unchanged).
- `test_task_fp`: **34 / 0** (the float design is reachable only from the
  voc task, which runs the library).
- `test_tx_fp`: **167 / 0**. `test_sd_paths`: **254 / 0**.
- `test_lang.py`: **3531 / 0**; `lang.py gen --check`: ok;
  `lang.py check ja.txt`: 3562/3562 translated, 0 skipped.
- **Simulator builds** (whole UI). The VOICE MODES page shows "Mic EQ"
  with the preset and cycles Flat → Presence → Warm, and the choice shows
  again after EXIT and reopening (read back from the settings byte) —
  screenshots read in the session.

Not run in the cloud (no `mkfs.fat`/`mtools` available): the card-based
nightly simulator tests (`test_ui_open.py`, `test_menu_tiles.py`) and the
full `make test` sweep. The VOICE MODES page's own UI check only confirms
the page title, which is unchanged; the page was exercised by hand in the
simulator instead. These run on the laptop/radio at the merge.

## What is NOT done / not in this job

- **SSB and FM voice RF audio** is shaped on the SHARC's DSP program, not
  the ARM, so this ARM EQ covers digital-voice transmit only. A SSB/FM mic
  EQ is a DSP (DSPPROG) change — the laptop's work, not the cloud's.
- **Custom's five band gains on the radio** (a band editor) are not built;
  the preset byte can select Custom and the library/module support it, but
  there is no on-radio editor and no card file reader wired in this job.
- **Heil Sound courtesy note and the "K9EID" / "In memory of Bob Heil"
  naming** are Bruce's step; until then the page shows only neutral names.
  The library still carries its internal `K9EID`/`Ragchew` identifiers (not
  shown anywhere on the screen); renaming the public page is unaffected.

## What must be seen on the radio

1. SET > Voice Modes: the **Mic EQ** key shows and cycles Flat → Presence
   → Warm; the choice survives a power-off (byte 1020 saved).
2. A **digital-voice transmission** (e.g. D-STAR or DMR into a dummy load,
   Bruce at the bench) with Presence and with Warm: a second radio decodes
   the audio; the EQ shapes the tone and **never splatters or widens** —
   measure the occupied bandwidth and deviation against Flat. Confirm no
   level rise over Flat (the library caps the curve to 0 dB; confirm on a
   real signal). The usual transmit safety (Transmit ON, power cap, SWR
   trip, watchdog) is unchanged.
3. The **CPU load** of the EQ on the Cortex-A9 during a DV transmission
   (the voc task's `dsp load` / `tx_busy`): the host figure is ~32 ns a
   sample; confirm the radio has the headroom at 24 kHz.
4. No audible click at the start of a transmission (the filter memory is
   reset at `tx_start`).

## What the merge (laptop) needs

- Rebuild the shackbox-ffi library for ARM so `sbx_eq_design_mic` is in
  it (the Rust change is in `crates/shackbox-ffi`).
- `app/mic_eq.c` is already in `APP_SRC` (firmware/src/Makefile, after
  `app/voice_ui.c`). The FFI header is mirrored to
  `firmware/src/include/shackbox_eq.h` (the ARM build's `-Iinclude`), a
  copy identical to `crates/shackbox-ffi/include/shackbox_eq.h` — keep the
  two in step if the header changes again.
- The settings byte 1020 is new in use but 0-default, so old settings
  files load as Flat (no migration).
- The cloud cannot build for ARM: watch the ARM APP build links
  `app/mic_eq.c` and `sbx_eq_design_mic`, and check RAM/stack (the module
  is tiny: a `struct sbx_eq` ~296 bytes of `.bss`, a 256-sample `int16_t`
  microphone block in `voc_cmd.c`'s existing static area).
- Full host tests and the screen self-test, then Bruce's radio test.
