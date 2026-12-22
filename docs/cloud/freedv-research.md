# cloud/freedv-research (2026-12-21)

Task (Bruce, 2026-12-21): FreeDV research only: which modes, what is
published as a specification apart from codec2's LGPL source, and an
honest estimate. No code.

Result: [docs/FREEDV_RESEARCH.md](../FREEDV_RESEARCH.md).

Headlines:
- 700D/700E/1600 are being retired upstream (hidden since FreeDV 2.2.0,
  removed in the 3.0 development line); RADE V2 (released 2026-12-11,
  820 Hz, USB only) is the FreeDV 3.0 mode.
- RADE code is BSD-2-Clause and its vocoder (FARGAN, in Opus) BSD-3: fits
  the MIT rule; the model weights' licence is not stated anywhere read.
- 700D/E/1600 cannot be built clean-room: the 700C/1300 quantiser tables
  and the LDPC matrices, unique words and pilots exist only in the LGPL
  source.
- The risk for RADE on the 705 is receive CPU (FARGAN ~300 MMAC/s on one
  Cortex-A9): benchmark first. Transmit for any mode needs SSB audio out.

Done: the research document with sources table (URLs, dates, licences),
facts and estimates marked, licence analysis, IC-705 fit, per-mode
estimate, recommended path and draft questions for the authors (not sent).

Not done: no benchmark (no radio here); the RADE PDFs in the radae repo
(FreeDV-036, FreeDV-060) and codec2.pdf were not opened; Opus's licence
page not re-read; no source of codec2, freedv-gui, radae, rade_c or Opus
was read. Nobody was contacted. CLAUDE.md and site/ untouched (the
laptop updates the FreeDV item and workbench entry if Bruce agrees).
