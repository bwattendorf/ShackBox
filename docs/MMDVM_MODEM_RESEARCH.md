# MMDVM modem serial protocol: sources and licences

Research for the "705 as the modem of a Raspberry Pi hotspot host"
(Pi-Star, WPSD) feature, branch `cloud/b4-mmdvm-modem` (2026-12-25). This
note answers STEP 1 of the task: **is there a description of the modem's
serial protocol that ShackBox may use** — a published specification
document, a wiki or manual, or a project under a permissive licence
(MIT/BSD/Apache-2.0/ISC/public domain) — **without opening or quoting
GPL/LGPL/AGPL source** (MMDVM, MMDVMHost, MMDVM_HS, Pi-Star, WPSD and their
forks), or a page that only copies such source?

**Answer: yes, for part of it.** A published specification document covers
the framing and the generic, D-STAR, DMR, System Fusion (YSF) and
calibration frames. It does **not** cover P25, NXDN or M17, nor the later
protocol revisions the current hosts use. So STEP 2 proceeded, scoped to
exactly what that document covers; P25/NXDN/M17 and the modern revisions
are out of scope because no usable non-GPL description of them was found.

## What a "modem" is here

A hotspot is split in two: a **host** on a single-board computer (Pi-Star /
WPSD run on a Raspberry Pi) that handles the networks, and a **modem** that
does the radio — decoding off-air traffic into vocoder/data frames for the
host and modulating what the host sends. The two talk over a 115200-baud
USB serial link. This feature makes a ShackBox radio act as that modem, so
an existing Pi-Star / WPSD host can use it in place of a modem board.

## Sources examined

| # | Source | Licence | What it documents | What it does **not** |
|---|---|---|---|---|
| 1 | **The MMDVM Specification (20150922)**, PDF, 10 pages. Retrieved from `https://www.f5uii.net/wp-content/uploads/2016/08/MMDVM-Specification-20150922.pdf` (a 20151222-dated copy also exists at `git.nyaaa.net`). | **No author or licence notice is stated in the document.** It is a published specification document describing an "open-source Multi-Mode Digital Voice Modem". | The whole thing ShackBox needs for the covered modes: the 0xE0 framing (frame-start, length, type, payload), and the frames for Get Version, Get Status, Set Config, Set Mode, ACK, NAK, D-STAR (header/data/lost/EOT), DMR (data+control, set-EOT, CACH short-LC, idle, TX-start, lost), System Fusion/YSF (data, set-EOT, lost) and calibration (received level, TX on/off). | **P25, NXDN, M17.** The long-frame form (0xE1 + two-byte length) the modern protocol uses for frames over 255 bytes. Every opcode added since 2015 (set-frequency, RSSI reporting, transparent/serial data, DMR abort, and more). So it is the **core and three modes, 2015-era**, not the current protocol. |
| 2 | **pyMMDVM** by tarxvftech, `https://github.com/tarxvftech/pyMMDVM`. Its README says it is a Python interface over serial to an MMDVM modem and "serves as high-level documentation of the MMDVM serial protocol." | **No licence file, no licence named** → all rights reserved by default. | — | **Not usable.** The task says to check its licence before opening its source; with no licence it is off-limits, so it was not read or relied upon. |
| 3 | **dmrgo**, `github.com/USA-RedDragon/dmrgo` (the `/v2/transport/mmdvm` package on pkg.go.dev). A Go DMR library with an MMDVM transport. | **MIT** (shown on pkg.go.dev). | A permissively-licensed implementation of (part of) the protocol. | — Usable in principle, but **not relied upon**: the published specification (1) already covers the scope, and building from the specification keeps the provenance to one clean document. Noted here as an MIT cross-reference if a later extension needs it. |
| 4 | **MMDVM, MMDVMHost, MMDVM_HS, Pi-Star, WPSD and their forks** (e.g. `github.com/g4klx/*`, `github.com/juribeparada/MMDVM_HS`). | **GPL** (GPL-2.0 / GPL-3.0). | The authoritative, current protocol — including P25/NXDN/M17 and every modern opcode. | **Off-limits.** Not opened, read or quoted. The modern frames defined only here are therefore **not implemented**. |
| 5 | **deepwiki.com** AI-generated wiki pages of the GPL repos (g4klx/MMDVM etc.). | Derived from the GPL source. | — | **Not used.** A page that only restates GPL source is off-limits by the task; avoided. |

## Clean-room record

- Every protocol fact in `crates/mmdvmmodem` and the Python stand-in was
  rebuilt in our own words and constants from source (1), the published
  specification document. No code, wording or tables were copied verbatim;
  the opcode values, frame lengths and field meanings are facts.
- **No GPL/LGPL/AGPL source was read or copied.** pyMMDVM (no licence) was
  not read. dmrgo (MIT) was not read either; it is listed only as a
  permissive option for a future extension.
- One care point from the document: in its DMR section the byte-index
  column is written one too high for the single-byte-payload frames (it
  labels the lone control byte "byte 4" where the frame's own length byte
  puts it at index 3). The length field is unambiguous, so the crate drives
  every layout by length (payload bytes = frame length − 3), which resolves
  it. This is noted in `crates/mmdvmmodem/src/msg.rs`.

## Scope decision (what STEP 2 built)

In scope, from the specification document: the framing; the generic
commands (version, status, config, mode, ACK, NAK); and the D-STAR, DMR and
System Fusion frames, plus calibration. Receive first (calls the radio
hears go to the host); transmit only as classified intent behind the
firmware's existing `tx_guard` and a run-time enable that starts off.

Out of scope, for want of a usable non-GPL description: **P25, NXDN, M17**,
and the modern protocol revisions (long frames, newer opcodes). Because of
this, **interoperation with a current Pi-Star / WPSD host is not proven** —
the library matches the 2015 specification, which those hosts have moved
beyond. See `docs/cloud/b4-mmdvm-modem.md` for what was built and tested and
what remains before this could talk to a real host on a radio.

## Sources

- [The MMDVM Specification (20150922)](https://www.f5uii.net/wp-content/uploads/2016/08/MMDVM-Specification-20150922.pdf)
- [pyMMDVM (tarxvftech) — no licence](https://github.com/tarxvftech/pyMMDVM)
- [dmrgo `/transport/mmdvm` (USA-RedDragon) — MIT](https://pkg.go.dev/github.com/USA-RedDragon/dmrgo/v2/transport/mmdvm)
