# cloud/wefax: HF weather fax (radiofax) receive

Cloud session, 2026-12-17. No radio; everything below ran on a PC.
Not merged: Bruce's local session reviews and merges after the freeze.

## What was built

- `crates/wefax` (no_std, no allocation, `libm` only):
  - `Decoder`: 12 kHz audio from an SSB receiver tuned 1.9 kHz below the
    listed frequency in, events out (`Start { ioc }`, `Line { y, grey }`,
    `End`, `Lost`). It never holds the chart: each line is handed over
    and the caller paints or saves it.
    - FM demodulation: mix down by 1900 Hz, 31-tap low-pass (1300 Hz),
      frequency from the phase step.
    - Start tone: 0.1 s blocks, the share of the frequency's variance at
      300 Hz (IOC 576) or 675 Hz (IOC 288); 0.8 s in a row starts a chart.
      The mean frequency over the tone is the carrier, so tuning error is
      taken out (`tuning_hz`).
    - Phasing: each line period is searched for the 5 % white pulse;
      pulse starts against line numbers are fitted (median slope, then
      least squares on the points near it), which gives where lines start
      and how long a line really is: slant from a sample-clock error is
      corrected (`slant_ppm`; up to +-3000 ppm). The caller can switch the
      fit off and give the error (`set_clock_ppm`).
    - The first picture line is the first one clearly lighter after the
      pulse than the phasing lines were (measured against the phasing
      lines themselves, so noise does not move the decision).
    - Pixels are the mean of the samples that fall in them; width pi x IOC
      (1810 for IOC 576, 905 for IOC 288) or the caller's (`set_width`,
      at most 1810). A line covers the whole period from the pulse start,
      so its first 5 % is the station's white margin.
    - Lines are held back 1.1 s, so lines that turn out to be the 450 Hz
      stop tone are dropped, not handed over. 1 s of stop tone ends the
      chart; 3 s without a steady carrier (or silence) ends it as Lost.
    - Line rate set by the caller (60..240 LPM, 120 at start: the signal
      does not carry it); shift 800 Hz or another (`set_shift(850)` for
      stations with +-425 Hz).
    - RAM: the `Decoder` is 60,352 bytes (a 16,384-sample ring of
      frequencies 32 kB, six held lines 10.9 kB, the pixel sums 10.9 kB,
      256 phasing points 4 kB). About 0.14 s of PC CPU for 200 s of audio
      (release build); not measured on the ARM.
  - `Encoder`: a chart in, the whole transmission out (start tone,
    phasing, lines with the white margin, stop tone, black), any rate
    8..48 kHz including a fractional one (to make a transmitter whose clock
    is off), any centre and shift. Used by the tests; it could feed an SSB
    audio transmit path, which the firmware does not have (nothing
    transmits).
- C interface `shackbox_wefax.h` (`sbx_wefax_*`, `wefax_if.rs`): receive
  callbacks (start with the IOC, line with its width, end/lost), the
  settings above, tuning and slant readouts, `sbx_wefax_width`, the
  encoder (`sbx_wefax_tx_start/read/seconds`). Integers and pointers only;
  the file and the header are in the `abi_guard` lists. The decoder is
  built on first use, so the static is all zero (`.bss`, not flash).
- `docs/PROVENANCE.md`: four rows. Sources: the Australian Bureau of
  Meteorology's "Technical characteristics of Voice and Fax HF
  transmissions" (carrier, shift, IOC 576, 120 LPM, start, phasing 25 ms
  white / 475 ms black, the line margin, stop, 10 s black), NOAA's
  "Worldwide Marine Radiofacsimile Broadcast Schedules" (1.9 kHz offset,
  RPM/IOC, 30 s phasing, a +-425 Hz station), sigidwiki (675 Hz for
  IOC 288, the line rates). No GPL decoder (fldigi or any other) was read.
  **From memory / assumed, unchecked:** pixels = pi x IOC, and the 5 %
  pulse and margin at line rates other than 120 LPM. The WMO and ITU
  texts themselves were not read.

## Tests that ran (all pass)

- `cargo test -p wefax --release`: 20 tests in `crates/wefax/tests/wefax.rs`:
  IOC 576 and 288 round trips; 60, 90, 240 LPM; refused settings; noise
  at 30/20/15/10 dB (error grows as SNR falls, every line and End still
  there); 6 dB (start, timing and stop still found); tuning -150..+150 Hz
  (measured within 3 Hz); a +-425 Hz station with and without
  `set_shift`; clock error -300..+300 ppm with the fit off (slant within
  20 % of ppm x lines x width), on (under 2 pixels, measured within
  10 ppm) and given by the caller; slant under noise (200 ppm, 15 dB);
  the stop tone at 60 and 240 LPM (exact line count, last line is
  picture, End during the stop tone); two charts in a row; a chosen
  width; noise alone (3 minutes at four levels), silence and a steady
  carrier start nothing; a cut into silence or into noise ends as Lost
  2.5..4 s later with the lines before the cut good; a cut during
  phasing; a chart of random black/white pixels at 10 dB not taken for a
  lost signal; a start tone with no phasing gives up as Lost; a 10-line
  phasing is enough; reset; black lines right after phasing (see below).
- `cargo test -p shackbox-ffi --release`: the new
  `wefax_if::tests::a_chart_goes_out_and_comes_back_through_the_c_interface`
  (IOC 288, 100 lines, every setting's refusal) and `abi_guard`.
- `make -C crates/shackbox-ffi/c test` (with `OPEN705=` pointing at an
  Open705 clone): all thirteen C host tests pass, including the new
  `test_wefax` (IOC 576 from a transmitter 500 ppm fast: slant measured
  500 ppm, the bar upright to 0.1 pixel where it would lean 100 pixels
  uncorrected, 120 lines in order, End).
- `cargo clippy --workspace --all-targets`: no warnings.
- `cargo build -p shackbox-ffi --release --target armv7a-none-eabihf`:
  builds.
- The workspace totals are at the end of this file.

Measured (mean absolute grey error of 255, margin and sharp edges left
out; IOC 576, 120 LPM, 300 lines unless said; SNR in 3 kHz):

| Case | Lines | Error | Notes |
|---|---|---|---|
| clean, IOC 576 / 288 | 300 / 300 | 0.05 / 0.02 | |
| 60 / 90 / 240 LPM (200 lines) | 200 each | 0.00 / 0.04 / 0.50 | 240 LPM: 1.7 samples a pixel |
| 30 / 20 / 15 dB | 300 | 3.1 / 9.8 / 17.3 | |
| 10 / 8 / 6 / 5 dB | 300 | 30.1 / 37.2 / 45.4 / 49.9 | grainy; the best flat grey guess (the chart's median everywhere) scores about 36, so from 8 dB down the grey is mostly noise |
| 4 dB | 0 | | start tone not found (seed 11); with other seeds lines came but phasing was misjudged (207-227 lines, no End) |
| tuned -200 / +250 Hz | 300 | 0.06 / 0.13 | measured -200 / 249 Hz |
| clock -300 / +300 ppm, fit off | 300 | 18.5 / 23.7 | bar leans -157.5 / +157.5 px |
| clock -300 / +300 ppm, fit on | 300 | 0.01 / 0.02 | measured -300 / 301 ppm, lean 0.1 / -0.4 px |
| clock -2000 / +2000 ppm, fit on | 300 | 0.06 / 0.03 | measured exactly |
| clock +300 ppm at 15 / 10 dB | 300 | 17.3 / 30.1 | measured 301 ppm both |

(At 10 dB and below the bar measure itself is noisy, so the "lean" it
reports, 4-9 px, is mostly the measure; the fitted ppm stays right.)

## Known limits (tested or by design)

- **Black lines right after phasing read as phasing**: a white-margin
  line that is black after it is a phasing line in every respect, so a
  chart that starts with black lines loses them (test
  `black_lines_right_after_phasing_read_as_phasing`: 20 black lines,
  80 of 100 given, the first one given is the first dark grey one). A
  dark grey (50 of 255) top is kept.
- No late entry: a chart joined after its start tone is not received
  (no start tone, no phasing). A "start now" with the line start taken
  from the white margins would fix that; not built.
- The line rate is not in the signal: the caller must set it (station
  schedules list it). A wrong rate gives a wrong chart.
- Slant is fitted once, on the phasing lines; drift during the chart is
  not followed.
- Lost is judged on the amplitude being steady: a real receiver's AGC and
  fading were not simulated.

## Not done / not tested

- **No real recording.** The public-domain NWS sample on Wikimedia
  Commons (`File:Radiofax.ogg`, public domain, National Weather Service)
  was found, but the download was refused with HTTP 429 (rate limit)
  several times from this session, so nothing real was decoded. Its
  description suggests a short excerpt, which may not include a start
  tone or phasing (the receiver would then need late entry).
- No radio: no audio from the IC-705 (the shared 12 kHz feed), AGC,
  fading, real stations' tones or margins.
- Not in the firmware: no WEFAX page, no SD file of the chart (lines are
  ready for a streamed PNG/BMP writer), no schedule.
- No colour fax (200 Hz start tone), no IOC other than 576/288, no
  100/180 LPM tests (they are accepted: any 60..240 works the same way).
- Transmit: the encoder exists, but WEFAX is broadcast by weather
  services; nothing keys and the firmware has no SSB audio transmit path.

## Workspace totals (2026-12-17, this branch)

`cargo test --workspace --release`: 594 passed, 0 failed, 21 ignored
(the ignored ones are the existing real-audio surveys and probes).
`cargo clippy --workspace --all-targets`: 0 warnings.
`make -C crates/shackbox-ffi/c test`: 13 of 13 C host tests pass.
`cargo build -p shackbox-ffi --release --target armv7a-none-eabihf`: ok.
