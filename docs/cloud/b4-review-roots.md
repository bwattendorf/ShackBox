# Independent security review: Wi-Fi root-certificate provisioning (issue #108)

Branch `cloud/b4-review-roots`, off `cloud/b4-wifi-roots`. **Report only; no
code was changed on this branch.** Nothing here ran on a radio: there is no
IC-705, no SimpleLink Wi-Fi module and no real TLS endpoint in this machine,
so every "real module" statement below is a question for Bruce's bench, not a
result.

Scope of the reviewed change (diff `origin/beta4..cloud/b4-wifi-roots`,
HEAD `f294b125`): `firmware/src/wifi/wifi_roots.{c,h}`, the generated
`firmware/src/wifi/wifi_roots_der.h`, the host test
`firmware/src/tests/test_wifi_roots.c`, `tools/build_ca_bundle.py` (adds
`--c-header`), `tools/test_ca_bundle.py`, one line in `firmware/src/Makefile`,
a MANUAL FAQ entry and the branch note. It does **not** touch
`firmware/src/wifi/tcp_stream.c` or wire provisioning into the firmware.

## Bottom line

The code is careful and **fails closed**. It ships OFF, changes no live TLS
path, only ever **adds** trust anchors (it never disables or weakens a check),
writes each root fail-safe and marks a root usable only after reading it back
byte-for-byte, and never names a CA file the module is not confirmed to hold.
I found **no Critical and no High defect introduced by this branch.** The five
pinned roots are the authentic, current published roots (verified below). The
real risks are (a) a handful of **real-module assumptions the simulated tests
cannot prove** — one of which could silently defeat the feature and cause
avoidable flash writes if it is wrong — and (b) a **design/expectation gap**:
provisioning roots does not, by itself, make any of the two `…_UNCHECKED`
clients (WEATHER, the online update) verify the server; each caller's security
level governs that, and only the one strict client (the Winlink gateway)
refuses a bad certificate.

## What I ran, with result lines

All on this cloud machine (x86 host gcc 13, Python 3.13); **no ARM toolchain,
no radio, no network to the real hosts except through the agent proxy.**

- `python3 tools/build_ca_bundle.py --check` → `OK: 5 roots validated, 7 hosts
  mapped.` (rc 0).
- `python3 tools/test_ca_bundle.py` → `all CA-bundle tests passed (5 roots, 7
  hosts).` (rc 0). (The one `FAIL: GTS_Root_R4: SHA-256 mismatch` line printed
  during the run is the tool's own intentional negative test #9, asserting the
  build refuses a wrong pin.)
- Built and ran the host test directly with the fetched SimpleLink headers:
  - with `-DWIFI_ROOTS_EMBED`: `test_wifi_roots   59 checks, 0 failed`.
  - without it (empty catalog): `test_wifi_roots   49 checks, 0 failed`.
  - `wifi_roots.c` compiled standalone with `-Wall -Wextra`: 0 warnings.
- `python3 firmware/tools/test_tx_paths.py` → `test_tx_paths: 52291 checks, 0
  failed` (no transmit path added).
- `python3 firmware/tools/test_stack_depth.py` → `test_stack_depth.py: 105
  checks, 0 failed`.
- **Pin authenticity (independent of the repo's own tooling):** I parsed the C
  byte arrays straight out of `firmware/src/wifi/wifi_roots_der.h` and hashed
  them, then separately downloaded each root from the issuing authority's own
  URL and hashed its DER. All three agree for all five roots:

  | Root | DER bytes | notAfter | SHA-256 (DER) | header==pin==upstream |
  |---|---|---|---|---|
  | ISRG Root X1 | 1391 | 2035-06-04 | `96bcec06…bddf08c6` | ✓ |
  | Amazon Root CA 1 | 837 | 2038-01-17 | `8ecde688…ae98196e` | ✓ |
  | Starfield Services Root G2 | 1011 | 2037-12-31 | `568d6905…e63edab5` | ✓ |
  | GTS Root R1 | 1371 | 2036-06-22 | `d947432a…57a7f4cf` | ✓ |
  | GTS Root R4 (EC P-384) | 525 | 2036-06-22 | `349dfa40…031b3c7d` | ✓ |

  Sources fetched 2026-12-25: `letsencrypt.org/certs/isrgrootx1.pem`,
  `amazontrust.com/repository/{AmazonRootCA1,SFSRootCAG2}.pem`,
  `pki.goog/repo/certs/{gtsr1,gtsr4}.pem`. All five parse as self-signed roots
  with the expiries above. These hashes also match the long-known published
  fingerprints of these roots.

## What I did NOT run / could not verify here

- **Nothing on a radio or a real SimpleLink module.** Every `sl_Fs*`/`sl_*`
  behaviour below is the stand-in's, not the module's.
- **No ARM build** (`arm-none-eabi-gcc` absent): `python3 firmware/build.py`,
  ARM code/RAM size and the `--gc-sections` "no cost when OFF" claim were not
  reproduced. `wifi_roots.c` is plain C and built clean for the host.
- The proxy here re-terminates TLS, so the authority fetches above prove the
  **bytes** are authentic (they hash to the well-known pins) but are not an
  end-to-end TLS-verified download. The hash match is the real assurance.
- `cargo`/clippy/fmt and the simulator all-pages test: not applicable (no Rust
  changed, no page added) and not run.

## Findings

Ranked by severity. None is a defect this branch introduces into a live path;
severities reflect risk once the feature is turned on and wired per the note.

### Critical
None.

### High
None. (The branch ships OFF, touches no live TLS path, adds no transmit path,
never disables the certificate store, and fails closed throughout.)

### Medium

**M1. `read_matches` end-of-file probe assumes `sl_FsRead` past EOF returns 0,
not a negative error.** `firmware/src/wifi/wifi_roots.c:165`
```c
if (sl_FsRead(h, (_u32)r->der_len, tmp, 1) != 0)
    ok = 0;
```
A correctly stored root is confirmed "present" only if a 1-byte read at offset
`der_len` returns exactly 0. The stand-in returns 0 at EOF
(`test_wifi_roots.c:124`), so the test passes. On the real NWP, a read whose
offset equals the file length may instead return a negative error
(`SL_ERROR_FS_OFFSET_OUT_OF_RANGE` or similar). If it does, `!= 0` is true,
`ok` becomes 0, and **every** provision decides the root is wrong: it is
re-written on every call (needless serial-flash wear) and **never marked
present**, so `wifi_roots_ca_for_host()` keeps returning 0 and the feature
never attaches a CA at all. Fails closed (no weakening), but silently defeats
the feature and wears flash. *Confirm the real `sl_FsRead`-past-EOF return
before trusting the read-back; if negative, accept `<= 0` or use
`sl_FsGetInfo` length instead.* The simulated test cannot prove this.

**M2. The test does not actually prove "a refused write leaves the old copy."**
The branch note and `wifi_roots.c:189-191` claim the fail-safe open means a
failed write never replaces a good root. But `write_root` always calls
`sl_FsClose(h,0,0,0)` after the write, and the stand-in commits whatever is
staged whenever close is not scripted to fail
(`test_wifi_roots.c:104-122`). In `t_write_refused`, `sl_FsWrite` returns an
error with nothing staged, yet the subsequent `sl_FsClose` **commits a
zero-length file** in the stand-in; the test still passes only because the root
is left not-present. So the specific claim "the module keeps its previous good
copy when a write is refused" is **not exercised** — only the power-loss path
(`t_power_loss_then_finish`, where close is scripted to discard) models
roll-back. On the real module, whether `open(CREATE|OVERWRITE|FAILSAFE)` +
partial/failed write + normal `close` rolls back to the old copy or commits a
truncated/empty file is unverified. Benign for security (a short/empty file is
caught by `read_matches` and never attached), but the durability claim needs a
real-module test, and a committed-partial would leave the module briefly
holding a junk file over a previously-good root. *On a write error, consider
aborting the fail-safe file rather than closing it normally, and add a test
that scripts a short write (not just an all-or-nothing error).*

**M3. Provisioning roots does not make the `…_UNCHECKED` clients verify; only
the one strict client refuses a bad certificate.** `tcp_stream.c:325-328`
decides "open unchecked" purely from the caller's level
(`secure == TCP_STREAM_TLS_UNCHECKED`), not from whether a CA was attached.
Current callers:
- `firmware/src/apps/winlink/wlgw_run.c:475` — `TCP_STREAM_TLS` (strict);
  a bad/expired/wrong-host/unknown-root cert → refused (`TCPS_NOT_VERIFIED`,
  nothing sent). This is the only client the roots protect.
- `firmware/src/apps/weather/wx_fetch.c:114` — `TCP_STREAM_TLS_UNCHECKED`.
- `firmware/src/app/upd_net.c:201` — `TCP_STREAM_TLS_UNCHECKED` (the online
  update, which fetches APP.BIN/BOOT.BIN).
- `firmware/src/apps/winlink/wl_run.c:825` — plain (CMS telnet), correct.

So after the owner applies the integration one-liner **and turns it on**,
attaching a root changes nothing for WEATHER or the online update: they still
fall back to unchecked on any verification error. Each must have its `sec`
argument changed to `TCP_STREAM_TLS` to benefit. The note handles WEATHER
correctly (its step 6 is an owner-gated switch to the checked path). The
**online update is not called out in the note's integration steps** as
remaining unchecked; its integrity instead rests entirely on the Ed25519-signed
manifest + per-file SHA-256 (`upd_net.h`, `docs/UPDATE_MANIFEST.md`) — a real,
strong control, so this is not an update vulnerability, but the owner should
not assume #108 makes the update "server-verified." *Document that each
`…_UNCHECKED` caller needs its own switch to strict, and that the update's
integrity is the signed manifest, not the root store.*

**M4. Verification is only as good as the module clock, and there is no
indication when the clock is unset.** `tcp_stream.c:217` calls `set_clock`
only `if (secure && utc)`, where `utc` comes from GPS. With no fix (`utc==0`)
the module keeps its own (likely wrong) clock: a strict TLS connect then fails
on the date check and is refused (safe but unavailable), while an `…_UNCHECKED`
client silently proceeds. Root provisioning itself needs no clock (good), but
the feature cannot verify anything until GPS time is set, and a spoofed/garbage
GPS time would break date validation either way. *On the bench, test
verification with (a) no GPS fix and (b) a deliberately wrong clock; consider
surfacing "clock not set — cannot verify" to the user rather than a bare
refusal.* Not introduced by this branch (pre-existing in `tcp_stream.c`).

### Low

**L1. A short write that still closes successfully commits a truncated root
over the previous good one.** `wifi_roots.c:188-195` writes then closes
unconditionally; if `sl_FsWrite` short-writes but `sl_FsClose` succeeds, the
committed file is shorter than `der_len`. `write_root` returns 0 and the root
is not marked present, so it is never attached and is rewritten next provision
(fails closed) — but there is a window where the module holds a partial root.
See M2 for the suggested abort-on-error.

**L2. `read_matches` treats any `sl_FsRead` short read as a mismatch.**
`wifi_roots.c:156-159`: `if (got != chunk …)`. Within file bounds TI's
`sl_FsRead` returns the full amount, so this is normally fine; but a
legitimate short read would be read as "wrong bytes" and trigger a needless
rewrite. Looping until `chunk` bytes are read (or EOF) would be more robust.

**L3. The Starfield Services Root G2 is embedded and provisioned but never
reachable.** The host map (`wifi_roots_der.h`, `wifi_roots_hosts_embedded`)
only ever returns a host's **primary** root; SWPC maps to `amazon_root_ca_1.der`
and nothing maps to `starfield_services_root_g2.der`. So it costs ~1011 B on
the module and is never attached. `roots.json` lists it as SWPC's `alt_roots`,
but `cmd_c_header` emits only `h["roots"][0]`
(`tools/build_ca_bundle.py`, `primary = h["roots"][0]`). Likewise dvref's
rotating GTS anchors (`roots[1:]`) are dropped from the firmware map. Harmless
today (no dvref TLS caller exists; the Amazon chain anchors fine on its primary),
but either drop Starfield from the embedded set to save flash, or extend the
attach logic to try a host's alternates before giving up. The branch note does
flag the dvref rotation caveat.

**L4. `wifi_roots_lost()` must be called on every module restart, and the
integration sketch does not show it wired.** If the module loses its files but
`g_present` still says a root is present, `wifi_roots_ca_for_host` would name a
file the module lacks → `SL_ERROR_BSD_ESECNOCAFILE` → the strict connect is
refused (fails closed, no weakening), but the Winlink gateway would stop working
until the next provision. *Call `wifi_roots_lost()` wherever `wifi.c` detects a
module reset/`sl_Start`.*

**L5. Trust-anchor longevity / renewal is sound, no action now.** Nearest
expiry is ISRG Root X1 (2035-06-04), over nine years out;
`build_ca_bundle.py --warn-days` (default 365) and `test_ca_bundle.py`'s no-drift
check guard against a stale or swapped pin. Noted only so it is on the record:
the renewal path is regenerate-the-header-and-ship-an-update, and the SHA-256
pins make a silent swap fail the build.

## Answers to the specific questions asked

- **Can it damage the module?** Within the modelled API, no. Every write is
  bounded to a compile-time-constant `der_len` (≤1391 B) reserved with
  `SL_FS_CREATE_MAX_SIZE(der_len)`; file names are fixed constants (no path
  traversal, no overwrite of TI system/catalog files); a full flash makes
  `sl_FsOpen` fail and is reported, nothing partial is marked present; writes
  are idempotent (read-back first, write only if missing/wrong), so there is no
  repeated-write wear in normal operation. Every write **is** read back and
  compared byte-for-byte and length-exact before the root is trusted. The two
  caveats are M1 (a wrong EOF assumption would cause a rewrite every provision
  = avoidable wear) and L1/M2 (a short/failed write may briefly commit a junk
  file). Power loss mid-write is handled by `SL_FS_CREATE_FAILSAFE` **as
  modelled**; the real roll-back-at-mount path is unproven here.

- **Are the certificates the right ones?** Yes. All five pins match the
  authentic roots downloaded from each issuer today and the DER embedded in the
  firmware hashes to the same values (table above). Expiries: ISRG Root X1
  2035-06-04, Amazon Root CA 1 2038-01-17, Starfield Services Root G2
  2037-12-31, GTS Root R1 2036-06-22, GTS Root R4 2036-06-22. GTS Root R4 is
  the self-signed EC P-384 trust anchor (correct for a root store), not the
  GlobalSign cross-sign.

- **Does a bad/expired/wrong-host cert stop the connection for every client?**
  No — see M3. It stops only the **strict** `TCP_STREAM_TLS` client (the
  Winlink gateway): expired, wrong-host (domain-name verification is set),
  unknown-root and not-verified all route to `TCPS_NOT_VERIFIED`/refused with
  nothing sent. The two `TCP_STREAM_TLS_UNCHECKED` clients (WEATHER, online
  update) fall back to unchecked regardless of the root store until their
  caller is switched to strict. The feature never makes an unchecked connection
  look checked, and never disables the certificate store anywhere.

- **What if the clock is wrong or not set?** See M4. No GPS fix → clock not set
  → strict connect refused (safe, unavailable), unchecked proceeds; a wrong GPS
  time breaks date validation either way. Provisioning itself needs no clock.

- **Do the tests prove what they claim?** The logic tests are solid and I
  reproduced them (59/49 checks, 0 failed). But because the module is a
  RAM stand-in, these **cannot** prove, and need the real module: whether a
  user-CA DER alone verifies on this NWP or the TI-signed catalog check must be
  disabled for the attached-CA socket (`SWRU455M §7.5.4`); whether the module
  negotiates ECDHE-ECDSA for the P-384 GTS Root R4; the real
  `SL_FS_CREATE_FAILSAFE` roll-back on power loss and on a failed/short write
  (M2/L1); `SL_FS_CREATE_MAX_SIZE` behaviour when overwriting an existing file
  with a different size (`t_wrong_size_rewritten`); and the `sl_FsRead`-past-EOF
  return value (M1). The embedded-root test checks shape only; authenticity is
  covered by `test_ca_bundle.py` + the pins, which I re-verified independently.

## Safest order of bench steps, and how to undo each

Preconditions: Transmit OFF (this feature touches no transmit path, but keep
the usual bench discipline), Wi-Fi joined, GPS time set, and a backup of the
module's current file system taken first if a tool exists (`sl_FsGetInfo`
listing at least). Build with `-DWIFI_ROOTS_ENABLE=1 -DWIFI_ROOTS_EMBED` (or
add the SET toggle). Do the reversible, read-only and single-host steps before
touching WEATHER's live behaviour.

1. **ARM build + size check.** `python3 firmware/build.py` with the two defines;
   confirm it links and record the APP.BIN delta and `RAM_MARGIN`. *Undo:*
   rebuild without the defines (default = OFF, zero cost).
2. **Provision and read back (reversible).** From the Wi-Fi task call
   `wifi_roots_provision(&n)`: expect `WIFI_ROOTS_OK`, `n==5` the first time
   and `0` on an immediate second call (idempotent). Confirm five DER files
   with the right sizes via `sl_FsGetInfo`. **This is the first step that
   writes the module.** *Undo:* delete the five `*.der` files
   (`sl_FsDel`), or restore the saved file-system listing; the files are user
   files, so removing them returns the module to its prior trust set.
3. **Confirm M1 before trusting the result.** Check that a freshly provisioned
   root reads back as present (`wifi_roots_present`/`wifi_roots_count_present`
   == 5). If count stays below 5 on a module that clearly holds the files, M1
   is real: fix the EOF probe before going further. *Undo:* none needed
   (read-only).
4. **One strict host, no live-path change.** On a scratch socket only, attach
   `isrg_root_x1.der` and open TLS to `api.weather.gov`; confirm it verifies
   (no `ESECSNOVERIFY`). If it fails with the catalog error, try the
   catalog-disable option (`SWRU455M §7.5.4`) **for that attached-CA socket
   only** and re-test. Keep the WEATHER page on its existing unchecked path
   throughout. *Undo:* close the scratch socket; nothing persistent changed.
5. **Power-loss durability (M2).** Provision, then pull power mid-write;
   restart and provision again; confirm no partial/empty `*.der` remains and
   the job finishes (`n` back to 5 present). *Undo:* delete any junk file left
   and re-provision.
6. **ECDSA anchor.** Repeat step 4 for `report.pskreporter.info` with
   `gts_root_r4.der` to confirm the module does ECDHE-ECDSA / P-384. *Undo:*
   as step 4.
7. **Only after 4–6 pass reliably, the owner-gated live changes** (separate,
   each its own commit and each individually revertible):
   a. Wire the `tcp_stream.c` attach one-liner (still inert while
      `wifi_roots_enabled()` is 0). *Undo:* revert the one commit.
   b. Switch WEATHER (`wx_fetch.c:114`) to `TCP_STREAM_TLS` and retire the
      `TCP_STREAM_TLS_UNCHECKED` exception. *Undo:* revert to
      `TCP_STREAM_TLS_UNCHECKED`; WEATHER returns to the labelled-unchecked
      path and keeps working.
   c. Decide separately whether the online update (`upd_net.c:201`) should move
      to strict; if not, document that its integrity is the signed manifest.
      *Undo:* revert the sec argument.

Turning the whole feature off again is a single step at any time: build without
`-DWIFI_ROOTS_ENABLE` (or `wifi_roots_set_enabled(0)`), which makes
`wifi_roots_provision` a no-op and `wifi_roots_ca_for_host` return 0, so
`tcp_stream.c` behaves exactly as today. The `*.der` files already on the
module are harmless if left (they are only ever consulted when a socket names
them) but can be deleted with `sl_FsDel` to fully restore the module.

## Review hygiene

Report-only: no firmware, tool, test or `tcp_stream.c` byte was changed on this
branch; the only new file is this report. Commits authored and committed as
`local <local@localhost>`. All results above are from this cloud machine; the
radio/module behaviour (M1, M2, L1, and the catalog/ECDSA questions) is
untested here and must be confirmed on Bruce's bench.
