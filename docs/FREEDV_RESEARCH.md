# FreeDV on ShackBox: research (2026-12-21)

Status: **research only, no code.** Written by a cloud session on branch
`cloud/freedv-research` for Bruce's question of 2026-12-21: "FreeDV
research only: which modes (700D/E, 1600), what's published as a
specification apart from codec2's LGPL source, and an honest estimate."

Nothing in this document came from codec2 or FreeDV source code. No `.c`,
`.h`, `.py` or `.m` file of codec2, freedv-gui, radae or rade_c was opened.
What was read: freedv.org posts, the freedv-gui release notes and user
manual (prose), two codec2 README pages (prose and parameter tables only),
the RADE paper's abstract and HTML text on arXiv, the ARDC article,
Wikipedia, and ShackBox's own docs. All sources are in the table at the end.
Every line is marked **[F]** (fact, with its source) or **[E]** (estimate
or opinion, with the reasoning). Not legal advice.

## The short answer

1. **The question has changed under us.** The modes Bruce named (700D,
   700E, 1600) are being retired by the FreeDV project itself. FreeDV 2.2.0
   (Jan 2026) hid them as "legacy" by default; the freedv-gui 3.0
   development line (started mid-2026) removes 700D/E/1600 *and* RADE V1;
   **RADE V2 was released on 2026-12-11** for FreeDV 3.0 ("available
   soon"). [F: freedv-gui releases, issue #1390, freedv.org July 2026 and
   "RADE V2 Release"] Building 700D/E/1600 now means building for a
   shrinking group of stations on older software and the stand-alone
   adapters.
2. **RADE (the mode people use now) is BSD-2-Clause**, not LGPL, and the
   vocoder it uses (FARGAN) is part of Opus (BSD-3-Clause, Xiph). [F:
   freedv.org RADE page and home page, radae and rade_c READMEs] That is
   MIT-compatible, so unlike codec2 it does **not** collide with this
   repo's licence rule. The open questions are the licence of the trained
   **model weights** (not stated anywhere I found) and whether this task's
   "no FreeDV source" rule (written with the LGPL in mind) should cover
   BSD code. Both are Bruce's to decide / ask.
3. **The legacy modes are not feasible clean-room** from what is
   published: Codec 2 700C (the vocoder of 700D and 700E) and Codec 2 1300
   (1600) depend on trained quantiser tables, and 700D/E on LDPC
   parity-check matrices, unique words, pilot values and an interleaver
   that are only in the LGPL source. [F for what the READMEs do and do not
   list; E that no other public description exists]
4. **The real blocker for any FreeDV mode on the 705 is the CPU on
   receive (RADE) and SSB audio out on transmit (all modes).** RADE's
   receiver costs roughly 330 million multiply-adds a second (V1 paper
   figures); the RZ/A1H's single Cortex-A9 may or may not keep up.
   [F: paper; E: the A9's share]
5. **Recommendation [E]:** skip 700D/E/1600. Ask Bruce to rule on reading
   the BSD RADE code and to ask the authors about the weights' licence;
   then do a one-to-two-week **benchmark spike** of RADE V2 *receive* on
   the radio as a separate app (the XARA.BIN pattern) before promising
   anything. Transmit waits for SSB audio out like every other HF data
   mode.

## 1. The modes

### What each mode is

| Mode | Year | Vocoder | Modem | RF bandwidth | FEC | Min SNR (AWGN) | Status 2026-12 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 1600 | 2012 | Codec 2 1300 | 14 DQPSK carriers + 1 DBPSK pilot (FDMDV) | 1125 Hz | Golay (23,12) | 4 dB | legacy, hidden by default since 2.2.0; removed in 3.0-dev |
| 700C | 2017 | Codec 2 700C | 14 coherent QPSK carriers + diversity | 1500 Hz | none | 2 dB | not in the current GUI's list |
| 700D | 2018 | Codec 2 700C | 17-carrier OFDM/QPSK, pilot-assisted | 1000 Hz (944 Hz) | LDPC (224,112) | -2 dB | legacy; removed in 3.0-dev |
| 700E | 2020 | Codec 2 700C | 21-carrier OFDM/QPSK | 1500 Hz | LDPC (112,56) | 1 dB | legacy; removed in 3.0-dev |
| 2020 / 2020B / 2020C | 2019-22 | LPCNet 1733 bit/s | 31 / 29 / 29-carrier OFDM/QPSK | 1600 / 2100 / 2100 Hz | LDPC (504,396) / (112,56) / (212,158) | 2 / 3 / 5 dB | gone from the manual's mode list |
| RADE V1 | 2024-25 | FARGAN (neural) | OFDM, 30 carriers, 50 sym/s, continuous-valued "QAM" symbols, pilots | ~1500 Hz | none (learned end to end) | about -3 dB | the default in FreeDV 2.x; removed in 3.0-dev |
| **RADE V2** | 2026-12 | FARGAN | OFDM, no pilot or sync symbols, 40 ms frames | **820 Hz** | none (learned) | **-5 dB AWGN, -2 dB fading** | **released 2026-12-11; the FreeDV 3.0 mode** |
| RADE-BBFM | 2025 | FARGAN | RADE symbols straight into an FM modulator (±1) | FM channel | none | n/a | experiment/paper, not released |
| datac0/1/3/4/13/14 | 2021- | none (data) | OFDM data modes | 500-2000 Hz | LDPC | n/a | used by FreeDATA, not voice |

Sources: [F] the mode table in codec2's README_freedv.md (prose page),
OFDM figures for 700D from README_ofdm.md, RADE V1 figures from the arXiv
paper (Nc = 30, Rs = 50, Tcp = 4 ms, 120 ms frames, ~1500 Hz), RADE V2
from freedv.org "RADE V2 Release" (820 Hz, 40 ms latency vs 120, PAPR
3.5 dB vs 4.5, about 2 dB better than V1, no pilots or sync symbols,
callsign streamed during the over, tells you which way to tune). The V1
"about -3 dB" is [E] from the V2 post's "-5 dB, about 2 dB better than
V1". The datac list is [E] from memory of the FreeDATA project; not
re-checked.

### Which are used on air now

- [F] FreeDV 2.x selects RADE V1 automatically; its manual calls RADE V1's
  quality and resilience "superior" and hides 700D/700E/1600 unless
  "Enable Legacy Modes" is ticked (v2.2.0, 28 Jan 2026).
- [F] RADE has been built into FlexRadio 8000/Aurora as a radio mode and
  runs on a Raspberry Pi for Flex 6000 (ARDC, 2026-08-27). The freedv.org
  RADE FAQ says it will not run on the SM1000 or ezDV adapters (ESP32,
  STM32 class), so those boxes stay on 700D/E/1600.
- [F] freedv-gui 3.0 development removes 700D/E/1600 and RADE V1
  (sub-issues #1391 and #1392 of #1390); v3.0.0-dev1 was a translators'
  source release on 3 Nov 2026. [F] The RADE V2 post says V1 and V2 are
  now "stable" and future changes come as new modes.
- [F] RADE V2 is USB on every band (Operating Convention, 2026-12-01);
  the official frequency is the dial, the signal centre is dial + 1500 Hz.
- [E] So in 2027 the active HF FreeDV crowd will be on RADE V2, with a
  tail of 700D/E users on SM1000/ezDV hardware and older software.

### Which an IC-705 user would want first [E]

RADE V2: it is where the stations are, it is the narrowest (820 Hz), the
most robust, and the only one whose licence fits ShackBox. 700D would be
the pick only for talking to SM1000/ezDV owners, and it cannot be built
clean-room (section 2).

## 2. What is published as a specification

The test: could someone write a station that interoperates bit for bit
from these documents alone, without the source?

### Codec 2 (the vocoder of 1600, 700C/D/E)

| Item | Published apart from source? | Where |
| --- | --- | --- |
| Sinusoidal model, pitch and voicing estimation, synthesis | **Yes, as prose and maths** | David Rowe's thesis "Techniques for Harmonic Sinusoidal Coding" (1997); TAPR DCC 2011 paper; `doc/codec2.pdf` in the codec2 repo (updated 2023-12-18). [F for existence; the PDF was **not** re-read this session, and it sits in the LGPL repo with no separate licence that I found] |
| 3200 bit/s frame (M17's) | **Yes, a written description exists** | OpenDMR's `m17/codec2-3200.md` (VA3BPF), the source ShackBox's `firmware/src/modes/c2enc.c` names; Bruce cleared c2enc.c as ShackBox's own (2026-12-20). [F: c2enc.h header, docs/WEB_MIC_DV.md] |
| 1300 bit/s frame (FreeDV 1600) | **No full spec found.** Bit allocation, scalar LSP quantiser tables, energy and Wo quantisers are tables in the source. [E: not found in any prose document searched] |
| 700C (700D/E) | **No.** 700C resamples the harmonic magnitudes to a fixed set of points and vector-quantises them with **trained codebooks** (two stages, thousands of numbers) plus mean/energy quantisers. The codebooks are data trained on a speech corpus; they cannot be re-derived from a description, and they only exist in the LGPL source tree. [F that 700C uses trained VQ: Wikipedia ("training the vector quantization, based on the principle of the 700C mode"); E for the detail, from memory of public talks, not re-checked] |

### FreeDV modems

| Item | 1600 | 700D | 700E | Notes |
| --- | --- | --- | --- | --- |
| Carriers, symbol rate, bandwidth | yes (README table) | yes: 17 carriers, Ts 18 ms, Tcp 2 ms, pilots 1 in 8, frame 160 ms, 944 Hz (README_ofdm) | carriers and bandwidth only (README_freedv); README_ofdm does not mention 700E | [F] |
| FEC code family and size | Golay (23,12): a textbook code, fully specified elsewhere | LDPC (224,112) | LDPC (112,56) | [F] |
| LDPC parity-check matrix | n/a | **source only** | **source only** | [F: README_ofdm lists only names and sizes] |
| Which codec bits are protected / bit order | source only | source only | source only | [E] |
| Interleaver | n/a | **not documented** | **not documented** | [F: not mentioned] |
| Unique word | n/a | length only (10 bits), values source only | source only | [F] |
| Pilot symbol values, scrambling, text channel, frame layout | source only | source only | source only | [F for 700D pilots/scrambler: not documented] |
| Clipper / compressor on TX | n/a | described in the manual, not specified | same | [F] |

### RADE

| Item | Published | Licence |
| --- | --- | --- |
| Architecture, carriers, frame timing (V1) | arXiv 2505.06671 (Rowe and Valin, 2025): Nc 30, Rs 50, Tcp 4 ms, 120 ms frames, ~1 M weights each for encoder and decoder (1 MB at 8 bits), ~32 MMAC/s each, FARGAN ~300 MMAC/s, 8 kHz | arXiv paper; text licence not checked |
| V1 and V2 waveform introduction | `doc/rade_intro_waveform.pdf` (FreeDV-036) and V2 test report (FreeDV-060) in drowe67/radae | repo BSD-2-Clause [F]; the PDFs themselves **not read** this session |
| Bit-for-bit behaviour | **Defined by the trained network weights.** There is no "spec" in the classic sense: a compatible station must run the same encoder/decoder weights and the same feature extraction (FARGAN/LPCNet features). | Python reference (radae) and C port (freedv/rade_c, "the C port of RADE V1 and V2"): BSD-2-Clause [F]; Opus/FARGAN BSD-3-Clause [F: opus-codec.org]. **Weights' licence: not stated** on any page read [F]. |

## 3. Interoperability

- [E] To talk to existing FreeDV stations everything in section 2 must
  match bit for bit (700D/E/1600) or number for number (RADE: the same
  weights, frame timing, OFDM layout, end-of-over and callsign frames).
  Small differences do not degrade gracefully: wrong LDPC or UW means no
  sync at all; a wrong VQ table means sync but garbage audio.
- [E] Codec 2 itself is specified outside its source only for the model
  and (through OpenDMR's write-up) the 3200 frame. 1300 and 700C are not.
- [F] ShackBox already has Codec 2 **3200** both ways: `modes/c2enc.c`
  (encoder, cleared by Bruce 2026-12-20 as ShackBox's own) and
  `vocoder/c2dec.c` (decoder; header carries VA3BPF's licence with a
  **non-commercial clause**, listed in firmware/docs/LICENSES.md). [E]
  What carries over to 1300/700C: framing, pitch (Wo) and voicing
  estimation, the harmonic analysis and synthesis. What does not: every
  quantiser, and all of 700C's resampling and VQ. So the M17 work saves
  maybe a quarter of a 1600 implementation and much less of 700D/E, and
  none of RADE (which does not use Codec 2 at all).
- [E] A clean-room path is realistic **only** for RADE (published,
  permissive) and only if the weights may be shipped. For 700D/E/1600 the
  clean-room path needs the authors to publish the tables and matrices as
  data under a permissive licence plus a written frame description.

## 4. Licences in plain words (not legal advice)

- **codec2 / FreeDV legacy modes:** LGPL-2.1 [F]. CLAUDE.md: "No
  GPL/LGPL/AGPL source read or copied", MIT only. So the source cannot be
  read even to learn the format. The CLAUDE.md exception for copyleft
  *specification documents* (MarsChat rule) would let us read prose
  documents like README_ofdm.md or codec2.pdf in our own words, but they
  do not contain the tables (section 2), so the exception does not get us
  there.
- **Linking the LGPL library** (libcodec2) is not an option: [E] the
  firmware is one statically linked image on a radio without a filesystem
  loader for shared libraries; LGPL-2.1 section 6 then requires that users
  can relink the image with a modified library (object files or source
  shipped, and a way to load it on the radio), which is a heavy, permanent
  obligation; and the repo's rule is MIT-only and "never read" for LGPL.
  The apps-from-the-card loader (IC-705/APPS/*.BIN) would make relinking
  more plausible for a separate FREEDV.BIN app, but that is still LGPL code
  in a ShackBox release, which the rule forbids. Bruce's call if he ever
  wants to revisit the rule; this document does not recommend it.
- **Black-box testing** (allowed, like ardopcf in crates/ardop): run the
  official FreeDV app on a PC, make recordings of its signals, and test our
  decoder against them / feed our signals into it. That checks an
  implementation; it cannot produce one, because a trained VQ codebook or
  an LDPC matrix cannot be recovered from recordings in any practical way.
  [E]
- **Asking the authors** for permission or a written spec is the only route
  for 700D/E/1600: e.g. "may we use the 700C codebooks and the 700D/E LDPC
  matrices as data under MIT/BSD, with a short frame description?" (draft
  questions in section 6).
- **RADE:** BSD-2-Clause code, Opus BSD-3-Clause [F]. These are
  MIT-compatible (keep the notices, list them in docs/PROVENANCE.md and
  LICENSES). [E] Reading or porting it fits CLAUDE.md's licence rules; the
  only reasons not to are this task's wording ("no code from codec2 or
  FreeDV source", which Bruce wrote for the LGPL case) and the unstated
  weights licence. Bruce should rule explicitly.
- **Patents:** [E] FreeDV/codec2 are designed to be patent-free and
  Opus comes with Xiph's and others' royalty-free grants; nothing found
  suggests a patent issue, but this was not researched.

## 5. IC-705 fit

Facts about the radio [F, ShackBox docs]: ARM Renesas RZ/A1H, one
Cortex-A9 core (400 MHz class, NEON, softfp ABI), FreeRTOS; SHARC
ADSP-21478 at 245.76 MHz busy with the radio's own DSP; receive audio
already reaches the ARM at 48/24/16/12/9.6/**8 kHz** (`7F 00 00 kk`,
squelched); free heap in recent builds is a few hundred KB, plus the BOOT
gap (720 KB seen) and the separate-app pattern (XARA.BIN gets the RAM
ShackBox normally holds). Transmit: there is **no SSB audio-out path** yet
(docs/SSB_TX_PATH.md, TX_HOOKS.md); every FreeDV mode needs it, plus the
transmit switch, the Max TX Power cap, SWR trip and watchdog, and a bench check.

Estimates [E] (no benchmark has been run; numbers from public figures and
typical Cortex-A9 throughput: NEON peak 4 float multiply-adds a cycle,
real dense matrix-vector code 25-40 % of peak, so roughly 0.4-0.65 GMAC/s
in float at 400 MHz, maybe double with 8-bit integer weights):

| Mode | Receive CPU | Transmit CPU | RAM | Verdict |
| --- | --- | --- | --- | --- |
| 1600 | FDMDV demod + Codec 2 1300 decode: ~10-20 % | ~5-10 % | < 64 KB | fits easily |
| 700D / 700E | OFDM demod, LDPC (224,112) or (112,56) decode (a few iterations, 7-14 frames/s), 700C decode: ~15-30 % | ~10 % | ~100-200 KB (codebooks ~ tens of KB, LDPC tables) | fits |
| RADE V2 | decoder ~32 MMAC/s + **FARGAN ~300 MMAC/s** (V1 paper; V2 not published) + sync: **about 50-85 % of the core in float, maybe 30-45 % with int8 NEON kernels**; the rest of ShackBox (GUI, Wi-Fi, audio) must fit beside it | feature extraction (a few MMAC/s) + encoder ~32 MMAC/s: ~10-15 % | weights ~1 MB encoder + ~1 MB decoder at 8 bits (paper) + FARGAN (est. ~1 MB); far more if stored as float. Needs the separate-app RAM, loaded from the card | **uncertain; benchmark first.** freedv.org says Raspberry Pi 4 or better (4x Cortex-A72 at 1.5-1.8 GHz, roughly 10x this core) and not ESP32/STM32. The A9 is between. |

[E] RADE's asymmetry is worth noting: *transmit* is cheap; it is the
FARGAN vocoder on *receive* that costs. If receive does not fit in real
time, a receive-only or record-then-decode mode is not useful for voice.
The SHARC is not a realistic home for FARGAN (busy, ~0.5 GMAC/s peak,
little RAM). [E]

## 6. Honest estimate and recommended path

### Per mode [E]

| Mode | Feasible? | Effort (weeks, one person + Claude, PC + radio) | Main risks |
| --- | --- | --- | --- |
| RADE V2 receive | **Feasible if** Bruce allows reading the BSD code, the weights may be shipped, and the A9 benchmark passes | 1-2 weeks spike (build the BSD C port for the A9 as an app, time it on the radio), then 3-6 weeks: port to no_std Rust or keep C behind shackbox-ffi, NEON/int8 kernels, audio feed at 8 kHz, page, tests against FreeDV 3.0 recordings | CPU (the main one); weights licence; V2 frozen but new modes may follow; RAM |
| RADE V2 transmit | Same, plus SSB audio out | +1-2 weeks after SSB audio out exists and is bench-checked | the whole HF audio TX path, PAPR/ALC behaviour (FreeDV asks for ALC just nudged; 3.5 dB PAPR) |
| 700D / 700E | **Not feasible clean-room.** Feasible with a written spec plus permissively licensed tables from the authors | 6-10 weeks with the spec (OFDM modem, LDPC decoder, 700C codec, tests vs recordings) | the permission may not come; the modes are being retired; Codec 2 700C quality is modest |
| 1600 | **Not feasible clean-room** (1300 quantiser tables, FDMDV details); feasible with spec and tables | 4-6 weeks with the spec; reuses some of c2enc/c2dec's analysis | same as above; weakest mode on fading paths |
| 2020 family | Not wanted (dropped upstream, LPCNet, wide) | n/a | n/a |

### Recommended path for Bruce [E]

1. Decide two things: (a) may ShackBox read and port the BSD-2-Clause
   RADE code (radae, rade_c) and Opus's FARGAN (BSD-3)? It fits the MIT
   rule; this task's own wording forbade it. (b) Ask the FreeDV authors
   about the weights (below).
2. If yes: a 1-2 week **benchmark spike**, receive only: build the RADE V2
   receiver for the Cortex-A9 as a separate app image, feed it a recorded
   FreeDV 3.0 signal from the card, and measure real-time factor and RAM on
   the radio. Go/no-go on that number.
3. If it fits: RADE V2 receive page (8 kHz audio feed, sync/SNR display,
   callsign), then transmit once SSB audio out and its bench checks exist.
4. Drop 700D/E/1600 from the plan unless the authors volunteer a
   permissive spec; note on the site's workbench that FreeDV means RADE.
5. Update CLAUDE.md's "More digital voice modes" FreeDV item and the
   workbench entry accordingly (laptop session; this branch does not touch
   CLAUDE.md or site/).

### Draft questions for the FreeDV authors (draft only; nobody was contacted)

To David Rowe VK5DGR and Mooneer Salem K6AQ, via the digitalvoice list or
freedv.org, **only if Bruce chooses to send them**:

1. ShackBox is an MIT-licensed firmware for the Icom IC-705 (built on
   VA3BPF's Open705). We would like to add RADE V2. Are the RADE V1/V2
   model weights (in radae and rade_c) covered by the repository's
   BSD-2-Clause licence, so they may be shipped in an MIT/BSD firmware
   image with your notice?
2. Is there a written description of the RADE V2 waveform beyond FreeDV-036
   and FreeDV-060 (frame layout, end-of-over and callsign frame, timing,
   the feature extraction it expects), or is the C port the reference?
3. Has rade_c been run on a single-core Cortex-A9 (or anything near
   0.4 GHz)? Any known minimum, and are int8/fixed-point kernels for FARGAN
   planned or welcome?
4. Is RADE V2 frozen for interoperability from FreeDV 3.0 on (the V2
   release post suggests so)? Where will on-air test recordings be?
5. For the legacy modes: would you consider releasing the Codec 2 700C
   codebooks and the 700D/700E LDPC matrices, unique words and pilot
   sequences as data under a permissive licence, with a short frame
   description? (Low priority now that 3.0 drops them.)
6. Would you like ShackBox stations to appear on qso.freedv.org (FreeDV
   Reporter), and is there a documented protocol for it?

## Sources

| Source | URL | Date | Licence / status | Used for |
| --- | --- | --- | --- | --- |
| FreeDV: RADE V2 Release | https://freedv.org/rade-v2-release/ | 2026-12-11 | web page | V2 figures, stability |
| FreeDV: Operating Convention for RADEV2 | https://freedv.org/operating-convention-for-radev2/ | 2026-12-01 | web page | USB only, dial + 1500 Hz |
| FreeDV: RADE (Radio Autoencoder) page and FAQ | https://freedv.org/radio-autoencoder/ | read 2026-12-21 | web page | 820 Hz, BSD-2, FARGAN, Pi 4, not ESP32/STM32/SM1000/ezDV |
| FreeDV: July 2026 archive | https://freedv.org/2026/07/ | 2026-07 | web page | 3.0-dev removes 700D/E/1600 |
| FreeDV home page | https://freedv.org | read 2026-12-21 | web page | GUI and legacy LGPL-2.1, RADE BSD-2 |
| FreeDV: RADE-BBFM | https://freedv.org/rade-bbfm/ | 2025 | web page; dr-bbfm branch BSD-2 | FM variant |
| FreeDV author archive (vk5dgr) | https://freedv.org/author/vk5dgr/ | read 2026-12-21 | web page | post dates |
| freedv-gui releases | https://github.com/freedv/freedv-gui/releases | read 2026-12 | LGPL-2.1 project; notes only | 2.2.0 hides legacy, 3.0.0-dev1 |
| freedv-gui issue #1390 | https://github.com/freedv/freedv-gui/issues/1390 | opened 2026-06-12 | issue text | removal of 700D/E/1600 and RADE V1 |
| freedv-gui USER_MANUAL.md | https://github.com/freedv/freedv-gui/blob/master/USER_MANUAL.md | read 2026-12 | LGPL-2.1 repo; prose | current modes, legacy switch, ALC |
| codec2 README_freedv.md | https://github.com/drowe67/codec2/blob/main/README_freedv.md | read 2026-12 | LGPL-2.1 repo; prose table only | mode table |
| codec2 README_ofdm.md (mirror) | https://pgit.metala.org/github.com/drowe67/codec2/about/README_ofdm.md | read 2026-12 | LGPL-2.1 repo; prose and parameter table only | 700D parameters, what is missing |
| codec2 doc/codec2.pdf (log only) | https://pgit.metala.org/github.com/drowe67/codec2/log/doc/codec2.pdf | updated 2023-12-18 | in LGPL repo; **not read** | existence of a design document |
| Wikipedia: Codec 2 | https://en.wikipedia.org/wiki/Codec_2 | read 2026-12 | CC BY-SA | modes, LGPL, history |
| Rowe and Valin, "RADE: A Neural Codec for Transmitting Speech over HF Radio Channels" | https://arxiv.org/abs/2505.06671 (HTML v2: https://arxiv.org/html/2505.06671v2) | 2025 | arXiv | V1 parameters, MACs, weights size |
| drowe67/radae README | https://github.com/drowe67/radae | read 2026-12 | BSD-2-Clause; README only | licence, C port pointer |
| freedv/rade_c README | https://github.com/freedv/rade_c | read 2026-12 | BSD-2-Clause; README only | C port of V1 and V2, Opus dependency |
| Opus licence | https://opus-codec.org/license/ | — | BSD-3-Clause + patent grants (not re-read this session) | FARGAN's licence |
| ARDC: "FreeDV RADE ... Now Integrated into Popular Radios" | https://www.ardc.net/?p=11880 | 2026-08-27 | web page | Flex integration, Pi 4/5 |
| ShackBox docs/WEB_MIC_DV.md, firmware/docs/PROVENANCE.md, firmware/src/modes/c2enc.h, firmware/src/vocoder/c2dec.h, firmware/docs/ic705/DSP.md | this repo | 2026-12 | MIT / VA3BPF's licence (c2dec) | what ShackBox already has, CPU/DSP facts |

Not read, on purpose: any source file of codec2, freedv-gui, radae, rade_c
or Opus; the RADE PDFs in the radae repo (FreeDV-036, FreeDV-060) were
not opened in this session and are the next thing to read once Bruce
rules on (1)(a) above.
