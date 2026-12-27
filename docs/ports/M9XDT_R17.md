# M9XDT's IC-7110 research, Part 2 (R17)

What Craig Magee, M9XDT, published in December 2026 as "IC-7110 Firmware &
Hardware Research, Part 2 - R17 Research Update": a post and a one-page
summary. Bruce passed both on, 2026-12-27. The text he passed on breaks off
at the end, so there may be more in the original.

**These are the author's claims [Comm].** Nobody here has repeated them, and
nothing was checked on a radio. The page is not copied here (its photos and
logos belong to others); this is a summary in our own words.

The page names https://github.com/Craig-M-M9XDT/Icom-Research for tools and
updates. That repository could not be read from the cloud session on
2026-12-27, so its method, files and licence are unknown.

## What he reports, for firmware 1.02

| Finding | The author's own status |
|---|---|
| Japanese and international packages analysed | Verified |
| Separate Main CPU and RF CPU programs in the package | Verified |
| Main CPU program: system control, screen, configuration. RF CPU program: RF control, frequencies, band control. Each shown with its own ECDSA P-384 / SHA-384 signature | From the page's diagram, no status given |
| Regional configuration structures, with differences between the packages | Verified |
| Separate frequency profile structures; region and transmit ranges may be set independently of each other | Preliminary |
| Signatures: ECDSA P-384 over SHA-384 | Verified |
| Five component signatures check out, offline | Verified |
| The signature of the complete **Japanese** package checks out, offline | Verified |
| Diagnostic and test functions exist in the firmware | Identified; no start-up keys confirmed on a radio |
| A Panasonic CR2032 3 V backup battery inside, reachable without taking off the shielding plate | Verified, from a photo |
| Which board is which (controller, RF unit) | Ongoing |
| Regional configuration on real hardware | Outstanding |

The author says plainly that finding these structures does not prove that a
radio can transmit more widely, and that the firmware findings have not been
confirmed on a physical radio.

The page asks owners for photos of both boards (both sides), board numbers and
revisions, technical documents, and differences between Japanese and
international radios.

## What it changes for ShackBox

- **Signing: more detail, not a second source.** The earlier report (9H1LO,
  2026-12-03) was also about M9XDT's work. It is still one researcher, so by our
  two-source rule it is still **not confirmed**. Plan as if it is true.
- **The international package is still open.** It is listed as analysed, but
  a complete package signature is claimed only for the Japanese one, and the page
  does not say which package the five component signatures are from.
- **Still nobody says whether the radio refuses a changed package.** A good
  signature in the file does not show what the radio checks, or when.
- **Five signatures, five sections.** Bruce's own `7110E102.dat` has five large
  sections (`FIRMWARE_NOTES.md`). One signature each would fit, but that is a
  guess [Inf].
- **Two computers:** Main CPU and RF CPU agree with the parts Icom lists for
  1.02. The chips are still not named.
- **Regional and frequency structures are not used.** ShackBox keeps its own
  band tables (`crates/civ/src/ic7110/bands.rs`), and Transmit stays OFF. This
  is no route to wider transmit.
- **The plan does not change:** ShackBox beside a stock radio (`BESIDE.md`).

## What would settle it

1. The probe on Bruce's own European file, on his laptop (`FORMAT_STUDY.md`).
   It shows whether the file looks signed, not whether the radio checks.
2. M9XDT publishing how it was checked, so a second person can repeat it.
   Questions to ask: which package are the five component signatures from? Was the
   complete international package signature checked? Where does the public key
   come from?
3. The FCC's internal photos, 2027-03-06, for the chips.
