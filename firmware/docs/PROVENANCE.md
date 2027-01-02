# Provenance of data files

Where the data that ShackBox ships (or makes with its tools) came from, and
under what terms. Code from other projects is listed in NOTICE.md.

## World map (`card/WORLD.MAP`)

The world map page's picture, `\IC-705\WORLD.MAP` on the card (5,620 bytes;
360 x 180 pixels, a degree a pixel; layout in `src/app/world_map.h`).

- **Source:** Natural Earth, 1:110m Cultural Vectors, Admin 0 – Countries
  (`ne_110m_admin_0_countries.geojson`) and 1:110m Physical Vectors, Lakes
  (`ne_110m_lakes.geojson`), from the `natural-earth-vector` repository at
  tag `v5.1.2`
  (`https://raw.githubusercontent.com/nvkelso/natural-earth-vector/v5.1.2/geojson/`).
- **Checked by SHA-256** (in `tools/mkworldmap.py`):
  - countries `6866c877d39cba9c357620878839b336d569f8c662d3cfab4cb1dbe2d39c977f`
  - lakes `eb02ecc86c82004fccbf979058bfabbbd6c2d07968c7844d38eb1c9152d2ffc9`
- **Licence:** public domain. "All versions of Natural Earth raster + vector
  map data found on this website are in the public domain. You may use the
  maps in any manner, including modifying the content and design, electronic
  dissemination, and offset printing."
  (naturalearthdata.com/about/terms-of-use; the repository's LICENSE.md.)
  Made with Natural Earth.
- **Made by:** `python3 tools/mkworldmap.py -o card/WORLD.MAP` (Pillow): the
  polygons drawn four samples a pixel each way, each pixel the majority:
  sea, land, polar land, coast, borders between countries, lakes. The
  result is committed so a build needs no network; running the tool again
  makes the same file.

## Callsign prefixes (`src/app/prefix_tab.c`)

The approximate places of digital voice callers on the world map, who send
no position: a call's prefix to a point in its country (or call district).

- **Prefixes:** the ITU's allocation of international call sign series
  (Radio Regulations, Appendix 42), written out by hand in
  `tools/mkprefix.py`, with a few prefixes amateurs use for territories
  (Alaska, Hawaii, Puerto Rico, Guam, the Canaries, Balearics, Madeira,
  Azores, Sardinia, Sicily, Liechtenstein, Falklands, Bermuda, Hong Kong,
  Gibraltar, Newfoundland, Labrador, Yukon, Prince Edward Island) and
  Fiji's 3D2. Facts, not copied from any program or list.
- **Points:** Natural Earth 1:110m countries' label points (`LABEL_Y`,
  `LABEL_X`; the same public-domain file and hash as the world map), else
  points near the capital typed into the tool for countries too small for
  that scale; the USA's ten call districts, Canada's VE areas and
  Australia's VK states by a point in each region's populated part, typed
  into the tool.
- **Made by:** `python3 tools/mkprefix.py` (writes `src/app/prefix_tab.c`,
  committed).
- **Names (`src/app/prefix_name.c`):** each place's plain English name,
  written by hand for the station page.
- **Approximate:** a country's label point, or a district's; a call kept
  after its holder moved is placed where it was issued. The map draws these
  dots hollow.

## The UK, EU and narrowest band plans (`src/drivers/tx_guard.c`, `tx_guard_bands_uk`, `_eu`, `_narrow`)

The transmit guard's plans for UK and European radios (`tx region uk|eu|narrow`,
2026-12-20), each the stock IC-705's own plan for that region AND the law.

- **UK, source:** Ofcom, *Amateur Radio Wireless Telegraphy Licence
  Conditions Booklet* (OFW611), published 21 February 2024, Schedule 1,
  Table C (Full Licence Parameters). Read 2026-12-20 from the Wayback
  Machine's copy of
  `https://www.ofcom.org.uk/siteassets/resources/documents/spectrum/emf/emf-amateur-licence-terms-and-conditions.pdf`
  (ofcom.org.uk refused automated fetches). Left out: 5 MHz (its channels,
  Note G), 431-432 MHz ("not available for use within 100 km radius of
  Charing Cross"). 70.0-70.5 MHz (4 m, Secondary, 160 W Full) is in the
  UK table but locked (TX_GUARD_4M_CHECKED 0) until bench-checked,
  docs/TX_4M.md.
- **EU (CEPT common), source:** ECC/CEPT ERC Report 25, the European
  Common Allocation (ECA) table, the edition approved November 2020
  (`https://docdb.cept.org/download/2ca5fcbd-4090/ERCReport025.pdf`), with
  its Annex 2 (RR footnotes 5.96, 5.169A, 5.169B). Read 2026-12-20. Only
  the common allocations; national footnote allocations (1850-2000 kHz
  under RR 5.96, 4 m) are not common.
- **Stock plans:** the five stock IC-705 transmit plans in the ShackBox
  repo's `crates/civ/src/bandplan.rs` (branch cloud/civ-safety; MIT, from
  sq6emm's `FREQUENCY_RANGES.md`, MIT), plans 0 Europe, 2 UK/Europe with
  4 m, 3 UK, 4 restrictive. The UK plan is inside plan 2, the EU plan
  inside plans 0, 2 and 4, the narrowest inside all five (host-tested).
- **The destination code** that recognises the US radio
  (`app/radio_region.c`, `radio_region_codes`): read off the development
  radio itself (a US IC-705, stock plan US) with the console's `region`
  on 2026-12-20: sub-CPU code f1 4f 70, EEPROM code f1 4f 70 00, tag
  "SX4075 V4.51-E00"; its EEPROM backup of 2026-12-16 has the same at
  0x3FC81. (docs/ic705/SUBCPU.md 7.1's "71 4d 70" is not what the radio
  reports.) No GPL code read.
- **Licence:** facts (frequency edges from regulators' documents), typed in
  by hand; no text or table copied.
- **Not legal advice:** a programmer's reading, not checked by anyone
  licensed in the UK or Europe; the operator's own licence terms apply on
  top (power, modes, national allocations).

## The US plan's segments by emission (`src/drivers/tx_guard.c`, `us_segs`, `tx_guard_seg_why`)

- The table (which parts of each band, 160 m to 70 cm, are for RTTY and
  data and which for phone and image; CW alone on 50.0-50.1 and
  144.0-144.1 MHz) is typed from 47 CFR 97.305(c), with 97.301(a)-(e) for
  the band edges (80 m 3.500-3.600, 75 m 3.600-4.000 MHz), 97.305(a) (CW
  on any frequency), 97.307(f)(9)-(11) (the notes on Novice and Technician
  and on 7.075-7.100 MHz) and 97.3(c) (what phone, image, data and RTTY
  mean; facsimile as data or image). Read 2027-01-01 from the eCFR's own
  text (ecfr.gov, Title 47 up to date as of 2026-12-30; 97.301, 97.305 and
  97.307 last amended 2026-01-14, 91 FR 1430-1431). US Government work, no
  licence issue; the frequencies are facts. The rows are typed a second
  time by hand, one for each row of the rule, in
  `src/tests/test_tx_seg.c`.
- Which source sends what (`src_sends`), the order of the checks and the
  refusals' words are ours.

## Japan's band plan (`src/drivers/tx_guard.c`, `tx_guard_bands_jp`)

The transmit guard's Japanese plan (`tx region jp`): the edges of Japan's
amateur allocations from 1.9 MHz to 430 MHz.

- **Source:** the Ministry of Internal Affairs and Communications' use
  classification for the amateur service, 「アマチュア業務に使用する電波の
  型式及び周波数の使用区別」, 令和5年3月22日 総務省告示第80号 (in force
  2023-09-25), last amended by 令和7年7月17日 総務省告示第259号 (which
  changed only the 2.4, 5.7 and 10 GHz repeater segments), as drawn in the
  MIC's own chart of it
  (`https://www.soumu.go.jp/main_content/001040318.pdf`, "最終改正 令和７年
  ７月17日総務省告示第259号").
- **Checked against:** the JARL band plan in force from 2025-07-17
  (`https://www.jarl.org/Japanese/A_Shiryo/A-3_Band_Plan/bandplan20250717.pdf`);
  every edge the IC-705 covers agrees. Both read 2026-12-16.
- **Licence:** facts (frequency edges from a government notice), typed in
  by hand; no text or table copied.
- **Not legal advice:** a programmer's reading, not checked by anyone
  licensed in Japan. The segments by emission within each band, the
  500 Hz limit in 1907.5-1912.5 kHz, the 2 kHz limit in 10.12-10.15 MHz
  and the J model's power limits are not modelled.

## SHARC C runtime constants (`src/dsp/rt`)

Not a data file, but the only outside constants in DSPPROG.BIN's runtime:
the MODE1 bit masks in `crt0.s` (RND32 bit 16 set; bits 0-7, 10, 13-15,
21-24 cleared), the fixed register values (M5 = M13 = 0, M6 = M14 = 1,
M7 = M15 = -1, L registers 0), the stack layout (I7 the stack pointer at
the top word, I6 the frame pointer) and the call sequence.

- **Source:** Analog Devices, *SHARC Processor Programming Reference*,
  rev 2.4 (82-000500-01), Table A-1 and the Register Listing; *ADSP-21000
  Family C Tools Manual*, 3rd ed. (1995), sections 3.2.7, 4.2.1 and 4.2.3.
  Facts about the hardware and the compiler's interface, taken from the
  documents, not code; the full list is in `src/dsp/rt/README.md`.
- **Not used:** the sharc-toolchain's own runtime sources (no licence);
  only their symbol names and section names and sizes were looked at.

## SSTV PD, Scottie and Robot modes (`src/app/sstv_pd.c`, `src/tests/test_sstv_pd.c`, `src/tests/test_sstv_modes.c`)

The receiver's timings, VIS codes, picture sizes, frequencies and colour
conversion for the PD, Scottie (S1, S2, DX) and Robot (36, 72) modes, and
the test-only encoders that check it.

- **Source:** JL Barber (N7CXI), Silicon Pixels, "Proposal for SSTV Mode
  Specifications", presented at the Dayton SSTV forum, 20 May 2000 (the
  PD modes' data credited there to their author, Don Rotier; the modes by
  Don Rotier and Paul Turner; the Scottie and Robot data taken by the
  paper from the Robot 1200C's firmware). Read from the copy at
  `https://www.darc.de/fileadmin/filemounts/distrikte/q/ortsverbaende/01/images/SSTV/Dayton_Paper.pdf`
  (14 pages, SHA-256
  `b3747964d8b3599c7f2236717f3e6519b57a5dd86942b7f509478efcbf616d49`),
  read 2026-12-16. Used from it: the calibration header and VIS (1900 Hz
  300 ms, 1200 Hz 10 ms, 1900 Hz 300 ms; start bit 1200 Hz, seven bits LSB
  first, 1100 Hz a one and 1300 Hz a zero, even parity, stop bit 1200 Hz,
  each 30 ms; the picture right after the stop bit); the PD VIS codes
  (PD50 93, PD90 99, PD120 95, PD160 98, PD180 96, PD240 97, PD290 94),
  sizes (320x256, 320x256, 640x496, 512x400, 640x496, 640x496, 800x616),
  scan times (91.520, 170.240, 121.600, 195.584, 183.040, 244.480,
  228.800 ms) and transmission times (49.7, 90.0, 126.1, 160.9, 187.1,
  248.0, 288.7 s: the test checks the table gives these); the timing
  sequence (sync 20.000 ms at 1200 Hz, porch 2.080 ms at 1500 Hz, Y of
  the first line, R-Y and B-Y averaged over the two lines, Y of the second
  line); 1500..2300 Hz for 0..255 (3.1372549 Hz a step); Appendix B's Y,
  R-Y, B-Y to RGB and back (ITU-R BT.601 scaling).
  Added 2026-12-16 from the same copy: the Scottie modes' VIS codes
  (Scottie 1 60, Scottie 2 56, Scottie DX 76), RGB scanned green, blue,
  red, 256 lines of 320, colour scan times (138.240, 88.064, 345.6 ms) and
  transmission times (109.6, 71.1, 268.9 s, checked by the test), and the
  timing sequence: a 9.0 ms 1200 Hz "starting" sync on the first line
  only, then each line separator 1.5 ms 1500 Hz, green, separator 1.5 ms
  1500 Hz, blue, sync 9.0 ms 1200 Hz, porch 1.5 ms 1500 Hz, red (the sync
  between blue and red). Robot 36: VIS 8, Y, R-Y, B-Y, 240 lines, 36 s;
  each line sync 9.0 ms 1200 Hz, porch 3.0 ms 1500 Hz, Y 88.0 ms,
  separator 4.5 ms (1500 Hz on even lines, 2300 Hz on odd), porch 1.5 ms
  1900 Hz, then 44 ms of R-Y (even lines) or B-Y (odd), each averaged over
  the two lines. Robot 72: VIS 12, 240 lines, 72 s; sync 9.0 ms 1200 Hz,
  porch 3.0 ms 1500 Hz, Y 138 ms, separator 4.5 ms 1500 Hz, porch 1.5 ms
  1900 Hz, R-Y 69 ms, separator 4.5 ms 2300 Hz, porch 1.5 ms 1500 Hz, B-Y
  69 ms. The paper gives no width for the Robot modes; 320 pixels a line is
  our choice. Not from it, our own: Robot 36's lines counted even from the
  first after the VIS; the separators' tones are sent by the test encoder
  but not used by the receiver (it goes by the line's count), except to
  tell even from odd in a picture joined late (2027-01-02).
- **Going on through fades, joining late (2027-01-02, #298):** our own
  design, from the same timings: a least-squares line through the syncs
  heard, and runs of syncs of a mode's length and spacing. No other
  program's method or source was looked at. Checked by
  `src/tests/test_sstv_fade.c` with made-up signals (noise, fades, sample
  clocks 200 ppm off) and made-up noise, speech-like sound and data.
- **Licence / terms:** the paper says it presents the specifications "for
  use or publication by anyone who finds them useful". Facts and numbers
  only are used; no text or code from it, or from any SSTV program, was
  copied. No GPL/LGPL SSTV source (QSSTV, slowrx, MMSSTV-derived code) was
  read.
- **Tables made here:** the mixer's cosine at 1700 Hz, the 31-tap
  Hamming-windowed low-pass (1300 Hz at 12 kHz) and the arctangent table in
  `sstv_pd.c` were computed by a short script from their formulas (given
  in the comments); nothing else is external.
- **Checked against:** only our own encoders in the tests, written from the
  same paper. Not against another SSTV program. On the air: part of one
  Robot 36 picture from the ISS was received; the other modes not yet.

## Time zones (`src/app/tz_tab.c`, `src/app/tz.c`)

The automatic UTC offset (SET > Time Set > UTC Offset Mode: Auto (GPS)):
which time zone a GPS position is in, and that zone's daylight saving.

- **Zones, offsets and DST rules:** the IANA tz database (public domain:
  "This database is in the public domain"; www.iana.org/time-zones), as it
  stands from 2026-12 (tzdata 2026f). The zone names (`America/New_York`),
  standard offsets and the rules in `tz.c` (`tz_rules[]`, the database's
  `Rule` lines written as month, "Sun>=8"/"lastSun", time and wall /
  standard / UTC) were typed in from it. Changes before December 2026 are
  not kept (for example British Columbia, Alberta, Manitoba and Morocco
  ending DST in 2026): the radio only needs the rules from its own date on.
- **Where each zone is:** rectangles typed in by hand in `tools/mktz.py`
  from geographic facts (the latitude or longitude of a state, province or
  country border, a river, a city), not traced or copied from any map or
  boundary dataset. In particular no data from timezone-boundary-builder
  (ODbL, share-alike) or OpenStreetMap is used. The first rectangle that
  holds the position wins, so exceptions come first (Arizona before the
  Mountain band, Saskatchewan, the Indiana and Kentucky counties, Michigan's
  western Upper Peninsula and so on).
- **Checked:** `tools/mktz_vectors.py` writes `src/tests/tz_vectors.h`
  from the PC's own copy of the database (Python's `zoneinfo`): each zone's
  offset on 15 December 2026, 15 January and 15 July 2027-2030, and the
  minute before and the minute of every change to the end of 2030 (2,892
  values, 206 zones). `test_tz` checks `tz.c` against all of them, plus the
  US, EU, Australian and New Zealand changes at their exact minutes and
  about 170 places by their well-known coordinates.
- **Made by:** `python3 tools/mktz.py` (writes `src/app/tz_tab.c`,
  committed; `make test` fails if it is out of date). After a tzdata
  release that changes a rule: edit `tools/mktz.py` or `tz_rules[]`, run
  both tools, and the tests show what moved.
- **Approximate:**
  - Borders are coarse: within roughly 10-50 km of a zone border (and
    more in places: the Navajo Nation, which keeps DST inside Arizona;
    Lloydminster; NW Ontario along the Rainy River; the Aegean islands
    by Turkey; Kashmir; Indochina's borders with China) the neighbour's
    zone may be picked. Where neighbours share a rule and offset only the
    name shown is wrong (a Dutch border town may show `Europe/Berlin`).
  - Where no rectangle holds the position (the open sea, and the few
    places not listed: Antarctica, some small islands) the nautical
    offset, round(longitude / 15) hours, is used and shown as
    "Sea UTC-3 (approx.)".
  - Not followed: Lord Howe Island's half-hour DST, the Palestinian
    territories' own rules (they get Israel's), and any rule the database
    adds after tzdata 2026f.
  - The radio shows the zone it picked (SET > Time Set > Time Zone, and a
    line on the CLOCK page); UTC Offset Mode: Manual overrides it.
- **Privacy:** the position is used only for the lookup, kept in RAM (the
  last place looked up, to see a move), never written to the card, logged
  or sent. The only thing saved is the choice, Manual or Auto (one byte in
  `SETTINGS.BIN`).
- **Size:** 206 zones and 464 rectangles: 9,540 bytes of constant data in
  `APP.BIN` (the rectangles 10 bytes each, the zones 8 and their names);
  the code (`tz.c`, `tz_clock.c`) about 2.9 KB more, and 32 bytes of RAM.

## PSK31 Varicode (`src/app/psk_dec.c`)

The PSK receive page's character table (128 codes, ASCII 0 to 127).

- **Source:** G3PLX's Varicode, published with PSK31 (Peter Martinez, G3PLX,
  "PSK31: A New Radio-Teletype Mode", Radio Communication, December 1998
  and January 1999), as printed in the ARRL's "PSK31 Spec" (prepared by
  Steven L. Karty, N5SK; arrl.org/psk31-spec, read 2026-12-16) and checked
  code by code against the table in Wikipedia's "Varicode" article (read
  the same day). The ARRL page's flattened layout gives `Z` the code of
  `Y`, shifts `Z` to `` ` `` one place, and prints `p` as `1111111` (the
  code of `I`); Wikipedia's table, with every code different, is the one
  used. Typed as data from the published table; no program's source (fldigi
  and the other GPL PSK31 programs included) was read.
- **The same table** as ShackBox's library (shackbox-modes,
  `crates/psk/src/varicode.rs`, branch `psk31-rx`), compared there entry by
  entry with Wikipedia's.
- **Licence:** a published standard's code table; facts.

The receiver itself (`src/app/psk_dec.c`) is our own, a C port of the
library's `crates/psk/src/rx.rs`, written from the published descriptions
above (and Steve Ford, WB8IMY, "PSK31 - Has RTTY's Replacement Arrived?",
QST, May 1999). The test signal (`src/tests/host/psk_gen.c`) is written from
the same descriptions.

## D-STAR position reports (`src/modes/dprs.c`)

How D-STAR callers' positions are read from the slow data, for the CLOCK
page's map (receive only; the positions are shown on screen and kept
nowhere else). Formats only: no code was taken from any program, and no
GPL D-STAR software was read.

- **JARL, D-STAR standard STD 7.0**
  (`https://www.jarl.com/d-star/STD7_0.pdf`, read 2026-12-16): 6.1.3, the
  slow data's mini headers (0x3X "simple data", 1 to 5 characters a block;
  D-PRS is carried as simple data); 6.2 and 6.6, the frame a gateway sends
  for a lost packet (data E7 84 76 with the silence voice frame
  9E 8D 32 88 26 1A 3F 61 E8), taken as frames lost; 6.7, the GPS mode's
  lines (1 to 3 NMEA sentences, an 8-character call, a 20-character
  message); 6.8, D-PRS ("$$CRC" and four characters, the call with its
  SSID, APRS fields, "_" for a time not known).
- **Pete Loveall AE5PL, "APRS and D-STAR = D-PRS"** (2007,
  `https://www.aprs-is.net/images/D-PRS.pdf`): the GPS-A CRC (the CCITT CRC
  of the radio header, reflected 0x1021 from 0xFFFF, inverted) over the line
  from the call's first character to the carriage return, which is included;
  the identification line "MYCALL I,GPS MESSAGE" with its comma ninth; a
  GPS sentence not in lock not shown. Its example line
  `$$CRCCE3E,AE5PL-T>API282,DSTAR*:!3302.39N/09644.66W>/` is a test fixture
  (`src/tests/test_dprs.c`, `src/tests/test_dstar_pos.c`); its CRC was also
  checked by an independent script.
- **TAPR, APRS Protocol Reference 1.0.1**: position reports (chapter 8)
  and compressed positions (chapter 9; its example `/5L!!<*e7>` for 49 deg
  30 min N, 72 deg 45 min W is a test fixture).
- **NMEA 0183 GGA, RMC, GLL**: the widely published example sentences
  (`$GPGGA,123519,4807.038,N,...*47`, `$GPRMC,123519,A,...*6A`,
  `$GPGLL,4916.45,N,12311.12,W,225444,A*31`) are test fixtures; their
  checksums were checked by an independent script.
- The calls in the simulator script `sim/scripts/dprs.txt` are made up.

## Receive filter prototypes (`src/dsp/filt_proto.h`)

The analog low-pass prototypes the SHARC's receive filters are designed
from at run time (SHARP and SOFT shapes).

- **Source:** computed, not copied: `python3 tools/filters/design.py
  --header src/dsp/filt_proto.h` (MIT, ours) from textbook approximations
  through SciPy (`scipy.signal.ellip`, `scipy.signal.cheby2`; BSD-3): the
  elliptic low-pass of order 8 (0.5 dB, 80 dB) and the inverse Chebyshev of
  order 10 (80 dB), as in T. W. Parks and C. S. Burrus, *Digital Filter
  Design* (Wiley, 1987), chapter 7. SHARP's rows are the ones `filt.c` had
  before; `design.py --check` holds the tool to them.
- **Not used:** any other receiver's filter tables or code (UHSDR/mcHF, GPL,
  was surveyed from its user documentation only, for the list of features).

## Satellites (`src/apps/sat/sat_*.c`, `docs/sat/SATS.TXT`, `sim/card/IC-705/SAT/`)

- **SGP4/SDP4** (`sat_sgp4.c`): a C port of ShackBox's own Rust crate
  `crates/sat` (MIT), which was written from the published equations:
  F. R. Hoots and R. L. Roehrich, *Models for Propagation of NORAD Element
  Sets*, Spacetrack Report No. 3 (1980, US government work), and D. A.
  Vallado, P. Crawford, R. Hujsak and T. S. Kelso, *Revisiting Spacetrack
  Report #3*, AIAA 2006-6753. Vallado's own code was not read. Constants:
  WGS-72 (the model's own), WGS-84 for the observer (NIMA TR8350.2), the
  IAU 1982 sidereal time, c = 299792.458 km/s.
- **Double maths** (`sat_math.c`): our own. The argument reduction's
  split of pi/2 into three parts (PIO2_1, PIO2_2, PIO2_2T) uses the values
  published in fdlibm's `e_rem_pio2.c` (Sun Microsystems, freely
  redistributable with its notice; the numbers only, not its code), and the
  cube root's first guess the well-known exponent-third bit trick.
- **Test vectors** (`src/tests/data/sat/SGP4-VER.TLE`, `tcppver.out`):
  the verification element sets and reference states published with Vallado
  et al. 2006 (CelesTrak), as copied inside the MIT-licensed python-sgp4
  2.27 package (the two data files only; none of its code used). Test data,
  not shipped.
- **Reference passes** (`src/tests/data/sat/passes_ref.txt`): computed by
  ShackBox's library (`crates/sat/tests/ref_passes.py`, NumPy, its own
  frame and a one-second scan); not shipped.
- **Uplinks** (`docs/sat/SATS.TXT`; `tx_guard_sat_segment`): frequencies,
  tones and "inverting" from AMSAT's "FM Satellites" (updated 2026-12-17)
  and "Linear Satellites" (updated 2026-10-31) pages, read 2026-12-30. The
  segments 145.800-146.000 and 435.000-438.000 MHz are the amateur-satellite
  parts of the 2 m and 70 cm band plans, as in docs/SAT_UPLINK.md.
- **Example downlinks** (`docs/sat/SATS.TXT`, also the simulator's card):
  facts from AMSAT's FM Satellite Frequency Summary (updated 2026-11-15)
  and Linear Satellite Frequency Summary (updated 2026-10-31), amsat.org,
  read 2026-12-16; ISS 145.800 FM (ARISS) from the same FM page. Marked in
  the file as examples, to be checked before use.
- **Element sets for the simulator** (`sim/card/IC-705/SAT/TLE.TXT`):
  eight satellites from CelesTrak's "Amateur Radio" group, fetched
  2026-12-16 (orbital elements from the US Space Force's public catalogue,
  redistributed by CelesTrak); the NORAD numbers in SATS.TXT were checked
  against it. Stale within weeks: for the simulator's screenshots only.
  The release does not ship it (`SAT` is a private folder in
  `tools/release.py`).

## POTA / SOTA (`src/app/pota*.c`, `sim/card/IC-705/POTA/`)

- **ADIF field names and formats** (`src/app/pota.c`): the ADIF
  specification, version 3.1.6 (`https://adif.org/316/ADIF_316.htm`, read
  2026-12-17): CALL, QSO_DATE, TIME_ON, BAND, FREQ, MODE, SUBMODE,
  RST_SENT, RST_RCVD, STATION_CALLSIGN, MY_SIG, MY_SIG_INFO, SIG, SIG_INFO,
  MY_POTA_REF and POTA_REF (added in 3.1.4), MY_SOTA_REF, SOTA_REF; the
  DIGITALVOICE submodes; the record and header syntax. Facts of a public
  interchange format, written from the specification (no code or tables
  copied). POTA's own use of MY_SIG/MY_SIG_INFO and SIG/SIG_INFO: its ADIF
  guide, `https://docs.pota.app/docs/activator_reference/ADIF_for_POTA_reference.html`.
- **Band edges** (`pota_band`): the ADIF band table, as already used by
  the logbook crate of shackbox-modes (`crates/logbook/src/band.rs`, MIT).
- **Activation rules** (10 POTA contacts in a UTC day and its dupe fields;
  4 SOTA stations): `https://docs.pota.app/docs/rules.html`; SOTA's General
  Rules through secondary summaries (the official page could not be read):
  facts, no text copied.
- **Reference forms** (POTA `PREFIX-NNNN`, the 2024-03-20 move from K- to
  US-: `https://docs.pota.app/docs/changes.html`; SOTA `ASSOC/RR-NNN`).
- **Spot list formats** (`src/app/pota_spot.c`): the field names of the
  JSON that `https://api.pota.app/spot/activator` and
  `https://api-db2.sota.org.uk/api/spots/...` served on 2026-12-17 (field
  names and types only; no spot data kept). SOTA's API terms:
  `https://api2.sota.org.uk/docs/` (docs/POTA_SOTA.md says what they ask).
- **Fixtures** `sim/card/IC-705/POTA/POTASPOT.JSN` and `SOTASPOT.JSN`,
  also read by `src/tests/test_pota_spot.c`: written by hand for ShackBox
  (MIT, as the rest of the tree) in those formats. Every call is an
  N0CALL-style placeholder (N0CALL ... N8CALL), every reference is made up
  with the unassigned prefixes XX and XY (XX-0001, XX/AA-001), every name
  is "Example ...", and the times are 2026-12-16 near the simulator's
  clock. No real station, park, summit or person is in them.

## Instant replay's coder and filters (`src/app/replay_buf.c`)

The store of the last seconds of receive audio (docs/REPLAY.md): IMA ADPCM
in WAVE IMA ADPCM blocks, and two FIR filters.

- **IMA ADPCM** (the 89-entry step-size table, the 8-entry index table, the
  encoder and decoder): the public algorithm of the Interactive Multimedia
  Association's Digital Audio Focus and Technical Working Group,
  "Recommended Practices for Enhancing Digital Audio Compatibility in
  Multimedia Systems", revision 3.00 (1992). The block layout (a 4-byte
  header: the first sample, the step index, a zero byte; then two samples a
  byte, the earlier in the low nibble; 505 samples in 256 bytes, mono) is
  Microsoft's WAVE_FORMAT_IMA_ADPCM (0x0011), "Multimedia Standards Update",
  revision 3.0 (1994). The tables were typed as data from the published
  algorithm (from memory of it: no document or program was opened for them
  in this session, which had no web access); `src/tests/test_replay.c`
  holds them to the table's own rules (89 steps from 7 to 32767, each about
  1.1 times the last; the index's -1 for the small codes, +2, +4, +6, +8 for
  the large) and checks the coder on sines. No ADPCM program's source (of
  any licence) was read; the code is ours.
- **The filters' taps** (16 kHz to 8 kHz: a 48-tap windowed sinc at 3.4 kHz,
  Blackman window; 8 kHz to 48 kHz: the 6 x 12 polyphase design of
  `src/vocoder/voc_up6.c`, ours, in Q15): computed, not copied, from those
  textbook designs; each sums to exactly 32768, the rounding put in the
  middle taps. `test_replay.c` computes them again from the formulas and
  compares them tap by tap.
- **Licence:** a published algorithm and its tables; facts. Ours, MIT.

## CHIRP CSV (`src/app/chirp_csv.c`, `src/tests/data/chirp/`, `sim/card/IC-705/CHIRP.CSV`)

- **The format**: CHIRP's public user documentation only: the CSV HowTo
  (chirpmyradio.com/projects/chirp/wiki/CSV_HowTo: header kept, Location
  first, other columns by name, omitted columns defaulted, quotes) and
  "Understanding CHIRP's columns"
  (chirpmyradio.com/projects/chirp/wiki/MemoryEditorColumns: Duplex, Tone,
  CrossMode, DtcsPolarity, Skip and Mode spellings), read 2026-12-17; the
  21-column header as seen in search results of third-party files. CHIRP is
  GPL: its source code was not read and nothing of it is copied. The
  export's filler values (88.5 Hz, DCS 023, NN, Tone->Tone, 5.00 kHz) are
  standard CTCSS/DCS values in CHIRP's documented spellings; that CHIRP
  accepts the file is not checked yet. Details: docs/CHIRP.md.
- **Fixtures** (`src/tests/data/chirp/full.csv`, `reordered.csv`,
  `bad.csv`, and the simulator's `sim/card/IC-705/CHIRP.CSV`, which is
  `full.csv` with two bad rows): written by hand for these tests
  (generated by a short script from rows typed out), with made-up channels
  and N0CALL-style names; no file exported from CHIRP or another program.
  Licence: as the repository (MIT).
- **Receive coverage in the test** (`src/tests/test_chirp_csv.c`):
  30 kHz-199.999999 MHz and 400-470 MHz, the IC-705's published receive
  range (Icom's specification), as a stand-in for the firmware's
  `radio_can_tune`.

## Scanner (`src/app/scanner.c`, `src/tests/test_scanner.c`, `sim/card/SHACKBOX/CONFIG/SCANNER.CSV`)

- **The format** (SCANNER.CSV, SCANLOG.CSV): ours, documented in
  docs/SCANNER.md; the scan's behaviour (priority, hold, lockout, carrier
  skip, resume delay) is the common idea of a conventional scanner, written
  from that description. No scanner or trunking project's code (OP25, DSD,
  SDRTrunk, trunk-recorder, CHIRP: GPL) was read.
- **Fixtures**: the frequencies, names and IDs in the test and the
  simulator's list are made up by hand; no agency's real channels and no
  RadioReference data.
- **The built-in sets** (`src/app/scanner_sets.c`, #261), each with its
  source beside it: the ARRL's, the RSGB's (IARU Region 1), IARU Region 1's
  UHF and the JARL's (2025-07-17) band plans, 47 CFR 80.373(f), 87.173,
  95.563, 95.1763 and 95.2763, ITU Radio Regulations Appendix 18 and ECC
  Decision (15)05, read 2027-01-01. NOAA Weather Radio's seven frequencies
  are common knowledge (its own page could not be read that day). Where a
  plan gives no channel step, the comment says which usual one was taken.
- **Licence:** ours, MIT.

## Japanese screens (`src/ui/lang/ja.txt`, `tools/lang_font.py`, `\IC-705\LANG.FNT`)

- **The translation** (`src/ui/lang/ja.txt`): drafted by a program (an AI
  assistant) from `src/ui/lang/en.txt`, key by key; no other firmware's or
  manual's text was copied. Ham terms stay as Japanese operators use them
  (FT8, SWR, CW, SSB, VFO ...). It needs a native speaker's review before
  a release calls it finished (its header says so). Licence: as the
  repository (MIT).
- **The font** (`LANG.FNT`, made by `tools/lang_font.py`, not in the
  repository): the characters `ja.txt` uses that the built-in fonts lack
  (454 of them), at 12, 14 and 16 px, 4 bits a pixel, rendered with
  Pillow from **Noto Sans JP Medium** (version 2.004),
  `Sans/SubsetOTF/JP/NotoSansJP-Medium.otf` in
  `https://github.com/notofonts/noto-cjk` (last changed in commit
  `165c01b46ea533872e002e0785ff17e44f6d97d8`), SHA-256
  `f396a3b57256e4515be9cb41f7aac54766d654890082a9f1b5c2451b5c093d8a`.
  "© 2014-2021 Adobe"; **SIL Open Font License 1.1** (`Sans/LICENSE` in
  that repository). The OFL allows a subset and a bitmap rendering of the
  font, shipped with software; the licence text must go with it, and the
  font may not be sold by itself. The file holds no font name.
- **Not committed:** the made file is about 135 KB and the source font
  4.5 MB; neither is in git. A release would make `LANG.FNT` with
  `tools/lang_font.py` from the font above, checked by that SHA-256 (as
  `tools/mkworldmap.py` checks its sources), and ship it beside `ja.txt`
  (as `LANG.TXT`) and the OFL text (`OFL.TXT`) in a `lang/ja/` folder of
  the release, for the user to copy into `\IC-705\`. `tools/release.py`
  does not do this yet.
- **The tool and the loader** (`tools/lang_font.py`,
  `src/ui/lang_font.c`): ours, MIT, written from LVGL's own MIT header
  `lv_font_fmt_txt.h`; the file format is ours (`src/ui/lang_font.h`),
  not LVGL's binfont, and `lv_font_conv` was not used.

## CI-V (`src/app/civ.c`, `src/tests/test_civ.c`, docs/CIV.md)

- **The protocol**: Icom's published CI-V reference for the IC-705 (the
  "CI-V Reference Guide" among the IC-705's documents from Icom): the
  frame (FE FE, the two addresses, command, sub-command, data, FD), OK
  (FB) and NG (FA), the jammer code (FC), the default address A4h, the
  5-byte BCD frequency (least significant first), the mode codes (00 LSB
  ... 17 DV), the S-meter's 0000..0241 and the command numbers. Protocol
  facts only, typed in from the reference's tables.
- **Not read**: hamlib (LGPL) and wfview (GPL) source code, nor any other
  program's CI-V code. The design notes of ShackBox's own CI-V library
  (branch cloud/civ, written by a Claude session, MIT, not merged) were
  read for ideas; none of its code is used here.
- **Fixtures**: the frames in the test are written by hand from the
  reference's layout.
- **Licence:** ours, MIT.

## DSB and ISB receive (`src/dsp/dsb.c`, `src/dsp/isb.c`, `src/drivers/ssb_rx.c`, docs/DSB_ISB.md)

- **DSB**: the Costas loop, J. P. Costas, "Synchronous Communications",
  Proc. IRE 44 (1956), as in textbooks (J. G. Proakis, "Digital Communications", the
  carrier-recovery chapter);
  a second-order loop filter (proportional and integral, the natural
  frequency and damping of any PLL text, F. M. Gardner, "Phaselock
  Techniques"); its error divided by a held power figure, and the DC
  blocker: ours.
- **ISB**: the Weaver method (D. K. Weaver, "A Third Method of
  Generation and Detection of Single-Sideband Signals", Proc. IRE 44
  (1956)), the same as our SSB machine (`src/dsp/ssb.c`), twice, one for
  each side, sharing one oscillator. The filters are our own
  (`src/dsp/filt.c`).
- **Not read**: no other program's code: not fldigi, GNU Radio,
  UHSDR/mcHF or any SDR program (GPL), nor the Rust DSB/ISB crate on
  another branch (not used).
- **Licence:** ours, MIT.

## USB audio (`src/drivers/usb_desc.c`, `src/app/uac_rate.c`, `src/app/usb_audio.c`, docs/USB_AUDIO.md)

- **The descriptors**: the USB Implementers Forum's "Universal Serial Bus
  Device Class Definition for Audio Devices", release 1.0 (1998), and its
  companions "Audio Data Formats" 1.0 and "Terminal Types" 1.0: the
  audio control and streaming interfaces, the header, input and output
  terminal descriptors, the general and Type I format descriptors, the
  9-byte isochronous endpoint and its class-specific endpoint
  descriptor, the terminal type codes (0101 USB streaming, 0201
  microphone), the SET_CUR/GET_CUR request codes; the "Interface
  Association Descriptor" ECN for the association. Layout facts only,
  typed in from the specifications' tables. The RZ/A1H's pipes (which can
  be isochronous, double buffering, PIPECFG's fields) as already used by
  `usb.c` and docs/CIV.md.
- **Not read**: no other USB stack's code: not the Linux gadget drivers
  (GPL) and not TinyUSB, nor any device's descriptor dump.
- **The rate adapter** (packet sizes from the averaged ring fill, a
  phase accumulator) is ours, written for this.
- **Licence:** ours, MIT.

## POCSAG (`src/apps/pocsag/`, `src/tests/test_pocsag_*.c`, `sim/scripts/app_pocsag.txt`)

- **The format:** ITU-R Recommendation M.584-2, *Codes and formats for
  radio paging* (ITU, freely available): the 576-bit preamble, the sync
  codeword 0x7CD215D8 and idle codeword 0x7A89C197, BCH(31,21) with the
  generator x^10+x^9+x^8+x^6+x^5+x^3+1 and an even parity bit, address
  codewords (18 address bits, the frame from the address's lowest 3 bits,
  2 function bits), message codewords (20 bits), 7-bit alphanumeric and
  4-bit BCD numeric text least significant bit first. Used only by the
  host test's own page maker (`test_pocsag_rx.c`), written from the
  Recommendation; the firmware itself decodes with shackbox-modes'
  `crates/pocsag` (its own provenance there).
- **DAPNET's channel, 439.9875 MHz:** the frequency the amateur paging
  network DAPNET uses for its 70 cm transmitters, as in the project's ideas list; a
  fact, not copied text.
- **Fixtures:** every address, call and text in the tests and the
  simulator is made up: addresses 208, 99001 and 1234565 (no network gave
  them out to this project), calls N0CALL and K1ABC, numbers 555-0100 and
  555-0199. No real page or pager is recorded here.
- **No GPL code:** no POCSAG decoder's source (multimon-ng and the like
  are GPL) was read.
## AIS (`src/apps/ais/`, `src/tests/test_ais_*.c`, `sim/scripts/app_ais.txt`)

- **The format:** ITU-R Recommendation M.1371-1, *Technical
  characteristics for a universal shipborne automatic identification
  system* (ITU, freely available; read from itu.int for the bit order):
  section 3.3.7's bit order (bytes from the top of a message's table, each
  output least significant bit first), the training sequence, HDLC flags,
  bit stuffing and FCS (ISO/IEC 3309), NRZI, GMSK of BT 0.4 at 9600 bit/s,
  the channels 161.975 and 162.025 MHz, and the fields of messages 1, 3, 5,
  18 and 24 (units: 1/10000 minute, 1/10 knot, 1/10 degree; 1023, 3600,
  511 not available; the navigational status words). Used by the host
  test's own burst maker (`test_ais_rx.c`) and the ship table; the
  firmware decodes with shackbox-modes' `crates/ais`.
- **A minute of latitude is 1852 m** (the nautical mile, by definition);
  the cosine by its Taylor series (`ais_msg.c`), checked against 0, 45, 60
  and 90 degrees.
- **Fixtures:** every MMSI, name, call and position is made up: MMSIs
  with the country digits 100 and 101, which no country has (no real
  ship); names SAMPLE CARGO, SIM YACHT, MADE UP FISHER, N0CALL TEST
  VESSEL, SAMPLE YACHT; calls N0CALL and K1ABC; positions on open sea
  (around 50 N, 4 W, and off-shore points in the tests). No real ship or
  recording is here.
- **No GPL code:** no AIS decoder's source (AIS-catcher, gnuais, rtl-ais
  and the like) was read.
## dPMR (`src/apps/dpmr/`, `src/tests/test_dpmr_rx.c`, `sim/scripts/app_dpmr.txt`)

- **The format:** ETSI TS 102 658 (dPMR) and TS 102 490 (dPMR446), freely
  available from ETSI: the communications mode field (0 voice, 1 voice
  and slow data, 2 and up data) as this page reads it, AMBE+2 voice at
  3600 bit/s in four 72-bit blocks a payload frame, and dPMR446's 16
  channels 6.25 kHz apart from 446.103125 MHz. The decoding itself is
  shackbox-modes' `crates/dpmr` (its provenance there); none of it was
  checked against a real dPMR radio or recording.
- **Fixtures:** every ID is made up (1234567, 7654321, 1000001, 2000002,
  4242 and the like); no real radio's ID is here.
- **No GPL code:** no dPMR or digital voice decoder's source (DSD,
  OP25 and the like) was read.
## GPS track logger (`src/app/track_log.c`, `src/app/track_card.c`, `src/drivers/gps.c`, docs/TRACK.md)

- **The track text** (GPX 1.1, CSV) and which fixes are kept are the
  library's (shackbox-modes `crates/track`; its PROVENANCE covers the
  GPX 1.1 schema). The firmware only appends what it returns.
- **RMC's speed and course**: NMEA 0183's RMC field order (speed over
  ground in knots, course over ground in degrees true, fields 7 and 8),
  as already used for RMC's other fields in `gps.c`; 1 knot = 1852 m an
  hour (the definition of the nautical mile).
- **UTC seconds from a date**: the usual era / day-of-era arithmetic for
  days from 1970-01-01 (the proleptic Gregorian calendar), written here
  from the calendar's rules. Test values from Python's
  `calendar.timegm` (`src/tests/test_track.c`).
- **Fixtures**: made-up positions (45 N, 75 W) and times; the
  library's functions stood in for by a few lines in the test.
## Repeater directory (`src/app/rptdir.c`, `src/app/rptdir_file.c`, `src/app/rptdir_ui.c`, docs/RPTDIR.md)

- **No repeater data** is in the firmware, its tests or its docs: the
  list is the user's own file. RepeaterBook's and RadioReference's data
  may not be redistributed, and none of it was looked at for this.
- **The file's format, distances, bearings, filters and the nearest 16**
  are the library's (shackbox-modes `crates/repeaters`, `docs/REPEATERS.md`).
- **The rest** (the steps, the mode mapping onto the radio's modes, the
  texts, the line splitter, the card job read a few sectors a turn after
  `chirp_file.c`'s pattern, the page after ACARS's) is ours.
- **Fixtures**: made-up repeaters (K1ABC, "Hill", "Town") and positions
  (45 N, 75 W).
## Voice memories (`src/app/vmem.c`, `src/app/vmem_card.c`, `src/app/vmem_ui.c`, docs/VMEM.md)

- **The record format and its IMA ADPCM coding** are the library's
  (shackbox-modes `crates/voicemem`; its PROVENANCE covers IMA ADPCM).
- **16 to 8 kHz and 8 to 48 kHz** are instant replay's filters
  (`replay_buf.c`, already in PROVENANCE); playing in place of the receive
  audio is instant replay's way (`replay.c`, the 69 word), followed here.
- **The rest** (the tasks' hand-over, the card jobs, the page) is ours.
- **Fixtures**: a made-up frequency (145.500 FM) and a stand-in for the
  library that counts samples instead of coding them.
## APRS notices and QSY (`src/app/aprs_note.c`, `src/app/aprs_ui.c`, docs/APRS_NOTICES.md)

- **Frequencies in packets** are read by the library (shackbox-modes
  `crates/aprs` `freq.rs`, after WB4APR's APRS frequency spec; its
  PROVENANCE covers it). The firmware only offers what it returns.
- **The message format** (":ADDRESSEE:text{id", nine characters padded
  with spaces, "ack"/"rej" answers) is the APRS 1.0.1 spec's, as public
  as APRS itself; the parsing here is ours.
- **Distances**: a flat-earth approximation (0.111195 m a micro-degree,
  the cosine by its series), written here; enough for "within 5 km".
- **Fixtures**: made-up calls (N0CALL, K1ABC), positions (45 N, 75 W) and
  frequencies.
- **Licence:** ours, MIT.
## D-STAR DR page (src/app/dr.c, dr_ui.c; modes/dstar.c's header)

- **Routes and the radio header** are built by ShackBox's library
  (shackbox-modes 09c4476c, `crates/dstar_dr`, MIT; the header
  `src/include/shackbox_dstar.h` vendored unchanged): `sbx_dstar_route`,
  `sbx_dstar_header`. The firmware's part (the fields as MENU > DV > CS keeps
  them, the transmit refusal for repeater routes, the page) is ours.
- **Facts used**: the D-STAR radio header's fields (UR, RPT1, RPT2, MY,
  8 characters each; the gateway commands in UR's 8th character, the
  gateway as RPT2 with G), from JARL's published D-STAR specification and
  the stock radio's manual (the DR screen's FROM/TO layout).
- **Not read**: no other D-STAR program's source (ircDDBGateway, MMDVM
  and its tools, G4KLX's programs: GPL) and no other radio's firmware.
- **Licence:** ours and the library's, MIT.
## CW keyer memories (src/app/kmem.c, kmem_file.c, kmem_ui.c)

- **Templates, fields and cut numbers** are the library's (shackbox-modes
  09c4476c, `crates/kmem`, MIT; the header `src/include/shackbox_kmem.h`
  vendored unchanged): `sbx_kmem_defaults`, `sbx_kmem_set`,
  `sbx_kmem_get`, `sbx_kmem_expand`. KEYER.TXT's line format, the page and
  the send path through tx_guard are ours.
- **Facts used**: the cut-number letters (0 as T, 9 as N, and the full
  set) are common contest practice, as the library documents.
- **Not read**: no other keyer's or logger's source (hamlib, fldigi, N1MM's
  files, other GPL programs).
- **Licence:** ours and the library's, MIT.
## Web PTT page script (`src/wifi/web_page.html`, the PTT part)

- **Source:** shackbox-modes `web/webptt.js` (MIT, ShackBox's own code),
  copied in shortened form: SHA-256 written from FIPS 180-4 (its round
  constants are the standard's), HMAC from RFC 2104, and the gate's key,
  login and command formats from shackbox-modes `crates/webptt`.
- **Licence:** MIT (ShackBox). No other project's code.
## Field Day log (MENU > FIELD > FIELD DAY)

- **No data shipped.** The ARRL/RAC section list is not built in: a
  section is checked only as 2 to 4 letters (or DX). The log's rules and
  its network messages are shackbox-modes' `crates/fdnet` (MIT, ShackBox's
  own code); the firmware's side (`src/app/fd_net.c`, `src/app/fd_ui.c`,
  `src/wifi/udp_bcast.c`) is ours, written from the library's header and
  TI's SimpleLink socket calls already used in `src/wifi/udp_peer.c`.

## PSKReporter spots (`src/app/pskrep.c`, `pskrep_run.c`, `src/wifi/udp_psk.c`)

- **Datagrams and PSKReporter's rules** are the library's (shackbox-modes
  3a8156b1c, `crates/pskreport`, MIT; the header
  `src/include/shackbox_pskreport.h` vendored unchanged; its own
  source there, docs/cloud/pskreporter.md: PSKReporter's public
  developer page, pskdev.html, and RFC 5101
  for IPFIX). The firmware's part (which decodes become spots, the
  4-character locator cut, the setting, the Wi-Fi sender) is ours,
  written from that header, the firmware's own decoders and TI's
  SimpleLink socket calls already used in `src/wifi/udp_peer.c`.
- **Test vectors:** the library's own known answer
  (`crates/pskreport/tests`), made-up calls (K1ABC, N0CALL) and grids.
- **Not read**: no other reporter's source (WSJT-X, fldigi, JTDX and
  other GPL programs).
- **Licence:** ours and the library's, MIT.

## Feld Hell transmit (`src/app/feld_tx.c`, `src/tests/test_feld_tx.c`)

- **The signal:** ShackBox's library's Feld Hell transmitter
  (`sbx_hell_tx_*`, shackbox-modes crates/hell, MIT; its own provenance
  there: ZL1BPU's description of Feld Hell). feld_tx.c only takes its
  24 kHz audio to 12 kHz (each pair of samples averaged: our own, the
  simplest two-tap filter, measured by the test: nothing 2 kHz or more
  from the tone above -79 dB) and to the transmit level.
- No program's source (fldigi and the other GPL programs included) was read.
- **Licence:** MIT, as ShackBox.

## DTMF send (`src/app/dtmf_tx.c`, `src/tests/test_dtmf_tx.c`)

- **The tones:** the 4 x 4 frequencies (rows 697, 770, 852, 941 Hz;
  columns 1209, 1336, 1477, 1633 Hz) and their keypad layout, from ITU-T
  Recommendation Q.23, "Technical features of push-button telephone sets"
  (public, free from itu.int). **Timing:** ITU-T Q.24, "Multifrequency
  push-button signal reception", tabulates the shortest tone and pause
  each administration's receivers accept; 40 ms each is the figure most
  of them give and the one dtmf_tx.c refuses to go under (check it
  against the document before using speeds that short). The page's
  speeds (100 to 500 ms) are the IC-705's own DTMF speed choices, well
  over it.
- **Levels:** our own design: each tone's FM deviation in proportion to
  its frequency (what a 6 dB an octave pre-emphasis does to equal tones,
  so a receiver's de-emphasis gives them back equal), the column tone a
  further 2 dB up (the usual "high group louder" twist, inside Q.24's
  limits), 3 kHz peak for the pair and 0.5 kHz for a CTCSS tone under it
  (common amateur FM practice, to be measured on the bench). The 256-point
  sine table was computed for this file.
- No program's source was read.
- **Licence:** MIT, as ShackBox.

## Voice memory SEND (`src/app/vmem_send.c`, `src/app/vmem.c`, `src/tests/test_vmem_send.c`)

- **The 8 to 12 kHz resampler:** our own: a 3/2 polyphase interpolator
  over a 60-tap Kaiser-windowed sinc (beta 6, cut-off 3700 Hz at 24 kHz),
  the textbook design (e.g. Smith, "The Scientist and Engineer's Guide to
  Digital Signal Processing", ch. 16; Kaiser's window as in Oppenheim and
  Schafer, "Discrete-Time Signal Processing", 7.6). The taps were computed
  for this file; tests/test_vmem_send.c measures them (flat to 0.2 dB from
  300 to 2700 Hz, images 60 dB down).
- **The level:** our own: the clip's loudest sample raised (at most 8x) or
  lowered to 26000 of 32767, so the SHARC's data level and ALC see the same
  peak whatever the clip; silence under 256 is refused.
- No program's source was read.
- **Licence:** MIT, as ShackBox.

## ARDOP transmit (`src/app/ardop_tx.c`, `src/tests/test_ardop_tx.c`, `src/include/shackbox_ardop.h`)

- **The signal and the session:** ShackBox's library's ARDOP ARQ
  (`sbx_ardop_*`, shackbox-modes crates/ardop, MIT; its own provenance
  there). `shackbox_ardop.h` is that library's header, copied unchanged as
  the others in src/include are. ardop_tx.c only keys each frame the
  session has ready on gen_tx; its limits (8 s a frame: the library's
  longest leader, 2 s, and its longest frame, about 4 s) are from the
  library's header and its frame tables.
- No program's source (ardopc, ardopcf and the other ARDOP programs
  included) was read for these files.
- **Licence:** MIT, as ShackBox.

## ARDOP on the radio (`src/app/ardop.c`, `ardop_id.c`, `ardop_ui.c`, `ardop_mem.c`, `src/tests/test_ardop.c`, `test_ardop_id.c`)

- **The session:** the library's (above); ardop.c drives its C API only.
  The frame and event names are the library header's.
- **The station ID:** 47 CFR 97.119(a) (identify at the end of each
  communication and at least every 10 minutes; CW is an accepted means) and
  97.119(b)(1) (CW at no more than 20 words a minute). The Morse code and
  its timing (dot 1, dash 3, gaps 1, 3 and 7 units; PARIS = 50 units) are
  ITU-R M.1677-1 (10/2009), sections 1 and 2. 20 wpm: 1.2 s / 20 = 60 ms a
  unit, 720 samples at 12 kHz. 1500 Hz is the middle of ARDOP's passband
  (the library's centre frequency). The 8-minute and 9.5-minute times are
  ours: margins inside the 10 minutes.
- **47 CFR 97.221** (automatically controlled digital stations): the
  reason LISTEN is off; this build never answers a call by itself.
- **Test fixtures:** the calls N0CALL and K1ABC (made up; N0CALL is the
  usual placeholder), "VE3ABC/P" and "0000000000" (lengths only).
- No program's source (ardopc, ardopcf, ARDOP_Win or others) was read;
  the ARDOP specification was not needed for these files.
- **Licence:** MIT, as ShackBox.

## Voice memories from the microphone (`src/app/vmem.c`, `src/tests/test_vmem.c`)

- **The source mark:** byte 7 of the library's voice-memory header
  (shackbox-modes crates/voicemem: "`7` 0", reserved; its CRC-32 runs over
  the header bytes as stored, so the mark is covered). `'M'` (0x4D) is
  ours. The CRC is zlib's CRC-32 (the test checks its own bitwise CRC
  against the standard check value: "123456789" gives 0xCBF43926).
- **47 CFR 97.113(e) and (f)** (retransmission of other stations' signals
  limited): why only microphone clips are sent.
- **The probe:** the DSP's 7C word (src/dsp/main.c probe_word(), slot 1:
  the transmit source), ours.
- **Licence:** MIT, as ShackBox.

## PC sound on the air (`src/app/usb_tx.c`, `src/tests/test_usb_tx.c`)

- **Limits:** ours (30 s a transmission as radio.c's cap; 600 ms of quiet
  under 300 of 32767, about -40 dBFS, as "the PC stopped"; 300 ms at full
  scale as "too loud"; 300 ms with no probe word). The SHARC's source 3
  as the PC's USB sound is [inferred] (src/drivers/radio.h), to be
  confirmed by the bench check.
- **Licence:** MIT, as ShackBox.

## SSB and AM's ALC, SSB's COMP (`src/drivers/alc_peak.c`, `src/dsp/tx.c`, docs/HF_TX_SSB.md)

- **Source:** va3bpf's Open705, develop commit bf75c78 ("TX: an ALC for
  SSB and AM, and COMP for SSB", va3bpf, 2026-12-17), brought in as that
  commit, its authorship kept. Thanks to va3bpf for the work and for the
  measurements behind it.
- **What is upstream's:** the table of measured RF per band at an IF of
  1024 and `alc_level` (now in `drivers/alc_peak.c`, unchanged), the 6F
  peak word and its design (a peak per band and RF POWER just into the
  radio's ALC, held by a look-ahead limiter), the COMP compressor and its
  6A word and meter, the FUNCTION second row, MULTI's COMP and the console's
  `tx comp`. The measurements [HW, va3bpf, 2026-12-18, dummy load] are
  upstream's and are quoted as such in docs/HF_TX_SSB.md.
- **What ShackBox changed:** one limiter (ShackBox's txlim.c, with
  upstream's peak as its ceiling); the peak from RF POWER under Max TX
  Power (`alc_peak`); COMP on the microphone only and OFF by default;
  instant replay's word moved from 6F to 69 so upstream's numbers win.
- **Licence:** MIT (Open705), as ShackBox.

## The antenna sweep (`src/app/sweep_tx.c`, `src/tests/test_sweep_tx.c`, docs/ANTENNA_SWEEP.md)

- **Our own**: the step plan, the steadiness test, the lowest SWR and the
  2:1 bandwidth, the stops and the limits. SWR from |G| is the textbook
  (1 + |G|) / (1 - |G|); |G| is the radio's own reading through stock's
  SWR calibration (tx_guard_gamma, as before). The band edges are
  tx_guard's plans, unchanged (Japan's as above).
- **The CW ID** after each sweep follows 47 CFR 97.119(a) (the call at
  the end of a communication, in CW or phone); the keying is ShackBox's
  library keyer (`sbx_cw_*`, MIT) through drivers/cw_key.c.
- **Not read**: no antenna analyser's source (NanoVNA's firmware and the
  other GPL/LGPL programs included); shackbox-modes' `antenna` crate
  (MIT, ShackBox's own) only as its header and docs, and not used.

## The antenna tuner (`src/app/tuner.c`, `tuner_ui.c`, `src/tests/test_tuner.c`, docs/TUNER_ATU10.md)

- **Our own**: the sequence, its limits, the page, the words and the icon.
- **Facts only**, no code or wording copied, read 2026-12-27: how much power
  the ATU-10 needs, how long it takes, what starts it and what its control
  jack does. From github.com/Dfinitski/ATU-10-10W-QRP-antenna-tuner (commit
  d675bcef, Unlicense: README, firmware 1.6, the board's Gerbers) and
  github.com/DL8UG/ATU-10_NG (commit f7da8d8a, Beerware: its manual,
  comparison and code).
- **Not read**: VK3PE's build document (its host could not be reached).

## The shared transmit path (`src/app/gen_tx.c`, `wspr_tx.c`, `psk_tx.c`, `rtty_tx.c`, `hell_tx.c`, `aprs_tx.c`, docs/TX_STATUS.md)

- **gen_tx.c:** our own. Its 12-to-48 kHz interpolator is a 48-tap
  windowed-sinc low-pass (Blackman window, cut-off 6 kHz, gain 4: the
  textbook design, e.g. Smith, "The Scientist and Engineer's Guide to
  Digital Signal Processing", ch. 16), split into four phases; the taps
  were computed for this file and are checked by tests/test_gen_tx.c
  (flat to 0.2 dB at 1 and 3 kHz, images over 70 dB down).
- **The signals:** WSPR's tones (`sbx_wspr_*`), FT8's (`sbx_ft8_tx_*`)
  and PSK31/63's audio (`sbx_psk_tx_*`) are ShackBox's library's
  (shackbox-modes, MIT; its own provenance there). wspr_tx.c's power
  levels are WSPR's legal dBm values (0, 3, 7 and 10 a decade), from the
  WSPR protocol's public description (K1JT, "WSPR 2.0 User's Guide");
  the even-minute start is the same description's.
- **FSK Hell (hell_tx.c):** the modulator is the library's (`sbx_fmhell_tx_*`,
  `src/include/shackbox_fmhell.h` copied from shackbox-modes, MIT). The
  pair (ink on the tone, blank 245 Hz above: 980 and 1225 Hz) is
  IZ8BLY's FSK-Hell as public descriptions of the mode give it (the
  library's header says the same), the HELL page's receive settings.
- **The APRS beacon (aprs_tx.c):** the AFSK modulator and the AX.25 UI
  frame are the library's (`sbx_aprs_*`, shackbox-modes, MIT). What
  aprs_tx.c chooses comes from public specifications only: Bell 202
  (1200/2200 Hz, 1200 Bd), AX.25 2.2 (callsign of 1-6 characters, SSID
  0-15), and the APRS Protocol Reference 1.0.1 (the "=" position report,
  the "/[" symbol from its symbol table, the WIDE1-1,WIDE2-1 path and
  the -7 handheld SSID as the usual conventions it describes). The 3 kHz
  peak deviation is the usual narrow-FM data level. No TNC or decoder
  source (Dire Wolf, multimon-ng and the other GPL programs included)
  was read.
- **FT4 (ft8_tx.c, branch tx3b):** the transmitter is the library's
  (`sbx_ft4_tx_*`, `src/include/shackbox_ft4.h` copied from
  shackbox-modes c3d72402, MIT). The 7.5 s cycle, the start about 0.5 s
  in and the 105 symbols of 48 ms are FT4's as its public description
  gives them (Franke, Somerville and Taylor, "The FT4 and FT8
  Communication Protocols", QEX July/August 2020). tests/test_ft8_tx.c's
  fixtures: made-up calls (K1ABC, N0CALL) and grids (FN42, FN31).
- **JT65 (ft8_rx.c, ft8_tx.c, ft8_view.c, branch tx3c):** the receiver
  and transmitter are the library's (`sbx_jt65_*`, `src/include/
  shackbox_jt65.h` copied from shackbox-modes c062563a, MIT). The UTC
  minute, the start 1 s in, the 126 symbols of 4096/11025 s and JT65's
  reports (-01..-30, R-NN, RRR, 73) are JT65's as its public description
  gives them (Taylor, "The JT65 Communications Protocol", QEX
  September/October 2005). Turning FT8's sequencer texts into JT65's
  (ft8_tx_jt65_text) is ours. TUNE's JT65 dials (1.838, 3.570, 7.076,
  10.138, 14.076, 18.102, 21.076, 24.917, 28.076, 50.310 MHz) are the
  usual ones written from memory, NOT checked against a published table.
  No WSJT-X source was read. Test fixtures: K1ABC, N0CALL.
- **JT9.BIN's dials and transmit (apps/weak/jt9_msg.c, jt9_tx.c):** the
  transmitter is the library's (`sbx_jt9_*`, MIT), 85 symbols of 0.576 s from
  second 1 of the UTC minute. The messages are JT65's 72-bit ones (Taylor,
  QEX September/October 2005, as above). 630 m's dial, 474.2 kHz USB: "JT9
  activity is typically on 474.2 kHz USB dial", its signals "typically between
  1000 and 1300 Hz up but this varies", John Langridge KB5NJD quoted in Steve
  McDonald VE7SL, "630m CW Activity", 28 May 2016,
  <https://www.amateurradio.com/630m-cw-activity/>. The other bands' (1.839,
  3.572, 7.078, 10.140, 14.078, 18.104, 21.078, 24.919, 28.078, 50.312 MHz):
  the JT9 column of "Conventional Dial Frequencies", OZ5EM's page
  <https://www.qsl.net/oz5em/amatorradio.html> (no source or date given
  there); <https://www.sigidwiki.com/wiki/JT9> agrees on 40, 20, 15 and 10 m
  and gives 3.578 MHz for 80 m. All read 2027-01-02. None is given for 60 m,
  so BAND has none. The key-up at 0.9 s and the decode from second 53 are
  ours. No WSJT-X source was read. Test fixtures: K1ABC, W1BAW, K2XYZ, K3XYZ,
  PJ4/K1ABC.
- **Olivia (olivia_rx.c, olivia_tx.c, olivia_ui.c, branch tx3c-olivia):**
  the receiver and transmitter are the library's (`sbx_olivia_*`,
  `src/include/shackbox_olivia.h` copied from shackbox-modes 8bb0840a,
  MIT). The modes offered (tones / bandwidth: 8/250, 8/500, 16/500,
  32/1000, 4/250, 16/1000) are the usual ones the header lists. What goes
  on air is the library's frequency output: our own constant-envelope
  waveform (one tone at a time, gliding), NOT the usual Olivia audio, and
  NOT checked against any other Olivia program. No fldigi or other GPL
  source was read. Test fixtures: K1ABC, N0CALL.
- **SSTV send (sstv_tx.c, branch tx3b):** the encoder is the library's
  (`sbx_sstv_tx_*`, `src/include/shackbox_sstv.h` copied from
  shackbox-modes c3d72402, MIT); its seconds a picture are the library's
  (`sbx_sstv_seconds`, checked by tests/test_sstv_tx.c). The firmware
  scales the page's 320 x 256 picture to the mode's by the nearest pixel
  (ours). tests/test_sstv_tx.c's picture is eight colour bars made by the
  test. No SSTV program's source (QSSTV, slowrx, MMSSTV and the others)
  was read.
- No program's source (WSJT-X, fldigi and the other GPL programs included)
  was read.
- **Licence:** MIT, as ShackBox.

## Packet link, BBS commands, automatic control (`src/app/pkt_*.c`, `src/app/bbs_cmd.c`, `src/drivers/tx_guard.c` `tx_guard_auto_*`, docs/BBS.md)

Written here from public specifications and rules only; no GPL, LGPL or
AGPL packet code (Dire Wolf, LinBPQ, JNOS, the Linux AX.25 stack and the
like) was read or copied.

- The link itself is shackbox-modes' (`sbx_ax25_*`, MIT). The host test's
  far station (`src/tests/test_pkt_link.c`) builds frames from the AX.25
  Link Access Protocol for Amateur Packet Radio, version 2.2 (TAPR/ARRL,
  1998): the address field (shifted ASCII, SSID byte, the extension bit),
  the U/S/I control fields (SABM, UA, DISC, DM, RR, I), bit stuffing, the
  0x7E flag and the FCS (CRC-16/X.25, ISO/IEC 13239 / ITU-T X.25, sent
  low byte first).
- The tones: Bell 202 (1200 Hz mark, 2200 Hz space, 1200 baud), NRZI as
  AX.25 2.2 section 3.
- Channel access (`pkt_csma.c`): p-persistence and slot time as the KISS
  TNC parameters PERSIST and SLOTTIME (Chepponis and Karn, "The KISS TNC",
  ARRL 6th Computer Networking Conference, 1987); TXDELAY likewise.
- Automatic control: 47 CFR 97.221(b) (automatically controlled digital
  station: the 6 m and shorter bands, and the listed HF segments), as
  amended 72 FR 3082 (2007) and 77 FR 5412 (2012); the RTTY/data segments
  of 97.305(c) (6 m 50.1-54.0, 2 m 144.1-148.0 MHz, 70 cm whole band);
  97.303(m) for 420-430 MHz (Line A); station identification 97.119(a),
  (b)(3). Read 2026-12-18 from the eCFR text as copied by Cornell's LII
  (law.cornell.edu/cfr/text/47/97.221, .305, .119). The keep-outs inside
  those segments (50.0-50.3, 144.0-144.3, 144.39 APRS, 145.8-146.0,
  432-433, 435-438 MHz) follow the ARRL band plans (arrl.org/band-plan),
  not the rule.
- The BBS's commands (L, R, S, K, B) follow the long-standing W0RLI/
  MBL-style single-letter mailbox convention, as described in public
  operating guides; the text and code are ShackBox's own.

## DV transmit settings, auto reply and memory send (`src/modes/dv_tx.c`, `src/app/dv_send.c`, `src/app/dv_send_ui.c`, `src/app/dv_tx_cmd.c`, tests `test_dv_tx`, `test_dv_tx_air`, `test_dv_send`)

- **Ranges in modes/dv_tx.h**, each from the mode's public document:
  - DMR: ETSI TS 102 361-1 (the colour code, 4 bits, 0..15) and
    TS 102 361-2 (24-bit IDs; 16776415 = 0xFFFCDF the last ordinary ID,
    the ones above it the standard's special and "all" IDs). The
    private-call/group-call choice is the full LC's FLCO, TS 102 361-2.
  - YSF: Yaesu's published C4FM System Fusion manuals (FT-70D, FTM-300D:
    DG-ID 00..99) and the 10-character destination of the frame's CSD1,
    as upstream's ysf_core.c already has it ("**********" = ALL).
  - P25: TIA-102.BAAA-A (the NAC, 12 bits; 0xF7E "receive any" and 0xF7F
    "repeat any" are receiver values, not for a transmitter) and
    TIA-102.AABF (talkgroup 16 bits, 0 "no one", 0xFFFF "everyone").
  - NXDN: NXDN Technical Specifications Part 1-A (RAN 6 bits, 0..63;
    group 16 bits, 65520..65535 reserved).
  - M17: the M17 protocol specification (m17-protocol-specification,
    spec.m17project.org): CAN 4 bits, 0..15; callsigns of 9 base-40
    characters A-Z 0-9 - / . ; ALL as the broadcast address.
- **The fixed values** (DMR TG 91 CC 1, YSF to ALL, P25 NAC 0x293 TG 1,
  NXDN RAN 1 group 1, M17 CAN 0 to ALL) are upstream Open705's, as its
  modes sent them before this branch.
- **The test fixtures**: N0CALL, K1ABC, K1XYZ, K1ABD..K1ABJ, K1AA0..5,
  K1AB0..2, K1ACC are made-up callsigns; DMR 3100 / 3125555, P25 0x123 /
  10100, NXDN 23 / 4321, YSF DG-ID 42, M17 CAN 9 are arbitrary values
  inside the ranges.
- **The auto reply** follows the IC-705's own Auto Reply as its manual
  describes it (Icom, IC-705 Advanced Manual, "Auto Reply": answers a
  call to MY with our call, a voice or a position); the timings (1.5 s
  after the call, 2 s key, 5 min per caller, 3 min idle OFF) and the
  rules are ours. The Part 97 reasoning (97.103, 97.105, 97.109, 97.119,
  97.201, 97.205, 97.213, 97.115) is from 47 CFR Part 97 as published
  (eCFR); docs/TX_STATUS.md has it.
- **The picture send**: JARL STD 6.0 (English edition), 6.1 and 7.1-7.4,
  as picfile.h already cites; nothing was built from it here.
- No program's source was read: not ircDDBGateway, MMDVMHost or its
  tools, DSD, OP25, SDRTrunk, codec2's GPL parts, or any other GPL/LGPL/
  AGPL program.
## Winlink (`src/app/wl_*.c`, `src/app/wlgw_*.c`, `src/wifi/tcp_stream.c`, docs/WINLINK.md)

- **The protocol** (B2F: proposals, LZHUF, the ;PQ:/;PR: challenge, the
  session's turns) and **the gateway list's reader and card file**
  (SBXWLGW1, distances, bearings, the catalog request's body) are the
  library's (shackbox-modes `crates/winlink`, `crates/wlgw`, MIT; its
  PROVENANCE: written from Winlink's public protocol notes, with Pat and
  wl2k-go, both MIT, as the reference for behaviour).
- **The web request** (`wl_http.c`): Winlink's GatewayStatus call with the
  fields Pat sends (MIT); **the user's own key**, never Pat's or any
  other program's.
- **The CMS telnet login** (`Callsign :`, `Password :` answered with
  `CMSTelnet`): Winlink's public telnet route, as Pat and wl2k-go use it.
- **The catalog reply reader** (`wl_cat.c`): ours, written without a
  sample (Winlink does not publish the reply's format); untested against
  a real reply.
- **The rest** (the card files and their head, the remote-task jobs, the
  TCP/TLS stream on SimpleLink, the ARDOP byte stream, the pages) is ours.
- No GPL, LGPL or AGPL source (LinBPQ, JNOS, the RMS programs) was read.
- **Fixtures**: N0CALL and K1ABC, made-up grids and positions, made-up
  gateways; no password or key anywhere.
- **Licence:** MIT, as ShackBox.
## The hotspot's network protocols (`src/app/hbp.c`, `m17net.c`, `ysfnet.c`, `dextra.c`, `sha256.c`; docs/HOTSPOT.md)

Written from published descriptions only. No GPL source was read
(MMDVMHost, DMRGateway, YSFGateway, YSFClients, DMR2YSF, ircDDBGateway,
Pi-Star, WPSD, HBlink and the like); no document's wording, code or tables
were copied: each header file restates the facts it uses in its own words
and cites the document letter.

- **DMR Homebrew Repeater Protocol** (`hbp.c`):
  - [H] "DMRplus IPSC Protocol for HB repeater (20150726)", DL5DI, G4KLX,
    DG1HT, 2015, as tabulated in OK-DMR's DMR-HAM-Protocols,
    `homebrew-2015.md` (github.com/OK-DMR/DMR-HAM-Protocols, read
    2026-12-18; the repository's licence was not stated on the page). Its
    MSTACK example (ID 00040178, challenge 0a7ed498) and RPTL example are
    used as test vectors.
  - [V] Vexillum DMR reference, https://vexdv.io/reference/dmr/ (KC1AWV,
    Vexillum Developers et al., "All rights reserved"; read 2026-12-18 for
    the facts of the protocol only).
  - The BrandMeister wiki's Homebrew pages could not be read (the site
    refuses automated reading); its use restriction (repeaters and hotspots
    with their own RF module) is quoted from search results only.
- **SHA-256** (`sha256.c`, for the Homebrew login): NIST FIPS 180-4
  (2015), sections 4.1.2, 4.2.2, 5.1.1, 5.3.3, 6.2; its constants are the
  standard's. Test vectors: FIPS 180-4's examples ("abc", the 448-bit
  message, a million "a"); the RPTK hash checked against Python's hashlib.
- **M17 reflector** (`m17net.c`): [V] Vexillum M17 reference,
  https://vexdv.io/reference/m17/ (read 2026-12-18): packets, sizes, the
  stream packet, its CRC parameters and the base-40 examples (N0CALL,
  W2FBI) used as test vectors. The LSF and Codec 2 payload are the M17
  specification's over-the-air ones, already in `modes/m17_core.c`.
  spec.m17project.org's "M17 over IP" page returned 404 on 2026-12-18.
- **YSF reflector** (`ysfnet.c`): [V] Vexillum YSF reference,
  https://vexdv.io/reference/ysf/ (read 2026-12-18): YSFP, YSFU, YSFD's
  tag and end flag at byte 34, the time-outs. The fields of YSFD between
  the tag and the end flag (three 10-byte callsigns) and the 120-byte frame
  after it are OUR READING (ysfnet.h says so), from the end flag's place
  and Yaesu's frame size ("Amateur Radio Digital Standards" rev 1.02: 480
  dibits); no published document describing them was found, and no GPL
  source was read for them. To check on a live reflector.
- **D-STAR DSVT voice packets** (`dextra.c`, the relay): [K] Kristoff
  Bonne ON1ARF, "Format of files and UDP-streams used on D-STAR" (2011),
  https://www.qsl.net/kb9mwr/projects/dv/dstar/formats%20of%20files%20and%20UDP-streams%20used%20on%20D-STAR.pdf
  (read in full 2026-12-18): every byte of the 56-byte header packet and
  the 27-byte voice packet. DExtra's link packets were already from [V]
  (2026-12-15).
- **P25 reflectors' voice** (`hs_refl.c`, `hs_net.c`; the records are read
  in `crates/hsnet/src/p25.rs`): the records' lengths and voice places from
  a published patent application and a TAPR conference paper, in
  docs/PROVENANCE.md. The 11 <-> 18 byte IMBE step (the error correction off
  and on) is our own vocoder's code.
- **Not built, no published document found:** NXDN reflectors' voice
  places (Vexillum's page calls them opaque), what some bytes of a P25
  reflector's packets mean (so sending is closed), D-STAR DPlus and DCS,
  YSF's FCS.
- **Network Terminal mode** (`src/app/nt*.c`, `drivers/ptt_route.h`;
  docs/NET_TERMINAL.md, 2026-12-19): our own code. It sends with the
  packet builders and framers above (same sources: the BrandMeister
  Homebrew document, the M17 specification, the YSF and DExtra public
  descriptions) and encodes with the radio's own vocoders
  (`src/vocoder`, `src/modes/c2enc.c`, whose provenance is above). The
  48 -> 8 kHz low-pass is a textbook Hamming-window FIR, its taps worked
  out here. The fake servers in `tests/test_nt_net.c` are written from
  the same documents. No GPL source (MMDVMHost, DMRGateway, YSFGateway,
  ircDDBGateway, Pi-Star, WPSD and the like) was read.
- **Reflector host list** (`src/app/refl_list.c`, REFLECT.CSV;
  docs/HOTSPOT.md, 2026-12-23): our own format and code. No host list or
  host file of any project was read or copied (Pi-Star, WPSD, MMDVMHost,
  DMRGateway, YSFGateway, ircDDBGateway: neither their source nor their
  host files). The three example lines in docs/HOTSPOT.md (XRF757,
  M17-M17, REFLECTOR on openquad.net) are reflectors linked to on
  the radio on 2026-12-23; nothing else is shipped. The test's names and
  hosts are made up (`example.net`, the 192.0.2.0/24 documentation
  addresses).

## The hotspot's map places and online lookups (`src/app/hs_pos.c`, `hs_lookup.c`, `hs_card.c`, `hs_set.c`; docs/HOTSPOT.md)

- **DMR GPS Info LC** (FLCO 8: 4 reserved bits, position error 3,
  longitude 25 bits at 360/2^25 degrees, latitude 24 bits at 180/2^24,
  both two's complement): ETSI TS 102 361-2, 7.2.16 (a free ETSI
  standard). Written from that layout; the test builds its own LCs and one
  by hand (+45, -90).
- **aprs.fi**: aprs.fi/page/api, read 2026-12-18: `api.aprs.fi/api/get`
  with `name`, `what=loc`, `apikey`, `format=json`; `lat`/`lng` strings;
  HTTPS only; terms (the user's own key, a User-Agent with the program's
  name, data only when a user needs it, caching encouraged, credit
  aprs.fi).
- **HamQTH**: hamqth.com/developers.php, read 2026-12-18: `xml.php?u=&p=`
  gives `<session_id>` (an hour); `xml.php?id=&callsign=&prg=` gives
  `<latitude>`, `<longitude>`, `<grid>`; errors in `<error>`.
- **QRZ XML data service**: its spec page (qrz.com/XML/current_spec.html)
  refused our automated fetch (HTTP 403). The request and element names
  (`username`/`password`/`agent`, `<Key>`, `s=`/`callsign=`, `<lat>`,
  `<lon>`, `<Error>Session Timeout`) are as widely documented; to be
  checked against the spec before the lookup is ever enabled.
- **RadioID.net**: its API page refused automated reading (a browser
  check). `/api/dmr/user/?id=` and the `count`/`results`/`callsign`/`fname`
  fields are as widely used; to be checked.
- None of these is reached by the firmware: every lookup needs HTTPS and
  this radio has no TLS (hs_lookup.h). The tests use canned answers.
## The hotspot's RF relay and network -> RF (`src/app/hs_relay.c`, `hs_air.c`, `src/modes/dv_feed.c`, the tap in `dv_call.c`; docs/HOTSPOT_FULL.md)

Our own design, written 2026-12-21 for ShackBox, from the facts already
restated in our headers for the network protocols (section above) and the
air interfaces (the modes' own sections): which IDs each header carries
(D-STAR MY1/MY2/RPT1/RPT2/UR: JARL's D-STAR specification; DMR source,
destination and FLCO group or unit: ETSI TS 102 361-1/-2; YSF source and
destination calls: Yaesu's published System Fusion description; M17 LSF
source and destination: the M17 Project's specification; Homebrew's DMRD
and the DExtra / YSF / M17 reflector packets: the documents cited above).
No MMDVMHost, DMRGateway, YSFGateway, DMR2YSF, Pi-Star, WPSD,
ircDDBGateway, OP25, DSD or codec2 source was read; the half-duplex floor,
the relay's decisions, the hand-off of frames between the tasks and the
transmit path through tx_guard are ours.

## The Morse trainer (`src/app/morse_*.c`, docs/MORSE.md)

- **What it is:** a thin screen over shackbox-modes' Morse trainer
  (`crates/morse_trainer`, `crates/cw` paddle, key decoder and side tone,
  `include/shackbox_morse.h`), which has the practice text, the Koch
  lessons, the echo scoring, the game and the settings file. The firmware
  adds the page, the sound line, the paddle hand-off and the card files.
- **The Koch method:** the idea (start at full character speed with two
  characters and add one at a time once you copy about 90 %) is Ludwig
  Koch's, published in "Arbeitspsychologische Untersuchung der Taetigkeit
  bei der Aufnahme von Morsezeichen, zugleich ein neues Ausbildungsverfahren
  fuer Funker", Zeitschrift fuer angewandte Psychologie 51 (1936). The
  lesson ORDER is ShackBox's own, chosen in shackbox-modes (its
  docs/PROVENANCE.md, `crates/morse_trainer/src/chars.rs`); no club's or
  other trainer's order was copied. `src/tests/test_morse.c` checks the
  method's rules on it (two to start, one new character a lesson, none
  twice, every letter and digit by the last lesson), not a list.
- **What a trainer offers:** the feature list only, from public user
  manuals and feature lists of stand-alone trainers, in our own words; no
  firmware source (GPL or other), menu wording, tables or word lists read
  or copied. The test's Morse code table is the international standard
  (ITU-R M.1677-1).
- **Licence:** MIT, as ShackBox.

## Open705's FPGA bitstreams (`\IC-705\FPGATEST.BIN`, `\IC-705\FPGA\VA3BPF.BIN`)

### `\IC-705\FPGATEST.BIN` since online update 8: ShackBox's "fixed5" build

fixed4 (below) with one more of ShackBox's own changes, on branch
`fpga-fixed5`: `rtl/ddc_mix.sv`, the receive mixer rounds its products
instead of cutting them off, so no steady tone is left at the tuned
frequency (#229). The transmit files are fixed4's.

- **Built** with Quartus Prime Lite 25.1std.0, the same settings; 334,962
  bytes, SHA-256
  `30cca942ffe9130e79aa16b7bde6c0697637442d9c1a2e61fe381c67b72e20ec`.
- **Checked:** in simulation; receive on the radio (2026-12-31): the tone gone
  on six bands from 160 to 6 m. Its transmit has not been measured yet.
- **Licence:** as fixed2's.

### `\IC-705\FPGATEST.BIN` in online update 7: ShackBox's "fixed4" build

fixed2 (below) with two more of ShackBox's own changes, on branch
`fpga-fixed4`: `rtl/fp_freq.sv`, spikes on the sub-CPU's frequency lines no
longer detune the receiver (#162), and `rtl/tx.sv`, dither from a 31-bit
shift register added before the cut to the DAC's 12 bits (#218).

- **Built** with Quartus Prime Lite 25.1std.0, the same settings; 334,140
  bytes, SHA-256
  `900e892532ba74b9a223672c534ee7c32782f4cba76d257f147eac1f37d26659`.
- **Checked:** in simulation; on the radio (2026-12-30, attenuator and tinySA)
  a tone down to 66 dB under full on 20 m, 54 dB under on seven more bands at
  1 %, and at 10, 50 and 100 % on 20 m and 2 m.
- **Licence:** as fixed2's.

### `\IC-705\FPGATEST.BIN` up to v1.0.0-rc.3.1: ShackBox's "fixed2" build

The FPGA the radio loads, by default (SET > Function > FPGA;
`src/app/fpga_choice.h`). The firmware only ever loads this file.

- **Source:** VA3BPF's Open705 FPGA design (`fpga/rtl/*.sv`), with
  ShackBox's changes, on branch `fpga-fixed2` of the ShackBox repository.
  ShackBox changed three files. `rtl/sport_in.sv` pairs each transmit I
  sample with the same frame's Q (VA3BPF's design paired it with the
  previous Q, which left the opposite sideband only 14 to 34 dB down).
  `rtl/tx.sv` ticks its CIC interpolators from its own frame counter and
  re-phases and clears them only while unkeyed; `rtl/cic_interp.sv`
  gained the clear input for that (firmware/docs/fpga/FIXED2_VS_ORIGINAL.md).
- **Checked:** in simulation (Verilator and cocotb), the opposite sideband
  of a 3 kHz USB tone is -110.1 dB (-14.0 dB before the change). This was
  checked in simulation; the bench measurement is pending. On the radio
  (2026-12-20, dummy load, 1 %) its transmit level matched VA3BPF's on
  every band.
- **Built** with Quartus Prime Lite 25.1std.0 (Build 1129), Open705's
  `build.py` settings; 333,579 bytes, SHA-256
  `32ef302512a9a48f152bff6956151a8b2de36223ab05cf54f911d240a879a13a`.
- **Licence:** MIT, "Copyright (c) 2026 The Open705 authors" (the design)
  and "The ShackBox authors" (the changes). Its only vendor block is
  Quartus's `altpll` primitive for the hard PLL (see docs/LICENSES.md,
  "Open questions" 7).
- **Transmit:** refused on it until allowed on the radio at every start
  (SET > Function > TX on Test FPGA).

### `\IC-705\FPGA\VA3BPF.BIN`: VA3BPF's original, a spare

A spare on the card for comparison testing. The firmware never loads it
from `FPGA\`: to test it, the user copies it over `FPGATEST.BIN` and
restarts. ShackBox does not build it: it ships VA3BPF's released file
unchanged.

- **Source:** va3bpf's [Open705](https://github.com/va3bpf/Open705), the
  `FPGATEST.BIN` asset of release
  [v0.3.0](https://github.com/va3bpf/Open705/releases/tag/v0.3.0), whose
  notes say it was built from commit `5c13e93`
  (`5c13e93a5a12364da26585fa19af63378f64fa8b`) with `fpga/build.py trx`
  (Quartus Prime Lite 25.1std, Cyclone 10 LP 10CL025). Releases 0.4.0,
  0.5.0 and 0.6.0 carry the same file ("same as 0.3.0").
- **Checked by SHA-256** against those releases' `SHA256SUMS.txt`:
  `64aeef0a5acb592c26932a5cd38c5859d08ac113ad4afdc9a50e7f5200005f65`,
  332,684 bytes.
- **Licence:** MIT, "Copyright (c) 2026 The Open705 authors" (Open705's
  `LICENSE` at that commit). The design is `fpga/rtl/*.sv`; its only
  vendor block is Quartus's `altpll` primitive for the hard PLL (see
  docs/LICENSES.md, "Open questions" 7).
- **Transmit:** refused on it until allowed on the radio at every start
  (SET > Function > TX on Test FPGA): its harmonics and spurs are not
  bench-checked yet.

## FM's tone squelch on the SHARC (`src/dsp/tonesq.c`, `src/tests/test_tone_dsp.c`)

CTCSS and DCS encode and decode, and the 1750 Hz tone burst, in our DSP
program (the 5C word).

- **Source:** a C port of ShackBox's own library crate `crates/tonesq`
  (MIT, ours; its sources are the rows for it in the top-level
  `docs/PROVENANCE.md`): the same front end, CTCSS detector, DCS
  detector, Golay (23,12) code (generator 0xC75, 12 data bits with the
  100 marker, 11 check bits, bit 0 sent first) and generators, with the
  crate's thresholds. The 50 tones are the crate's list.
- **Test data:** twenty Normal / Inverse DCS code pairs (023 / 047,
  025 / 244 ... 662 / 466) from the WAVECOM decoder's DCS help page
  (https://cartoonman.github.io/WAVECOM/wavecomhtm/dcsselcal.htm, read
  2026-12-23), facts used as the reference our construction must meet
  (each pair the same 23-bit stream, turned); no table of codewords was
  copied. DCS deviation 500 to 800 Hz: qsl.net/kb8qeu "DCS (Digital
  Coded Squelch)" (read 2026-12-23); the CTCSS level of 10 to 20 % of
  the system's deviation: Wikipedia, "Continuous Tone-Coded Squelch
  System" (read 2026-12-23). The 600 Hz (FM) and 350 Hz (FM-N) defaults
  and the burst's 70 % are our own choices inside those.
- **Not checked against:** TIA-603 (paywalled), any other radio. DCS's
  sense on the air (a 1 bit as the higher frequency) is the crate's
  choice, to be checked against another radio on the bench.
- No program's source was read. **Licence:** MIT, as ShackBox.
