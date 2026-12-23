# cloud/scanner-fixes

Two SCANNER (SCAN > SCANNER) Fix items from the top of CLAUDE.md's Ideas
list. Receive only: nothing here keys the radio or touches tx_guard. One
commit each, each with a test that fails without the change.

## (a) AUTO sticks on "AUTO DV" on an analog FM station

**Cause.** An AUTO channel's search (app/scanner_ui.c `detect`,
app/scanner.c `scanner_detect`) tried each digital decoder in turn and kept
the first one whose "syncs" counter moved. For D-STAR that counter was
`dstar_stats.syncs`, the raw 24-bit bit-sync match (`dstar_demod.c`, two bit
errors allowed). That short pattern turns up in FM voice and in noise, so on
an analog FM channel such as NOAA 162.550 the D-STAR sync ticked up and the
search latched on "AUTO DV". DMR used the same raw demod sync
(`dmr_stats.syncs`); P25/YSF already used validated counters (`units`,
`fichs`).

**Fix.** New module app/scanner_found.c / .h: `scanner_found_count(mode)`
returns only VALIDATED decodes for each mode — frames, data units or
voice/control bursts that passed the decoder's own error checks, which FM
voice and noise cannot raise:

| mode   | counted (found)                              | not counted            |
|--------|----------------------------------------------|------------------------|
| P25    | `units` (NID + decoded NAC)                  | raw `syncs`            |
| DMR    | `voice` + `headers` (BPTC + 5-bit LC CRC)    | raw `syncs`            |
| NXDN   | `voice` + `facchs` (CRC-12)                  | `frames`, SACCH (CRC-6)|
| YSF    | `fichs` (Golay + CRC)                        | raw `syncs`            |
| D-STAR | `voice` + good `headers` (`headers-headers_bad`, FCS ok) | raw `syncs` |

`detect` now compares `scanner_found_count` since the radio came to the
mode, in place of the old `counters()` syncs; `s.det_sync0` became
`s.det_found0`. `counters()` is unchanged and still drives the reception's
kind and the P25 code.

**Tested.** `make test` host test `test_scanner_auto` (new;
TEST_SRC_scanner_auto links the DV modes as test_dv_area does): 23 checks,
0 failed. It feeds each digital receiver, at 24 kHz, (1) a real stream from
the mode's own encoder, (2) a deterministic white-noise stream, (3) an FM
tone, and checks `scanner_found_count`:

- D-STAR: a real stream is found (`dstar_stats.voice > 0`); 15 s of noise
  raises the raw `dstar_stats.syncs` (proving the false sync) but leaves
  `found == 0`; an FM tone leaves `found == 0`.
- DMR and YSF: a real stream is found; the canonical noise leaves
  `found == 0`.
- P25: noise and an FM tone leave `found == 0`.
- NXDN: an FM tone leaves `found == 0` (see the limit below).

Proof it fails without the change: with `scanner_found_count(RADIO_DV)`
reverted to `dstar_stats.syncs`, the D-STAR noise check fails
(`found is 13, not 0`); the test then reports 1 failed.

**Limit (noted for the laptop/radio).** NXDN's per-frame CRCs are short
(SACCH CRC-6, FACCH CRC-12). Pure white noise — harsher than any
band-limited FM station — can clear the CRC-12 a few times over many
seconds, so `found` for NXDN is not guaranteed 0 on arbitrary white noise
the way it is for the strongly-coded modes; the found counter already uses
the strongest NXDN evidence (AMBE voice + CRC-12 FACCH, not the frame hunt
or the CRC-6 SACCH). The reported bug (D-STAR on an FM voice station) is
fully fixed. Not run: on a radio against real analog signals.

## (b) SCANNER bottom line overlaps

**Cause.** The SCANNER.CSV source line (`v.source`, right-aligned) and the
"Nothing heard (receive only)" / "HEARD" line (`v.heard_head`, left) were
both at `top + 122`, so when both texts were long (e.g. no channel list:
"Put a channel list in \IC-705\SCANNER.CSV (docs/SCANNER.md)" beside
"Nothing heard (receive only)") they ran into each other.

**Fix.** `v.source` moved to the status row (`top + 6`, right-aligned),
beside the short amber status word; `v.heard_head` keeps `top + 122` to
itself.

**Tested.** The screen simulator's layout check (tools/test_sim_fit.py,
sim/fit.c, sim/scripts/fit_pages.txt). sim/fit.c gained an "over text"
fault: two labels of one parent that run into each other — FIT_MIN or more
of horizontal overlap AND on the same baseline (vertical centres within
FIT_MIN), so a name stacked over its value (a softkey's two lines) is not
flagged. The SCANNER page was added to fit_pages.txt.

With the fix: `test_sim_fit` 27 checks, 0 failed (all 12 pages, scanner
included). Proof it fails without the change: with `v.source` put back at
`top + 122`, the scanner page reports
`over text ... "Put a channel list in \IC-705\SCANNER.CSV (docs/SCANNER.md)"
by ... "Nothing heard (receive only)"` — 1 fault; the test reports 1 failed.

**How the sim was built here.** This cloud environment has no SDL2 and, more
importantly, no ARM cross-toolchain and no prebuilt shackbox-modes host
library, which app/update.c (merged from cloud/update-radio) needs to link
into the simulator — a pre-existing gap, unrelated to this branch. To run
the fit test the simulator was built headless (`make -C src sim SDL=0`) with
the host library built locally (`cargo build --release -p shackbox-ffi`) and
passed on the link line
(`SIM_LIBS="-Wl,--allow-multiple-definition -lm <lib> -lpthread -ldl"`);
neither the host library nor that link override is committed. The laptop,
which has the simulator set up, runs `python3 tools/test_sim_fit.py` as
usual.

## Not done / not run here

- The full host `make test` and the ARM firmware build were not completed in
  this environment (no ARM cross-toolchain; `make test` is very slow and
  buffers its output). `test_scanner_auto` was built and run directly with
  the same sources the Makefile's TEST_SRC_scanner_auto names, and passes.
- Nothing was tested on a radio.
