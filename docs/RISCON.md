# RISCON: Rhode Island Statewide Communications Network

Research only, gathered 2026-12-22 from public sources. No code, nothing
transmits. This notes what the ShackBox 800 MHz receive option (the
harmonic-mix test build, 851-867.9 MHz, receive only) would need to hear
RISCON, and what cannot be known from public records without listening.

**Public sources only.** FCC ULS licence records, a Rhode Island state
document, and a vendor/agency press release, each cited with the date it
was read. RadioReference and the Southern New England wiki (snewiki) were
deliberately **not** used for frequency or talkgroup data: their terms
restrict automated use and redistribution, and the task bars private
frequencies. So this doc carries no channel-by-channel frequency list; it
states only the licensed band ranges that are FCC public record.

## What RISCON is

RISCON is the Rhode Island Statewide Communications Network: the state's
land-mobile radio (LMR) system for public safety, operated by the Rhode
Island Emergency Management Agency (RIEMA), which "provides access to all
state and local public-safety agencies at no cost."

- Rhode Island's own interoperability plan says the state "operates a
  statewide Project 25 (P25) 800-Megahertz (MHz) trunked radio system as
  well as a statewide 700 MHz data system," and calls the statewide system
  "a closed system to avoid instances of cyberattack." It defines RISCON as
  the Rhode Island Statewide Communications Network.
  Source: RIEMA, *Statewide Communication Interoperability Plan* (SCIP),
  March 2020, https://riema.ri.gov/media/26/download?language=en
  (read 2026-12-22). (The plan names RISCON and separately describes the
  statewide P25 800 MHz system, but does not spell out in one sentence that
  they are the same thing; common usage and the FCC licence below tie them
  together.)
- A 2023 announcement that RIEMA hired a consultant to assess the system
  gives the system's scale and standard: it "complies with the Project 25
  (P25) standard," runs in the "800-megahertz (MHz) band," has **4 zones
  and 29 sites** and about **15,000 subscriber devices** used by all state
  and local public-safety agencies, and the state has funded an assessment
  of coverage/capacity and a plan to upgrade or replace it (and to explore
  interconnecting with Massachusetts' planned statewide system). Coverage
  benchmark 95 %, reliability 99.999 %.
  Source: "Rhode Island emergency management agency selects Mission
  Critical Partners to support its land mobile radio system," press release
  dated 2023-03-08, on Police1,
  https://www.police1.com/police-products/police-technology/software/cad/press-releases/rhode-island-emergency-management-agency-selects-mission-critical-partners-to-support-its-land-mobile-radio-system-zdBlbNiDX50cD3Ld/
  (read 2026-12-22).

That the system is being assessed in 2023 for "upgrade or replacement"
means it is an established, older system, not a new build.

## Band: does it fall in 851.0-867.9 MHz?

**Yes, the voice/downlink band is within 851.0-867.9 MHz.** The FCC licence
for the trunked system is public record:

- FCC ULS call sign **WQDV555**, licensee "Rhode Island, State of -
  Emergency Management Agency," radio service
  "PubSafty/SpecEmer/PubSaftyNtlPlan," described as a
  **806-817 / 851-862 MHz Trunked License**.
  Source: FCC ULS licence record WQDV555, read via the FCC ULS public
  search on wireless2.fcc.gov (result title; read 2026-12-22). The live
  licence page would not load in this session (session-scoped URL), so the
  band and "Trunked" come from the FCC search result title, not a fetch of
  the full record.

In US 800 MHz public-safety LMR the base/repeater transmits (the downlink,
what a receiver hears) on the upper half of the pair. WQDV555's downlink is
**851-862 MHz**, and the mobiles transmit 806-817 MHz. 851-862 MHz sits
entirely inside ShackBox's proposed 851.0-867.9 MHz receive window, and
clear of the US cellular segments the build must block (824-849 and
869-894 MHz; 47 CFR 15.121). The 800 MHz public-safety base band itself is
851-869 MHz under the FCC band plan (47 CFR 90.617,
https://www.law.cornell.edu/cfr/text/47/90.617, read 2026-12-22).

A second RIEMA 800 MHz licence seen in the FCC data is **WQCW404**
(fcc.report/ULS/2725191, read 2026-12-22): RIEMA, Cranston RI; two
frequencies 811.9375 / 856.9375 MHz; emission **20K0F9W** (a 20 kHz
composite emission, not a P25 voice emission); 3 locations including a
tower in Exeter, RI. This looks like a separate/legacy or ancillary channel
pair rather than the P25 voice trunk, so it does not settle the phase
question. (No site addresses beyond what the FCC record itself publishes are
repeated here.)

Rhode Island also holds a **700 MHz** public-safety licence (e.g. FCC call
sign WPTZ792, "Public Safety 700 MHz Band-State License," State of Rhode
Island; seen in FCC ULS search, read 2026-12-22). Per the SCIP that 700 MHz
system is a **data** system, separate from the 800 MHz voice trunk. ShackBox's
800 MHz test build does not reach 700 MHz, and 700 MHz data is a different
job anyway.

## P25 phase, control channel, encryption

These three are the facts a receiver most needs, and they are the three
that the **citable public sources do not pin down**:

- **Phase 1 (FDMA / C4FM) or Phase 2 (TDMA / H-DQPSK)?** Not stated in the
  SCIP or the 2023 press release (both say only "P25" / "P25 standard").
  The FCC licence title ("Trunked") does not say, and the one RIEMA
  emission designator retrieved this session (20K0F9W on WQCW404) is a
  20 kHz emission that matches neither phase's voice channel, so it does
  not resolve it. The trunked licence WQDV555's own emission designators
  could not be fetched this session. Context only, not proof: an older
  statewide system under assessment for upgrade is commonly P25 Phase 1
  C4FM, sometimes with Phase 2 TDMA added later; this is a guess, not a
  finding.
- **Control channel style.** P25 trunking by definition uses a dedicated
  control channel carrying continuous 9600 bps signalling, and WQDV555 is a
  "Trunked License," so RISCON is a dedicated-control-channel P25 trunk
  (not conventional). The actual control-channel frequency, the per-site
  frequencies, and whether the system identifies as standard P25 CAI
  trunking or a vendor variant are in scanner-community databases and are
  learned by listening; they are not in the citable public records used
  here, and are not reproduced.
- **Encryption.** Not addressed in the SCIP or the press release. The SCIP
  calls the statewide system "closed" (an access/security posture, not a
  statement that voice traffic is encrypted). How many talkgroups are
  encrypted, and which agencies encrypt, is per-talkgroup information kept
  in scanner communities and confirmable only by listening. This research
  cannot quantify it from citable sources. (Nationally, public-safety
  encryption has been spreading, so some encrypted RISCON traffic is
  likely, but the fraction is unknown here.)

## What ShackBox would need to hear RISCON

In rough order of difficulty:

1. **The 800 MHz receive path has to work at all.** ShackBox's 800 MHz
   option is an unproven harmonic-mixing idea (the LMX2571 second harmonic
   mixing 851-862 MHz down to IF), receive only, and has never heard a real
   tower. The 70 cm front-end filter/preamp roll-off near 860 MHz and the
   harmonic-conversion loss (guessed 10-20 dB extra) are unknown until
   bench-measured and tried against an actual 800 MHz signal. This is the
   first gate; nothing else matters until a RISCON site is audible on the
   antenna with usable SNR. Still receive only; cellular 824-849/869-894
   stays blocked.
2. **Trunk following.** A P25 trunk is useless to a single tuned receiver
   without control-channel decode: ShackBox would need to decode the
   control channel's grant messages and hop its one receiver to the voice
   frequency for the chosen talkgroup(s), then back. ShackBox decodes P25
   **Phase 1** voice today but trunk-follow is scanner-mode "phase 3" and
   is **not built**. Build it from the published TIA-102 TSBK description
   only (never OP25 / DSD / SDRTrunk / trunk-recorder source: GPL).
3. **If RISCON voice is Phase 2 TDMA, ShackBox needs a Phase 2 decoder,
   which is not built.** Phase 2 H-DQPSK/TDMA is a separate, larger decoder
   than the Phase 1 C4FM one, and the audio/IQ path width needs checking.
   Until the phase is known, this is an open, possibly large piece of work.
4. **Encryption caps everything.** ShackBox never decrypts and never will;
   its scanner policy is to show "encrypted" and move on. Whatever fraction
   of RISCON is encrypted is simply unlistenable, so the encrypted share
   (unknown here) directly limits how much is worth the effort.
5. **One receiver, one call at a time.** The 705 has a single receiver, so
   even with trunk-follow working it hears one talkgroup at a time across a
   4-zone / 29-site system; a busy multi-site trunk is only partly captured.

## What cannot be known without listening (or scanner-community data)

- Whether RISCON voice is P25 Phase 1 or Phase 2 (the control channel's
  grant/mode messages reveal it; a Phase 2 system is heard as TDMA on the
  voice channel).
- The control-channel frequency and the current per-site voice frequencies.
- Which talkgroups are encrypted and the overall encrypted fraction.
- The real-world receive sensitivity of the harmonic path at RISCON's
  actual site frequencies and from a given location with the 705's antenna.
- Whether any RISCON site's 851-862 MHz downlink is even reachable at a
  usable level where the radio happens to be.

Everything above that is not in a cited public record (phase, control
channel frequency, encryption extent, real coverage) would have to come
from a bench + on-air test on the radio, which no cloud session can do and
which this task does not do.

## Legal / policy notes

- Listening to unencrypted public-safety radio is generally legal in the US
  (18 USC 2511 / state law); ShackBox never decrypts encrypted traffic and
  never transmits on these frequencies (amateurs may not transmit on
  public-safety channels). The 800 MHz receive build hard-disables transmit.
- No RISCON talkgroup list, control-channel frequency, site location beyond
  what the FCC public record itself states, or other restricted detail is
  recorded here, by choice.
