# EchoLink on ShackBox: research (2026-12-24)

Status: **built for rc.3 (2026-12-28), way 1 only** (issue #89): see "What was
built, and where the byte layouts come from" next. The rest of this page is
the research of 2026-12-24 as it was written then, by a cloud session on branch
`cloud/echolink-research` for Bruce's EchoLink question (CLAUDE.md Ideas
list, 2026-12-23): talk on EchoLink from the radio over Wi-Fi, the same two
ways as AllStar (radio mic/speaker first, a handheld link node later,
bench-locked). The Ideas entry says "RESEARCH FIRST, no code until Bruce
decides."

**No GPL source was read.** No `.c`, `.h`, `.cpp` or other source file of
SvxLink, Qtel, TheLinkBox, `microlink`, `thebridge`, or any other EchoLink
program was opened. What was read is listed in the sources table at the end:
echolink.org / echolink.sharkrf.com help and policy pages (prose), Wikipedia,
one independent bridge write-up (prose), the README landing pages of three
third-party projects (prose only, no code), and the ETSI GSM Full Rate
standard reference. Every line below is marked **[F]** (fact, with its
source) or **[E]** (estimate or judgement, with the reasoning). Not legal
advice; the owner decides anything with a licence or terms question.

## What was built, and where the byte layouts come from (2026-12-28)

**What it is.** MENU > DIGITAL > NET VOICE > EchoLink: the operator's own
microphone and loudspeaker talk to one EchoLink station or conference over
Wi-Fi. Nothing goes on the air, and nothing of it reaches another voice
network, or comes from one: Access Policy item 4 forbids that, and Bruce
decided on 2026-12-28 that ShackBox will not do it. The firmware holds to it
in one place, `firmware/src/app/net_audio.c`: the PTT, the microphone and the
loudspeaker are lent to one network at a time, sound of any other is dropped,
and EchoLink does not start while the hotspot, Network Terminal or AllStar is
linked, nor the hotspot while EchoLink is (`tests/test_net_audio.c`,
`tests/test_el_run.c`, `tests/test_hs_e2e.c`).

**Where the facts come from.** The layout of the directory's sign-in and list,
and of the packets on UDP 5198 and 5199, is not published by EchoLink. We took
it from the source of **`northidaholabs/qsolink`** (Apache-2.0, Copyright 2026
Jim Coleman / North Idaho Labs, LLC, https://github.com/northidaholabs/qsolink),
read on 2026-12-28: `linux/echolink-core/src/packets.rs`, `directory.rs`,
`node.rs`, its README and its PROVENANCE.md.

**What that means, plainly.** qsolink's PROVENANCE.md says that its authors
learned those facts by reading SvxLink's `echolib`, which is GPL, and that they
took facts only (byte values, field order, fixed texts, timings) and none of its
code. So the facts reached us at second hand from a GPL program's source. We
opened no GPL source ourselves, took facts only in our turn, and wrote our own
code and our own tests; no line of qsolink's is in ShackBox. qsolink's notes
also say it was tried on the live network on 2026-12-07 (sign-in, list, and the
echo test both ways), which is why we trust the layouts.

**Not proven yet.** All our tests run on a PC against a directory and a station
that we made up from the same facts. Nothing of ours has been connected to
EchoLink. The first contact is Bruce's, with their own account, on the radio.

**Left out:** calls that come in, the EchoLink proxy and relay, the Speex codec
that some stations use (the page says so), and any link to the air.

**Good to know.** EchoLink's directory takes the password as plain text, as
every EchoLink program sends it. If the contact opens but no voice comes, the
router has to pass UDP 5198 and 5199 to the radio. The directory is told a
version number that it knows ("3.38", or "3.40" in a contact); it is a number of
the protocol, and does not say that this is EchoLink's own program.

## The short answer

1. **The protocol is NOT published as an official open specification, but it
   is documented well enough outside GPL code to build from.** EchoLink is a
   privately run, closed network; its owner publishes help pages that give
   the ports and the broad design but no packet-level spec. [F] Every full
   packet-level description that exists has been **reverse-engineered** by
   third parties, and most of those live inside GPL projects (SvxLink, Qtel,
   TheLinkBox, `microlink`). [F] So the clean path is the CLAUDE.md
   "reverse-engineer from behaviour / published-fact" path, **not** reading
   those projects' code. The facts needed (ports, codec, login handshake
   shape) are available from non-GPL prose and from first-principles
   reverse engineering of our own. [E]

2. **EchoLink's terms do not forbid third-party clients, and many exist**
   (Qtel, SvxLink, EchoMac, EchoHam, echoLinux, and newer independent
   clients). [F] But two of its Access Policies matter a great deal for
   ShackBox:
   - validation is **per licensed operator**, checked against the
     government licence database, tied to the user's own account/password;
     [F] and
   - **"it is also not permitted to interconnect EchoLink with other VoIP
     systems that support direct access from a computer."** [F] This is the
     clause that bears on cross-mode bridging (EchoLink ↔ DMR/YSF/AllStar
     through the hotspot), and it is Bruce's call.

3. **The audio codec is GSM 06.10 Full Rate (RPE-LTP)**, an ETSI standard
   (ETS 300 961 / 3GPP TS 46.010), 8 kHz, 13 kbps, 20 ms frames of 33 bytes
   (260 bits). [F] The standard is public; a clean codec can be written from
   it (or ShackBox can reuse the GSM work it already did for other modes —
   see note). No DVSI/AMBE licence is involved (EchoLink is plain GSM). [F]

4. **Recommendation: buildable cleanly, as a receive-and-talk network client
   (the "radio mic/speaker" way 1), with moderate effort — PROVIDED Bruce
   decides the two terms questions first** (interconnect clause for
   cross-mode; and whether an AI-written client on the EchoLink network is
   acceptable to him and to the operator). The RF link-node side (way 2) and
   any cross-mode bridge are a separate, larger, terms-gated step. [E]

## What EchoLink is

[F] EchoLink is a Voice-over-IP system that links licensed amateur radio
stations, repeaters and computers over the internet. It was designed by
Jonathan Taylor, K1RFD, and released in 2002; he has been its system
engineer/administrator since. [Wikipedia; echolink.org]

[F] The **EchoLink** name is a trademark of **Synergenics, LLC** (USPTO
owner record). [Justia trademark record] The service describes itself as "a
privately owned and operated system." [echolink.org Access Policies, item
15]

[F] As of 2024-2025 the EchoLink help/support site is also served at
`echolink.sharkrf.com` (SharkRF, maker of the openSPOT), alongside
`echolink.org` / `secure.echolink.org`. [echolink.sharkrf.com news/help
pages] So the operator contact today is effectively via SharkRF's EchoLink
support; Synergenics remains the trademark owner. [E, from the two sites
serving the same content]

## Is the protocol published outside GPL programs?

[F] **No official specification is published.** The owner's help pages give
only operational facts:
  - **UDP 5198-5199** must be open between the internet and the PC in both
    directions; **TCP source-any → destination 5200** from PC to internet.
    [amateur-radio-wiki; hb9v.ch guide; echolink.org firewall help]
  - Validation and callsign rules (below).
They do **not** publish packet formats, the login/directory handshake, or
the audio framing.

[F] Independent, **prose** descriptions of how it works exist and are
citable without touching GPL code:
  - The commonly cited role split: **UDP 5198 = RTP audio, UDP 5199 = RTCP,
    TCP 5200 = the directory/addressing "control" connection.** [hampost.com
    guide; amateur-radio-wiki]
  - The directory/addressing server is reached by hostname such as
    `naeast.echolink.org` on **TCP 5200**; a client logs in with a short
    text record (an "ONLINE…" status string with version and location) and
    receives the station directory. [microlink README prose; echolink.org
    "setting up a node" help]
  - Audio is **GSM** at 13 kbps carried in RTP-style UDP packets; a common
    framing is several 20 ms GSM frames per packet. [hampost.com; rtpdir
    write-up; microlink README prose]

[F] **Full packet-level knowledge is reverse-engineered, and the detailed
write-ups live mostly inside GPL projects:**
  - **SvxLink / Qtel** (GPL-2.0) — the reference open implementation; also
    publishes an `echolink_proxy_protocol` *documentation* page on
    svxlink.org (the EchoLink **proxy** relay protocol, distinct from the
    core protocol). **Not read for code; the doc page was not usable this
    session (redirect).**
  - **TheLinkBox** (skiphansen) and **theBridge** (conference server) —
    GPL.
  - **`microlink`** (brucemack / KC1FSZ, an RP2040 EchoLink+AllStar node) —
    **GPL-3.0**; its README states plainly that "the reverse-engineering of
    the EchoLink protocol was the most time-consuming part of the project"
    and that it keeps reverse-engineering notes in-tree. Its code and those
    notes are GPL and were **not** read.

[F] **Non-GPL / independent clients also exist**, which is evidence the
protocol can be (and has been) re-derived independently rather than only
from GPL code: newer third-party clients written from scratch in Rust and
Swift (e.g. `qsolink`, `echolink-tui`) appear on GitHub. Their licences were
not confirmed this session and their code was **not** read; they are cited
only as existence proof that independent implementation is feasible. [E]

[E] **Conclusion for cleanroom:** there is enough in public prose (ports,
codec, the shape of the TCP 5200 login and the UDP 5198/5199 audio split) to
*start*, and the rest is a protocol that multiple parties have
reverse-engineered independently. ShackBox would follow its usual rule:
learn the facts from non-GPL prose and from observing the wire itself
(packet captures of ShackBox's **own** account on the live network, or a
private loopback), never from SvxLink/Qtel/TheLinkBox/microlink source. The
CLAUDE.md "GPL protocol specifications may be read" carve-out does **not**
obviously apply here, because what exists is reverse-engineering *notes
embedded in GPL projects*, not a standalone specification document — so
treat those as off-limits and rely on behaviour + public prose instead. [E]

## What Synergenics' / the operator's terms say about third-party clients

Source: echolink.org **Access Policies** (also at secure.echolink.org and
echolink.sharkrf.com), read 2026-12-24. Key items, in ShackBox's words:

[F]
- **Licensed operators only.** "Access is granted only to licensed Amateur
  Radio operators holding a CEPT Class 2 license, or equivalent." No
  listen-only ("SWL") access.
- **One callsign per person**, a permanent fixed-station callsign; do not
  share or lend the password; a callsign may not be logged in from two
  machines at once; each logged-in station needs a distinct public IP.
- **No impersonation / malicious use;** access may be withdrawn "at any
  time, without notice." "EchoLink is a privately owned and operated
  system."
- **The interconnect clause (item 4): "it is also not permitted to
  interconnect EchoLink with other VoIP systems that support direct access
  from a computer."**

[E] What this means for ShackBox:
- **Third-party software is NOT prohibited.** The policies regulate *who*
  connects and *how they behave*, not *which program* they use; the large
  set of open-source clients the owner's own help pages list as
  "compatible" confirms non-official clients are tolerated in practice. So a
  ShackBox EchoLink client is not, on its face, against the rules. [E]
- **But the interconnect clause is squarely aimed at the cross-mode idea.**
  A ShackBox hotspot that bridged an EchoLink conference to a DMR talkgroup,
  a YSF room, or an AllStar hub would be "interconnecting EchoLink with
  other VoIP systems that support direct access from a computer." That reads
  as not permitted by item 4. **Bruce must decide this before any
  cross-mode EchoLink work**, and the safe default is: EchoLink stays a
  standalone endpoint (talk/listen on EchoLink itself), **not** a bridge to
  other networks. [E]
- **An RF link node** (way 2: handheld ↔ 705 RF ↔ EchoLink) is a *sysop
  node*, which EchoLink explicitly supports; it links RF to EchoLink, which
  is the intended use, not "interconnecting with other VoIP systems." That
  is allowed in principle, but it is RF transmit and stays bench-locked
  through `tx_guard` as every other transmit does. [E]
- **No published clause forbids reverse engineering or writing a
  compatible client.** The Access Policies as read contain no
  reverse-engineering or "official software only" clause. [F] (The Windows
  program's own EULA was not located this session; if one exists it binds
  only users of that program, not a clean-room client. [E])
- **AI-written software:** unlike SOTA, EchoLink's policies say nothing
  about AI-generated software. [F] There is therefore no stated bar, but
  because the system is privately run and access can be pulled without
  notice, the courteous step is for Bruce to contact the operator (via the
  SharkRF EchoLink support channel) before putting a new third-party client
  on the live network at any scale. [E]

## How it checks licences (the user's own account)

[F] Validation is of the **operator**, not the software:
- You register your callsign, then **cannot connect to anyone** until your
  callsign is *authenticated* ("validated").
- Proof is of **licence and identity** — e.g. uploading a scan/photo of the
  station licence (JPG/GIF/TIF/PDF/PNG), with the stated goal to "verify
  that you are indeed the licensee."
- For countries with an official licence database (the **United States**
  included, via the FCC/ULS record), a callsign that does not appear there
  is not accepted; US validation is now largely automated against that
  database. [echolink.org validation; faq_validation; hampost.com]
- **One callsign per person**, a permanent fixed-station callsign; the
  password is per account and must not be shared.

[E] For ShackBox this means the design is simple and account-based, exactly
like AllStar/Winlink in the Ideas list: the user enters **their own**
EchoLink callsign and password on the radio; ShackBox never ships or embeds
credentials, never validates on the user's behalf, and the password is
masked on screen and never written to the log (same rule as WIFI.TXT, the
DMR network password and the Winlink password). Validation itself is done
once by the user on echolink.org in a browser; ShackBox only *uses* an
already-validated account. [E]

## Audio codec: GSM 06.10 Full Rate (RPE-LTP) and the ETSI spec

[F]
- EchoLink audio is **GSM at 13 kbps.** [hampost.com guide] The specific
  codec is **GSM Full Rate (GSM-FR), the RPE-LTP coder**, historically
  numbered **GSM 06.10**. [general public knowledge of EchoLink's codec;
  microlink README prose names "GSM Full Rate (RPE-LTP)" and "GSM 06.10"]
- Parameters: **8 kHz** sampling, **13 kbps**, **20 ms** frames = 160
  samples → **260 bits = 33 bytes** per frame. [ETSI GSM-FR / libgsm
  documentation]
- EchoLink packets commonly carry **several 20 ms frames per UDP packet**
  (a frequently-seen framing is four frames per packet; the exact count is
  something to confirm on the wire). [microlink README prose; rtpdir]

[F] **The specification is public and free:** ETSI publishes the GSM Full
Rate transcoding standard as **ETS 300 961** (later 3GPP **TS 46.010 / TS
06.10**), downloadable from etsi.org (e.g.
`etsi.org/deliver/.../300961/...`). A codec can be written from this
standard with no licence fee or patent concern (GSM-FR patents have long
expired). [etsi.org]

[E] **ShackBox does not need to read GPL codec code.** Options, cleanest
first:
  1. **Reuse ShackBox's own GSM work if any exists.** (EchoLink cross-mode
     notes in CLAUDE.md already mention "a GSM 06.10 codec (EchoLink's
     audio) written from the ETSI specification" as the plan — i.e. the
     project already intends an own-code GSM-FR from the ETSI spec.) [F,
     CLAUDE.md]
  2. **Write GSM-FR from ETS 300 961** as a new `no_std` crate
     (`crates/gsm` or inside an `echolink` crate), host-tested against the
     ETSI standard's own published test sequences (the spec ships encoder
     input/output test vectors, which are the right thing to assert
     against). [E]
  - The well-known public-domain-ish **libgsm / "toast"** reference (Jutta
    Degener & Carsten Bormann, TU Berlin) is a *separate implementation*
    with its own copyright notice; **do not copy it** — write from the
    standard instead. [E]

## Rough size estimate

[E] PC-testable library work, if Bruce decides to proceed with way 1 (talk
on EchoLink itself, no bridge):

| Piece | Effort (rough) | Notes |
|---|---|---|
| `crates/gsm` GSM-FR encode/decode from ETS 300 961 | **Large** (~2-3k LOC) | The codec is the bulk of the work; test against the ETSI test vectors. Smaller if ShackBox already has GSM code to reuse. |
| EchoLink directory/login client (TCP 5200): login record, station list parse, keepalive | Medium | Prose-level understood; exact record bytes confirmed by capture of our own account. |
| EchoLink audio session (UDP 5198 RTP-style + 5199 RTCP): packetise/depacketise GSM frames, the "oNDATA"/info and end-of-transmission signalling | Medium | PTT in/out, jitter buffer, half-duplex turn-taking. |
| Proxy-protocol support (optional, for CGNAT/Starlink users) | Small-Medium | The one documented *proxy* relay; lets users behind NAT connect. |
| Firmware wiring (Wi-Fi sockets, SET page for callsign+password, Network-Terminal-style talk) | Not in a cloud task (firmware) | Same pattern as AllStar way 1 and Network Terminal. |
| RF link node (way 2) + cross-mode bridge | Separate, terms-gated | Way 2 = sysop node (allowed in principle, RF transmit bench-locked). Cross-mode bridge likely blocked by Access Policy item 4 — Bruce decides. |

The codec dominates: if ShackBox already has usable GSM-FR, EchoLink way 1
is a Medium job; if not, the GSM crate makes it Large.

## Clear recommendation

[E] **Buildable cleanly — yes, as a standalone EchoLink client (way 1) —
subject to Bruce's decisions. Specifically:**

1. **Codec and protocol are clean-room-feasible.** GSM 06.10 is a public
   ETSI standard; the EchoLink ports and the shape of the login/audio
   handshake are in non-GPL prose; the remaining detail is a protocol
   independently reverse-engineered by several parties and can be re-derived
   from behaviour + captures of ShackBox's own account. **Do not read
   SvxLink/Qtel/TheLinkBox/microlink source or their in-tree RE notes;** do
   not copy libgsm. Write GSM-FR from ETS 300 961 (or reuse ShackBox's own).

2. **Two decisions are Bruce's before coding:**
   - **(a)** Is he comfortable putting an AI-written third-party client on a
     privately-run network whose operator can withdraw access without
     notice? The policies don't forbid it, but a courtesy note to the
     operator (SharkRF EchoLink support) is the right move before any scale.
   - **(b)** **No cross-mode EchoLink bridge** without an explicit terms
     decision: Access Policy item 4 ("not permitted to interconnect EchoLink
     with other VoIP systems that support direct access from a computer")
     reads as forbidding EchoLink↔DMR/YSF/AllStar bridging through the
     hotspot. The safe default is EchoLink as a standalone endpoint only.

3. **Order, if Bruce says go** (mirrors the AllStar Ideas entry):
   - Library first: `crates/gsm` (or reuse) + an `echolink` library (login,
     directory, audio session, proxy), all `no_std`, PC-tested against ETSI
     vectors and against captures of ShackBox's own validated account.
   - Then firmware way 1 on the radio once Wi-Fi is set: mic/speaker talk on
     EchoLink, the user's own callsign+password (masked, never logged),
     a talk-timeout, no RF — exactly the Network-Terminal pattern.
   - Then way 2 (RF sysop link node) later, RF transmit through `tx_guard`,
     bench-locked.
   - Cross-mode only if (and as) Bruce resolves item 4.

4. **Nothing connects to EchoLink's live servers from an automated/cloud
   session.** All library tests run offline against ETSI vectors and saved
   sample captures; the first live connection is Bruce's, with his own
   validated callsign, on the radio or his PC.

## Sources (all read 2026-12-24 unless noted)

| Source | URL | Used for |
|---|---|---|
| Wikipedia, "EchoLink" | https://en.wikipedia.org/wiki/EchoLink | Ownership (K1RFD), validation requirement, list of compatible third-party clients, no-cost validation |
| echolink.org Access Policies | https://echolink.org/access_policies.htm | Terms: licensed-only, one callsign, no impersonation, the item 4 interconnect clause, "privately owned and operated" |
| echolink.org Validation | https://echolink.org/validation.htm | How validation works: licence+identity proof, per callsign, government-database check incl. US |
| echolink.org / amateur-radio-wiki firewall & ports | https://www.amateur-radio-wiki.net/echolink/ ; echolink.org firewall help | UDP 5198-5199, TCP 5200 |
| hampost.com EchoLink guide | https://hampost.com/guides/echolink-ham-radio-voip-guide | GSM 13 kbps codec, ports+roles, directory server, US FCC/ULS automated validation |
| echolink.sharkrf.com (news/help) | https://echolink.sharkrf.com/ | Current operator/host (SharkRF) alongside echolink.org |
| Justia trademark record, Synergenics LLC | https://trademark.justia.com/owners/synergenics-llc-1777673 | EchoLink trademark owner = Synergenics, LLC |
| `microlink` README (brucemack, GPL-3.0) — **prose landing page only, no code/notes read** | https://github.com/brucemack/microlink | Prose: addressing server `naeast.echolink.org:5200`, "ONLINE…" login string, GSM-FR (RPE-LTP) 33-byte/20 ms frames, protocol is reverse-engineered; cites ETSI GSM 06.10 |
| rtpdir bridge write-up (KB9MWR, 2007) — prose | https://qsl.net/kb9mwr/projects/voip/rtpdir.html | Confirms RTP/RTCP + GSM for EchoLink bridging |
| ETSI ETS 300 961 (GSM Full Rate / GSM 06.10) | https://www.etsi.org/deliver/etsi_i_ets/300900_300999/300961/ | The public GSM-FR codec standard and its test vectors |
| libgsm / "toast" documentation (reference impl, NOT copied) | https://www.cs.cmu.edu/Groups/AI/areas/speech/systems/gsm/0.html | GSM-FR parameters (8 kHz, 260 bits/33 bytes/20 ms); noted as a separate-copyright impl to avoid |

---
*As it stood on 2026-12-24: research only. No code was written, nothing was connected to the EchoLink
network, and no GPL source was read. The owner decides the terms questions
in section "Clear recommendation" before any implementation.*
