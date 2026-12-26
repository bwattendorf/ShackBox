# cloud/b4-log-upload — sending the signed log (LOG SEND, the SEND side)

Branch `cloud/b4-log-upload`, continued from `8b92bb16` (the LOG app and
LOG SEND's certificate-loading part). This is the **sending** half of
docs/LOGGING_DESIGN.md C3/B4: sign a batch and send it, with a crash-safe
queue, the service gate, and the never-sent rules.

Made-up certificates and Q-prefix calls only; nothing contacted LoTW or any
service; no GPL/LGPL/AGPL source read (TQSL included); no transmit code
changed; `crates/awards` and `crates/dxcluster` untouched.

## What this environment could and could not build

The cloud checkout has the Rust crates, the firmware C and the host-test
harness, but **not LVGL** (`firmware/src/third_party/lvgl` is absent and
there is no submodule), so the **simulator does not build here**. The
crypto, the FFI and the pure queue are therefore built and host-tested; the
LVGL SEND screens, their English/Japanese strings and the simulator
pictures are the laptop step (as the certificate part's screens were), and
so is the one real upload. `tools/mkfat.py` is present but no `mkfs.fat`/
`mtools`, so the card-image tests are a laptop step too.

## What works (built and host-tested here)

### 1. The signer seam — `crates/tq8`, `crates/shackbox-ffi` (commit 503b66eb, cf8dc084)

- **`p12::rsa_from_pkcs8`** (public): turns the PKCS#8 key DER that
  `seal::open(Cn.SEA, passphrase)` returns back into the signer's
  `RsaPrivate`, the same parse `p12::open` does for the `.p12` key bag — the
  "small public key accessor" the seam asked for.
- **`writer::build_lotw`**: builds one complete gzip `.tq8` for a batch of
  contacts that share one certificate (ident, tCERT, a tSTATION per changed
  location, a signed tCONTACT each). The service's own refusals
  (`check_contact`: a bad call, a date outside the certificate, an unknown
  mode, a satellite contact missing its name) **hold** that one contact — it
  writes nothing and its negative code is reported in `outcomes[i]` — while a
  key or cert that will not parse, or a sink error, stops the whole file.
- **FFI** (`sbx_tq8_build_lotw`, `sbx_tq8_multipart`,
  `sbx_tq8_content_type`, `sbx_tq8_upload_reply`), declared in
  `shackbox_tq8.h`: the C queue opens the seal with `sbx_tq8_open_seal` (it
  was already there), builds the `.tq8` for a batch of `sbx_tq8_item`
  (a contact + its station location as `ptr`/`len` ASCII fields), wraps the
  one `upfile` multipart POST and reads the `.UPL.` / `.UPLMESSAGE.` reply.
  Nothing here keys, tunes or sends.

### 2. The upload queue — `firmware/src/apps/logsend/logsend_queue.{h,c}` (commit 78396b5f)

Pure policy and the `LOG.STA` journal; no LVGL, FFI, card or network, so it
host-tests and ports with the radio. It takes **no secret**, only whether a
login/key is set and whether the link is a CHECKED TLS link.

- **`logsend_decide`**: steps 3 (the gate) and 5 (never-sent) in one place —
  master off, service off, no checked TLS (LoTW may use the unchecked link
  only with the owner's allowance, since it carries no secret), no login,
  Club Log's missing program key; and bad-ADIF, held (typed/coasting) time,
  a repeater/internet/EchoLink/IRLP path (never LoTW; another service only
  if the operator allowed log-only there), and for LoTW a contact with no
  matching certificate.
- **`LOG.STA`**: append-only `id rev svc state msg` lines, latest wins, a
  torn final line ignored — so SENT-before / DONE-after is crash-safe (a cut
  leaves SENT, which resumes as a resend, never a second DONE). A
  service-level STOP/CLEAR latch: a bad login stops the whole service until
  the operator reopens its page.
- **`logsend_resume_action`** (WAITING send / SENT resend / else skip) and
  **`logsend_retry_delay_s`** (60, 300, 1800, then next power-on).

## Tests that actually ran, with their result lines

```
cargo test -p tq8 --release
  lib unit tests        70 passed, 0 failed
  p12_vectors           13 passed, 0 failed
  secrets                1 passed, 0 failed
  writer_vectors         6 passed, 0 failed   (incl. build_lotw_from_sealed_key,
                                               build_lotw_bad_key_is_fatal)
cargo test -p shackbox-ffi send_tests
                         3 passed, 0 failed   (build_lotw over the C ABI: gzip
                                               magic + outcome 0; a bad call held;
                                               multipart body + accepted/rejected reply)
firmware host tests (host gcc)
  test_logsend_queue    93 checks, 0 failed
  test_tx_paths      80278 checks, 0 failed   (as strict as before; covers the
                                               new files, which name no transmit entry point)
```

`cargo clippy -p tq8` / `-p shackbox-ffi`: no warnings from the new code
(one pre-existing warning in `tq8`'s `p12_vectors` test, untouched). The new
C module and test compile clean under the harness `-Wall -Wextra`.

Not run here (need the missing tools): the full `make test` suite, the
simulator, the FAT card-image tests, and the ARM build.

## What is NOT done, and why

1. **The LVGL SEND screens** (step 4): the SEND page, one switch per service
   and the master switch, the lists (waiting / sent / accepted / refused /
   held-with-reason), and the first-time page saying what is sent and to
   whom, everything OFF until the owner turns it on. **Not built**: LVGL is
   not in this checkout, so nothing LVGL compiles or screenshots here.
   `logsend_ui.c` already has the certificate screens; the SEND screens hang
   off a SEND key on `SC_LIST` and drive `logsend_queue` + the adapter below.
2. **English and Japanese strings and the simulator pictures** (step 7):
   coupled to the screens (the language check wants every `str_id` a screen
   uses), so they are the same laptop step. The reason enums (`LSH_*`), the
   service names and the state words are the keys the UI turns into text.
3. **The real LoTW / HTTP adapter** that drives the FFI over the kit: read
   `Cn.SEA`, `sbx_tq8_open_seal` → PKCS#8 DER in RAM, `cert_pick` the
   certificate, gather the batch, `sbx_tq8_build_lotw`, write `Tyymmddn.TQ8`
   to the card, `sbx_tq8_multipart`, POST over the kit's **checked** TLS
   socket, `sbx_tq8_upload_reply`, then the `LOG.STA` state. **Not built**:
   it needs the kit TLS socket and the card, which are radio pieces; and the
   opened key DER and the passphrase must be **wiped on every way out** (as
   the load flow already wipes its secrets in `logsend_load.c`), which is an
   on-radio behaviour to add with the adapter.
4. **QRZ, eQSL, Club Log, HamQTH, Wavelog** adapters: the queue already
   **gates** them (HELD with the reason until there is a checked TLS link and
   a login; Club Log also HELD for the missing program key), so with no
   checked link no password or key leaves the radio. Their request builders
   (each is one ADIF record or file over `TCP_STREAM_TLS`) and the reply
   readers are the adapter step, after #108's root certificates.
5. **The fake server for the adapter tests** at the HTTP level: the queue's
   state machine is already exercised by a scripted fake server in
   `test_logsend_queue.c` (accepted / rejected / no answer / cut / wrong
   cert / bad login). A card/FAT-level fake and the per-service HTTP fakes
   go with the adapter on the laptop.

## Open correctness gap: the certificate DER is not kept on the card

`sbx_tq8_build_lotw` (and `writer::build_lotw`) **requires the certificate's
X.509 DER** for the `tCERT` record of the `.tq8` (docs/LOGGING_DESIGN.md
B4.2). The sealed store keeps only the sealed **key** (`Cn.SEA`) and the
**public fields** (`Cn.CRT` = `cert_rec`: call, entity, dates, serial,
profile); it does **not** keep the DER (`cert_store.{h,c}`,
`cert_store_card.c`, and the load flow `logsend_load.c` / `cert_store_add`,
which is given only the record and the sealed key). So on the radio the
adapter can open the key but has no certificate DER to pass to
`build_lotw`, and LoTW cannot actually be signed and sent yet.

This was verified on `b70fbeaa` (nothing in `apps/logsend/` or `cert_store*`
reads or writes a cert DER). It must be closed before the LoTW adapter can
work, by keeping the DER at load time. Least-disruptive options:

- a new per-slot file `Cn.DER` (public, unsealed — the certificate is not
  secret), written from `opened.cert_der` when the certificate is loaded
  (`logsend_load` / `cert_store_add` gains the DER), and read by the adapter
  with an `io->read_cert_der`; or
- seal the DER together with the key in `Cn.SEA` (changes the already-merged
  seal format and the `sbx_tq8_p12_seal` FFI, so more disruptive).

The first is recommended. It touches the merged certificate-loading code, so
it is a coordinated change, not a drive-by.

## The exact next step (next firing / laptop)

Build the adapter and the SEND screens, in this order, in an environment
with LVGL and `mkfs.fat`:

1. `apps/logsend/logsend_send.c` (pure where it can be): the per-service
   request/answer glue that turns a `logsend_queue` decision into
   `LOG.STA` writes, using the FFI for LoTW (open_seal → build_lotw →
   multipart → upload_reply) and a `TCP_STREAM_TLS`-only socket for the
   rest. Wipe the opened key DER and the passphrase on every way out, each
   tested (as `logsend_load` tests its wipes).
2. The SEND screens in `logsend_ui.c` off a SEND key on the CERTIFICATES
   list: the master switch, a switch per service, the waiting/sent/
   accepted/refused/held lists with each held contact's reason in plain
   words, and the first-time "what is sent and to whom" page. EVERYTHING
   OFF until the owner turns it on.
3. English + Japanese strings for the `LSH_*` reasons, the service names
   and the state words; a simulator script `app_logsend_send.txt` and a
   picture of every SEND screen, each read and any overlap/cut-off fixed.
4. `test_tx_paths` must keep covering `logsend_send.c` and stay strict.

## How to test on the radio (laptop, with LVGL / mkfs.fat / a made-up cert)

1. Seed `\SHACKBOX\CONFIG\TQ8` with a made-up Q-prefix certificate (loaded
   through LOG SEND's LOAD flow with a made-up `.p12`, sealed on the radio).
   Log a few made-up Q-prefix contacts, one direct, one via a repeater, one
   with a typed time, one with no certificate.
2. Open LOG SEND > SEND with every switch OFF: a Wi-Fi capture shows no
   packet to any log service (C4.3 step 8). The first-time page shows what
   would be sent and to whom.
3. Turn LoTW ON with the owner's allowance for the unchecked link: the
   direct contact signs and uploads to the **LoTW test/soak path only**
   first; the repeater, typed-time and no-cert contacts show "-" with their
   reason and are never sent (C3, rows 4/13/31 etc.). Time 100 signatures;
   heap and stack margins; pull the card during a write (at most one record
   lost, `LOG.STA` still reads); power off between SENT and the answer (the
   contact resumes as a resend, never a second upload).
4. `get Cn.SEA` / `Cn.CRT` / `*.TQ8` holding a key are refused over USB and
   Wi-Fi; the bug bundle holds no passphrase or key; the passphrase popup is
   not on the `/screen` mirror and not typeable from the web keyboard.
5. Only after all of that, and only the owner: the **one real upload** of
   two or three new real contacts to LoTW (B4.7), recorded here. Nothing
   against QRZ/eQSL/Club Log/HamQTH/Wavelog until #108's checked TLS link.

## Commits on this branch (all authored and committed by `local`)

- `503b66eb` tq8: the sender seam — public `rsa_from_pkcs8` and `build_lotw`.
- `cf8dc084` ffi: C entry points to send the signed log (build_lotw,
  multipart, reply).
- `78396b5f` logsend: the upload queue's policy and `LOG.STA` journal (C3).
