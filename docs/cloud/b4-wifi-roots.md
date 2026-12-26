# Root certificates on the Wi-Fi module: the firmware side (issue #108)

## Now (2026-12-26, branch b4-lotw-root): connected, and still OFF by default

The rest of this page is the first step's own record, from before anything used
the code. What changed:

- **SET > WLAN Set > Root certificates** (settings byte 923, `wifi_roots`), OFF
  by default and after a reset. Its page says what ON does: it writes six
  public certificates (6104 bytes) to the Wi-Fi chip's own storage.
- **OFF is what it was.** Nothing is written, no CA file is named, and a
  connection asks the module for the same things in the same order as before:
  `tests/test_tls_roots.c` compares every call with a record made by the
  `tcp_stream.c` from before the change.
- **ON:** the Wi-Fi task writes the roots once after the module starts, before
  it opens any connection (`wifi_roots_poll`); a root that is there and right is
  read and left alone. Then a `TCP_STREAM_TLS` connection names the root of its
  host (`SL_SO_SECURE_FILES_CA_FILE_NAME`), after the name's check is set. Two
  programs open such connections: LOG SEND (`lotw.arrl.org`) and the Winlink
  gateway list (`api.winlink.org`).
- **Three tries.** A root that does not read back as it was written is written
  again at the next start of the module, and each program that is started starts
  it. After three starts at which something was written, nothing is written any
  more until the row was OFF or the power was. What is there is still read and
  used, and the row says "given up after 3 tries". The count goes from program
  to program in the last bytes of the launch block (`lib/launch.h`).
- **Names.** Every file is `shackbox_....der`: the module's storage is one
  folder, and other programs (Icom's) may write there too. A test build before 2026-12-26 wrote
  the same files without `shackbox_`; they are not used and not deleted.
- **Only ever stricter.** With a root named, a module that refuses the option
  for the name's check gets no connection at all. The date is checked as before.
  Nothing in ShackBox names `SL_SO_SECURE_DISABLE_CERTIFICATE_STORE`.
- **WEATHER and the online update** (`TCP_STREAM_TLS_UNCHECKED`) never name a
  root, ON or OFF, so a root can not break them.
- `WIFI_ROOTS_EMBED` is on in the ARM build, for ShackBox and for every app with
  the Wi-Fi task. An app reads the same settings byte.
- **CHECK LINK** in LOG SEND (and `logsend link` over USB) connects to
  `lotw.arrl.org`, checks it, closes and says YES or the reason with the
  module's error number. It sends no request.

### If the catalog refuses our root

The module has a list of known roots of its own, signed by TI (the "certificate
store"). If a CA file is read and its root is not in that list, the module
should answer **-468**, `SL_ERROR_BSD_ESECUNKNOWNROOTCA` (from TI's header; not
seen on a radio). ShackBox then sends nothing
and says so in the log and on the page. What TI documents for that case:

1. A newer list from TI, with TI's signature, written to the module. It keeps
   every check. It is Icom's module: that is the owner's decision, after a test.
2. Another root of the same server that is in the list.
3. The socket option that turns the list's check off for one connection
   (SWRU455M 7.5.4). It takes a check away, so ShackBox does not do it.

What was not tried: all of this on a real module.

---

Cloud task, branch `cloud/b4-wifi-roots` (off `beta4`). This is the firmware
side of issue #108: the code that writes the public root certificates to the
IC-705's TI SimpleLink Wi-Fi module so it can verify a TLS server, written and
tested against a **simulated module**, and **OFF by default**. It builds on the
earlier research and PC tool (`docs/cloud/root-certs.md`, `tools/ca_roots/`,
`tools/build_ca_bundle.py`), which this branch extends with a C-header
generator. No radio, no network, no secret, no personal data. Nothing writes to
a real module and nothing weakens a certificate check.

Supersedes nothing in CLAUDE.md. The open radio questions in
`docs/cloud/root-certs.md` still stand and are the reason this ships OFF.

## Why, in one paragraph

ShackBox's HTTPS clients (the site / online update, WEATHER, SWPC space
weather, the Winlink gateway list, PSKReporter retrieve, wspr.live, DVRef) run
on the Wi-Fi module, which does TLS 1.2 itself and checks the server against
the root certificates it holds. Today it holds none of the roots those hosts
chain to, so `firmware/src/wifi/tcp_stream.c` reports "server NOT checked" and
the WEATHER page keeps an unchecked link (`TCP_STREAM_TLS_UNCHECKED`). Issue
#108 is to put the public roots on the module so it can verify the server and
the unchecked path can be retired. This branch provides the provisioning code.

## Design

### How the module holds a root (from the research, confirmed in the headers)

The module is a TI SimpleLink NWP. A user root CA is a **DER** file on the
module's own serial-flash file system, attached per socket with
`sl_SetSockOpt(sd, SL_SOL_SOCKET, SL_SO_SECURE_FILES_CA_FILE_NAME, "name.der",
len)` (option 32; SimpleLink secure files must be DER, SWRU368C). The firmware
already sets `SL_SO_SEC_METHOD_TLSV1_2` and
`SL_SO_SECURE_DOMAIN_NAME_VERIFICATION` and sets the module's clock from the
GPS before a secure connect (`tcp_stream.c`). The TI FS API this code uses —
`sl_FsOpen`, `sl_FsWrite`, `sl_FsClose`, `sl_FsRead`, and the
`SL_FS_CREATE | SL_FS_OVERWRITE | SL_FS_CREATE_FAILSAFE | SL_FS_CREATE_MAX_SIZE`
open flags — is in the fetched driver headers
(`third_party/simplelink/.../fs.h`, `sl_socket.h`).

### Which roots, for which hosts, and their size

From `tools/ca_roots/roots.json` (pins and host map; research in
`docs/cloud/root-certs.md`). DER sizes:

| Root | Key | DER | notAfter | Hosts that need it |
|---|---|---|---|---|
| ISRG Root X1 | RSA 4096 | 1391 B | 2035-06-04 | shackbox.app, api.weather.gov, wspr.live, dvref.com |
| Amazon Root CA 1 | RSA 2048 | 837 B | 2038-01-17 | services.swpc.noaa.gov, api.winlink.org |
| Starfield Services Root G2 | RSA 2048 | 1011 B | 2037-12-31 | (alternate anchor for the Amazon chain) |
| GTS Root R1 | RSA 4096 | 1371 B | 2036-06-22 | dvref.com (Cloudflare Google RSA leaf) |
| GTS Root R4 | EC P-384 | 525 B | 2036-06-22 | report.pskreporter.info, dvref.com (Google ECDSA leaf) |

All five = **5135 B**; the essential hosts need only ISRG + Amazon + GTS R4 =
**2753 B**. These are tiny, so this build embeds all five (when the feature is
compiled in) and writes the ones hosts need.

No TLS, so no root, for: the PSKReporter spot **upload** (plain UDP IPFIX) and
the Winlink CMS **mail** login (CMS telnet, the `;PQ` challenge keeps the
password off the wire).

### Renewal

The nearest expiry is ISRG Root X1, **2035-06-04** — over nine years out; none
expires within any beta/release horizon. `tools/build_ca_bundle.py --check`
warns if any root falls inside `--warn-days` (default 365). CAs publish
successor roots years ahead; when one does, refresh `tools/ca_roots/`, run
`tools/build_ca_bundle.py --c-header firmware/src/wifi/wifi_roots_der.h` to
regenerate the embedded table, and ship an update. The SHA-256 pins make a
silent swap impossible, and `test_ca_bundle.py` fails if the committed header
drifts from the pins. On the radio, provisioning is idempotent and verifies by
read-back, so a new or changed root is written on the next provision and an
unchanged one is left alone.

### What happens if power is lost halfway (the task's question)

Each root is written with `SL_FS_CREATE_FAILSAFE`. The module keeps the
previous good copy of a file until a write is committed on close, and rolls a
half-written copy back on the next mount, so a power loss mid-write leaves the
**old** root (or none) — never a usable partial or corrupt root. On top of
that, this code never trusts a write it did not verify: a root is marked
present only after its full bytes are **read back and compared equal** (and the
stored length matches exactly). So after any interruption the next
`wifi_roots_provision()` sees the root still missing / wrong and writes it
again; a root already correct is skipped. Writes are independent and order
does not matter, so the job always finishes by re-running. The "which roots are
present" record is derived from the module itself (read-back), never from a
separate flag that a crash could leave out of step.

This is tested: `t_power_loss_then_finish` cuts power on every close for one
call (nothing commits, the module holds no partial file, nothing is marked
present), then restores power and the next call writes all three and marks
them present.

### OFF by default, and never weakening a check

- `wifi_roots_enabled()` is **0** until the owner opts in: a build with
  `-DWIFI_ROOTS_ENABLE=1`, or a future SET toggle calling
  `wifi_roots_set_enabled(1)`. While disabled, `wifi_roots_provision()` does
  nothing and `wifi_roots_ca_for_host()` returns 0, so nothing is written to
  the module and no CA file is named.
- Actually writing to the module's storage therefore needs the owner's
  explicit yes. This branch does **not** turn it on and does **not** touch the
  live TLS path in `tcp_stream.c`, so a normal build behaves exactly as before
  (the existing `test_tcp_stream` is unchanged and still passes).
- The default ARM build compiles `wifi_roots.c` with an **empty** catalog
  (`WIFI_ROOTS_EMBED` undefined), so the 5 KB of DER and the table are not in
  APP.BIN and `--gc-sections` drops the unused code: no flash or RAM cost, no
  `RAM_MARGIN` / stack-margin change.
- This module only **adds** trust anchors. It never calls
  `SL_SO_SECURE_DISABLE_CERTIFICATE_STORE` and never changes domain-name
  verification; a server the module cannot verify is still refused by
  `tcp_stream.c` as before. Attaching a CA file can only make verification
  succeed for a real, correctly-chained server — it cannot make an unchecked
  connection look checked.

Since then (b4-lotw-root, 2026-12-26) `tcp_stream.c` believes the module only
when it took every option: on a `TCP_STREAM_TLS` link a refused clock, TLS
method, server name or CA file ends as `TCPS_NOT_VERIFIED`, and so does the
answer "already connected" (EISCONN, -106) to the first look, which says
nothing of a check. If a radio shows that the module gives -106 for a good
link, that is where to look.

### The integration that is NOT done here (needs the radio / owner)

Two small, owner-gated steps complete the feature once the module behaviour is
confirmed on Bruce's radio. They are written out so they are one-liners, but
left out of this branch so the live TLS path is untouched:

1. In `tcp_stream.c`, after the two secure sock-opts, attach the host's CA file
   **only when enabled and the root is confirmed present** (so a file the
   module lacks is never named):

   ```c
   if (wifi_roots_enabled()) {
       const char *ca = wifi_roots_ca_for_host(host);   /* 0 unless present */
       if (ca)
           sl_SetSockOpt(sd, SL_SOL_SOCKET, SL_SO_SECURE_FILES_CA_FILE_NAME,
                         ca, (SlSocklen_t)strlen(ca));
   }
   ```
   This is strictly additive (default-off); `wifi_roots_ca_for_host` returns 0
   while disabled, so the change is inert until the owner turns it on.

2. Retiring the WEATHER `TCP_STREAM_TLS_UNCHECKED` exception. Leave it until a
   radio test shows api.weather.gov verifies with ISRG Root X1 attached; then
   WEATHER uses the normal checked path. This is a safety-relevant change, so
   it is the owner's call on the radio, not this cloud branch's.

A runtime SET toggle ("Verify TLS with shipped roots", OFF) would call
`wifi_roots_set_enabled()` and `wifi_roots_provision()` from the Wi-Fi task.
It needs one free settings byte (reserve from `firmware/docs/SETTINGS_MAP.md`
when built); this branch does not wire `settings.*`.

## Files

- `firmware/src/wifi/wifi_roots.h` / `wifi_roots.c` — the provisioner and the
  host→CA lookup. Talks to the module only through `sl_Fs*`; no transmit path,
  no card read, no FreeRTOS task of its own.
- `firmware/src/wifi/wifi_roots_der.h` — generated, committed; the embedded DER
  table and host map, compiled in only under `WIFI_ROOTS_EMBED`.
- `firmware/src/tests/test_wifi_roots.c` — host test against a simulated module
  file system.
- `tools/build_ca_bundle.py` — adds `--c-header` (emit `wifi_roots_der.h`).
- `tools/test_ca_bundle.py` — adds the no-drift / content checks for the header.
- `firmware/src/Makefile` — registers the `wifi_roots` host test and adds
  `wifi/wifi_roots.c` to the ARM build (WIFI list).

## Kit calls / settings added

None in the app kit (this is base-radio Wi-Fi plumbing, not a card app). No
settings bytes wired; one would be reserved when the SET toggle is built (see
above). No transmit path (`test_tx_paths` unchanged, 0 failed).

## Tests — exact results (PC only; no radio, no ARM toolchain in this machine)

- `firmware/src/tests/test_wifi_roots.c`: **59 checks, 0 failed** (built with
  `-DWIFI_ROOTS_EMBED`, so the five real shipped roots are checked too; 49
  checks without it). Covers: the OFF gate (nothing written, no CA named),
  a fresh provision of three roots with read-back verify, idempotency (a
  second call writes nothing), a root already present left alone, a
  wrong-bytes and a wrong-size stored file rewritten, a module write error
  reported with nothing marked present, power loss mid-write (no partial file,
  then a later call finishes), the host→CA map, `wifi_roots_lost()` forgetting,
  an empty catalog, and the embedded five-root table and its host map.
- `tools/test_ca_bundle.py`: **passes** (5 roots, 7 hosts), now including that
  `--c-header` names every root array/DER file and host, and that the committed
  `firmware/src/wifi/wifi_roots_der.h` matches a fresh generation byte for byte
  (no drift from the pins).
- `firmware/src/tests/test_tcp_stream.c`: **130 checks, 0 failed** (unchanged;
  confirms the live TLS path is not touched).
- `tools/test_tx_paths.py`: **52291 checks, 0 failed** (no new transmit path).
- `tools/test_stack_depth.py`: **105 checks, 0 failed**.
- The whole `make -C firmware/src test` ran: `test_wifi_roots 59 checks, 0
  failed` and `test_tcp_stream 130 checks, 0 failed` came through the real
  harness. The run also showed failures in `test_fat`, `test_transfer`,
  `test_replay`, `test_meter_draw`, `test_layout_mem`, `test_card_check` and
  `test_bug_report` — all caused by this cloud machine, not by this change:
  `mkfs.vfat` is not installed (the FAT/card-image tests), the AddressSanitizer
  runtime is not preloaded (status 86), and the shackbox-modes Rust PC library
  was not built (the "did not build" ones). None of them touch wifi or the
  files in this branch.

## Not done / not tested

- **Nothing on a radio.** The proxy in this cloud machine re-terminates TLS and
  there is no module, so the real questions from `docs/cloud/root-certs.md`
  remain: whether a user CA DER alone verifies on this NWP or the TI-signed
  catalog check must be disabled; whether the module's shipped catalog already
  lists any of these roots; that the module negotiates ECDHE-ECDSA for the
  P-384 GTS Root R4; and the actual flash write (needs the owner's OK).
- **No ARM build run here**: `arm-none-eabi-gcc` is not installed in this
  machine, so `python3 firmware/build.py` and the ARM-only stack/size numbers
  were not produced. `wifi_roots.c` is plain C built clean on the host with
  `-Wall -Wextra`; the `sl_Fs*` symbols it calls come from TI's `fs.c`
  (already in the ARM `SL_FILES`). This must be built for ARM before the radio
  steps.
- `cargo test --workspace`, clippy and `cargo fmt --check` were **not re-run**:
  this branch changes no Rust (`.rs`) file, only C, the Makefile, two Python
  tools and docs, so the workspace result is beta4's. The simulator all-pages
  test was not run either (no page was added; the feature draws no screen).
- The feature stays OFF; the two integration one-liners and the SET toggle are
  not applied, by design.
- `dvref.com` rotates its leaf across three anchors; a single attached CA file
  gives one anchor, so dvref verification may need the socket retried with
  another CA (or dvref left on best-effort). dvref is a convenience, not a
  release host.

## To test it on the radio (when the owner is ready)

1. Build with `-DWIFI_ROOTS_ENABLE=1 -DWIFI_ROOTS_EMBED` (or add the SET toggle
   and turn it on). Load on the radio with Wi-Fi joined and the GPS time set.
2. From the Wi-Fi task, call `wifi_roots_provision(&n)`; expect `WIFI_ROOTS_OK`
   and `n` = 5 the first time, 0 after. Confirm five DER files on the module
   (`sl_FsGetInfo`) with the right sizes.
3. Wire the `tcp_stream.c` attach (one-liner above) and open a TLS connection
   to api.weather.gov; confirm it now verifies (no `ESECSNOVERIFY`) with the
   WEATHER page still on the unchecked path as a fallback.
4. If step 3 fails with the catalog error, try the documented
   catalog-disable option per SWRU455M §7.5.4 **for the attached-CA socket
   only**, and re-test; record the result.
5. Pull power during a provision (interrupt the write), restart, provision
   again; confirm no partial file and that it finishes.
6. Only after api.weather.gov verifies reliably, retire the WEATHER unchecked
   exception (owner's decision).
