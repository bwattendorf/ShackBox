# cloud/cw-ideas: status

Bruce's Ideas list item "CWK 1.6 by IZ0JNY", part (2) only: feature
ideas for ShackBox's own CW skimmer and CW page. Part (1), the CI-V
black-box test, needs Bruce's radio and PC and was not done. What it
should measure is listed at the end of docs/CW_IDEAS.md.

## Source

The program's public English user manual (the PDF on its v1.6 GitHub
release page) was read in full, as text taken from the PDF. The program
is GPL-3.0, so its source was never opened. The ideas are written in our
own words. The program's name, wording and screens are not in the code
or any UI string.

## Built

- `docs/CW_IDEAS.md`: the feature list. For each idea: what ShackBox has
  today, what was built, what is missing, whether it can be done on the
  PC or needs the radio, and the safety rule for sending.
- `crates/cwassist` (no_std, no allocation; uses skimmer, kmem, awards):
  - `alert`: a wanted-call list (16) with one alert per run of sightings
    and another only after two quiet minutes. New-one alerts come through
    a `NewOne` hook (`AwardsCheck` wraps `awards::tracker::Awards` and the
    prefix table) with a mask of the `NEW_*` bits.
  - `spots`: a ranked station list (strongest, newest, unworked first)
    that ages out old stations, with a "next" walk that does not repeat
    a station until all have had a turn. Skimmer spots are converted to a
    radio frequency through `Tuning`.
  - `pileup`: a guess at where a split DX listens next, from the
    callers' 599/5NN reports (fixed, up, down, back and forth). The DX's
    own reports and repeats are ignored, and old marks drop out.
  - `qso`: a step-by-step contact helper (Run, Answer, Contest scripts
    built from kmem templates). `prepare` changes nothing. `confirm(ticket)`
    is the SEND press: a stale ticket is refused, and one press sends
    once. Fields come only from the operator's settings and a checked
    call. There is no timer, and decoded text gives hints only.
- `shackbox-ffi`: `cwassist_if.rs` and `include/shackbox_cwassist.h`
  (`sbx_cwa_*`), integers and pointers only, listed in `abi_guard`.

## Tested (these runs actually happened, on Windows)

- `cargo test -p cwassist --release`: 34 passed, 0 failed.
- `cargo test -p shackbox-ffi --release --lib -- cwassist abi_guard`:
  2 passed (an end-to-end test of the C functions, and abi_guard).
- `cargo test --workspace --release`: 1623 passed, 0 failed, 30 ignored.
- `cargo clippy --workspace --release --all-targets -- -D warnings`: clean.
- `cargo build --release --target armv7a-none-eabihf -p shackbox-ffi`: builds.

## Not done or not tested

- The C host test (`crates/shackbox-ffi/c/Makefile`): it needs gcc on
  Linux and was not run here. No `test_cwassist.c` was written.
- Anything in firmware/ or site/: no CW skimmer page, no wanted-list
  editor, no next key, no contact-helper page, and no skimmer on the
  radio's audio feed.
- Nothing ran on a radio. The pile-up guess has seen only made-up
  frequencies, never a real pile-up. The contact helper has never fed the
  real keyer.
- From the doc's list, not built: noise-row hiding (a readability score
  and the carrier/beacon filters), "CQ only" and "worked on another band"
  filters, speed marks inside a macro, the one-key contest flow,
  tap-to-check a call, the known-calls file.
- The weak-signal check needs CW recordings from the radio (instant
  replay WAVs).
- Part (1), the CI-V black-box test.
