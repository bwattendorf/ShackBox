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
    https://shackbox.app/update/test/...                   the beta builds, read only while
                                                           SET > Online Update > BETA BUILDS is ON;
                                                           their manifest says "channel beta"

**The name's address** (#297; PC-tested, radio check pending). The Wi-Fi
module asks the name server that the network gave it (DHCP), three times, a
second apart, or once if that took over 10 s. Only when that fails, the radio
sends one question of its own (an A record, UDP port 53) to 1.1.1.1
(Cloudflare) and, without a good answer in 3 s, one to 8.8.8.8 (Google):
`wifi/tcp_stream.c`, `lib/dns_msg.c`. This is done for the name shackbox.app
and no other, so no other host the radio talks to is ever named to them. An
answer counts only from the server and port asked, with the question's number
and name, whole, and with an address of the Internet (not 0, private, or a
group's). The address is used for 10 minutes or until the network is lost. The
name in TLS (SNI and the certificate's check) and in the Host header stays
shackbox.app, and nothing changes in what is trusted: a wrong address can
only make the update fail, as the signature decides.

HTTP/1.0 GET to shackbox.app port 443, `User-Agent: ShackBox`, nothing
else about the radio or its owner. Redirects are followed only to
shackbox.app itself (3 at most). Each file's Content-Length must be the
manifest's size for it; the manifest is at most 8192 bytes (4096 up to beta.3); a quiet link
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

Plain ASCII, lines ending in LF (no CR), at most 8192 bytes in all:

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
- `file <path> <size> <sha256>`: one line per file, 1 to 64 files (32 up to beta.3), 1 byte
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
`WINLINK`; but not in `IC-705/APPS`, where a `.BIN` is an app (`LOG.BIN` and
`WINLINK.BIN` are ours). Settings, EEPROM backups, WIFI.TXT, logs, recordings, mail and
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
4. **Before the swap**: `PREVIOUS.TXT`, `KEPT.TXT` and the old kept files
   are deleted. Each file about to be replaced is read, and its size and
   SHA-256 (or that there was none) are written to
   `SHACKBOX/UPDATE/KEPT.TXT`: this is the way back, and it is there from a
   radio's first online update on. Then the signed manifest is saved as
   `SHACKBOX/UPDATE/PENDING.TXT` (and the card flushed). `PENDING.TXT` on
   the card means "a swap is in progress".
5. **Swap**: for each file, the current one is copied to the kept name
   (`P` plus two letters: `APP.BIN` -> `APP.PBI`), the copy is read back
   and checked against `KEPT.TXT`, then the temporary one goes over the
   real name. After the last one, each installed file is **re-read from the
   card** and its SHA-256 checked against the signed manifest (H2), while
   `PENDING.TXT` is still there: a mismatch, or a power cut during this
   check, goes back to the old version.
6. **Commit**: `INSTALLD.TXT` becomes `PREVIOUS.TXT`; for a **core install**
   (one that replaces `APP.BIN` or `DSPPROG.BIN`) the signed manifest is also
   written as `SHACKBOX/UPDATE/TRIAL.TXT` before the next step, so that
   marker is present whenever `INSTALLD.TXT` is the new release; then
   `PENDING.TXT` becomes `INSTALLD.TXT` (this last rename ends the swap),
   then restart. A restart asked for while transmitting waits for the end
   of the transmission.
7. **Trial** (core installs only, H1): see "The trial" below.

A card error during steps 5 and 6 puts the kept files back at once (if that
fails too, `PENDING.TXT` stays for the next start). A
power cut anywhere is mended at the next start: if `PENDING.TXT` is
there, the firmware hands it (and `INSTALLD.TXT`, `PREVIOUS.TXT` if
there) to `sbx_upd_recover`, which puts every kept file back, removes
files the old release did not have (when that release is known), deletes
temporary files, mends the two manifests and restarts. When in doubt the
old version wins. A `PENDING.TXT` that was read and does not verify (cut
while being saved, so nothing was swapped) is only deleted.

**Not read is not "not there".** A read that fails is tried once more after
a short pause (50 ms: the driver has just abandoned the transfer). The one
exception is a read that is part of a write to the card (its file table and
folders): then that write counts as failed, and the next start does it
again. If the card
still does not give up `PENDING.TXT`, `KEPT.TXT`, `INSTALLD.TXT`,
`PREVIOUS.TXT`, `APP.BIN`, `DSPPROG.BIN` or a kept copy of those two,
nothing is decided from that: the start stops, `PENDING.TXT` stays, and the
next start looks again. For an app or a map the rest goes back first and
`PENDING.TXT` stays as well. The same for GO BACK and a trial: an error,
nothing changed.

**Without `KEPT.TXT`.** If a radio's first online update is cut and
`KEPT.TXT` is damaged or gone too, nothing on the card says what the files
were. The kept files still go back, so `APP.BIN` and `DSPPROG.BIN` belong
together, but an app or a map that came with the new version may be left.
That can not be mended by itself: `MIXED.TXT` is written, before
`PENDING.TXT` is deleted, so that a second power cut does not lose it, and the page says
"The cut update may have left a newer app or map: INSTALL again", until an
install or GO BACK works (or the next start finishes one that was cut late).
The page also says so when that file is the same in both versions: without
`KEPT.TXT` nothing on the card can tell.

**Going back** (GO BACK on the page, `update rollback` on the console, or
the trial by itself): `INSTALLD.TXT` must verify and be for this radio
model, and so must `PREVIOUS.TXT` if it is there. What each file was comes
from `KEPT.TXT` (it names the manifest it belongs to and carries its own
SHA-256; a damaged one, another release's, or one that names just what is
installed is not used), else from `PREVIOUS.TXT`. With nothing to go back
to it is refused, and an offer on the page stays as it was. First every kept file is read and checked; if one is missing
or damaged, or the card has no room for the largest one, nothing changes.
Then `INSTALLD.TXT` is renamed to `PENDING.TXT` and, file by file: the kept
one is checked, copied over the one in place, read back, and only then
deleted. **The first file that cannot be put back stops it**, before any
bookkeeping: `PENDING.TXT` stays and the next start goes on from there, as
after a power cut. Only one previous version is kept.

**The owner's own files.** A start never replaces an `APP.BIN` or
`DSPPROG.BIN` that the owner copied to the card with a card reader or over
USB. Before a recovery, before a trial's start is counted and before a
trial goes back, both are compared with the release and with what it
replaced. One that is neither, and does not carry the fixed date and time
the update gives its own files (2025-12-07 07:05:10), is the owner's: all
files stay as they are, the update's marks (`PENDING.TXT`, `TRIAL.TXT`,
`TRYCOUNT.TXT`) and temporary files are deleted, and nothing restarts. An
app or a map of his own stays too while the rest goes back. GO BACK and
INSTALL, which he touches himself, do replace them.

### The trial

After a core install the new version is live but on trial until it has run
well. The firmware (`firmware/src/app/upd_run.c`) works like this:

- **What counts.** Each start writes itself down in `TRYCOUNT.TXT` as a
  start that has not ended well. When the program ends as it should
  (switched off with POWER, by the auto power-off or by the low battery;
  restarted; an app started) the count is deleted. A crash, a hang, or the
  power pulled leaves it. So only bad ends **in a row** add up: switching
  off soon after the start, however often, never puts a good version back.
  Switching off while a file is being sent to or from the radio (USB,
  Wi-Fi) counts as a bad end: the card is busy and nothing more is written.
  A job of the update itself is waited for, up to 15 s.
- **Going back.** With three bad ends in a row on the card, the next start
  puts the old version back and restarts. That start does not wait for the
  battery's first reading; a battery measured as low puts it off to a later
  start. If it cannot be done (a kept file damaged, a card error, no room)
  the count stays, the page says so, and every start tries again.
- **Confirmed.** Once the radio has been up for 60 s, and the screen's task
  and the radio's task are then both seen running over 2 s, `TRIAL.TXT` and
  the count are deleted: the new version is kept, and the old one stays on
  the card for GO BACK. If either stands still the version is only not
  confirmed yet; that alone never puts it back. If the card refuses, it is
  asked again every 10 s. An offer or a download on the page is not touched.

**What the trial does not catch.** `BOOT.BIN` is never replaced online, so
the loader that starts `APP.BIN` is always the known-good one; but:

- **It needs the owner's hand.** After a crash, or a hang that the watchdog
  ends, the loader does not start `APP.BIN` again: it waits, with the
  reason on its screen. Each of the starts above is the owner switching
  off and on.
- A crash or a hang **very early**, in the program's own start before
  `upd_run_start`, is never counted, so nothing goes back. The way out is
  the old files from a card reader (`APP.PBI` is the old `APP.BIN`).
- A hang inside `card_ready` **after** `upd_run_start` is counted.
- A version whose **screen is dark or frozen but which switches off
  normally** is never confirmed and never put back by itself: GO BACK over
  the console (`update rollback`), or a card reader.
- A crash **after it was confirmed** (after about a minute) is not on trial
  any more: GO BACK.
- **After the card reader's way back** the apps, the maps and `FPGATEST.BIN`
  are still the new version's until GO BACK.
- **The power pulled** cannot be told from a hang. A radio run from a supply
  that is cut at the wall three times in a row, each within a minute of
  switching on, goes back to the old version.

The tests check these by relation: one bad byte anywhere, a cut or long
download, a card error at every step, a power cut before every step (and
during recovery, rollback and a trial's own way back), a power cut and then
a sector that cannot be read in the start that mends it: the card always ends with one whole
release, never a mix, unless `KEPT.TXT` is lost too (see "Without
`KEPT.TXT`"; the page then says so), and the user's files are never touched.

## Not decided or not built

- A radio test of all of it (docs/cloud/update-radio.md "Still needs a
  radio"), and the first signed manifest on shackbox.app (Bruce's step).
- The daily background check (`sbx_upd_set_auto`): not used; Bruce chose
  a manual CHECK only (2026-12-24).
- Root certificates on the Wi-Fi chip (#108): then the connection is
  checked too (the signature stays the trust).
- BOOT.BIN is never updated online (H1): it is installed from the card
  only, so the loader that starts `APP.BIN` is always known-good. A trial
  count in the loader itself and the hardware watchdog would catch the
  early crash and restart after a hang without the owner ("What the trial
  does not catch"); both need a new BOOT.BIN and are left for Bruce
  (docs/cloud/b4-update-fix.md "H1").
