# cloud/b4-log-upload — sending the signed log (LOG SEND, the SEND side)

Branch `cloud/b4-log-upload`, continued from `8b92bb16` (the LOG app and
LOG SEND's certificate-loading part). This is the **sending** half of
docs/LOGGING_DESIGN.md C3/C4/B4: sign a batch and send it, with a crash-safe
queue, the service gate, the never-sent rules, the SEND screens, and the
on-radio session that opens a key, builds the request and wipes the secret.

Made-up certificates and Q-prefix calls only; nothing contacted LoTW or any
service; no GPL/LGPL/AGPL source read (TQSL included); no transmit code
changed and the sending code names no transmit entry point; `crates/awards`
and `crates/dxcluster` untouched.

## What this environment built

The checkout has the Rust crates, the firmware C, the host-test harness and
**the LVGL simulator** (`make -C firmware/src sim SDL=0` downloads LVGL and
builds the per-app `*-sim` binaries; `tools/mkfat.py` on `PATH` as
`mkfs.fat`/`mmd`/`mcopy` builds the FAT card images the sim reads). So the
crypto, the FFI, the pure queue, the on-radio session adapter and the LVGL
SEND screens were all built and exercised here; the English and Japanese
screens were rendered and read. The **one real upload** to a live service is
the only piece that is not — and must never be — done here.

## What works (built and host-tested here)

### 1. The signer seam — `crates/tq8`, `crates/shackbox-ffi` (503b66eb, cf8dc084)

- **`p12::rsa_from_pkcs8`** (public): turns the PKCS#8 key DER that
  `seal::open(Cn.SEA, passphrase)` returns back into the signer's
  `RsaPrivate` — the small public key accessor the seam asked for.
- **`writer::build_lotw`**: builds one complete gzip `.tq8` for a batch of
  contacts that share one certificate (ident, tCERT, a tSTATION per changed
  location, a signed tCONTACT each). A service refusal (`check_contact`: bad
  call, a date outside the certificate, an unknown mode, a satellite contact
  missing its name) **holds** that one contact — nothing written, its
  negative code in `outcomes[i]` — while a key/cert that will not parse, or a
  sink error, stops the whole file.
- **FFI**: `sbx_tq8_build_lotw`, `sbx_tq8_multipart`, `sbx_tq8_content_type`,
  `sbx_tq8_upload_reply`, and **`sbx_tq8_p12_cert_der`** (pulls the public
  X.509 DER out of a `.p12` at load time, for the `tCERT` record), declared
  in `shackbox_tq8.h`. Nothing here keys, tunes or sends.

### 2. The certificate DER on the card — `cert_store*` (4e752d95)

The sealed store now keeps the public certificate DER as a new per-slot
file **`Cn.DER`** (unsealed — the certificate is not secret), alongside the
sealed key `Cn.SEA` and the public record `Cn.CRT`. `cert_store_add` writes
`SEA → DER → CRT`, with `CRT` the commit point written last, so a listed
slot always has its DER; a replace writes the three new parts then wipes the
old slot's three; `cert_store_remove` wipes all three. A pre-DER certificate
(key + record, no DER) still loads and lists; the sender reads `NONE` and
simply cannot send LoTW for it. `logsend_ui.c seal_and_store` pulls the DER
with `sbx_tq8_p12_cert_der` while the file password is in hand and wipes the
DER buffer on the way out like the sealed key. **This closes the
certificate-DER gap** the review flagged on `038857cd`: the LoTW adapter can
now read the DER (`cert_store_read_der`) and pass it to `build_lotw`.

### 3. The upload queue — `logsend_queue.{h,c}` (78396b5f)

Pure policy and the `LOG.STA` journal; no LVGL, FFI, card or network, so it
host-tests and ports with the radio. It takes **no secret**, only whether a
login/key is set and whether the link is a CHECKED TLS link.

- **`logsend_decide`**: the gate (step 3) and never-sent (step 5) — master
  off, service off, no checked TLS (LoTW may use the unchecked link only with
  the owner's allowance, since it carries no secret), no login, Club Log's
  missing program key; bad-ADIF, held (typed/coasting) time, a
  repeater/internet/EchoLink/IRLP path (never LoTW), and for LoTW a contact
  with no matching certificate.
- **`LOG.STA`**: append-only `id rev svc state msg`, latest wins, a torn
  final line ignored — SENT-before / DONE-after is crash-safe (a cut leaves
  SENT, which resumes as a resend, never a second DONE). A service STOP latch
  on a bad login until the operator reopens the page.
- **`logsend_resume_action`**, **`logsend_retry_delay_s`** (60/300/1800/
  next power-on), and **`logsend_sta_tally`** (latest state per key, for the
  screen counts).

### 4. The on-radio session — `logsend_send.{h,c}` (b70fbeaa)

The adapter between the queue and the FFI/network. Compiled with
`-Wall -Wextra -Werror=implicit-function-declaration`, using only functions
declared in firmware headers (`memset`, not `lib_memset`).

- **`ls_send` session**: `ls_send_reset` / **`ls_send_wipe`** (a `volatile`
  zero loop over the opened key DER *and* the passphrase) / `ls_send_has_secret`
  / `ls_send_expired` (a 10-minute key life). Every exit — success, each
  refusal, each error path — wipes, and a test drives each exit and asserts
  the buffer holds no secret byte afterward.
- **LoTW**: `ls_lotw_build` opens the seal, reads `Cn.DER`, builds the
  `.tq8` with `sbx_tq8_build_lotw`, writes `Tyymmddn.TQ8` to the card, then
  the multipart POST; `ls_lotw_to_outcome` maps `.UPL.`/`.UPLMESSAGE.`.
- **QRZ / eQSL / Club Log / HamQTH / Wavelog**: `req_qrz`/`req_eqsl`/… build
  one ADIF record or file each over `http_post` with `put_form`/`put_json`
  escaping (QRZ never `OPTION=REPLACE`); `ls_http_reply` reads each service's
  markers into `LSS_OK`/`DUP`/`REFUSED`/`BAD_LOGIN`/`NOANSWER`. These run
  only over a **checked** TLS link; with none, the queue holds them and no
  password or key leaves the radio.
- **Config**: `ls_cfg` (master + per-service switches, all OFF) with
  `ls_cfg_default`/`write`/`parse` (magic `LS` + version + checksum) and
  `ls_cfg_to_queue`.

### 5. The SEND screens — `logsend_ui.c`, EN + JA (25f6f1c6)

Off a **SEND** key on the certificates list:

- a **master** switch and a switch per service, the status beside each
  (ready / needs secure Wi-Fi / needs a login / off), **everything OFF**
  until the owner turns it on;
- the counts line (waiting / sent / done / refused / held) from
  `logsend_sta_tally`;
- the **first-time** page: what is sent and to whom, the amber line that
  repeater/internet/EchoLink/IRLP and unconfirmed-time contacts are not sent
  to award services, and "nothing is sent until you turn it on";
- the **lists**: held (with each contact's reason in plain words) and
  refused.

The screens were rendered in the simulator in **English and Japanese**
(`sim/scripts/app_logsend_send.txt`), every screen read, and the two layout
overlaps found were fixed (the first-time body under the GOT IT key; the
master label under the ON column). All eight renders report **`fit: 0
faults`**. `sscanf` is not a firmware header function, so the list screen
parses its `LOG.STA` lines with a hand-written `line_u` parser and a `seen[]`
dedup, not `sscanf`.

## Tests that actually ran, with their result lines

```
cargo test -p tq8 --release
  lib unit tests        70 passed, 0 failed
  p12_vectors           13 passed, 0 failed
  secrets                1 passed, 0 failed
  writer_vectors         6 passed, 0 failed   (incl. build_lotw_from_sealed_key,
                                               build_lotw_bad_key_is_fatal)
cargo test -p shackbox-ffi (whole lib)
                       242 passed, 0 failed   (incl. send_tests: build_lotw over
                                               the C ABI round-trip, holds a bad call,
                                               cert_der matches opened, multipart+reply)
firmware host tests (host gcc, -Wall -Wextra; logsend_send with
                     -Werror=implicit-function-declaration)
  test_logsend_queue    98 checks, 0 failed
  test_logsend_send    142 checks, 0 failed   (wipe on every exit; the request
                                               builders; the readers via a scripted
                                               HTTP-level fake server: accepted /
                                               refused / no answer / cut / wrong cert /
                                               bad login; the config round-trip)
  test_cert_store       67 checks, 0 failed   (DER written between key and record,
                                               read back, absent for a pre-DER slot,
                                               carried through a replace, wiped on
                                               remove; crash-safety loop covers the six
                                               mutating writes of a replace)
  test_tx_paths      80391 checks, 0 failed   (as strict as before; LOGSEND is in
                                               apps/pages.mk PAGE_APPS, so the per-file
                                               sweep scans logsend_send.c and the whole
                                               app and confirms they name no transmit
                                               entry point, no driver header and no
                                               radio_*() call)
  test_fake_tq8_guard   14 checks, 0 failed   (fake_tq8.c never reaches a radio build)
tools/lang.py gen --check  1 check, 0 failed  (en/ja strings in sync)
simulator renders (make sim SDL=0; LOGSEND-sim)
  English  logsend_send 1_list / 2_first / 3_switches / 4_list   fit: 0 faults
  Japanese (-l -c JA)   1_list / 2_first / 3_switches / 4_list   fit: 0 faults
```

`cargo clippy` on the new Rust is clean. One pre-existing `-Wunused-function`
warning for `str_copy` in `app/cert_store.c` is **not** from this work (it is
unused on `origin` too) and was left untouched (one concern per commit).

Not run here: the full `make test` suite end to end (it runs the whole
firmware test matrix and times out in this sandbox; the individual tests
above were compiled and run directly with the harness flags) and the ARM
build.

## What is NOT done (left for the laptop / radio, as asked)

1. **The radio secure random source** for sealing: `logsend_seal` returns
   `LOGSEND_SEAL_NORNG` and the UI says so until it is wired.
2. **The CONFIRM date** check (a certificate valid-from/to against the
   on-radio date) and the **station location** grid / CQ / ITU zones for the
   `tSTATION` record: the batch builder takes them as given; filling them
   from the radio's own clock and My Station is the radio step.
3. **The one real upload.** The adapter was driven only against the scripted
   fake server here. The first real `.tq8` to LoTW's test/soak path, then two
   or three real contacts, is the owner's own on-radio step (B4.7), never a
   session's.
4. **QRZ / eQSL / Club Log / HamQTH / Wavelog over the air**: built and
   gated, but they need #108's root certificates on the Wi-Fi chip (a checked
   TLS link) before they connect. Until then the queue holds them with the
   reason and nothing leaves the radio.

## How to test on the radio (laptop, with a made-up cert)

1. Seed a made-up Q-prefix certificate through LOG SEND's LOAD flow (a
   made-up `.p12`, sealed on the radio once the secure-random source is
   wired). Confirm `Cn.SEA`, `Cn.CRT` and the new `Cn.DER` are written.
   Log a few made-up Q-prefix contacts: one direct, one via a repeater, one
   with a typed time, one with no matching certificate.
2. Open LOG SEND > SEND with every switch OFF: a Wi-Fi capture shows no
   packet to any log service (C4.3 step 8). The first-time page shows what
   would be sent and to whom.
3. Turn LoTW ON (with the owner's allowance for the unchecked link): the
   direct contact signs from `Cn.DER` + the opened key and uploads to the
   **LoTW test/soak path only**; the repeater, typed-time and no-cert
   contacts show "-" with their reason and are never sent. Confirm the opened
   key DER and the passphrase are gone from RAM after each send (the wipe).
   Time 100 signatures; heap and stack margins; pull the card during a write
   (at most one record lost, `LOG.STA` still reads); power off between SENT
   and the answer (resumes as a resend, never a second upload).
4. `get Cn.SEA` / `Cn.CRT` / `*.TQ8` holding a key are refused over USB and
   Wi-Fi; the bug bundle holds no passphrase or key; the passphrase popup is
   not on the `/screen` mirror and not typeable from the web keyboard.
5. Only after all of that, and only the owner: the **one real upload** of two
   or three new real contacts to LoTW (B4.7), recorded here. Nothing against
   QRZ/eQSL/Club Log/HamQTH/Wavelog until #108's checked TLS link.

## Commits on this branch (all authored and committed by `local`)

- `503b66eb` tq8: the sender seam — public `rsa_from_pkcs8` and `build_lotw`.
- `cf8dc084` ffi: C entry points to send the signed log (build_lotw,
  multipart, reply).
- `78396b5f` logsend: the upload queue's policy and `LOG.STA` journal (C3).
- `b70fbeaa` logsend: the sending side — session wipe, per-service requests,
  states (C3/B2).
- `25f6f1c6` logsend: the SEND screens, switches and lists, English and
  Japanese (C3 step 4/5/7).
- `4e752d95` cert store: keep the public certificate DER on the card
  (`Cn.DER`) — closes the DER gap so LoTW can sign.
- `63a9fc60` test_fake_tq8_guard: allow the guard's own test-runner line (a
  pre-existing false positive; the safety check is unchanged).
