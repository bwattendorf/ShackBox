# Digital voice, network and weather research (cloud/dv-research)

Research only: no code. Written 2026-12-20 by a cloud session for the
Ideas items "More digital voice modes", "Built-in hotspot", "Network
Terminal mode for every DV mode", "More modes, in the roadmap order"
(item 9, MSK144) and "Full-screen APRS map, weather and propagation pages"
(weather outside the US). All sources were read on **2026-12-20**. No
source code of codec2/FreeDV, MMDVM or its tools, Pi-Star/WPSD, OP25,
SDRTrunk, DSD, trunk-recorder, WSJT-X, JS8Call, ircDDBGateway, hamlib, xlxd,
osmo-tetra or any other GPL/LGPL/AGPL project was opened. GitHub README
pages were read as documentation only (CLAUDE.md's rule for GPL protocol
documents), and only where noted. Anything marked **guess** or **from
memory** was not confirmed in a document.

What the repo already has (from firmware/docs/HOTSPOT.md and
firmware/docs/PROVENANCE.md on master, read, not changed): network
receive/transmit for DMR Homebrew, YSF, M17 and D-STAR DExtra, built from
Vexillum's reference pages (vexdv.io), the DMRplus Homebrew document and
ON1ARF's D-STAR UDP-stream document. Listed there as "no published
document found": P25 and NXDN voice payloads, DPlus, DCS, FCS. This report
re-checks those and the other questions.

---

## (a) FreeDV 700D / 700E / 1600 and their Codec 2 modes

### Sources

| Document | Licence / terms | Notes |
|---|---|---|
| D. Rowe, "Codec 2 Algorithm Description", revision 01e1b6b, 16 Dec 2026, `doc/codec2.pdf` in github.com/drowe67/codec2 (raw.githubusercontent.com/drowe67/codec2/main/doc/codec2.pdf) | **CC BY 4.0** (stated on page 1; "The Codec 2 source code is licensed separately, under the LGPL 2.1") | Read in full (text extracted). |
| github.com/drowe67/codec2 README | Repository LGPL 2.1; the README says doc/codec2.pdf is CC BY 4.0 | README only. |
| github.com/drowe67/codec2/blob/main/README_ofdm.md | No licence stated on the page (it sits in the LGPL repo) | README only. |
| "FreeDV Specification", freedv.org/freedv-specification/ | No licence stated ("Proudly powered by WordPress"); undated | Read. |
| github.com/drowe67/radae README (RADE) | Code **BSD-2-Clause** (stated); model weights' licence not stated | README only. |

### What they contain

- **codec2.pdf** describes the sinusoidal model, pitch estimator (NLP),
  voicing, phase synthesis, LPC/LSP modes and the 700C "newamp1" mode
  (rate-K resampling, K = 20, two-stage 9+9-bit VQ with mbest search, post
  filter) at the level of equations and block diagrams, plus the bit
  allocation of 3200 and 700C and a summary table of all modes (3200, 2400,
  1600, 1400, 1300, 1200, 700C). It says itself that, "combined with the C
  source code", it is meant to let the reader understand the codec, and it
  points to the source for the details: "The quantisation and bit packing
  source code for each Codec 2 mode can be found in codec2.c", the
  `codebook` directory holds the quantiser tables, and some steps ("see the
  C source code in sine.c for details") are not described. The **trained
  VQ tables** for 700C (2 x 512 entries x 20 values) and the LSP
  quantiser tables for 1300 exist only in the LGPL source.
- It also states: "Developers of third party implementations of Codec 2,
  including AI assisted implementations, are responsible for the licensing
  and legal status of their own work", and that no compatibility claims are
  reviewed or endorsed.
- The codec2 README says release **1.3.0 was the last with the FreeDV
  voice modes** (1600, 700C, 700D, 700E, 2020); codec2 2.0.0 keeps the
  speech codec, the OFDM data modem and the data API. README_ofdm.md says
  "The FreeDV 700D voice mode is not part of this version of codec2."
- **README_ofdm.md** gives no modem numbers (carriers, symbol rate, cyclic
  prefix, pilots, unique word, LDPC code, interleaver): it points to
  `ofdm.c`, `ofdm_mode.c`, Octave scripts and a spreadsheet
  `doc/modem_codec_frame_design.ods` (not opened; licence unstated).
  A search-result snippet (not opened) of another README describes 700D
  as 17 carriers, 1400 bit/s raw, rate-1/2 LDPC (224,112), 2 ms cyclic
  prefix, and 700E as 21 carriers with LDPC (112,56): **unconfirmed**.
  The LDPC parity-check matrices (e.g. "HRA_112_112") are, as far as any
  page says, defined only in C/Octave source files.
- **freedv.org's "FreeDV Specification"** describes the original 1450 bit/s
  FDMDV waveform (15 carriers: 14 DQPSK + 1 DBPSK pilot, 50 baud, 75 Hz
  spacing, 55-bit 40 ms codec frame, 1-bit text channel with a varicode
  table, no FEC). It does not mention FreeDV 1600, gives no Codec 2
  bitstream, and refers to the source for "further explanation". FreeDV
  1600 is (from memory, **unconfirmed**) Codec 2 1300 + a 16-carrier FDMDV
  with a small FEC on the most important bits: not described in any
  document found.
- **RADE** (FreeDV's newer neural "Radio Autoencoder" mode): BSD-2 code
  (MIT-compatible, so even the code may be read and ported with its
  notice) and a paper (Rowe & Valin, arXiv:2505.06671, 2025, not read).
  It runs a neural encoder/decoder plus the FARGAN vocoder; the README
  says pre-trained models run on "a standard laptop CPU" and gives no
  figures. Whether it fits the IC-705's ARM/SHARC is a **guess: unlikely
  without a large porting and optimisation effort**.

### Verdict

**Usable by an MIT project from documents alone: no**, because the only
cleanly licensed document (codec2.pdf, CC BY 4.0) gives the algorithms but
not the trained quantiser tables or the bit packing, and no public document
gives the 700D/700E OFDM framing, LDPC matrices, interleaver or 1600's
FDMDV/FEC layout; every page found points to LGPL C/Octave source for
those. A bit-exact FreeDV 700D/E/1600 cannot be written without reading
LGPL code or obtaining the tables under another licence. Possible ways
forward (for Bruce, not researched further): ask David Rowe whether the
700C VQ tables, the 700D/E LDPC matrices and the frame layout could be
published as data under CC BY (as codec2.pdf is); or look at RADE (BSD-2),
if the ARM can run it. Note: ShackBox's existing Codec 2 3200 encoder for
M17 (`c2enc.c`, cleared by Bruce 2026-12-20) does not help with 700C,
which uses a different quantiser.

---

## (b) Network protocols: P25, NXDN, DPlus, DCS, XLX, FCS

### Sources

| Document | Licence / terms | Notes |
|---|---|---|
| Vexillum protocol reference index, vexdv.io/reference/ | "(c) 2026 KC1AWV, Vexillum Developers, et al. All rights reserved"; facts only | Pages exist for DMR, DExtra, M17, NXDN, P25, VAFM, YSF. **None** for DPlus, DCS, XLX, FCS, IPSC. |
| vexdv.io/reference/p25/ | as above | Read. |
| vexdv.io/reference/nxdn/ | as above | Read. |
| TIA-102.BAHA (June 2006), "Project 25 Fixed Station Interface Messages and Procedures", copy at qsl.net/k/kb9mwr/projects/dv/apco25/TIA-102.BAHA-2006.pdf | "(c) TIA, All rights reserved"; the copy carries a licensed-download watermark: an unofficial mirror of a paid standard. Only the cover, notices and table of contents were looked at | See below. |
| NXDN Forum, nxdn-forum.com/instructions | Standards "available for download via the Download tab" (members/guest login); terms not shown on the page | Download page not opened. |
| W6KD, "Reflections on Reflectors" rev 1.02, 15 June 2016, qsl.net/kb9mwr/.../Reflections on Reflectors 1.02.pdf | No licence stated | Read: user-level only. |
| DJ0ABR, "DCS D-Star Reflectors", qsl.net/k/kb9mwr/projects/dv/dstar/dcs-reflectors.html (undated) | No licence stated | Read: user-level only. |
| github.com/LX3JL/xlxd README | Repository **GPL-3.0**; README read as a document only | See below. |

### Findings

- **P25 reflector (UDP 41000).** Vexillum documents the link layer: poll
  `0xF0` + 10-byte callsign (11 bytes, echoed), disconnect `0xF1`,
  everything else (1 to 200 bytes) is voice/data forwarded opaquely; byte 0
  `0x80` ends a stream; the source ID is read as a u24 at bytes 1..3 of the
  "LDU1 0x66 record"; 120 s session timeout, 3 s stream idle. It says its
  reflector is "not an implementation of the P25 specification" and does
  not describe the voice records. **TIA-102.BAHA** section 8.4 ("DFSI Voice
  Conveyance Service", "Voice Conveyance RTP Payload, Block PTs", "Format
  for CAI Frames 1, 2, 10 and 11", "CAI Voice Header") defines how P25 IMBE
  voice frames and link control are carried between a fixed station and a
  host. **Guess, not confirmed**: the amateur P25 network's records
  (0x62..0x73) follow BAHA's CAI-frame blocks; the only place that would
  confirm it is GPL code (not read). BAHA itself is TIA copyright, sold by
  TIA; the free copy found is not an authorised source.
- **NXDN reflector (UDP 41400).** Vexillum documents NXDNP/NXDNU (17
  bytes: tag, 10-byte callsign, u16 talk group), NXDND (43 bytes: tag,
  u16 source, u16 destination, flags byte with 0x01 group and 0x08 end, then
  the frame), 120 s / 3 s timeouts. The 34 bytes after the IDs are "opaque";
  Vexillum does not implement "ICV/RAN handling, or frame structure".
  **Guess**: they are one over-the-air NXDN frame (LICH, SACCH, voice/FACCH)
  as defined in the NXDN Forum's TS 1-A Common Air Interface; the NXDN
  Forum publishes its standards for download after a login whose terms were
  not seen. If those terms allow implementation, the payload could be
  derived from TS 1-A plus a live capture.
- **D-STAR DPlus (REF, UDP 20001).** No byte-level description found. The
  xlxd README names opcodes "Connect (0x05)", "Keepalive (0x03)" and a
  "Login ACK (OKRW)", keepalive 5 s, timeout 30 s; nothing more. REF
  reflectors need the user's call registered (dstargateway.org, from search
  results only). The voice packets are probably DSVT as in ON1ARF's
  document (already used for DExtra) inside a small DPlus header:
  **guess**.
- **DCS (UDP 30051).** No byte-level description. Facts found: no separate
  header packet, every voice packet carries the full routing header
  (DJ0ABR); the xlxd README gives "Connect Packet 519 bytes", "Connect ACK
  (14 bytes)", keepalive 5 s, timeout 30 s. Not enough to build from.
- **XLX.** A user-side XLX connection needs no XLX protocol: XLX reflectors
  accept DExtra (UDP 30001), DPlus and DCS, and ShackBox already has
  DExtra, so **XLX rooms are reachable today over DExtra**. XLX
  *interlink* (reflector-to-reflector, UDP 10002) has a field diagram in
  the GPL repo's README (53-byte "Revision 3" frame) but is not needed for
  a client.
- **FCS (YSF rooms).** Nothing published found, by this session or the
  hotspot work. BrandMeister's "YSF Direct" wiki mentions YSFL/YSFK/YSFO
  login messages (search snippet only; the wiki refuses automated reading).

### Verdict

- **P25 network: unclear**, because the link layer is published (Vexillum,
  facts only) but the voice records are not; TIA-102.BAHA probably defines
  them but is a paid, all-rights-reserved standard (buying it would let us
  implement from it; reading the unauthorised mirror is not a clean
  source), and that the amateur network uses BAHA's layout is unconfirmed.
- **NXDN network: unclear**, because the link layer is published and the
  payload is probably the air-interface frame of NXDN TS 1-A, whose
  download terms were not seen.
- **DPlus: no**, because no packet-level document exists outside GPL code.
- **DCS: no**, for the same reason.
- **XLX: yes for users** (over DExtra, already built); interlink not needed.
- **FCS: no**, nothing published.

---

## (c) Amateur TETRA DMO

### Sources

| Document | Licence / terms | Notes |
|---|---|---|
| ETSI EN 300 396-2 V1.4.1 (2011-12), "TETRA; Technical requirements for Direct Mode Operation (DMO); Part 2: Radio aspects", etsi.org/deliver/etsi_en/300300_300399/30039602/01.04.01_60/en_30039602v010401p.pdf | Free download from ETSI, no registration (etsi.org/standards/get-standards). Copyright Notification: "No part may be reproduced except as authorized by written permission ... (c) ETSI 2011. All rights reserved." Implementing from it is the normal use; IPR declarations are in ETSI's IPR database (not checked) | Read the radio parameters. A search listing marks 2011 as possibly superseded: check ETSI for a newer version. |
| ETSI EN 300 395-2 (TETRA speech codec, ACELP), V1.3.1 (2005), etsi.org/deliver/etsi_en/300300_300399/30039502/01.03.01_60/ | Same ETSI terms; the C reference code is a separate archive (en_30039502v010301p0.zip, per the Osmocom wiki); **its licence was not seen** | Not opened. |
| hamtetra.com (Germany/Netherlands pages), pi4tta.nl "Getting Started Motorola Tetra ... DMO mode" v0.83, pe2kmv.nl, RepeaterBook DE TETRA list | Web pages, no licence relevant | From search results only. |

### Findings

- **Amateur activity exists, regional, mostly Germany and the
  Netherlands.** RepeaterBook lists 39 German TETRA entries on 70 cm
  (430-439 MHz); hamtetra.com proposes German TMO site frequencies (Feb
  2026) and lists Dutch DMO repeaters (Arnhem, Nijmegen, Putten, south
  Limburg) with a shared network code 204/7373; a Dutch group (PI4TTA)
  publishes a DMO getting-started guide. No UK or US activity found. Much
  of it is TMO (hotspots and small networks) as well as DMO. All from
  search results: **not counted or verified**.
- **Air interface (EN 300 396-2):** carrier separation **25 kHz**,
  pi/4-DQPSK, root-raised-cosine roll-off 0.35, modulation rate 36 kbit/s
  (18 ksymbol/s), 255-symbol timeslots; traffic channels TCH/7.2, 4.8, 2.4.
- **Voice:** ACELP per EN 300 395-2; ETSI ships C reference code whose
  licence must be checked before any use (Ideas list already says so).
- **IQ path requirement (noted only, no firmware study):** the occupied
  bandwidth is about 18 k x 1.35 = **24.3 kHz**, so receive needs a complex
  IQ stream at least ~25 kHz wide, i.e. about 36-48 kS/s complex with
  margin for tuning error, from the FPGA/SHARC to whatever runs the
  demodulator. Narrow-band FM/DV paths (12.5 kHz class) are not enough.

### Verdict

**Air interface: yes**, because EN 300 396 (and EN 300 392 for TMO) are
free ETSI downloads describing the facts needed, with the usual
"no reproduction" copyright (rebuild tables from the text, cite in
PROVENANCE). **Voice: unclear**, because the ACELP reference code's licence
was not seen and EN 300 395-2 alone may not be enough for bit-exact speech
(guess). **Worth it: doubtful** for most users: activity is local to a few
European countries.

---

## (d) MSK144 LDPC(128,90) tables

### Sources

| Document | Licence / terms | Notes |
|---|---|---|
| S. Franke K9AN, J. Taylor K1JT, "The MSK144 Protocol for Meteor-Scatter Communication", QEX July/August 2017, wsjt.sourceforge.io/MSK144_Protocol_QEX.pdf | ARRL QEX article (copyright ARRL / authors; no reuse licence on the copy) | Read. |
| A. Talbot G4JNT, "The Coding Process for the FST4, FST4W, FT8, FT4 and MSK144 Modes used in WSJT-X", Dec 2021, g4jnt.com/WSJT-X_LdpcModesCodingProcess.pdf | No licence stated | Read. Written from study of the WSJT-X (GPL) source. |
| docs.rs/crate/mfsk-core/0.8.0 (Rust, MSK144 with LDPC(128,90)) | **GPL-3.0-or-later**, "a Rust re-implementation of WSJT-X" | Crate page only: **do not use**. |

### Findings

- The QEX 2017 paper describes the **original (128,80)** code (72-bit
  message + 8-bit CRC; 48 x 128 parity-check matrix, column weight 3, row
  weight 8) and says "concise definitions of the two matrices, can be found
  in the open source code for WSJT-X". It does not print them, and it
  predates the 77-bit messages.
- The current MSK144 uses **(128,90)**: 77-bit message + CRC-13 (G4JNT:
  polynomial 0x15D7, computed over the message padded to 96 bits). G4JNT
  names the generator file `ldpc_128_90_generator.f90` and does not print
  it. His document was itself written by reading GPL source.
- No non-GPL document or MIT/BSD implementation printing the (128,90)
  generator or parity-check matrix was found. (ShackBox's FT8 tables came
  via kgoba/ft8_lib, MIT; there is no MSK144 equivalent found.)

### Verdict

**No**, because the (128,90) matrices are published only in WSJT-X's GPL
source (and GPL derivatives); the QEX paper covers only the old (128,80)
code and also defers the matrices to the source. Options for Bruce: ask
K1JT/K9AN for permission to use the matrices as data (the matrix is a
fact-like table, but CLAUDE.md's rule forbids taking it from GPL code), or
wait for an MIT source like ft8_lib.

---

## (e) Open weather APIs outside the US

Requirement from the Ideas item: a hobby device fetches forecasts/alerts
for its GPS position over HTTPS, User-Agent "ShackBox", no call sign or
e-mail, at most hourly in the background (OFF by default), with the
source's attribution shown.

| Source (coverage) | Terms read 2026-12-20 | Key / contact | Limits | Attribution | Fits "ShackBox" UA, no contact? |
|---|---|---|---|---|---|
| **Open-Meteo** (worldwide forecasts; **no alerts**) open-meteo.com/en/terms, /en/licence, /en/pricing | Free tier for **non-commercial** use only; examples allowed: private/non-profit apps "that do not have subscriptions or advertising", personal home automation. "Commercial products" need a subscription. Data CC BY 4.0. Undated (footer 2022-2026) | No key, no contact, no UA rule stated | 600/min, 5,000/h, 10,000/day, 300,000/month, per IP | "Weather data by Open-Meteo.com" with a link next to the data; CC BY 4.0 credit | **Yes**, as long as ShackBox stays free and ad-free. A device people *buy* with ShackBox on it could count as a "commercial product": ask info@open-meteo.com if that ever happens. |
| **MET Norway Locationforecast 2.0** (worldwide forecasts, "any location on earth"); **MetAlerts 2.0** (Norwegian warnings, CAP/RSS/GeoJSON) api.met.no/doc/TermsOfService (rev. 2026-11-05) | Free; data CC BY 4.0; must not look like Yr/NRK/MET | UA must identify the app (and ideally version); "should" include a company e-mail or website; without contact info they may block without warning; fake/random UAs = permanent ban | < 20 req/s per application; obey `Expires`, use `If-Modified-Since`; lat/lon at most 4 decimals (5+ gives 403); no bursts on the hour; gzip and redirects required; HTTPS only | CC BY 4.0: credit MET Norway, link to the licence | **Partly**: "ShackBox/0.x" identifies the app, but they want a contact. A project URL (github.com/bwattendorf/ShackBox) is not personal data and would satisfy "website": Bruce to decide. |
| **Environment and Climate Change Canada** (Canada: city forecasts, CAP alerts, GeoMet OGC API) eccc-msc.github.io/open-data/en/licence/ (v2.1.1, Aug 2026), /en/usage-policy/ | Free, worldwide, perpetual, **including commercial**; weather alerts must be reproduced with "no alteration of the content or intent" | No key or registration; a "meaningful HTTP User-Agent" is asked | Contact them above 86,400 requests/day; no `no-cache` headers; Datamart HTTPS polling "reserved for ad hoc retrieval" (systematic retrieval should use AMQPS) | "Data Source: Environment and Climate Change Canada" (or the "Contains information licenced under the Data Server End-use Licence ..." line) | **Yes** for an hourly per-device fetch via GeoMet (api.weather.gc.ca). Which GeoMet collections hold point forecasts and alerts was **not checked** (the API answered 503 today). |
| **DWD** (Germany; MOSMIX forecasts, CAP warnings on opendata.dwd.de) opendata.dwd.de/README.txt, dwd.de legal notice | Free, no registration; open spatial data CC BY 4.0; DWD keeps IP addresses 7 days | No key, no contact | None stated | Acknowledge DWD as source (CC BY 4.0) | **Yes**, but the files are bulk (station/region files, KMZ/XML), not per-point JSON: heavy for a radio. |
| **Australian Bureau of Meteorology** (Australia) bom.gov.au/copyright, bom.gov.au/catalogue/data-feeds.shtml | Anonymous FTP products "free to access and are not for commercial use", under the default notice: personal or in-organisation use, "must not supply it to any other person"; scraping the website is forbidden. CC BY content exists but the feeds fall under the default notice "unless otherwise stated" | No key on anonymous FTP | Not stated | "(c) Bureau of Meteorology" at least | **Unclear**: each device fetching for its own owner is arguably personal use, but it is plain FTP (no HTTPS), and the terms are restrictive. The unofficial api.weather.bom.gov.au was not found documented: do not use. |
| **WMO World Weather Information Service** (worldwide city forecasts from national services, JSON) worldweather.wmo.int/en/dataguide.html | Must acknowledge "WMO World Weather Information Service" and reproduce accurately; no other terms stated (footer 2020) | None stated | None stated | As left | **Probably yes**, but per *city*, not per GPS point. |
| **MeteoAlarm** (European warnings, Atom/CAP at feeds.meteoalarm.org) | Terms page not found; a third-party docs page says CC BY 4.0 from EUMETNET/MeteoAlarm | Unknown | Unknown | Unknown | **Unclear** until its terms are read. |
| **WMO Severe Weather Information Centre** (worldwide warnings) severeweather.wmo.int/feeds.html | No reuse terms found; disclaimer only | Unknown | Unknown | Unknown | **Unclear**. |
| UK Met Office DataHub, Météo-France | From memory, **not checked**: both require registration and an API key | Key | - | - | **No** for a no-contact device (each user would need their own key). |

### Verdict

**Yes**: Open-Meteo (worldwide forecasts, no key, free non-commercial) and
ECCC (Canada, forecasts and alerts, commercial use too) fit the ShackBox
rules as written; MET Norway fits if a project URL in the User-Agent is
acceptable. **Worldwide alerts remain the gap**: Open-Meteo has none;
MeteoAlarm and WMO SWIC terms are unclear; per-country alerts exist for
Canada (ECCC), Norway (MetAlerts) and Germany (DWD CAP). A sensible plan
(suggestion only): NWS in the US, ECCC in Canada, Open-Meteo elsewhere for
the forecast; alerts only where a source above allows it, and the page says
"no alerts source for this country" otherwise (rule (d) of the Ideas item).

---

## Which blocked ideas each finding unblocks

| Finding | Idea (CLAUDE.md Ideas list) | Unblocks? |
|---|---|---|
| (a) codec2.pdf CC BY 4.0 | More digital voice modes (1) FreeDV | **No**: tables, LDPC and framing only in LGPL source. Needs a data release from David Rowe, or RADE (BSD-2) if the ARM can run it. |
| (a) RADE is BSD-2 | More digital voice modes (1) FreeDV | **Maybe**: licence OK; compute fit unknown. |
| (b) P25 link layer (Vexillum) + TIA-102.BAHA | Built-in hotspot (P25 net); Network Terminal (P25) | **Not yet**: buy TIA-102.BAHA and confirm the layout against a capture. |
| (b) NXDN link layer (Vexillum) + NXDN TS 1-A | Built-in hotspot (NXDN net); Network Terminal (NXDN) | **Not yet**: check the NXDN Forum download terms; then likely yes. |
| (b) XLX accepts DExtra | Network Terminal (D-STAR) | **Yes, already**: XLX rooms over the existing DExtra code. |
| (b) DPlus, DCS, FCS | Built-in hotspot; Network Terminal (D-STAR REF/DCS, YSF FCS) | **No**: nothing published. |
| (c) EN 300 396 free, 25 kHz channel | More digital voice modes (3) TETRA DMO | **Partly**: demodulator/framing from ETSI docs yes; voice needs the ACELP code licence; needs a >= 25 kHz IQ path (24.3 kHz occupied, ~36-48 kS/s complex). Little activity outside DE/NL. |
| (d) MSK144 (128,90) | More modes in roadmap order (9) MSK144 | **No**: matrices only in GPL source; ask K1JT/K9AN. |
| (e) Open-Meteo, ECCC, MET Norway | Full-screen APRS map, weather and propagation pages: "Outside the US no source is chosen yet" | **Yes** for forecasts (Open-Meteo worldwide; ECCC Canada; MET Norway if a project URL in the UA is OK). Alerts outside US/Canada/Norway/Germany stay open. |
