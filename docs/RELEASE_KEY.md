# The ShackBox release key

Status (2026-12-20): **no release key exists and nothing here is decided.**
Every choice below (which machine, where the secret is kept, how many
backups, when to change keys) is Bruce's. This page describes how the tool
`shackbox-sign` (tools/shackbox-sign) supports a careful setup; it is a
proposal, not a rule.

The online update (docs/UPDATE_MANIFEST.md) installs a release only if its
manifest is signed by one of the 1 to 4 public keys built into the
firmware. Whoever holds a matching secret key can make every ShackBox radio
install their files, so the secret key is the most valuable thing in the
project.

## What the tool does

```
shackbox-sign keygen   --out SECRET_FILE --pub PUBLIC_FILE
shackbox-sign manifest --dir RELEASE_DIR --seq N --version V --channel release|beta --min-seq M --out MANIFEST.TXT
shackbox-sign sign     --key SECRET_FILE MANIFEST.TXT
shackbox-sign verify   --pub PUBLIC_FILE --dir RELEASE_DIR MANIFEST.TXT
```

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

The firmware's table of trusted keys (given to `sbx_upd_init`, 1 to 4
keys) gets the line of key 1 **and** key 2. Public keys are not secret: they
can be in the public repository and in every APP.BIN. With both in, a
release signed by either installs, so the spare can take over without a
card-reader update.

## Signing a release

1. On the normal PC, build the release folder (the card files only: APP.BIN,
   BOOT.BIN, DSPPROG.BIN, apps, maps, language packs) and write the
   unsigned manifest:
   `shackbox-sign manifest --dir release --seq 18 --version 0.6.0 --channel
   release --min-seq 12 --out MANIFEST.TXT`.
   It refuses anything an update may not write (any `.DAT`, settings,
   EEPROM backups, WIFI.TXT, logs).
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

- Whether to make the key at all before the online update is in the
  firmware.
- The machine, the media, the number and places of backups, paper or not.
- Whether one person or two must be present to sign.
- Where the signed manifest is published, and one per channel or one in
  all.
- When to change keys routinely (for example, yearly) besides after a
  loss.
