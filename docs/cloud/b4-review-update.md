# Security and safety review: the signed online update (cloud/b4-review-update)

Independent review, **report only — no code was changed**. It covers the
whole signed-update path for beta.4's first signed release: the PC signing
tool, the package, the site's update list, the download on the radio, the
signature check, writing the card, the restart, and going back.

Base: `cloud/b4-integration`. Nothing here has been tried on a radio.

## What was read

- Crypto and manifest: `crates/update/src/ed25519.rs`, `sha512.rs`,
  `manifest.rs`, `plan.rs`, `lib.rs`.
- Firmware side: `firmware/src/app/update.c`, `update.h`, `upd_net.c`,
  `upd_net.h`, `upd_run.c`, `upd_run.h`, `update_keys.h`, `update_cmd.c`,
  `firmware/src/app/main.c` (start order, line 852).
- PC side: `tools/shackbox-sign/src/{lib,main}.rs`, `tools/sign_update.sh`,
  `tools/site_update.py`, `tools/windows/ShackBox-Update.bat`.
- Docs: `docs/UPDATE_MANIFEST.md`, `docs/RELEASE_KEY.md`,
  `docs/RELEASE_CHECKLIST.md`.

## What was run (this cloud machine, no radio)

- `cargo test -p update --test ed25519` → **8 passed, 0 failed** (RFC 8032
  §7.1 vectors, FIPS 180-4 SHA-512, independent cross-impl vectors,
  `any_flipped_bit_is_refused`, `non_canonical_s_is_refused`,
  `non_canonical_key_is_refused`, `reduce_mod_l`).
- `cargo test -p update --tests` → manifest **16 passed, 0 failed**
  (incl. `signature_is_checked_before_anything`, `every_cut_is_refused`,
  `forbidden_paths_are_refused`, `anything_after_end_or_too_long_is_refused`,
  `duplicates_and_clashing_temp_names_are_refused`, `fuzz_signed_mutations`);
  memory **2 passed**; plan **21 passed, 0 failed** (incl.
  `a_power_cut_at_any_step_is_recovered`,
  `a_card_error_at_any_step_leaves_one_whole_release`,
  `a_single_bad_byte_anywhere_installs_nothing`,
  `downgrade_same_and_other_channel_need_the_operators_choice`,
  `rollback_needs_two_signed_manifests`,
  `nothing_starts_without_a_touch_and_a_valid_signature`).

**NOT run:** the firmware C tests (`make -C firmware/src test`), the ARM
build, the simulator, `cargo test --workspace`, clippy, `cargo fmt`. None of
this was tried on a radio. No code was changed, so there was nothing new to
test; the runs above only confirm the current tree's own checks that this
review relies on.

## Bottom line for the signer

**Unsigned, forged, or tampered content cannot be installed, whatever the
network does.** The manifest's Ed25519 signature is checked first, over
exactly the signed body, before any field is parsed
(`manifest.rs:163-187`); every file is gated by a SHA-256 that the signed
manifest fixes; and the three on-card manifests (PENDING / INSTALLED /
PREVIOUS) are re-verified on *every* use (`plan.rs:802-806, 834-839`). The
Ed25519 verifier is strict (S < L, canonical point decode, the cofactorless
equation) and well tested. The anti-rollback floor is a build-time constant,
not a card file, so it cannot be lowered by card tampering.

The findings below are therefore mostly about **what happens when an
authentic-but-bad release ships, when the SD card lies, or when the key
itself is lost or stolen** — not about an attacker injecting code over the
wire.

---

## Findings

### Critical

None found. The core guarantee (only a release signed by the built-in key,
with matching per-file hashes, can install) holds across the paths read.

### High

**H1. A committed-but-broken signed release can brick the radio with no
automatic rollback.**
Files: `crates/update/src/plan.rs:528-607` (Commit → Restart → Done);
`firmware/src/app/update.c:744-777` (`upd_install`); `main.c:852`
(`upd_run_start` at start).
The scheme is power-cut safe: `PENDING.TXT` is written and flushed before
any installed file is touched, the old files are kept as `.P..`, and at the
next start `upd_recover()` rolls a *cut* swap back to the old set before
anything else writes the card. But once the swap **commits** (`PENDING`
renamed to `INSTALLED`, `plan.rs:528-532`), the marker is gone and there is
**no "did the new version actually boot?" gate**. Recovery lives inside the
new `APP.BIN` (`main.c:852`). `BOOT.BIN`, `APP.BIN` and `DSPPROG.BIN` are all
OTA-updatable (`manifest.rs:308-319`). So a correctly-signed, correctly-sized
but broken `BOOT.BIN`/`APP.BIN` (the start-up/lockup failure class this repo
already tracks) installs, the radio restarts into it, and if it hangs before
reaching the recovery code there is no auto-fallback: the operator cannot
reach SET > Online Update > GO BACK, and must recover with a card reader.
`upd_file_fits` only blocks an *over-size* BOOT (`update.c:648-651`), not a
broken one.
Mitigation already present: stock firmware still starts (hold POWER), and
`.P..` + `PREVIOUS.TXT` allow a manual rollback *if the radio boots*.
Recommend: deliver `BOOT.BIN` (and ideally `APP.BIN`) only with a
trial-boot/confirm step — keep the swap "pending" across one restart and
commit only after the new build signals a good boot (watchdog-armed), so an
un-booting install auto-reverts; or exclude `BOOT.BIN` from OTA for beta.4
and update it by card only. At minimum, document that a bad OTA `BOOT.BIN`
needs a card-reader recovery, and keep the hardware watchdog in mind here.

**H2. Each file's SHA-256 is checked over the received RAM stream, never
re-read from the card after it is written and before the swap.**
Files: `firmware/src/app/update.c:401-457` (`download`: the same `u.buf` is
fed to `sbx_upd_data_in` at line 430 *and* to `fat_stream_add` at 439/449,
then `fat_stream_end` at 454, then `sbx_upd_file_end_in` at 456);
`crates/update/src/plan.rs:724-771` (`data`/`file_end` hash the bytes handed
in).
So the integrity check covers the bytes that *arrived*, not the bytes that
**landed on the card**. A card write that returns success but stores wrong
or short data — a counterfeit/fake-capacity SD card, or the FAT write-back
corruption class this repo has been fixing — would pass the hash check (RAM
was fine) and be swapped in and used. This is a direct "no" to the review
question *"is the signature checked over exactly the bytes that are then
used, after they are on the card?"*. It is not a crypto bypass (an attacker
cannot use it to install unsigned code — they would also have to corrupt the
card), but it defeats the integrity guarantee in exactly the hardware-failure
mode ShackBox calls out, and the consequence can be a bricked `BOOT.BIN`.
Write failures that the FAT layer *reports* are caught (`note()`); silent
corruption is not. Recommend: before `file_end` accepts a file (or at latest
just before the swap), re-open the temporary file from the card and re-hash
it against the manifest, and fail the update on a mismatch. This also pairs
well with the boot self-test / fake-card-check idea already on the list.

**H3. Only one release key is built into the firmware, so the documented
lost/stolen-key recovery cannot work.**
File: `firmware/src/app/update_keys.h:23` (`#define UPD_NKEYS 1`).
`docs/RELEASE_KEY.md` ("Putting the public key into the firmware", "If a key
is lost or leaked") is built around shipping **key 1 and a spare key 2** so a
release signed by key 2 can retire key 1 without a card-reader reflash of
every radio. The firmware ships with one key. Consequences:
- **Lost** (the only secret, with no field-usable second key): no future OTA
  update can ever be signed for already-deployed radios — OTA is permanently
  dead for them; every radio needs a card-reader install forever.
- **Stolen** (someone else has the secret): there is no revocation list or
  key expiry, so removal requires shipping a new signed firmware that drops
  the key — which the thief's copy can also sign, so it is a race, and radios
  still on the old build trust the stolen key until they take that release.
Recommend (do it before the first signed beta.4 ships, since the public key
cannot be added later without an update): provision **two independent keys**
now (`MAX_KEYS` already allows four, `manifest.rs:25`), keep the active
signing secret offline with a separately-stored backup, and keep the spare
secret entirely offline and unused. Also note the planner has no key-id or
expiry concept; rotation is "ship firmware trusting the new key, raise
`min-seq`, drop the old key".

### Medium

**M1. The manifest has no radio-model / hardware identifier.**
Files: `crates/update/src/manifest.rs:124-137` (fields: seq, min_seq,
channel, label, files — no model); `plan.rs:371-400` (`offer` checks seq,
min-seq, channel only); `upd_net.c:311-314` (the URL splits only
beta/release). Beta.4 is the IC-7110 port, and the plan is to reuse the apps
and share card paths (`IC-705/APP.BIN`). If the same signing key signs both
an IC-705 and an IC-7110 release and they are served on the same channel,
nothing stops an IC-7110 `APP.BIN`/`BOOT.BIN` being offered to and installed
on an IC-705 (signature valid, hash valid), which would brick it. Today only
the IC-705 exists, so this is latent, but it should be closed before a second
model is ever signed. Recommend: add a signed `model` (or board) field to the
manifest and refuse any manifest whose model is not this build's; or use a
per-model signing key; or at least per-model channel folders plus a documented
rule.

**M2. The update is fetched over TLS with the server certificate not
verified.**
File: `firmware/src/app/upd_net.c:201`
(`tcp_stream_open(UPD_NET_HOST, 443, TCP_STREAM_TLS_UNCHECKED, ...)`;
`:212` only records `n->unchecked`, it does not fail). This is the same
"certs come with #108" stance as the WEATHER page. Because the manifest
signature and per-file hashes are the real gate, this does **not** let anyone
inject unsigned or forged code. Residual risk: an active network attacker can
(a) serve an *older but validly signed* manifest to attempt a downgrade —
bounded by the `min-seq` floor and the operator's explicit older/same consent
(`plan.rs:382-392`, `update.c:698-704`), so not silent; and (b) block checks
or observe that a radio is checking (DoS / privacy). Redirects are limited to
the same host or a relative path (`upd_net.c:90-109`), but with TLS unchecked
that pinning is weak. Recommend: verify the certificate once the Wi-Fi
module's root store lands (#108); until then, keep this clearly stated in the
release notes, and rely on (and keep testing) the signature + anti-rollback
as the real defence. The signature-first design means shipping before #108 is
defensible, but the gap should be tracked as closing, not permanent.

### Low

**L1. Nothing checks that a newly published `seq` actually exceeds the last
published one.** `tools/site_update.py` takes `--seq`/`--min-seq` from the
operator and only checks `0 <= min_seq <= seq`; it does not compare against
the previously published manifest. A mistaken reuse or lower value is caught
only by the radio's consent prompt (it would read as "same/older"), not at
publish time. Recommend a check in the signer's checklist, or have
`site_update.py` read the current published `MANIFEST.TXT` seq and refuse a
non-increase (with an override for a deliberate downgrade).

**L2. `docs/RELEASE_KEY.md` is stale.** Its status line still says "no
release key exists and nothing here is decided" (dated 2026-12-20), but
`firmware/src/app/update_keys.h` now carries a real public key (made
2026-12-24). The signer follows this doc, so it should be updated to reflect
the real key, how many keys ship (see H3), where the secret and its backups
live, and whether one or two people sign.

**L3. File timestamps use a fixed placeholder date when GPS/RTC is absent**
(`update.c:47-53`, `stamp()` → `0x5B87`). Cosmetic (FAT directory dates
only); no security impact. Noted for completeness.

## What is solid (kept short, so it is not re-litigated)

- **Signature + hash chain.** Signature over exactly the signed body, checked
  before parsing (`manifest.rs:163-187`); strict bounded reader (size, line,
  path, duplicate, file-count, total limits) that is fuzzed
  (`fuzz_signed_mutations`); files bound by signed SHA-256; all stored
  manifests re-verified on use. Ed25519 is TweetNaCl-derived field
  arithmetic with an RFC-8032-faithful strict verifier, passing RFC +
  cross-impl + negative/malleability/non-canonical tests.
- **Anti-rollback.** Installed `seq`/channel are build-time constants
  (`update_keys.h:35-36`, passed at `upd_run.c:136`), not a tamperable card
  file; `min-seq` is a hard floor refused regardless of consent; downgrade or
  other-channel need an explicit operator choice.
- **Power-loss / card-pull consistency.** `PENDING` written+flushed before
  any installed file changes; old files kept as `.P..`; `upd_recover()` at
  start rolls a cut swap back to the old whole set before anything else
  writes the card, runs regardless of battery, is idempotent (a cut during
  recovery is recovered again), reports an unrecoverable mix as `Broken`
  rather than leaving it silent, and a card error mid-swap triggers in-session
  rollback. Covered by `plan.rs` power-cut/card-error tests. The old version
  is always kept until the swap completes — the one gap is *after* commit
  (H1).
- **Settings/memories/logs preserved.** `NEVER_BASE` + any `.DAT` + an
  explicit allow-list exclude SETTINGS, WIFI, EEPROM backups, LOG(1..3), IDS,
  HOTSPOT, WINLINK and every Icom package (`manifest.rs:289-353`,
  mirrored in `update.c:288-340`). The C layer re-checks every action's path
  (`update.c:459-471`), so even a mis-emitted planner path is refused.
  Transmit-OFF-at-power-on is firmware behaviour the update does not touch.
- **Path safety.** 8.3 names, 2-3 parts, capitals/digits/`_`/`-` only — no
  `..`, no absolute paths, no traversal; temp (`.N..`) and kept (`.P..`)
  names derived with clash detection.
- **Signing tool.** Offline-only; key from the OS CSPRNG (`getrandom`); secret
  file mode 0600, never overwritten, `Debug` redacted, zeroized on drop,
  never quoted in errors; `read_secret` warns on loose permissions;
  `build_manifest` validates with a throw-away probe key; `verify` is the
  firmware's own reader plus per-file size+SHA-256. `sign_update.sh` refuses a
  secret inside the repo, refuses a public key not built into the firmware,
  requires the operator to type the version (explicit "sign this one"), and
  verifies after signing. The `sign` feature is enabled only by the PC tool
  and fuzzer, never by the firmware library.

---

## Checklist for the person who signs a release

Before you sign:
1. **Keys first (once, before the first signed beta.4).** Ship two
   independent public keys in `update_keys.h` (active + offline spare, H3).
   Keep the signing secret on an offline machine only, with a separately
   stored backup; keep the spare secret offline and unused. Never let either
   secret touch the repo, the site, a cloud machine, CI, a chat, the radio or
   its card.
2. **Right machine.** Sign only on an offline PC you control; never in CI, on
   a server, or any machine someone else can watch or run code on (the signer
   is not constant-time).
3. **Build with the real number and channel.** `UPD_SEQ=N` one higher than
   the last published; `UPD_CHANNEL` correct. Set `min-seq` to the oldest
   release allowed to jump straight to this one; raise it after any key
   compromise.
4. **Confirm the seq increases** over the currently published manifest (L1):
   not re-used, not lowered, unless you mean a downgrade.
5. **Decide what ships.** Prefer to keep `BOOT.BIN` out of OTA until a
   trial-boot/confirm or auto-revert exists (H1); a bad OTA `BOOT.BIN` can
   only be recovered with a card reader. Never include `.DAT`/Icom files,
   settings, EEPROM, WIFI, logs — the tools refuse these, but confirm the file
   list is only what you intend.
6. **One model only.** Until a signed `model` field exists (M1), never sign a
   build for another radio (e.g. IC-7110) with the same key or on the same
   channel.

Signing and publishing:
7. Lay out unsigned: `python3 tools/site_update.py --seq N --min-seq M
   --channel ... --notes "..." <release zip>` (refuses a non-empty channel
   folder — move the old one out on purpose).
8. Sign + verify in one step on the offline PC: `sh tools/sign_update.sh
   <version> [release]`. It must report: the secret is outside the repo, the
   public key is built into the firmware, the version/channel match, the file
   list is what you expect, and the signed manifest verifies (signature +
   every file's size and SHA-256). If anything fails, the unsigned manifest
   is left untouched — fix and retry; do not hand-edit.
9. Keep `shackbox-sign verify --pub <pub> --dir site/update/<ch>
   .../MANIFEST.TXT` green against the exact files you will publish.
10. Publish the static folder; nothing there is trusted without the
    signature, so a site compromise cannot inject code (it can at most serve
    an old signed manifest — bounded by `min-seq` + consent).

After first on-radio tests (not yet done):
11. On a radio on Wi-Fi: SET > Online Update > CHECK shows the new version
    and notes; download, install, restart into the new build; then GO BACK
    and confirm the previous release returns.
12. Test power loss mid-install and mid-recovery (pull DC), a pulled card,
    and Wi-Fi dropped mid-download: the radio must still start, on one whole
    release, with settings/memories/logs intact and Transmit OFF.
13. Test on a known-bad / fake-capacity SD card (ties to H2 and the card
    self-test) and confirm the update refuses rather than installs corrupt
    bytes.

## Suggested follow-up work items (not done here)

- H1: trial-boot/auto-revert for OTA `BOOT.BIN`/`APP.BIN`, or BOOT-by-card
  only for beta.4.
- H2: re-hash each temporary file from the card before the swap.
- H3: ship a second release key; document key custody in `RELEASE_KEY.md`.
- M1: signed `model` field in the manifest, checked against the build.
- M2: verify the update server certificate once #108 lands.
- L1: `site_update.py` refuses a non-increasing `seq`.
