# cloud/b4-log-tq8: the ARRL logbook signer library and host tool

Branch `cloud/b4-log-tq8`, base `origin/beta4`. Works with LoTW. No
firmware code and no network in this order (per the order): a `no_std`,
no-heap library `crates/tq8`, a std host tool `tools/shackbox-tq8`, and a C
interface in `crates/shackbox-ffi`. Commits authored and committed as
`local <local@localhost>`.

Naming: the crate, the tool, the C prefix and the menu wording are `tq8` /
`sbx_tq8_` and never use "LoTW" or "Logbook of the World" (TQSL's BSD-style
licence forbids those marks in a derived product; they are the ARRL's).
"Works with LoTW" is used only as a plain description.

## What it does

Everything needed to read a ham's certificate file, keep its key sealed,
sign contacts, and write the signed `.tq8` the ARRL logbook service takes —
as a library, with a host command-line tool. No firmware, no screens, no
network (all of that is a later beta.4 piece; this order is the engine).

- SHA-1 and HMAC-SHA-1 (FIPS 180-4, RFC 2104). SHA-256/HMAC-SHA-256 reused
  from `webptt` (the same code `crates/awards` keeps privately — nothing
  there was changed).
- RSA: a fixed-size big integer (≤ 2048-bit modulus) with Montgomery
  modular exponentiation and a binary long-division remainder; the private
  operation by CRT (the values a `.p12` holds), the public operation, and
  PKCS #1 v1.5 padding for SHA-1 (RFC 8017). TQSL makes 1024-bit keys;
  2048 is headroom. **Every signature is verified with the public key
  before any byte is returned** (a failed check returns an error and no
  bytes; this also blocks the single-fault CRT key-leak attack).
  Timing: the exponentiation squares and multiplies on every exponent bit
  and selects the result with a mask, not a branch on the bit, so its time
  does not depend on the private exponent beyond its length (which plain
  square-and-multiply also reveals). The reduction and multiply time depend
  on the operands as any plain big-integer code does. No data-dependent
  table indexing on key bits.
- AES-256 (FIPS 197, S-box built in `const fn` from GF(2^8), not copied)
  and CBC both ways (NIST SP 800-38A), with PKCS #7 pad/unpad.
- PBKDF2 (RFC 8018) with HMAC-SHA-1 and HMAC-SHA-256; the PKCS #12 key
  derivation (RFC 7292 app. B.2) with SHA-1 and SHA-256.
- A strict DER reader (definite length only, minimal lengths enforced).
- A PKCS #12 reader for OpenSSL's default form (PBES2 = PBKDF2 +
  AES-256-CBC key bag and certificate bag; MAC HMAC-SHA-256 or HMAC-SHA-1).
  The MAC is checked **first**. A wrong password and a damaged file are
  both "wrong password or damaged file". A file whose MAC matches an empty
  password (either way OpenSSL writes one: truly empty, or the bare
  `00 00` terminator) is reported "no password". The old Apple Keychain
  form (3DES key bag, 40-bit RC2 certs) is recognised and answered with its
  own code, not read. A non-ASCII password is refused with its own code.
- Certificate fields: subject call, serial, issuer name, validity, RSA
  public key, and the ARRL extensions (call sign, QSO not-before/not-after,
  DXCC entity). **The ARRL extension OIDs (under IANA enterprise 12348) are
  named constants taken from the ARRL's public developer-PKI documentation,
  NOT read from TQSL's source**, and a test reads them back from a made-up
  certificate.
- File-kind detection (`.p12`, `.tq6`, `.tq5`, gzip, PEM, unknown) with a
  plain message for the operator.
- The radio's own sealed key store: magic+version, 16-byte salt, rounds,
  16-byte IV, AES-256-CBC of the key, then HMAC-SHA-256 over everything
  before it; two keys from the passphrase by PBKDF2-HMAC-SHA-256. Rounds
  floor 50,000 (and a 4,000,000 ceiling so a hostile file can't make the
  radio spin before the HMAC check). The caller supplies the random salt
  and IV. Opening checks the HMAC first. A `Secret<N>` holds the passphrase,
  prints as `***`, and is wiped on drop.
- The signed `.tq8` writer, streamed to a `Sink` through a gzip-of-
  stored-blocks wrapper (RFC 1952, CRC-32; no compressor — any gzip reader,
  and `gzip -dc`, reads it). It builds the exact signed string (the
  location's values then the contact's, in the version-2.0 order, empties
  skipped, each trimmed, the whole upper-cased), checks the service's
  refusals, signs RSA-SHA1, and writes `tCERT`/`tSTATION`/`tCONTACT`
  records (a new `tSTATION` whenever the location changes). The
  tSTATION/signature tags are in one table (their exact spelling is to be
  settled against a real TQSL file; the host tool's `compare` does that).
- gzip (stored) and base64 both ways; a `multipart/form-data` body builder
  for the one `upfile` part; a reader for the reply's `.UPL.` /
  `.UPLMESSAGE.` HTML comments.
- Refusals, each with its own `tq8::Error` code: a call that is not a call;
  a QSO date outside the certificate's QSO range; an expired or not-yet-
  valid certificate for the date; `PROP_MODE` not in the set (AS AUE AUR BS
  ECH EME ES F2 FAI ION IRL MS RS SAT TEP TR); SAT without a name or a name
  without SAT; a mode the map does not know (MODE is written as the logbook
  service's own name — FT4, not MFSK).

### The host tool (`tools/shackbox-tq8`)

- `inspect FILE` — say what the file is; for a `.p12`, ask the password on
  the terminal without echo (`stty`, falling back cleanly off a tty), then
  show call, entity, dates, serial and issuer.
- `sign --p12 FILE --adif LOG.ADI --out X.tq8` — sign every QSO, skipping
  and reporting any the service would refuse.
- `unpack X.tq8` — decompress (system `gzip`) and print the records.
- `compare A.tq8 B.tq8` — field-by-field differences of two files.

It never takes a password on the command line, never prints or logs one,
and never uploads.

## Files

- `crates/tq8/`: `lib.rs`, `sha1.rs`, `pbkdf2.rs`, `aes.rs`, `bignum.rs`,
  `rsa.rs`, `der.rs`, `cert.rs`, `p12.rs`, `filekind.rs`, `seal.rs`,
  `base64.rs`, `gzip.rs`, `http.rs`, `writer.rs`, `secret.rs`; tests in
  `tests/p12_vectors.rs`, `tests/writer_vectors.rs`, `tests/secrets.rs`.
- `tools/shackbox-tq8/`: `src/main.rs`; `testdata/make.sh` and its
  committed outputs (a made-up CA "ShackBox TEST CA, not the ARRL" and
  K1ABC `.p12` variants, wrong-kind files, and golden signdata).
- `crates/shackbox-ffi/src/tq8_if.rs`, `include/shackbox_tq8.h`,
  `c/test_tq8.c` (the C interface and its test).
- Shared lists (one "Register tq8" commit): root `Cargo.toml` members;
  `crates/shackbox-ffi/Cargo.toml` + `src/lib.rs`; `c/Makefile`.
- This report; a `docs/MANUAL.md` section.

## Test results (exact)

Run on this PC (x86-64), not on a radio.

- `cargo test --release -p tq8`: 70 lib + 12 `p12_vectors` + 1 `secrets` +
  4 `writer_vectors` = **87 passed, 0 failed**. (In debug the 50,000-round
  seal tests are slow; they pass in release.)
- `cargo test --release -p shackbox-tq8`: **3 passed, 0 failed**.
- `make -C crates/shackbox-ffi/c test_tq8 && ./test_tq8`: **all passed**
  (file-kind, sealed-store round trip, and the made-up `.p12`'s fields).
- `cargo clippy --release -p tq8 -p shackbox-tq8 --all-targets -- -D warnings`:
  **clean**. `cargo clippy --release -p shackbox-ffi -- -D warnings`:
  **clean** (includes `tq8_if`).
- `cargo fmt --check` on `tq8`, `shackbox-tq8` and `tq8_if.rs`: **clean**.
- `cargo build --workspace --release`: **ok** (28.9 s; the whole workspace
  compiles with the new members).
- `python3 firmware/tools/test_tx_paths.py`: **52203 checks, 0 failed**
  (adds no transmit path).
- `python3 firmware/tools/test_stack_depth.py`: **105 checks, 0 failed**.

Key known-answer coverage: SHA-1 (FIPS 180), HMAC-SHA-1 (RFC 2202), PBKDF2
(RFC 6070 and RFC 7914), AES-256 (FIPS 197 C.3) and CBC (SP 800-38A
F.2.5/6), modexp/modreduce vs `u128`. RSA: a made-up OpenSSL 1024-bit key
whose signature this code matches **byte for byte**, and `openssl dgst
-sha1 -verify` accepts a written file's own SIGNDATA. PKCS #12: every
variant opened (SHA-256 and SHA-1 MAC, no-password, long/short password,
legacy refused, non-ASCII refused), cut at every byte and 10,000 random
corruptions with no panic and no leaked key. Writer: `gzip -dc` reads the
output; SIGNDATA and the signature equal openssl byte for byte; two
stations for two locations; a satellite contact; every refusal.

### Timing and size

- 100 signatures plus opening the `.p12` ran in **~0.2 s** total on this PC
  (opt-level "s"). On a 400 MHz Cortex-A9 the estimate from LOGGING_DESIGN
  B4.5 is 1–4 s for 100; **not measured on a radio**.
- Code size: the `tq8` crate built for `armv7a-none-eabihf` at opt-level
  "s", LTO off, debug off, is **~39.7 kB `.text`** for the whole crate
  (every function). With LTO and dead-code elimination in the firmware's
  final link only the used subset is kept; LOGGING_DESIGN B4.5 estimates
  14–20 kB for the parts the radio needs. The exact linked size needs the
  firmware's LTO link, which this order does not run.

### Memory and stack

- Opening a `.p12`: a `p12::Scratch` of **~12.3 kB** (lent by the caller;
  the C `sbx_tq8_p12_info` Boxes it on the heap), plus up to ~8 kB of stack
  temporaries during PKCS #12 decryption, plus the parsed `RsaPrivate`
  (seven `Big`s, ~3.6 kB), plus the `.p12` itself (3–6 kB).
- Signing a contact: the gzip stored-block buffer is **4 kB** (lowered from
  64 kB so signing stays under the ~16 kB RAM budget of B4.5), the
  signdata/signature/base64 scratch a few kB, the RSA `Big` temporaries
  ~3–4 kB. The one-off `tCERT` write uses an 8 kB stack buffer for the
  certificate's base64. These are the library's own buffers; the firmware
  lends or stacks them.

## Settings added

None. This order adds no firmware settings and no SETTINGS_MAP bytes. The
on-radio flow (which would use one settings byte for "which certificate,
ask every time or keep until power off", per B5.7) is a later beta.4 piece.

## What was NOT tested

- **Nothing was tried on a radio.** No ARM build, no on-radio run.
- **Not compared with a real TQSL file, and not tried against the ARRL's
  service.** The `.tq8` is validated against OpenSSL (the signature and
  SIGNDATA are byte-identical to `openssl dgst -sha1 -sign`, and
  `gzip -dc` reads the file), but the exact spelling of a few tSTATION
  field tags and the ident line, and whether LoTW's server accepts a
  stored-block gzip, are **not confirmed** — they are gathered in one table
  (`writer.rs`) and `shackbox-tq8 compare` exists to diff our output against
  a real TQSL file once the owner makes one (LOGGING_DESIGN B4.7).
- The ARM `.text` size is a non-LTO whole-crate figure, not the linked
  size. 100-signature timing is on the PC, not the radio.
- `python3 firmware/build.py` (the ARM build) **did not run**: no
  `arm-none-eabi-gcc` or SHARC toolchain in this environment.
- `make -C firmware/src test` and the simulator all-pages test **did not
  complete** in the time available here; this order changes no
  `firmware/src` C code and adds no page, so neither is affected by it.
- `cargo test --workspace --release` **did not complete** within the
  10-minute shell limit (a ~100-crate suite); the crates this order touches
  (`tq8`, `shackbox-tq8`) pass in release as shown above, and the whole
  workspace compiles.

## What is not done (future work, mostly beta.4)

- The firmware screens and the signing session (CERTIFICATES / LOAD NEW /
  the six load steps / send-to-logbook), the card files (`Cn.CRT`,
  `Cn.SEA`, the upload queue and its journal), the web-page load route, the
  "radio only" password field and the screen-blanking, and the `get`/bug-
  bundle door closures (LOGGING_DESIGN B4.6, B5.4, B5.7). All later.
- Making a certificate request from the radio (`.tq5`), and the old-format
  `.p12` reader (3DES/RC2) — both held per B5.6 / B4.3.
- The mode map and the tSTATION/ident tags are provisional until the real
  TQSL comparison.
- Nothing connects to any service; the feature ships OFF when it is built,
  after the ARRL note and the owner's one real upload (B4.9).

## Steps to test it on a radio (when the firmware piece is built)

These are for the later firmware work; this order produces no card image.

1. On a PC with `openssl`, run `tools/shackbox-tq8/testdata/make.sh`, then
   `cargo run -p shackbox-tq8 -- inspect testdata/k1abc_sha256.p12` and
   enter `rhodeisland73`: it must show K1ABC, United States (291), the
   dates and the serial.
2. `cargo run -p shackbox-tq8 -- sign --p12 testdata/k1abc_sha256.p12
   --adif <a few QSOs>.adi --out out.tq8`, then `unpack out.tq8` and
   `gzip -dc out.tq8`: the records must read, and (owner step) TQSL's own
   file for the same QSOs and `.p12` must have identical signatures
   (`shackbox-tq8 compare ours.tq8 tqsl.tq8`), differing only in the ident
   line.
3. The owner's one real upload of two or three new real contacts, checked
   in the LoTW account (B4.7). Until then the feature says "not tried
   against LoTW".
