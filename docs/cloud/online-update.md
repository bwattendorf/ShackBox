# cloud/online-update: signed online update (library only)

Built by a cloud session on 2026-12-20 with no radio, from the Ideas
list's "Online update over Wi-Fi" item. A `no_std`, allocation-free crate
`crates/update` and its C interface; **no network code and no card
writes**: the firmware fetches and writes, this crate decides and checks.
PC-tested only. Not merged into master (Bruce's local session reviews and
merges). Not reviewed by a security specialist. **Publishing updates
needs Bruce's OK** (and a release key he makes, below).

Format and the install steps: `docs/UPDATE_MANIFEST.md`.

## What was built

- `crates/update/src/ed25519.rs`: Ed25519 signature checking written from
  RFC 8032 section 5.1 (S < L, A and R decoded per 5.1.3 with y < p and
  no "negative zero", cofactorless group equation, which the RFC calls
  sufficient). Signing only behind the `sign` feature (tests and an
  offline release tool; not constant time; never in the firmware: the
  ARM build's feature tree shows `update` with default features only).
  No outside crypto crate.
- `crates/update/src/sha512.rs`: SHA-512 (FIPS 180-4), constants computed
  from the primes. File hashes use `webptt::sha256` (FIPS 180-4), reused
  as a dependency, not moved.
- `crates/update/src/manifest.rs`: the manifest (`SBXUPD 1`, seq,
  version, channel, min-seq, 1..32 files with path, size, SHA-256; `end`;
  `sig`). Signature checked first, over the bytes up to `end`, against
  1..4 trusted keys; then a strict reader: unknown format version, any
  line out of place, leading zeros, capital hex, sizes 0 or over 16 MiB
  (64 MiB in all), duplicates, more than 4096 bytes: refused. Paths only
  from an allow-list (APP.BIN, BOOT.BIN, DSPPROG.BIN, FPGATEST.BIN,
  WORLD.MAP, IC-705/APPS/*.BIN, SHACKBOX/MAPS/*.MAP, SHACKBOX/LANG/*.TXT
  and *.FNT); `.DAT` (Icom), settings, EEPROM backups, WIFI.TXT, logs and
  user files refused.
- `crates/update/src/plan.rs`: the planner. Check only when asked or once
  a day with the switch ON (OFF by default; the clock may wrap); offer
  with a verdict (newer / same / older / other channel / too old); the
  operator's touch starts it; refused on low battery or while
  transmitting, and stopped if either happens during the download;
  downgrade, reinstall and other channel only with the operator's choice,
  too old (below `min-seq`) never; downloads to temporary names
  (`APP.NBI`) with size and SHA-256 checked as the bytes arrive; any bad,
  short, long or cut file deletes every temporary file at once and
  installs nothing (retry offered); then PREVIOUS and old kept files
  deleted, the signed manifest saved as `SHACKBOX/UPDATE/PENDING.TXT`
  (the swap marker), each file kept (`APP.PBI`) and replaced, the
  manifests rotated (INSTALLD -> PREVIOUS, PENDING -> INSTALLD), restart.
  A card error during the swap puts the old files back; `recover` at the
  next start mends any power cut; `rollback` restores the previous
  release (checks every kept file is there first, then uses the same
  marker so it is cut-safe too).
- `crates/shackbox-ffi/src/update_if.rs`, `include/shackbox_update.h`
  (`sbx_upd_*`, integers and pointers only, both in the `abi_guard`
  test), `c/test_update.c` with `c/test_update_fixture.h` (made and kept
  current by `crates/update/tests/c_fixture.rs`).

## Tests that ran (all pass)

- `cargo test --workspace --release` (this branch on master 92b8a66b):
  1635 passed, 0 failed, 30 ignored. The crate's own: 47 tests in five
  files.
  - `tests/ed25519.rs`: RFC 8032 TEST 1-3 (public key, signature and
    check); 21 Ed25519 and 23 SHA-512 vectors made with Python's
    `cryptography` and `hashlib` (`tests/vectors.txt`); FIPS 180-4
    SHA-512 examples; SHA-512 fed in pieces; every single flipped bit of
    signature and key refused, message bits, another key's signature;
    S + L and S = L refused; non-canonical keys (y = p, p + 1) refused;
    reduction mod L against Python's integers.
  - `tests/manifest.rs`: read-back; every changed byte of a signed
    manifest refused; every cut; wrong key, no key, second key accepted;
    unknown format; ten bad header forms; no files, too many; 19 forbidden
    and 14 malformed paths, 11 allowed ones; duplicates; sizes; bad hex;
    lines after `end`; fuzz: 3000 random mutations re-signed with the test
    key (never a panic; anything accepted keeps every rule) and 2000
    random garbage inputs (never accepted).
  - `tests/plan.rs` (by relations, against a simulated card and server
    holding the user's files too): a clean update installs all and keeps
    the old; nothing before a touch or with a wrong key; a flipped byte at
    four places in each of six files leaves the card byte-for-byte
    unchanged and stops at that file; cut at 0 and 50 bytes and one byte
    too long, each file; a short file reported complete; retry; low
    battery and transmitting at start, and transmitting from every step
    of the download; abort; consent rules and too old; the daily check;
    a card error at every card step ends with one whole release; a power
    cut before every step then `recover` ends with one whole release
    (both outcomes seen) and INSTALLD.TXT never wrong; a power cut at 30
    points during recovery; a half-saved PENDING only deleted; rollback,
    rollback cut at every step, rollback refused with a kept file
    missing, rollback needs two signed manifests; calls out of turn.
    Three hand-made mutants (hash check off, new files not removed on
    rollback, swap order reversed) each failed 2 to 7 of these tests.
  - `tests/memory.rs`: `Planner` is 5504 bytes, `Manifest` 2604 (PC); a
    whole check and update ran in a 24 KB thread stack on the PC (the
    OS may round small stacks up; ARM frames differ: not measured).
- `cargo clippy --workspace --all-targets --release`: no warnings.
- `cargo build --release -p shackbox-ffi --target armv7a-none-eabihf`:
  builds. In the ARM static library before the firmware's link: the
  planner's global 5496 bytes (in `.data`), update code about 24 KB.
- `make -C crates/shackbox-ffi/c test` (with a clone of Open705): all C
  host tests pass; `test_update`: RFC 8032 TEST 1 through
  `sbx_upd_ed25519_verify` (and refused with a flipped bit), a forged
  manifest refused (-22), offer and its info, nothing before the touch,
  refused while transmitting and on low battery, a flipped byte (failed,
  bad hash, only downloads and deletes), a clean run (PENDING saved
  before any rename, restart last, progress complete), reinstall needs
  consent, daily check OFF by default and once a day when ON.

## What was NOT done, and what needs Bruce and the firmware

- **The release key**: Bruce makes the Ed25519 key pair on an offline PC
  and keeps the secret off GitHub, the site, the radio and any cloud
  machine; the public key goes into the firmware (1..4 keys allowed, for
  a change-over). No real key exists in the repo: the tests' key is TEST
  ONLY (its secret is the SHA-256 of a public sentence).
- **A signing tool** for releases: built on branch cloud/shackbox-sign
  (`tools/shackbox-sign`: keygen, manifest, sign, verify on this crate;
  see docs/cloud/shackbox-sign.md and docs/RELEASE_KEY.md). Not built:
  `make_release.py` calling it.
- **The site's signed manifest** (`site/card/`, one per channel) and
  where the files are served from. Publishing anything there is Bruce's
  call.
- **Firmware**: the HTTPS client (the Wi-Fi chip's TLS or our own, as
  Winlink/POTA/HamClock also need), the card actions (delete, rename,
  move-if-exists, exists, save-and-flush, all through the FAT code; a
  rename across a full directory must fail cleanly), the start-up
  `sbx_upd_recover` call when PENDING.TXT is there, the SET page (daily
  check switch OFF by default, the offer with older/other-channel
  choices, progress, retry, rollback, the "broken: copy the card" screen),
  the battery and transmitting conditions, the release number and channel
  built into each APP.BIN, and the planner's 5.5 KB.
- BOOT.BIN is swapped like the other files; whether that is safe with
  the hook in flash must be checked on the radio first.
- Nothing ran on a radio or against a real server; no Wi-Fi traffic was
  made.
