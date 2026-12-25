# The ShackBox release key

Status (2026-12-25): **one release key exists; a second (spare) key must be
added before the first signed beta.4.** Bruce made release **key 1** on
2026-12-24 with `shackbox-sign keygen`; its public half is built into the
firmware (`firmware/src/app/update_keys.h`, `UPD_NKEYS 1`), its secret half
is Bruce's alone. The online update is first used in beta.4, and the public
keys cannot be added to already-installed radios except by an update they
can only take if they already trust the signer — so **key 2 (an offline,
unused spare) has to ship in the first signed beta.4**, or a lost/stolen
key 1 could never be retired over the air (H3 below). Making key 2, where
the secrets live, how many backups, and when to change keys are all
Bruce's: the steps below are how the tool `shackbox-sign`
(tools/shackbox-sign) supports a careful setup.

The online update (docs/UPDATE_MANIFEST.md) installs a release only if its
manifest is signed by one of the 1 to 4 public keys built into the
firmware. Whoever holds a matching secret key can make every ShackBox radio
install their files, so the secret key is the most valuable thing in the
project.

## What the tool does

```
shackbox-sign keygen   --out SECRET_FILE --pub PUBLIC_FILE
shackbox-sign manifest --dir RELEASE_DIR --seq N --version V --channel release|beta --model IC-705 --min-seq M --out MANIFEST.TXT
shackbox-sign sign     --key SECRET_FILE MANIFEST.TXT
shackbox-sign verify   --pub PUBLIC_FILE --dir RELEASE_DIR MANIFEST.TXT
```

The manifest also carries a signed `model` (M1): a radio refuses a release
whose model is not its own, so a build for another radio (e.g. an IC-7110)
can never be offered to an IC-705. `IC-705/BOOT.BIN` is never updated
online (H1): the loader is installed from the card only, and both
`shackbox-sign` and `tools/site_update.py` leave it out. `tools/site_update.py`
also refuses a release number that does not go up over the published one
(L1, its `--prev`).

- `keygen` takes 32 bytes from the operating system's random source
  (`getrandom`), never overwrites a file, writes the secret file with mode
  0600 on Unix, and prints the public key and the line for the firmware's
  trusted-key table. It never prints the secret.
- `manifest` and `verify` need no secret: they can run on the normal build
  PC. `sign` is the only step that needs the secret key.
- `verify` runs the same reader the firmware runs (`update::manifest::read`,
  also behind `sbx_upd_offer`), then checks every file's size and SHA-256.

**The signing code is not constant time.** Its timing can depend on the
secret. That does not matter on an offline machine that signs a few
manifests a year, and it is the reason the tool must never run on a server,
in CI or on any machine someone else can watch or run code on.

### Key file formats

Secret file (92 bytes, plain ASCII, LF line ends):

```
SHACKBOX-SIGN SECRET KEY 1
<64 lowercase hex digits: the 32-byte Ed25519 seed of RFC 8032>
```

Public file:

```
SHACKBOX-SIGN PUBLIC KEY 1
<64 lowercase hex digits: the 32-byte Ed25519 public key>
```

The secret file is not encrypted by the tool: protect it with the medium it
lives on (an encrypted USB stick, below). The repository's `.gitignore`
refuses `*.secret`, `*.key` and `*.sbxkey`, as a last guard; do not rely on
it.

## Making the key (a suggestion)

1. Use a PC that is not on any network while the key exists on it: a spare
   laptop with Wi-Fi off and no cable, or a live USB Linux started with
   networking off. Build `shackbox-sign` on the normal PC (`cargo build
   --release -p shackbox-sign`) and carry the program over on a USB stick.
2. Run `shackbox-sign keygen --out shackbox-release-1.secret --pub
   shackbox-release-1.pub` with both files on the encrypted stick (not the
   PC's own disk).
3. Make a second copy of the secret on a second encrypted stick, and keep
   the two apart (for example one in the RV, one with family). A paper
   copy of the 64 hex digits in a sealed envelope is a third choice:
   anyone who reads it can sign releases.
4. Make the second key pair (`shackbox-release-2`) the same way and keep it
   the same way, but do not use it: it is the spare (see below).
5. Copy only the two `.pub` files back to the normal PC.

Never put a secret file on GitHub (the repository is public), the website,
email, a cloud drive, a chat, CI secrets, the radio or its SD card, or any
machine that goes online.

## Putting the public key into the firmware

`keygen` prints a line like

```
{ 0xcb, 0x29, ... }, /* ShackBox release key cb29ae4629cb090b */
```

The firmware's table of trusted keys (`firmware/src/app/update_keys.h`,
given to `sbx_upd_init`, 1 to 4 keys) should hold the line of key 1 **and**
key 2. Public keys are not secret: they can be in the public repository and
in every APP.BIN. With both in, a release signed by either installs, so the
spare can take over without a card-reader update. Today `update_keys.h` has
only key 1 (`UPD_NKEYS 1`).

### H3 — add key 2 before the first signed beta.4 (Bruce's own steps)

This is Bruce's to do; nothing here makes a key, and no secret key is ever
asked for, printed, committed or sent anywhere.

1. On the offline PC (networking off; see "Making the key"), make the spare:
   `shackbox-sign keygen --out shackbox-release-2.secret --pub
   shackbox-release-2.pub` with both files on an encrypted stick. Do **not**
   use key 2 to sign anything: it stays offline and unused.
2. Copy only `shackbox-release-2.pub` back to the build PC. From it, get the
   firmware line: `shackbox-sign` prints it at keygen, or run it again on the
   `.pub` — never on the secret.
3. Edit `firmware/src/app/update_keys.h`: set `#define UPD_NKEYS 2` and add
   key 2's `{ 0x.., ... }` line after key 1's in `upd_keys[]`. Keep key 1
   first (it is the one that signs). Do not remove key 1.
4. Build and ship beta.4 with both keys in. Because the public keys travel
   only inside APP.BIN, every radio that installs this first signed beta.4
   then trusts both keys, so a later release signed by key 2 can retire key 1
   without a card reader. If key 2 is added only after radios are in the
   field, those radios can never be moved to it over the air.
5. Store key 2's secret offline, apart from key 1's, and never let either
   secret touch the repository, the site, GitHub, a cloud machine, CI, a
   chat, the radio or its card.

Until key 2 is added, `UPD_NKEYS` is 1: a lost or stolen key 1 would leave
already-deployed radios with no safe over-the-air recovery (a card reader
for each). That is why key 2 goes in before the first signed release.

## Signing a release

1. On the normal PC, build the release folder (the online-updatable card
   files: APP.BIN, DSPPROG.BIN, FPGATEST.BIN, apps, maps, language packs —
   **not** BOOT.BIN, which is card-only, H1) and write the unsigned
   manifest:
   `shackbox-sign manifest --dir release --seq 18 --version 0.6.0 --channel
   release --model IC-705 --min-seq 12 --out MANIFEST.TXT`
   (or lay the whole thing out with `tools/site_update.py`, which fills in
   `--model` and, with `--prev`, refuses a non-increasing `--seq`, L1).
   It refuses anything an update may not write (any `.DAT`, settings,
   EEPROM backups, WIFI.TXT, logs, and BOOT.BIN).
2. Read MANIFEST.TXT (it is short and plain), copy it to the offline PC.
3. On the offline PC: `shackbox-sign sign --key /media/stick/shackbox-release-1.secret
   MANIFEST.TXT`. The tool refuses a manifest already signed or one the
   firmware would refuse.
4. Copy the signed MANIFEST.TXT back and check it against the very files
   that will be published:
   `shackbox-sign verify --pub shackbox-release-1.pub --dir release MANIFEST.TXT`.
5. Publish (where the manifest lives on shackbox.app is not decided yet;
   publishing is Bruce's call).

`seq` must rise with every release; `min-seq` is the oldest release that may
update straight to this one.

## If a key is lost or leaked

- **Lost** (both copies gone, nobody else has it): sign the next release
  with key 2. That release's firmware should list key 2 and a new spare key
  3; drop key 1 from it.
- **Leaked** (anyone else may have it): the same, at once, and treat every
  manifest signed by key 1 after the leak as hostile. Radios still running
  firmware that trusts key 1 can be fed a fake update by whoever holds it
  until they install the release that drops key 1, so: publish that release
  signed with key 2, raise its `min-seq` so older paths are closed, and say
  plainly on the site and in the beta notes what happened and that users
  should update (or copy the card by hand). Radios on releases that trust
  only key 1 can only be moved off it by a release signed with key 1 (if
  Bruce still has it), which the other holder can match: a card reader is
  the safe way for them.
- **Both keys leaked or lost**: the online update cannot be trusted any
  more; every radio needs a release copied with a card reader, built with
  new keys.

## Not decided (Bruce)

- Making key 2 (the spare) and adding it to the firmware before the first
  signed beta.4 (H3 above) — this one should be done before that release.
- The machine, the media, the number and places of backups, paper or not.
- Whether one person or two must be present to sign.
- Where the signed manifest is published, and one per channel or one in
  all.
- When to change keys routinely (for example, yearly) besides after a
  loss.
