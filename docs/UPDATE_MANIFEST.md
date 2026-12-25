# The update manifest and how an online update runs

Status (2026-12-24): the format, its reader and the planner are built and
PC-tested in `crates/update` (C interface `shackbox_update.h`,
`sbx_upd_*`); since 2026-12-24 the firmware has it too: the Wi-Fi
transport, the start-up recovery and the page SET > Online Update
(docs/cloud/update-radio.md). The release key exists (Bruce's, made
2026-12-24; its public half is the firmware's only trusted key).
**Nothing ran on a radio yet and nothing is published**: publishing a
signed manifest needs Bruce's OK and his key (docs/RELEASE_CHECKLIST.md
"Online update").

## Where the radio looks

Only when the operator touches CHECK (no background check):

    https://shackbox.app/update/<channel>/MANIFEST.TXT     channel: release or beta
    https://shackbox.app/update/<channel>/<card path>      e.g. .../beta/IC-705/APP.BIN

HTTP/1.0 GET to shackbox.app port 443, `User-Agent: ShackBox`, nothing
else about the radio or its owner. Redirects are followed only to
shackbox.app itself (3 at most). Each file's Content-Length must be the
manifest's size for it; the manifest is at most 4096 bytes; a quiet link
for 20 s, a connection that does not open in 35 s, Wi-Fi lost or a body
cut short all stop the download cleanly ("cut": the old version runs, the
partial file is removed, and the next start finds nothing to mend).
`tools/site_update.py` lays a release out like this (unsigned).

**TLS for now.** The Wi-Fi chip holds no root certificates yet (#108), so
the connection is TLS that the module does not check against a
certificate (`TCP_STREAM_TLS_UNCHECKED`, as the weather fetch;
CLAUDE.md "WEATHER TLS FOR NOW"). That is acceptable for the update
because the transport is not what is trusted: every manifest must carry a
valid Ed25519 signature by a key built into the firmware, and every file
must match that manifest's size and SHA-256, before anything is
installed. A server or network in the middle can stop an update or offer
an old signed one (refused unless the operator agrees to go older, and
never below the manifest's `min-seq`), but cannot make the radio install
anything Bruce did not sign. Nothing secret is sent.

## What it is for

When the radio is on Wi-Fi it can fetch a small text file from
shackbox.app saying what the newest release is, show it, and on the
operator's touch download the card files itself, check each one, swap
them in and restart, keeping the previous version on the card to go back
to. A fake server, a wrong DNS answer or a damaged download must not be
able to install anything: every manifest is signed with the ShackBox
release key (kept offline), and the firmware holds only the public key.

## The file

Plain ASCII, lines ending in LF (no CR), at most 4096 bytes in all:

```
SBXUPD 1
seq 17
version 0.6.0-beta3
channel beta
model IC-705
min-seq 12
notes Fixes: FM squelch, D-STAR level. 70 cm still in testing.
file IC-705/APP.BIN 1698496 bef7a4e0...  (64 lowercase hex digits)
file IC-705/DSPPROG.BIN 245760 197bcb95...
file IC-705/APPS/XARA.BIN 901120 7a1aded8...
end
sig 3f2a...  (128 lowercase hex digits)
```

- `SBXUPD 1`: the format and its version. Any other first line is
  refused (an unknown version, or not a manifest).
- `seq`: the release number (decimal, no leading zeros, up to 2^32-1). It
  rises with every release and is the only thing compared for newer or
  older; `version` is only the text shown (1..32 characters, no spaces).
- `channel`: `release` or `beta`.
- `model`: the radio model this release is for (1 to 16 characters,
  capitals, digits, `_` and `-`; e.g. `IC-705`). The firmware refuses a
  manifest whose model is not its own build's (M1, error -11), so a
  release signed for one radio can never be offered to another even on the
  same channel and key.
- `min-seq`: the oldest installed release this one may update from (at
  most `seq`). A radio below it is refused, whatever the operator says;
  it needs an intermediate release (or a card reader).
- `notes <text>` (optional, 2026-12-24): one line on the radio's update
  page saying what the release changes, only right after `min-seq`: 1 to
  64 printable ASCII characters, single spaces, none at either end. It is
  signed with the rest, so a fake server cannot change it either.
- `file <path> <size> <sha256>`: one line per file, 1 to 32 files, 1 byte
  to 16 MiB each, 64 MiB in all. The path is from the card's root, `/`
  between folders, capitals, digits, `_` and `-`, 8.3 names (the FAT code
  has no long names), 2 or 3 parts.
- `end`, then `sig`: the Ed25519 signature (RFC 8032, pure Ed25519, no
  context) over every byte from the start of the file to the end of the
  `end` line, its LF included. Nothing may follow the `sig` line's LF.

The lines come in exactly this order; a missing, extra, repeated or
reordered line, a second space, a capital in the hex, a leading zero, or
anything after `end` refuses the whole manifest.

### Which files an update may write

Only these (one table, `ALLOWED` in `crates/update/src/manifest.rs`):

| Path | What |
|------|------|
| `IC-705/APP.BIN`, `IC-705/DSPPROG.BIN` | the program and the SHARC program |
| `IC-705/FPGATEST.BIN` | Open705's FPGA, when a release ships it |
| `IC-705/WORLD.MAP`, `SHACKBOX/MAPS/WORLD.MAP` | the world map |
| `IC-705/APPS/*.BIN` | the separate apps (XARA.BIN ...) |
| `SHACKBOX/MAPS/*.MAP` | map files |
| `SHACKBOX/LANG/*.TXT`, `SHACKBOX/LANG/*.FNT` | language packs |

`IC-705/BOOT.BIN` (the loader) is **not** in the table: BOOT.BIN is never
updated online (H1). A manifest that lists it is refused (`MfError::BootOta`,
code -31 on the radio) before anything is downloaded, with a clear message
that the loader is installed from the card only. A correctly-signed but
broken BOOT.BIN could brick a radio where only a card reader could recover
it, so the online path leaves it alone.

Refused everywhere, even where a pattern would match: any `.DAT` (Icom's
packages), and the names `SETTINGS`, `SETBAK`, `WIFI`, `EEPROM`,
`EECHECK`, `EEPR705`, `EEPR706`, `IDS`, `LOG`, `LOG1`..`LOG3`, `HOTSPOT`,
`WINLINK`. Settings, EEPROM backups, WIFI.TXT, logs, recordings, mail and
the user's own files are outside the table anyway. The radio's flash and
EEPROM are never written.

Two files in one folder may not share a name and the first two letters of
their extension (their temporary names would clash).

## Keys

The release key pair is made once on a PC that stays offline; the
secret key never goes on the radio, the site, GitHub or a cloud machine.
The firmware is built with 1 to 4 trusted public keys (so a new key can be
added before an old one is retired). A manifest signed by any other key
is refused before a single file is downloaded. Keys are made and
manifests written, signed and checked with `tools/shackbox-sign`
(docs/RELEASE_KEY.md). The crate's tests use a TEST ONLY
key whose secret is the SHA-256 of a public sentence: anybody can sign
with it, and it must never be built into a release.

## Install, step by step

The planner (`crates/update/src/plan.rs`) gives the firmware one card
action at a time and checks every byte; the firmware fetches and writes.

1. **Check**: only when the operator asks, or once a day when SET's
   switch for it is ON (OFF by default). The manifest is fetched and given
   to the planner with the card's `SHACKBOX/UPDATE/INSTALLD.TXT`. The
   signature is checked first, then the text.
2. **Offer**: newer, same, older, other channel or too old. A newer
   release on the same channel installs with a touch; the same or an
   older one, or another channel, only if the operator picks that on the
   screen; too old never.
3. **Download** (after the touch; refused on low battery or while
   transmitting, and stopped at once if either happens during it): each
   file goes to a temporary name in its own folder, extension `N` plus the
   first two letters of its own (`APP.BIN` -> `APP.NBI`). Its size and
   SHA-256 are checked as the bytes arrive. A file that is too long, too
   short, cut off or has a wrong hash stops everything: every temporary
   file is deleted at once, nothing is installed, the old version keeps
   running, and RETRY starts again.
   After every file has downloaded, each temporary file is **re-read from
   the card** and its SHA-256 checked against the signed manifest again
   (H2), so a card that stored wrong or short data (a fake-capacity card, a
   FAT write-back fault) is caught even though the hash of the received
   bytes passed; a mismatch deletes the temporary files and installs
   nothing.
4. **Before the swap**: `PREVIOUS.TXT` and the old kept files are deleted,
   then the signed manifest is saved as `SHACKBOX/UPDATE/PENDING.TXT`
   (and the card flushed). `PENDING.TXT` on the card means "a swap is in
   progress".
5. **Swap**: for each file, the current one is renamed to the kept name
   (`P` plus two letters: `APP.BIN` -> `APP.PBI`), then the temporary one
   to the real name.
   After the renames, each installed file is **re-read from the card**
   once more and its SHA-256 checked against the signed manifest (H2); a
   mismatch (a card that lies, a bad rename) rolls back to the old version
   at once, before the radio restarts into the new build.
6. **Commit**: `INSTALLD.TXT` becomes `PREVIOUS.TXT`; for a **core install**
   (one that replaces `APP.BIN` or `DSPPROG.BIN`) the signed manifest is also
   written as `SHACKBOX/UPDATE/TRIAL.TXT` before the next step, so that
   marker is present whenever `INSTALLD.TXT` is the new release; then
   `PENDING.TXT` becomes `INSTALLD.TXT` (this last rename ends the swap),
   then restart.
7. **Trial** (core installs only, H1): after the restart the new build is
   live but on trial. The firmware counts its boot attempts
   (`TRYCOUNT.TXT`); once the radio has run cleanly for a while the build is
   **confirmed** (`sbx_upd_confirm_in` drops `TRIAL.TXT`, keeping the new
   release and the kept old one for a manual GO BACK). If instead the new
   build does not start well, after a few un-confirmed boots the firmware
   **reverts** to the kept old version by itself (the ordinary rollback,
   which also drops `TRIAL.TXT`). A new build that crashes back to the
   loader is caught by the boot count; a new build that *hangs* without
   restarting needs the loader's own trial count and the hardware watchdog
   (for Bruce; docs/cloud/b4-update-fix.md). BOOT.BIN is never replaced
   online, so the loader that starts `APP.BIN` is always the known-good one.

A card error during steps 5 and 6 puts the kept files back at once. A
power cut anywhere is mended at the next start: if `PENDING.TXT` is
there, the firmware hands it (and `INSTALLD.TXT`, `PREVIOUS.TXT` if
there) to `sbx_upd_recover`, which puts every kept file back, removes
files the old release did not have (when that release is known), deletes
temporary files, mends the two manifests and restarts. When in doubt the
old version wins. A `PENDING.TXT` that does not verify (cut while being
saved, so nothing was swapped) is only deleted.

**Rollback** (the operator asks): `INSTALLD.TXT` and `PREVIOUS.TXT` must
both verify and every kept file must be on the card (checked first; if one
is missing nothing changes). Then `INSTALLD.TXT` is renamed to
`PENDING.TXT` and the same putting-back runs, so a power cut during a
rollback is recovered the same way. Only one previous version is kept.

The tests check these by relation: one bad byte anywhere, a cut or long
download, a card error at every step, a power cut before every step (and
during recovery and rollback): the card always ends with one whole
release, never a mix, and the user's files are never touched.

## Not decided or not built

- A radio test of all of it (docs/cloud/update-radio.md "Still needs a
  radio"), and the first signed manifest on shackbox.app (Bruce's step).
- The daily background check (`sbx_upd_set_auto`): not used; Bruce chose
  a manual CHECK only (2026-12-24).
- Root certificates on the Wi-Fi chip (#108): then the connection is
  checked too (the signature stays the trust).
- BOOT.BIN is never updated online (H1): it is installed from the card
  only, so the loader that starts `APP.BIN` is always known-good. The
  loader's own trial count and the hardware watchdog (for a new `APP.BIN`
  that hangs rather than crashes) are left for Bruce
  (docs/cloud/b4-update-fix.md "H1").
