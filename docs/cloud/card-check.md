# cloud/card-check: start-up SD-card self-test

Task (Bruce, cloud, 2026-12-24): on branch `cloud/card-check`, library only
(no I/O), a start-up card check — `crates/cardcheck`:

- detect fake-capacity SD cards and bad sectors with a write/read-back plan
  that is SAFE on a card holding user files (only inside a scratch file it
  creates and deletes);
- sized and paced for a slow start-up;
- FAT32 free-space and sanity checks;
- a C interface, and host tests against a simulated fake card that wraps
  around at its real size.

Claimed with an empty `cloud/card-check` pushed from `bench-1223`. No
existing branch or crate did this (checked `git ls-remote --heads origin
'cloud/*'` and `crates/`: nothing on SD cards, fake capacity or FAT
checking; `update` is the online-update signature/manifest logic, `mapfile`
is the map-tile reader, neither touches card health or FAT geometry).

## What the firmware does vs. what this crate does

This crate does **no I/O**. The firmware owns the FAT file system and the
card reads and writes. It makes **one scratch file** in free space, asks the
crate where to probe and for the bytes to write, hands back what it reads,
and the crate gives the verdict. The whole test stays inside that one scratch
file, so the user's logs, settings and maps are never touched; the firmware
deletes the file when done.

## How a fake-capacity card is caught

A counterfeit card's controller wraps high addresses back onto low ones, so
a file written past the real flash silently overwrites earlier data. The
check writes a pattern to each probe block **in increasing-offset order**,
every block carrying a header that names the file offset it was written for,
then reads them all back. On a genuine card every probe reads back its own
pattern. On a card whose real size is `R`, a write to offset `L >= R` lands
physically at `L mod R` and overwrites whatever probe shares that physical
block; reading the lower probe then returns the **other** probe's pattern.
The header names that other offset, so the checker sees the aliasing directly
and reports a fake.

Probing is a **power-of-two ladder** of offsets (0, 1, 2, 4, 8, ... blocks)
plus the last block, not an even linear spread. A few evenly spread probes
need not land on the same physical block as each other, so a wrap-fake could
pass unseen; but counterfeit flash almost always has a real size that is a
power of two, and for `R = block * 2^m` the probe at offset `R` wraps onto
physical block 0, colliding with probe 0. The ladder is `~log2(size)` probes,
so the test writes only tens of kilobytes however large the card claims to
be — quick, and paced for a slow start-up.

The scratch file lies in free space, so the probe reaches only as far as the
free space extends. That is the honest limit of a quick, safe start-up
check: it verifies the space it is given and catches a fake whose claimed
free space runs past the real flash, which is the common case for a freshly
formatted counterfeit card.

## Sources (read and cited, no program's source read)

- **Microsoft FAT32 File System Specification** (the public FAT spec, v1.03,
  2000): BPB field offsets, the "65525 or more data clusters = FAT32" rule,
  and the FSInfo sector layout and signatures. Field tables are typed as
  facts in our own words; no text or code copied.
- The **write-the-block's-own-address-and-read-it-back** method of flash
  capacity testing is a general, widely described technique; no program's
  source was read or named. The pattern generator (splitmix64 seed,
  xorshift64\* stream — public-domain algorithms), the block header and the
  power-of-two ladder are our own design.

Both added to `docs/PROVENANCE.md`.

## Built

`crates/cardcheck` (`#![no_std]`, `#![forbid(unsafe_code)]`, no allocation,
no float):

- **`pattern`** — `fill_block(offset, run_seed, buf)` writes a header (magic,
  run seed, the offset) plus a pseudo-random stream keyed by the offset;
  `read_block(offset, run_seed, buf) -> Reading` classifies a read-back as
  `Match`, `Aliased { stored_offset }`, `Corrupt` or `Foreign`. A read-back
  regenerates the whole block for the offset named in its header and compares
  every byte, so the stream is a full integrity check.
- **`plan`** — `Plan::new(scratch_bytes, block, max_blocks)` builds the
  bounded power-of-two ladder of block offsets (sorted, unique, first and
  last always included; an evenly spaced subset if the ladder is larger than
  the budget). `offset(i)`, `count()`, `block()`, `write_bytes()`. Fixed
  arrays, no allocation (`MAX_PROBES = 64`).
- **`check`** — `Checker::new(expected, block)` and `observe(offset,
  reading)`, giving a `Verdict`: `Healthy { verified_bytes }`,
  `FakeCapacity { estimated_real_bytes, verified_bytes }` (aliasing wins; the
  estimate is the gcd of the observed aliasing distances, which the true size
  divides and usually equals), `BadBlocks { count, first_offset }`, or
  `Incomplete`.
- **`fat32`** — `parse_boot_sector(&[u8]) -> Result<Fat32, FatError>` with
  sanity checks (signature, bytes/sector, sectors/cluster, FAT count,
  reserved sectors, FAT12/16 markers zero, data region within the volume,
  65525+ clusters); `parse_fsinfo` for the free-cluster count;
  `Fat32::{cluster_bytes, capacity_bytes, data_start_sector, free_bytes,
  fits_device}`. `fits_device` flags a FAT that claims more sectors than the
  device really has — itself a fake-capacity sign the firmware can check
  before any probe.

C interface — `crates/shackbox-ffi/src/cardcheck_if.rs`,
`include/shackbox_cardcheck.h` (`sbx_cardck_*`; integers and pointers only,
passes `abi_guard`): `fill`, `read`, `plan` (+ `plan_offset`, `plan_count`,
`plan_write_bytes`), an opaque caller-owned `struct sbx_cardck` with `init`,
`observe` and `verdict`, and `fat32` (+ `fits_device`).

## Tested

- Crate unit tests (28): pattern round-trips and the four readings, the plan
  (aligned, strictly increasing, in range, power-of-two ladder present, caps,
  endpoints) across a spread of spans/blocks/caps, the checker verdicts and
  the gcd estimate, and FAT32 parsing (sane card, free space, nonsense free
  count ignored, every rejection path, `fits_device`).
- Integration test `tests/fake_card.rs` (8): simulated cards driven through
  the full plan → pattern → checker pipeline — a genuine card and a larger
  genuine card (`Healthy`), a wrap-around fake at many power-of-two real
  sizes and seeds (`FakeCapacity` with the estimate equal to the real size
  exactly), a small wrap fake, a drop-high fake (`BadBlocks`), worn blocks
  and a dropped write (`BadBlocks` with the right count and first offset),
  and a fake with a coincident worn block (still `FakeCapacity`).
- C host test `crates/shackbox-ffi/c/test_cardcheck.c` (in the `c/` Makefile
  `test` target): fill/read match, aliased and corrupt; a simulated wrap card
  run end to end through the C functions (genuine → healthy, fake → fake with
  the exact estimate); struct sizes; FAT32 parse and `fits_device`. Built and
  run against the release static library (`test_cardcheck: ok`).
- `cargo clippy -p cardcheck --all-targets` and `-p shackbox-ffi --lib`
  clean; `cargo fmt --check` clean; the crate builds for
  `armv7a-none-eabihf` (the radio's target); `shackbox-ffi`'s `abi_guard`
  test passes with the new module and header added.

## Not done / limits (honest)

- **Nothing ran on a radio.** No card I/O, FAT driver or scratch-file
  plumbing is in the firmware; the firmware side (make/delete the scratch
  file, pace the writes, surface the verdict at start-up) is a separate
  firmware task, not part of this library branch.
- The quick ladder reliably catches **power-of-two** real sizes (what
  counterfeit flash has). A fake with an odd non-power-of-two real size that
  no ladder pair happens to collide with can slip a sparse probe; the honest
  catch-all is a fuller fill, which this start-up check deliberately does not
  do. A card that silently drops high writes (returns zeros) surfaces as
  `BadBlocks`, not `FakeCapacity`, but is still flagged as not to be trusted.
- The free-space check trusts the card's FSInfo free count (sanity-capped);
  an exFAT or non-FAT32 card is rejected by `parse_boot_sector`, not handled.

## cloud-rest (2026-12-24)

The firmware side is built: app/card_check.c (pure; tests/test_card_check.c,
75 checks) reads the card at start-up, read-only (sector 0, the FAT32 boot
sector, FSInfo, then a doubling ladder of sectors compared with sector 0,
and the last sector), using this crate's sbx_cardck_fat32 for the boot
sector. A fake shows STR_CARD_FAKE on screen and a LOGW in the log; it never
writes and never formats. Not on a radio.
