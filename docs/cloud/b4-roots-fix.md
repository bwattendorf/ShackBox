# Wi-Fi root-certificate review: fixes for M1 and M2, plan for M3

Branch `cloud/b4-roots-fix`, off `cloud/b4-wifi-roots`. This fixes the two
Medium findings M1 and M2 from the review (`docs/cloud/b4-review-roots.md` on
`cloud/b4-review-roots`), each in its own commit with a test that fails before
the fix and passes after, and writes a plan only for M3 (no code changed for
M3). Critical/High findings: none in the review, none touched here.

**Nothing here was tried on a radio.** There is no IC-705 and no real
SimpleLink Wi-Fi module in this machine, so every "real module" statement is
the stand-in's behaviour or TI's documented behaviour, not a measured result.
The two fixes keep the feature OFF by default, add no transmit path, and touch
no `tx_guard`, power limit, SWR trip, PA protection, band plan, watchdog,
`RAM_MARGIN`, stack margin or the Transmit-OFF-at-power-on rule. Neither fix
needed any such change, so none was made.

Files changed: `firmware/src/wifi/wifi_roots.c` and its host test
`firmware/src/tests/test_wifi_roots.c`. `tcp_stream.c` was not changed.

---

## M1 — a correctly stored root whose EOF probe errors must still be accepted

**Finding (`wifi_roots.c:165`, review M1).** `read_matches()` confirms the
stored file is not longer than the root by reading one byte at offset
`der_len`; it treated anything but `0` as a mismatch:

```c
if (sl_FsRead(h, (_u32)r->der_len, tmp, 1) != 0)
    ok = 0;
```

The stand-in returns `0` at EOF, so the test passed. On a real NWP a read that
starts at the file length may instead return a negative error
(`SL_ERROR_FS_OFFSET_OUT_OF_RANGE`, which exists in the fetched headers). If it
does, `!= 0` is true, the root is never marked present, so it is rewritten on
every provision (needless serial-flash wear) and `wifi_roots_ca_for_host()`
keeps returning 0, so no CA is ever attached and the feature is silently
defeated. It fails closed (nothing is weakened), but it never works.

**Fix.** A one-byte probe at offset `der_len` returning `0` (EOF) **or** a
negative error both mean "nothing past the end". Only a **positive** byte count
means a byte exists past `der_len`, i.e. the file is too long. So the test is
`> 0`, not `!= 0`:

```c
if (sl_FsRead(h, (_u32)r->der_len, tmp, 1) > 0)
    ok = 0;
```

This keeps the length check exactly as strong (a file longer than `der_len`
still returns a positive count and is rejected and rewritten) while tolerating
a module that errors at the exact-EOF offset. The read is still read-only and
bounded; no limit, lock or default changed.

**Guarding test.** `test_wifi_roots.c` gains a scripted fault `read_eof_err`:
when set, the stand-in's `sl_FsRead` returns that error for a read at/after
EOF instead of 0. `t_eof_returns_error` provisions with
`read_eof_err = SL_ERROR_FS_OFFSET_OUT_OF_RANGE` and asserts all five roots are
written, verified and marked present, and that a second call rewrites nothing.

- Before the fix (commit stage with only the M1 test added):
  `test_wifi_roots   66 checks, 6 failed` — `wifi_roots_provision` returned
  `WIFI_ROOTS_MODULE_ERR` (3) not `WIFI_ROOTS_OK` (1), and
  `wifi_roots_count_present()` was 0.
- After the fix: `test_wifi_roots   66 checks, 0 failed`.

Commit `c44ac811`.

---

## M2 — a failed or short write must abort, leaving the old copy, not commit a partial

**Finding (`wifi_roots.c:189-191`, review M2).** `write_root()` opened each
root fail-safe but always closed with a normal `sl_FsClose(h, 0, 0, 0)`, which
commits the staged file. On a write error, or a short write that staged only
part of the DER, the normal close could commit a truncated or empty file
**over a previously-good root**. The root is still never marked present (the
write returned `< der_len`), so nothing bad is attached and it fails closed —
but the module is left briefly holding a junk file where a good root was, and
the review's durability claim ("a refused write leaves the old copy") was not
actually exercised: `t_write_refused` scripts an all-or-nothing error with
nothing staged, so its normal close committed a zero-length file and the test
passed only because the root was left not-present.

**Fix.** On any write error or short write, close the fail-safe file with TI's
documented **abort** convention — signature `'A'`, length 1 (`fs.h`
`sl_FsClose` note: *"Call the fs_Close with signature = 'A' signature len = 1
for activating an abort action"*) — which discards the staged file and keeps
the module's previous copy. Only a full write is committed with a normal close:

```c
w = sl_FsWrite(h, 0, (_u8 *)r->der, r->der_len);
if (w != r->der_len) {
    sl_FsClose(h, 0, &WIFI_ROOTS_ABORT_SIG, 1);   /* abort: old copy stands */
    LOGW("write %s: w=%ld (aborted)", r->module_name, (long)w);
    return 0;
}
c = sl_FsClose(h, 0, 0, 0);                        /* commit the full copy */
```

Every write stays bounded to the compile-time `der_len` reserved with
`SL_FS_CREATE_MAX_SIZE`; no bound was loosened. This also resolves the review's
L1 (the short-write-then-successful-close window). It changes no limit, lock or
default, and adds no transmit path.

**Guarding test.** `test_wifi_roots.c` gains a scripted short write
(`short_write`: `sl_FsWrite` stages only that many bytes and returns the short
count) and teaches the stand-in's `sl_FsClose` to honour the abort signature
(discard the staging, a successful close). `t_short_write_keeps_old` puts an old
copy of `root_b` on the module, forces every rewrite to short-write, and
asserts the old `root_b` copy is unchanged (not a 2-byte partial), the roots
with no prior copy hold no partial, and a later provision with the short write
cleared finishes the job.

- Before the fix (commit stage with M1 + M2 tests):
  `test_wifi_roots   75 checks, 3 failed` — the old `root_b` copy was replaced
  by a 2-byte partial, and `root_a`/`root_c` held committed 2-byte partials.
- After the fix: `test_wifi_roots   75 checks, 0 failed`.

The existing `t_write_refused` and `t_power_loss_then_finish` still pass
unchanged. Commit `da56a8b2`.

---

## M3 — plan only: a bad cert must stop the connection for every client

**No code was changed for M3.** M3 is a design/expectation gap, not a bug this
branch introduces: provisioning roots does not, by itself, make any client
verify the server. Two things decide that, and both live in **the one shared
point, `firmware/src/wifi/tcp_stream.c`**:

1. **The CA-file attach, in `begin()` (around lines 224–231).** A secure socket
   today sets `SL_SO_SECMETHOD` and `SL_SO_SECURE_DOMAIN_NAME_VERIFICATION` but
   **never attaches a CA file** (`SL_SO_SECURE_FILES_CA_FILE_NAME`). With no CA
   attached the module cannot verify at all, so every secure connect returns
   `SL_ERROR_BSD_ESECSNOVERIFY`. This is the branch note's integration one-liner
   (step 7a): wire `wifi_roots_ca_for_host(host)` into
   `SL_SO_SECURE_FILES_CA_FILE_NAME` here. Until it is wired, a strict client
   refuses **everything** (safe but unavailable) and an unchecked client opens
   anyway — so this one line is the precondition for any verification to happen.

2. **The connect-result decision (around lines 322–341), the single
   enforcement point.** Every client reaches TLS through
   `tcp_stream_open(host, port, secure, utc)`, and the choice of
   open-checked / open-unchecked / refuse is made only here:

   ```c
   } else if (r >= 0 || r == SL_ERROR_BSD_EISCONN ||
              (secure == TCP_STREAM_TLS_UNCHECKED && r == SL_ERROR_BSD_ESECSNOVERIFY)) {
       int ok = secure && r != SL_ERROR_BSD_ESECSNOVERIFY;
       ... state = TCPS_OPEN; checked = ok; ...
   } else {
       end(unverified(r) ? TCPS_NOT_VERIFIED : TCPS_REFUSED, r);   /* refused */
   }
   ```

   The **only** path that opens an unverified connection is
   `secure == TCP_STREAM_TLS_UNCHECKED && r == ESECSNOVERIFY`. Every other
   verification failure — `unverified(r)` covers `ESECSNOVERIFY`,
   `ESECDATEERROR` (expired/clock), `ESECUNKNOWNROOTCA`, `ESECNOCAFILE`,
   `ESECBADCAFILE` — falls to the `else` and becomes `TCPS_NOT_VERIFIED`:
   the socket is closed before a byte is sent. Domain-name verification is set
   in `begin()`, so a wrong-host cert is refused the same way.

**So the refusal already lands in one shared place for every strict
(`TCP_STREAM_TLS`) caller.** "No client can fall back to unchecked" is achieved
by three rules, none of which needs a refusal check inside any caller:

- (a) wire the CA attach once in `begin()` (step 7a), so a valid cert can
  actually verify;
- (b) every client that must be checked passes `TCP_STREAM_TLS` (strict), so a
  bad/expired/wrong-host/unknown-root cert routes to the shared `else` →
  `TCPS_NOT_VERIFIED` → refused;
- (c) `TCP_STREAM_TLS_UNCHECKED` (level 2) is used only at a call site where the
  owner has explicitly accepted no verification and documented why — ideally
  retired entirely once the roots are proven on a radio.

A bad cert is then refused at the shared point for every strict client; the
caller only sees "connection did not open" and shows its own no-data message.

### Every client / path that opens (or will open) a checked connection

Production call sites of `tcp_stream_open` and the known future ones (the only
TLS clients in the firmware; everything else is UDP, plain TCP, card-only, or
not built):

| # | Client / path | Where it opens | Level today | Where the refusal must land |
|---|---|---|---|---|
| 1 | **Winlink gateway list** (`api.winlink.org`, carries the account key) | `apps/winlink/wlgw_run.c:475` | `TCP_STREAM_TLS` (strict) | Already correct. The shared `else` in `tcp_stream.c` → `TCPS_NOT_VERIFIED`, nothing sent. **No caller change.** Needs the CA attach (7a) wired, or it refuses everything (today's state); the account key must never go over an unchecked link, so it must stay strict. |
| 2 | **Winlink CMS "telnet"** (`cms.winlink.org`) | `apps/winlink/wl_run.c:825` | plain (`secure = 0`) | Not TLS; the `;PQ` challenge protects the password (no secret travels). No certificate to check. Leave plain. |
| 3 | **Weather — NWS + SWPC** (`api.weather.gov`, `services.swpc.noaa.gov`) | `apps/weather/wx_fetch.c:114` | `TCP_STREAM_TLS_UNCHECKED` | Switch the `sec` argument to `TCP_STREAM_TLS` (branch note step 7b, owner-gated). Then a bad cert lands in the same shared `else` → refused; `wx_fetch` gets no body and the page shows its existing "why no data" reason. **wx_fetch needs no refusal logic of its own** — only to stop requesting level 2. Precondition: those hosts' roots provisioned, else strict refuses (safe, unavailable). |
| 4 | **Online update** (`shackbox.app`, fetches APP.BIN/BOOT.BIN) | `app/upd_net.c:201` | `TCP_STREAM_TLS_UNCHECKED` | Owner decides (step 7c). Recommend switching to `TCP_STREAM_TLS` for defence-in-depth once `shackbox.app`'s root is provisioned — then the refusal lands at the shared `else`. **Either way, DOCUMENT that the update's integrity is the Ed25519-signed manifest + per-file SHA-256 (`upd_net.h`, `docs/UPDATE_MANIFEST.md`), not the root store** — do not assume #108 makes the update "server-verified." If it stays UNCHECKED, that is a deliberate, documented exception resting on the signed manifest. |
| 5 | **"Who heard me" retrieve** (`wspr.live`, `report.pskreporter.info`) | `app/heard_run.c` — **stub, socket not wired** (its comment says it will use `tcp_stream.h`, secure) | not wired | When wired it MUST open with `TCP_STREAM_TLS` (strict), never level 2, so the refusal lands at the shared `else`. It sends only the user's own call (no secret), but should still be checked. Host map already lists both hosts. |
| 6 | **PSKReporter spotting** | UDP IPFIX (`crates/pskreport`), not `tcp_stream` | n/a | No TLS, no server certificate to verify (UDP, OFF by default, sends only the user's own call). Out of the root store's scope. Listed so it is not mistaken for a checked client. |
| 7 | **POTA** | — none — | n/a | Forbidden by POTA's terms (no third-party API use, recorded in `docs/SERVICES.md`); no firmware contacts `api.pota.app` and none may be added. No TLS client exists. Out of scope. |
| 8 | **Call lookups** (QRZ / HamQTH / RadioID / aprs.fi) and the **DV directory** (`dvref.com`) | not built in this tree (the station-info page #130 is being built elsewhere; this branch adds no lookup) | n/a | Rule for whoever builds them: any HTTPS lookup must open `TCP_STREAM_TLS` (strict), especially any that sends the user's own login or API key — those must be strict, never level 2. The refusal then lands at the shared point. Flag this in #130's review. |

### The named shared point

`firmware/src/wifi/tcp_stream.c` is the one place: the CA attach in `begin()`
(~224–231) and the connect-result decision (~322–341). No caller makes the
open-checked/unchecked/refuse decision itself. So the enforcement is: wire the
CA attach once (7a), make every must-be-checked caller pass `TCP_STREAM_TLS`,
and keep `TCP_STREAM_TLS_UNCHECKED` as a per-call, owner-approved, documented
exception (clients 3–5 above), or retire it.

### Structural hardening to consider (note only, not implemented here)

To stop a *new* caller from silently choosing `TCP_STREAM_TLS_UNCHECKED`, the
owner could make level 2 an explicit allow-list: a small host-test (like
`test_tx_paths` for transmit) that scans production call sites of
`tcp_stream_open` and fails if any passes level 2 except the ones the owner has
listed. That keeps the refusal at the shared point and makes "unchecked" a
visible, reviewed decision. Left as a recommendation; no code changed for M3.

### Related precondition (review M4, not fixed here)

Strict verification needs the module clock set (`tcp_stream.c:216`
`if (secure && utc) set_clock(utc)`, `utc` from GPS). With no GPS fix a strict
connect fails the date check and is refused (safe but unavailable), while a
level-2 caller proceeds. This is pre-existing (review M4) and out of M3's scope;
noted because it decides whether a strict client connects at all.

---

## What was run, and what was NOT

Run on this cloud machine (x86 host gcc), on the branch's last commit:

- `test_wifi_roots` (the changed test), both build configs:
  - `-DWIFI_ROOTS_EMBED` (the five shipped roots): **75 checks, 0 failed.**
  - without it (empty catalog): **65 checks, 0 failed.**
  - the failing-first runs are recorded under M1 and M2 above.
- `wifi_roots.c` compiled standalone with `-Wall -Wextra`: **0 warnings.**
- `python3 firmware/tools/test_tx_paths.py` → **`test_tx_paths: 52291 checks,
  0 failed`** (no transmit path added; as strict as before).
- `python3 firmware/tools/test_stack_depth.py` → **`test_stack_depth.py: 105
  checks, 0 failed`.**
- `python3 tools/test_ca_bundle.py` → **`all CA-bundle tests passed (5 roots,
  7 hosts)`**; `python3 tools/build_ca_bundle.py --check` → **`OK: 5 roots
  validated, 7 hosts mapped.`** (unchanged by these fixes; run to confirm the
  pins and host map still validate).

NOT run here (say which did not run; a check that did not run is not a pass):

- **Nothing on a radio or a real SimpleLink module.** The two fixes address the
  two real-module assumptions M1 and M2 named, but the real
  `sl_FsRead`-past-EOF return value (M1) and the real
  `SL_FS_CREATE_FAILSAFE` roll-back on abort/short write (M2) are confirmed
  only against the stand-in and TI's documentation. Bench steps 3 and 5 in the
  review's "Safest order of bench steps" are the ones that prove them.
- **No ARM build.** `arm-none-eabi-gcc` is absent, so `python3 firmware/build.py`,
  the APP.BIN/RAM-size delta and the `--gc-sections` "no cost when OFF" claim
  were not reproduced. `wifi_roots.c` is plain C and builds clean for the host.
- **The full `make -C firmware/src test`, `cargo test --workspace`, clippy,
  `cargo fmt --check` and the simulator all-pages test** were not run as whole
  suites (no Rust changed and no page added; `make test` also re-fetches
  codec2/FreeRTOS/LVGL). The single changed host test was built and run
  directly with the same flags the Makefile uses for it, and the transmit and
  stack-depth guards were run in full.
- **M3 changed no code**, so there is nothing to test for it; the plan is for
  the owner-gated integration steps 7a–7c and whoever builds clients 5 and 8.
