# cloud/sstv-more

More SSTV modes in `crates/sstv`, on top of the existing Martin M1/M2,
Scottie S1/S2/DX, Robot 36/72 and PD90/120/180. Library only: receive and
encode audio (and the Open705 frequency path). No transmit hook — SSTV
transmit needs SSB audio out, which the firmware does not have. The existing
modes are unchanged.

## Modes added

| Mode | code | VIS | size | per-scan ms | family |
|------|------|-----|------|-------------|--------|
| Martin M3 | 11 | 36 | 320 x 128 | 146.432 (G, B, R) | Martin |
| Martin M4 | 12 | 32 | 320 x 128 | 73.216 (G, B, R) | Martin |
| Scottie S3 | 13 | 52 | 320 x 128 | 138.240 (G, B, R) | Scottie |
| Scottie S4 | 14 | 48 | 320 x 128 | 88.064 (G, B, R) | Scottie |
| Wraase SC2-180 | 15 | 55 | 320 x 256 | 235.000 (R, G, B) | Wraase (new) |
| PD50 | 16 | 93 | 320 x 256 | 91.520 (Y, R-Y, B-Y, Y) | PD |
| PD160 | 17 | 98 | 512 x 400 | 195.584 (Y, R-Y, B-Y, Y) | PD |
| PD240 | 18 | 97 | 640 x 496 | 244.480 (Y, R-Y, B-Y, Y) | PD |

- **Wraase SC2-180** is a new colour layout (`Family::Wraase`): after the
  5.5225 ms sync (1200 Hz) a 0.5 ms porch at 1500 Hz, then R, G and B scans
  of 235 ms each with no separators between them. Line = 711.0225 ms, so a
  picture is just over 3 minutes; the segment (8532 samples at 12 kHz) fits
  the full decoder's buffer but not the small one, like Scottie DX and PD.
- **PD50/PD160/PD240** reuse the PD frame (one sync for a pair of lines:
  sync 20 ms, porch 2.08 ms, Y of the first line, R-Y and B-Y of the pair,
  Y of the second line). PD240's segment is exactly 1000 ms (12000 samples),
  within the 12800-sample buffer.
- **Martin M3/M4, Scottie S3/S4** are the 128-line versions of M1/M2 and
  S1/S2: the same per-line timing, half the lines. They fit the small
  decoder, as M1/M2/S1/S2 do. PD50 (320 wide, short segment) also fits the
  small decoder now.

The receive mode mask widened from `u16` to `u32` (18 modes need 18 bits);
`SizedDecoder::set_modes`, `modes`, `fitting`, `ALL_MODES_MASK` and the ffi's
`init_in` follow. The ffi's C boundary (`sbx_sstv_rx_modes(uint32_t)`) was
already `u32`, so `shackbox_sstv.h` is unchanged apart from a comment
(every mode is now `0x3ffff`).

## Sources

- J. L. Barber N7CXI, "Proposal for SSTV Mode Specifications" (the Dayton
  Paper, 2000) for Wraase SC2-180 (sync 5.5225 ms, porch 0.5 ms, scan
  235 ms, R-G-B, VIS 55) and PD50/160/240 (sync 20 ms, porch 2.08 ms, scans
  91.520 / 195.584 / 244.480 ms, VIS 93/98/97), read 2026-12-22 through a
  summarising fetch of the mirror at k183.bake-neko.net.
- sstv.org.uk's SSTV mode spec sheet for the VIS codes and 320 x 128 sizes
  of Martin M3/M4 (36/32) and Scottie S3/S4 (52/48); their per-line timings
  were rebuilt from the Martin/Scottie frames the crate already had and
  checked against the spec sheet's total durations (M3 57.145 s, M4 29.030 s,
  S3 54.812 s, S4 35.545 s all match 128 x the respective line length).
- No SSTV program, decoder or encoder source was read (slowrx, QSSTV,
  MMSSTV and the rest are GPL or unlicensed); no timing table was copied, all
  rebuilt from the rules. See docs/PROVENANCE.md.

## Tests (`crates/sstv/tests/sstv_more.rs`, 10 tests; all pass)

Same battery as the existing modes, on synthetic audio:

- **Round trip clean** (`every_new_mode_reads_back_clean`): encode each mode,
  decode it, mean pixel error of 255 — M3 0.95, M4 1.12, S3 0.89, S4 0.96,
  SC2-180 0.86, PD50 1.72, PD160 1.70, PD240 1.73. Zero lines missing, lines
  in order, ends cleanly.
- **Published line lengths and sizes** (`the_new_timing_matches_the_published_line_lengths`,
  `the_new_vis_codes_are_the_published_ones`): `line_ns`, width, height and
  VIS of each mode against the figures above; and that the whole-picture
  audio length is the 910 ms preamble plus the picture.
- **Noise sweep** (`a_noisy_new_picture_still_comes_through`): SNR in 3 kHz
  of 30 and 20 dB. Mean error (255): at 30 dB M3 4.73, M4 5.39, S3 5.01,
  S4 5.29, SC2-180 3.59, PD50 9.90, PD160 9.85, PD240 9.89; at 20 dB M3 14.4,
  M4 16.1, S3 15.3, S4 16.0, SC2-180 11.1, PD50 28.0, PD160 27.9, PD240 28.0.
  The PD/colour-difference modes carry the colour-difference noise into R, G
  and B (up to x2 by BT.601), hence higher. No lines missing at either SNR.
- **Where the VIS is missed** (`the_noise_floor_where_vis_is_missed`): at
  10 dB in 3 kHz no picture starts (and never a wrong mode), as with the
  earlier modes.
- **Wrong sample clock** (`a_wrong_sample_clock_is_followed_line_by_line`):
  +-0.3 % (0.997, 1.003), the same sweep as the existing modes; error stays
  under 7 and no lines are lost (the per-line sync keeps it in step).
- **Receiver tuned off** (`a_receiver_tuned_off_is_corrected`): -40 and +50 Hz;
  the tuning is read off the VIS and sync and corrected, error under 2.
- **Transmitter sample rate** (`the_transmitter_rate_does_not_matter`): M3 at
  8 kHz, S4 at 48 kHz, SC2-180 and PD160 at 24 kHz, resampled to 12 kHz and
  decoded.
- **VIS parity** (`a_wrong_parity_bit_starts_no_picture`): a flipped parity
  bit starts nothing; the right bit in the same slot does start (so the slot
  is in the right place).
- **Two pictures in a row** (`two_new_pictures_in_a_row_both_come_out`):
  SC2-180 then PD50, both decoded.

The existing `tests/modes.rs`, `tests/sized.rs` and the ffi tests were
updated for the wider mask and the new fitting set (M3/M4/S3/S4/PD50 now fit
the small decoder; the "unknown mode" sentinel moved from code 11 to 19).
No existing test was weakened or removed.

## Checks run (2026-12-22)

- `cargo test -p sstv --release`: 13 + 5 + 10 + ... tests, 0 failed.
- `cargo test -p shackbox-ffi --release`: 163 lib tests + doc/string tests,
  0 failed; `cargo test -p fuzzkit --release --test audio_rx`: 0 failed.
- `make test_sstv` in `crates/shackbox-ffi/c` (C host test against the real
  `shackbox_sstv.h` and the static library): ok.
- `cargo clippy -p sstv -p shackbox-ffi --all-targets --release -- -D warnings`
  (the dependency graph of both crates): clean.
- ARM build: `cargo build -p sstv --target armv7a-none-eabihf --release` and
  the same for `shackbox-ffi`: both build.
- `cargo test --workspace --release` was started but its test-binary compile
  for the whole (60-plus crate) workspace exceeds the 10-minute limit here;
  every crate that references the changed sstv API (sstv, shackbox-ffi,
  fuzzkit) was built and tested on its own and passes, and a grep found no
  other crate that touches the mask API. The two pre-existing master test
  failures noted in CLAUDE.md (crates/ais helper, `update --test memory`)
  are unrelated to this branch.

## Not done

- **Transmit hook**: none. SSTV transmit needs the SSB audio-out path the
  firmware lacks; the encoder gives audio samples and the frequency output
  only, as the existing SSTV modes do.
- **PD290** (VIS 94, 800 x 616): left out — 800 pixels and 616 lines exceed
  the library's `MAX_WIDTH` 640 and `MAX_HEIGHT` 496 buffers, so adding it
  would enlarge every decoder. Easy to add later by raising those two
  constants; its scan is 228.800 ms.
- **Wraase SC2-120 and SC2-60** (VIS 63, 59): not added. The Dayton Paper
  copy read here gives full per-channel timings only for SC2-180; SC2-120 is
  mentioned in passing and SC2-60 not at all, so their scan times were not
  confirmed from a primary source.
- **No real audio**: no SSTV recording, program or station was available, so
  as with every other mode in this crate the encoder and decoder are shown
  to agree with each other and with the published figures only, not that a
  real SSTV program would read the pictures.
