# Studying the IC-7110 .dat format, on Bruce's own copy

Hold lifted by Bruce 2026-12-25. His copy of the firmware stays on his laptop
(C:\open705\icom-7110); it is never sent here, committed, or quoted. Only the
probe's report comes back.

## Why this is the gate

ShackBox the way Open705 does it needs the radio to accept a package we built
from the user's own firmware. If the IC-7110 verifies a signature on the
package, that approach cannot work, whatever else we learn. So the first
question is: **is the European 1.02 file signed?** A researcher reported the
Japanese one signed (ECDSA P-384/SHA-384) and did not check the European one.

## The tool

`tools/ic7110_dat_probe.py`, read only. On the laptop:

    python3 -I tools/ic7110_dat_probe.py 7110E102.dat

It reads the file once and prints: the header, the section table, each
section's size and hash, and the trailer, with a scan for signature-shaped
data (DER ECDSA shapes, raw P-384/P-256 blocks, trailer entropy). It does not
write the file, change a radio, or defeat anything. Paste back its report.

## What the answer means

- **Signature-shaped trailer, confirmed against Icom's public key** → the
  package is signed; the Open705-style hook cannot load ShackBox on this radio.
  That is a wall, honestly reported, not something to work around.
- **No signature, or one not enforced at boot** → the format study continues:
  the five sections, the MD5 placement, the bootstrap vectors, against the
  documented IC-705 container (sq6emm's IC705_DAT_FORMAT, MIT).

## Not done here

The real file was never opened in this cloud session. The probe was written
from the structure notes in CLAUDE.md and tested only on a made-up file.
