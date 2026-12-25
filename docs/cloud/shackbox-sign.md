# cloud/shackbox-sign: the release manifest signing tool

Status (2026-12-20): built and PC-tested on branch `cloud/shackbox-sign`,
not merged. No release key was made; no real key is anywhere in the
repository, its tests or this document. Nothing was published, nothing
touches the network or the radio.

## What was built

`tools/shackbox-sign` (a std Rust program in the workspace, on top of
`crates/update`; there is still one manifest format and one reader):

- `keygen --out SECRET --pub PUBLIC`: a key pair from the OS random source
  (`getrandom`); refuses to overwrite either file (a refused keygen leaves
  no half pair behind); secret file mode 0600 on Unix; prints the public
  key in hex and the C initialiser line for the firmware's trusted-key
  table (`sbx_upd_init` takes 1..4 keys). The secret is never printed;
  `Secret`'s `Debug` prints `Secret(***)`, and it is overwritten when
  dropped (best effort). File formats are in docs/RELEASE_KEY.md.
- `manifest --dir D --seq N --version V --channel release|beta --model IC-705
  --min-seq M --out FILE [CARD_PATH ...]`: the `model` is signed, so a
  release for one radio cannot be offered to another (M1); walks the folder
  (or takes the card paths
  given), refuses the whole set and names every path
  `update::manifest::allowed` refuses (any `.DAT`, settings, EEPROM
  backups, WIFI.TXT, logs, user files, lowercase or non-8.3 names,
  symbolic links), streams each file for its size and SHA-256
  (`webptt::sha256`), writes the unsigned text exactly per
  docs/UPDATE_MANIFEST.md, and never overwrites FILE. Before writing, the
  text goes through the firmware's own reader (`update::manifest::read`),
  signed with a throw-away random key that is dropped at once, so a
  manifest it writes is one the radio accepts once signed.
- `sign --key SECRET [--out FILE] MANIFEST`: appends the `sig` line
  (`update::ed25519::sign`, the crate's `sign` feature); refuses a manifest
  with a `sig` line already, one not ending in the `end` line, and one the
  firmware's reader would refuse after signing. Without `--out` the file is
  replaced through a temporary file and a rename.
- `verify --pub PUBLIC [--pub ...] --dir D MANIFEST`: `update::manifest::read`
  with the given keys (the check `sbx_upd_offer` runs), then each listed
  file's size and SHA-256 in D; every problem is listed; exit 0 only if
  all pass (1 refused or failed, 2 wrong arguments).

Library change: **none**. `crates/update` already accepted the tool's
output; no rule of the reader was changed.

docs/RELEASE_KEY.md: how Bruce could make the real key on an offline PC,
keep it (encrypted sticks, a spare key pair, optional paper copy), put the
public keys in the firmware (key 1 and the spare key 2), sign a release
(manifest on the normal PC, sign offline, verify back), and what to do if a
key is lost or leaked. Every choice is marked as Bruce's; nothing is
decided. It says the signing code is not constant time and is only for an
offline machine.

`.gitignore`: `*.secret`, `*.key`, `*.sbxkey`.

## Tested (checks that ran, 2026-12-20, Linux x86_64)

- `cargo test -p shackbox-sign --release`: 18 tests, 0 failed. Every test
  makes a fresh TEST key pair with the program's own `keygen` in a
  temporary folder, deleted afterwards; release files are made up.
  - A good manifest passes `shackbox-sign verify` (exit 0), the library's
    `verify`, `update::manifest::read` directly (fields and every file's
    size and SHA-256 checked against the files), the same with the key
    among other trusted keys, and the C path (`tests/c_path.rs`:
    `sbx_upd_init` + `sbx_upd_offer` gives Newer, `sbx_upd_offer_info` and
    `sbx_upd_file_info` read back seq, min-seq, channel, 4 files, total,
    label and the first path; too old below min-seq, same at seq).
  - Must fail, and do: every byte of the signed manifest with bits 0x01,
    0x20 and 0x80 flipped (reader and verify), every byte removed and a
    byte inserted at every place, and four places through the program
    (exit 1, "manifest refused"); every byte flipped through
    `sbx_upd_offer` (negative); a changed byte at four places in a listed
    file (Hash); a wrong key (another fresh pair: Signature, through the
    reader, verify, the program and the C path, also with four wrong
    trusted keys) and a manifest signed by the wrong secret; a missing
    file; a file one byte short and one byte long (Size with both
    numbers); two problems at once both reported; a forbidden file
    (`.DAT`, SETTINGS, EEPR705, WIFI.TXT, LOG.TXT, a file under LOGS, a
    lowercase name, a README) refuses the folder and writes nothing,
    while naming only the good files still works; min-seq above seq, a
    space in the version, a 33-character version, an unknown channel, an
    empty folder, a named file that is missing, an empty file; signing
    twice (refused, the file unchanged; a `sig` line moved above `end`
    refused too); eight malformed manifests not signed (no end, CR LF,
    `SBXUPD 2`, forbidden path, lowercase path, min-seq above seq, a line
    after end, two spaces), the files left unchanged; `sign --out` never
    overwrites, and signing the same text again gives the same bytes.
  - `keygen`: the secret is mode 0600, its public key matches the public
    file, the printed key and firmware line are right; refuses an existing
    secret, an existing public file, and the same file for both, leaving
    the old files unchanged and no new file; two keygens differ.
  - The secret's hex (and its first 16 digits) appears in no output of
    keygen, sign, a wrong option, a public file used as the secret, the
    secret used as a public file, verify or help; bad key files (empty, no
    header, short, not hex, an extra line) are refused.
  - RFC 8032 TEST 1: the public key of its secret through `Secret`.
  - Mutations tried by hand: verify without the hash compare, sign
    without the reader's check, manifest without the allow-list: each
    made a test fail. Verify without its size-before-hash check passed all
    tests (the hash step's own size check catches it: the precheck only
    saves reading a wrong file).
- `cargo test --workspace --release`: 2019 passed, 0 failed, 31 ignored
  (the 1635 of the online-update run plus what master and this branch
  added since).
- `cargo clippy --workspace --all-targets -- -D warnings`: clean.
- `cargo build --release -p shackbox-ffi --target armv7a-none-eabihf`:
  builds. `cargo tree -p shackbox-ffi --target armv7a-none-eabihf -e
  features -i update` shows only `update feature "default"`: the
  firmware's library does not get `sign`, and getrandom is not in it.
  (`cargo test --workspace` on the PC does unify `sign` into the host
  build of shackbox-ffi, as update's own dev-dependency already did; that
  build is for tests only.)
- `make -C crates/shackbox-ffi/c test` with a clone of Open705 develop:
  all 61 C host tests pass, `test_update` included.
- A hand run of the program (keygen, manifest, sign, sign again, verify,
  a changed file, a SETTINGS file, keygen over an existing secret) in a
  scratch folder outside the repo.

## Not done

- No real release key: Bruce decides (docs/RELEASE_KEY.md).
- Not run on Windows or macOS (the secret file gets no special
  permissions on Windows: the doc says to keep it on the encrypted stick).
- `make_release.py` does not call the tool yet; where the signed manifest
  is published is not decided.
- The firmware's trusted-key table does not exist yet (the online update
  is not in the firmware).
- No hardware key / HSM support, no passphrase on the secret file, no
  two-person signing.
- The tool overwrites the secret in its own buffers when done, but copies
  the OS or compiler made are not reached.

## Dependencies

No new crate. The tool uses workspace crates `update` (with its `sign`
feature, host only) and `webptt`, and `getrandom` 0.2.17 (with `cfg-if`
1.0.5 and `libc` 0.2.192 on Linux), the versions `tools/shackbox-sync`
already uses: all MIT OR Apache-2.0 (read with `cargo metadata`), listed
in docs/PROVENANCE.md. Dev-dependency: the workspace's `shackbox-ffi` for
the C-path test.
