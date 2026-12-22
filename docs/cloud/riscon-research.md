# cloud/riscon-research: what was gathered and what was not

Cloud session, 2026-12-22, no radio. Docs only: this branch adds
`docs/RISCON.md` and this summary. No code, nothing transmits, nothing on a
radio. Not merged into master; Bruce's local session reviews and merges.

## Task

Research, from public sources only, Rhode Island's RISCON for the ShackBox
800 MHz receive option: what it is, its band (700/800), P25 Phase 1 vs 2,
control-channel style, whether its 800 MHz sites fall in 851.0-867.9 MHz,
and how much is encrypted; cite every source with a date; end with what
ShackBox would need to hear it and what cannot be known without listening.

## Sources used (all read 2026-12-22)

Public, citable, and clear of the terms problem:

- RIEMA, *Statewide Communication Interoperability Plan* (SCIP), March 2020:
  https://riema.ri.gov/media/26/download?language=en . Says the state
  "operates a statewide Project 25 (P25) 800-Megahertz (MHz) trunked radio
  system as well as a statewide 700 MHz data system"; "a closed system to
  avoid instances of cyberattack"; defines RISCON as the Rhode Island
  Statewide Communications Network.
- Press release, "Rhode Island emergency management agency selects Mission
  Critical Partners...," 2023-03-08, on Police1:
  https://www.police1.com/police-products/police-technology/software/cad/press-releases/rhode-island-emergency-management-agency-selects-mission-critical-partners-to-support-its-land-mobile-radio-system-zdBlbNiDX50cD3Ld/
  . RIEMA operates it, free to all state/local public safety; P25-compliant;
  800 MHz; 4 zones, 29 sites, ~15,000 subscriber devices; assessment to
  upgrade or replace; explore interconnect with Massachusetts.
- FCC ULS licence **WQDV555**, "Rhode Island, State of - Emergency
  Management Agency," "PubSafty/SpecEmer/PubSaftyNtlPlan, 806-817/851-862
  MHz, Trunked License" (from the FCC ULS public search result title on
  wireless2.fcc.gov; the live licence page would not load this session).
  Band: base/downlink 851-862 MHz, mobile 806-817 MHz, trunked. → the
  downlink sits inside 851.0-867.9 MHz, and clear of 824-849/869-894.
- FCC ULS licence **WQCW404** (fcc.report/ULS/2725191): RIEMA, Cranston RI;
  811.9375 / 856.9375 MHz; emission 20K0F9W; 3 locations. A separate/legacy
  RIEMA 800 channel pair, not the P25 voice trunk.
- FCC 800 MHz band plan: 47 CFR 90.617,
  https://www.law.cornell.edu/cfr/text/47/90.617 (public-safety base/downlink
  851-869 MHz).
- The State of Rhode Island also holds a 700 MHz public-safety licence
  (FCC call sign WPTZ792, seen in FCC ULS search) — the SCIP's 700 MHz data
  system, separate from the 800 MHz voice trunk.

## What was gathered (confirmed)

- RISCON = RIEMA's statewide P25, **800 MHz, trunked** land-mobile system;
  4 zones, 29 sites, ~15,000 radios; free to state and local public safety;
  "closed."
- **Band overlap: YES.** The trunked licence's downlink is 851-862 MHz,
  entirely within ShackBox's proposed 851.0-867.9 MHz window and clear of
  the US cellular blocks. So RISCON's voice downlink is, in principle, in
  the band the 800 MHz option targets.
- Control channel: it is a dedicated-control-channel P25 trunk (that is what
  "P25 trunked" means and what the licence says), not conventional.

## What could NOT be gathered from citable public sources

- **P25 Phase 1 (C4FM/FDMA) vs Phase 2 (TDMA/H-DQPSK).** Not in the SCIP or
  the press release (both say only "P25"). The licence title doesn't say.
  The one RIEMA emission designator retrieved (20K0F9W on WQCW404) matches
  neither phase's voice channel. WQDV555's own emission designators could
  not be fetched (FCC ULS session URLs failed in this environment).
- **The control-channel frequency and per-site frequencies.** These live in
  scanner-community databases (RadioReference, snewiki). Those were **not**
  used: their terms restrict automated use/redistribution, and the task bars
  private frequencies. snewiki also returned a client error on fetch.
- **Encryption extent.** Not addressed in the state docs or press release.
  Per-talkgroup encryption is scanner-community / listening knowledge, not
  in the citable sources.

## Fetches that failed this session (reported, not worked around)

- FCC ULS live licence pages (wireless2.fcc.gov `license.jsp`) — client
  error both with and without the session id. Band/trunked for WQDV555 came
  from the search-result title instead.
- snewiki RISCON page — client error, not retried against its terms.
- RadioReference pages — deliberately not fetched (terms / private freqs).

## Bottom line for ShackBox (full reasoning in docs/RISCON.md)

To hear RISCON, in order of difficulty: (1) the unproven 800 MHz
harmonic-RX path has to actually receive 851-862 MHz with usable SNR
against a real tower — never yet done, front-end roll-off and conversion
loss unknown; (2) trunk-following (control-channel decode + voice-grant
hop) is not built; (3) if voice is Phase 2 TDMA, a Phase 2 decoder is not
built and is a larger job; (4) any encrypted talkgroups are never decoded
(policy: show "encrypted," skip), so the unknown encrypted share caps what
is listenable; (5) one receiver = one call at a time. Receive only; the
800 MHz build hard-disables transmit and blocks 824-849/869-894 MHz.

Cannot be known without listening (or scanner-community data not used
here): the P25 phase, the control-channel and site frequencies, the
encrypted fraction, and the real receive sensitivity of the harmonic path
at RISCON's actual frequencies and locations.
