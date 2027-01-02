#!/usr/bin/env python3
r"""Bring the web installer's card (site/card/) up to a released online update.

    python3 tools/site_card_update.py                    site/update/beta/, what the radios get
    python3 tools/site_card_update.py --channel release
    python3 tools/site_card_update.py --check            say what would change, write nothing

site/card/ is filled from a full release's zip (tools/site_card.py); online
updates go to site/update/<channel>/. Without this step the installer goes on
putting the last full release on new cards (issue #245). Run it after the
update is signed, and commit both together (docs/RELEASE_CHECKLIST.md "Online
update"). It copies files that are already released and builds nothing.

From the update (each file by its size and SHA-256 in the SIGNED manifest):

    IC-705/APP.BIN, DSPPROG.BIN, WORLD.MAP, FPGATEST.BIN, IC-705/APPS/*.BIN

Kept from the card's own release, because an online update never carries them
(each by the card's SHA256SUMS.txt); a radio that updated itself has the same:

    IC-705/BOOT.BIN, tools/hook/hook.bin                 the loader and the boot hook
    IC-705/FPGA/VA3BPF.BIN, IC-705/BBS/*, IC-705/SPLASH.BMP

So an update that needs a new loader or hook needs a full release first.

It refuses, and writes nothing, if
  - the manifest is not signed by a key in firmware/src/app/update_keys.h (only
    the PUBLIC key is read; nothing here signs), or a file is missing, is not
    the manifest's, is not in the manifest, or is not one the installer knows;
  - a kept file is missing or is not the one in the card's SHA256SUMS.txt;
  - any file fails the installer's own checks: the FPGA pins of site_card.py AND
    of site/install/js/card.js, the games' pins, an app's name, header, app block
    and CRC, the hook's room, and release.py's refusals of Icom's files;
  - the update is older than the card, or has not got an app the card has
    (--drop-apps takes those off the card).

Then it writes SHA256SUMS.txt, VERSION.txt (the update's version) and, in
RELEASE.json, "card": {"version": V, "update": N}. The rest of RELEASE.json
stays: it describes the release zip on GitHub, which is still the older one.
Standard library only. Exit status: 0 done, 1 usage, 2 refused.
"""
import argparse
import hashlib
import json
import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import site_card  # noqa: E402

TOP = site_card.TOP
UPDATE = ("IC-705/APP.BIN", "IC-705/DSPPROG.BIN", "IC-705/WORLD.MAP", site_card.FPGATEST)   # always in one
KEPT = ("IC-705/BOOT.BIN", site_card.HOOK, site_card.VA3BPF)                                # always on the card
SUM = re.compile(r"([0-9a-f]{64}) [ *](.+)")


def sha(data):
    return hashlib.sha256(data).hexdigest()


def version_key(v):
    """A sort key in SemVer's order: 1.0.0-rc.3 < 1.0.0-rc.3.4 < 1.0.0-rc.10 < 1.0.0."""
    core, _, pre = v.partition("+")[0].partition("-")
    ids = [(0, int(x), "") if x.isdigit() else (1, 0, x) for x in pre.split(".")] if pre else []
    return [int(x) for x in core.split(".")], not pre, ids


def trusted_keys(fw):
    """The release's public keys, as the firmware has them."""
    text = (Path(fw) / "src" / "app" / "update_keys.h").read_text(encoding="utf-8")
    m = re.search(r"upd_keys\[[^]]*\]\s*=\s*\{(.*?)\};", text, re.S)
    raw = bytes(int(h, 16) for h in re.findall(r"0x([0-9a-fA-F]{2})", m.group(1))) if m else b""
    if not raw or len(raw) % 32:
        raise ValueError("no public keys read from firmware/src/app/update_keys.h")
    return [raw[i:i + 32] for i in range(0, len(raw), 32)]


def signed_by(key, msg, sig):
    """Ed25519 (RFC 8032, 5.1.7), on upd_testsign.py's arithmetic."""
    import upd_testsign as E  # firmware/tools, on the path since use_firmware()
    s = int.from_bytes(sig[32:], "little")
    y = int.from_bytes(key, "little")
    sign, y = y >> 255, y & (1 << 255) - 1
    if s >= E.L or y >= E.p:
        return False
    x = E.recover_x(y, sign)
    if (x * x * (1 + E.d * y * y) - (y * y - 1)) % E.p:
        return False                                    # not a point of the curve
    minus_a = (-x % E.p, y, 1, -x * y % E.p)
    k = E.h512(sig[:32] + key + msg) % E.L
    return E.encode(E.add(E.mul(s, E.G), E.mul(k, minus_a))) == sig[:32]


def read_manifest(path, keys, channel):
    """(seq, version, {name: (size, sha256)}) of a signed MANIFEST.TXT; raises ValueError."""
    raw = Path(path).read_bytes()
    m = re.fullmatch(rb"(SBXUPD 1\n(?:[ -~]+\n)+?end\n)sig ([0-9a-f]{128})\n", raw)
    if not m:
        raise ValueError("%s: not a signed manifest (sign it first: docs/RELEASE_CHECKLIST.md)" % path)
    if not any(signed_by(k, m.group(1), bytes.fromhex(m.group(2).decode())) for k in keys):
        raise ValueError("%s: not signed by the release key the firmware trusts" % path)
    head, files = {}, {}
    for line in m.group(1).decode().splitlines()[1:-1]:
        word, _, rest = line.partition(" ")
        if word == "file":
            name, size, digest = rest.split(" ")
            files[name] = (int(size), digest)
        else:
            head[word] = rest
    if head.get("channel") != channel or head.get("model") != "IC-705":
        raise ValueError("%s: for channel %s, model %s; the installer's card is for an IC-705, channel %s"
                         % (path, head.get("channel"), head.get("model"), channel))
    if not site_card.release.VERSION.fullmatch(head["version"]):
        raise ValueError("%s: version %r" % (path, head["version"]))
    return int(head["seq"]), head["version"], files


def update_files(folder, listed):
    """{name: bytes} of the update's files, each the manifest's; raises ValueError."""
    why, files = [], {}
    for n, (size, digest) in listed.items():
        if n not in UPDATE and not n.startswith(site_card.APPS):
            why.append("%s: the installer does not put this file on a card (site/install/js/card.js)" % n)
            continue
        p = folder / n
        data = p.read_bytes() if p.is_file() else None
        if data is None:
            why.append("%s: in the manifest, not in %s" % (n, folder))
        elif len(data) != size or sha(data) != digest:
            why.append("%s: not the manifest's file (size or SHA-256)" % n)
        else:
            files[n] = data
    why += ["%s: not in the update" % n for n in UPDATE if n not in listed]
    for p in sorted(folder.rglob("*")):
        n = p.relative_to(folder).as_posix()
        # NAME.DFZ is the packed copy of a listed NAME, for the radio only
        if p.is_file() and n != "MANIFEST.TXT" and n not in listed and n.removesuffix(".DFZ") not in listed:
            why.append("%s: in %s, not in the manifest" % (n, folder))
    if why:
        raise ValueError("\n  ".join(why))
    return files


def card_files(card):
    """{name: bytes} of the card's own release, each the one in its SHA256SUMS.txt; raises ValueError."""
    why, files = [], {}
    for line in (card / "SHA256SUMS.txt").read_text().splitlines():
        m = SUM.fullmatch(line.strip())
        if not m:
            raise ValueError("card/SHA256SUMS.txt: %r" % line)
        p = card / m.group(2)
        data = p.read_bytes() if p.is_file() else None
        if data is None or sha(data) != m.group(1):
            why.append("card/%s: missing, or not the one in card/SHA256SUMS.txt" % m.group(2))
        files[m.group(2)] = data
    why += ["card/%s: not on the card" % n for n in KEPT if n not in files]
    if why:
        raise ValueError("\n  ".join(why))
    return files


def checks(files, card_js):
    """Why the installer (or release.py) would not take @files: [] if it would."""
    release, why = site_card.release, []
    for n, data in files.items():
        why += ["%s: %s" % (n, w) for w in release.icom_reasons(n, data)]
        if n == site_card.HOOK:
            if len(data) > release.HOOK_MAX:
                why.append("%s: %d bytes, more than the hook's room (%d)" % (n, len(data), release.HOOK_MAX))
        elif not n.startswith("IC-705/"):
            why.append("%s: not a file of the installer's card" % n)
        elif n not in ("IC-705/DSPPROG.BIN", site_card.FPGATEST, site_card.VA3BPF):
            # DSPPROG.BIN's own check needs the build folder, and was made when the release was;
            # the two FPGAs go by their pins, below
            why += ["%s: %s" % (n, w) for w in release.card_reasons(n[len("IC-705/"):], Path(n), data)]
    for n, const, pin in ((site_card.FPGATEST, "FPGATEST_SHA256", site_card.FPGATEST_SHA256),
                          (site_card.VA3BPF, "VA3BPF_SHA256", site_card.VA3BPF_SHA256)):
        m = re.search(r"^export const %s = '([0-9a-f]{64})';" % const, card_js, re.M)
        for where, want in (("tools/site_card.py", pin), ("site/install/js/card.js", m and m.group(1))):
            if sha(files[n]) != want:
                why.append("%s: SHA-256 %s is not the one pinned in %s (%s)" % (n, sha(files[n]), where, const))
    return why


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--channel", choices=("beta", "release"), default="beta",
                    help="the released update's folder (never test/: beta builds are not for new users)")
    ap.add_argument("--site", default=str(TOP / "site"), help="the site's folder (site/)")
    ap.add_argument("--firmware", default=str(TOP / "firmware"),
                    help="the firmware tree: tools/release.py's checks and the public key")
    ap.add_argument("--drop-apps", action="store_true", help="take apps the update has not got off the card")
    ap.add_argument("--check", action="store_true", help="every check, and say what would change; write nothing")
    a = ap.parse_args(argv)
    site_card.use_firmware(a.firmware)
    card, folder = Path(a.site) / "card", Path(a.site) / "update" / a.channel
    try:
        seq, version, listed = read_manifest(folder / "MANIFEST.TXT", trusted_keys(a.firmware), a.channel)
        new, old = update_files(folder, listed), card_files(card)
        have = (card / "VERSION.txt").read_text().strip()
        if version_key(version) < version_key(have):
            raise ValueError("the update is %s, the card is already %s" % (version, have))
        gone = [n for n in old if n.startswith(site_card.APPS) and n not in new]
        if gone and not a.drop_apps:
            raise ValueError("on the card, not in the update: %s (--drop-apps takes them off)" % ", ".join(gone))
        # the card's order kept, new apps at the end
        files = {n: new.get(n, d) for n, d in old.items() if n not in gone}
        files.update((n, d) for n, d in new.items() if n not in files)
        why = checks(files, (Path(a.site) / "install" / "js" / "card.js").read_text(encoding="utf-8"))
        if why:
            raise ValueError("\n  ".join(why))
        meta = json.loads((card / "RELEASE.json").read_text())
        meta["card"] = {"version": version, "update": seq}
    except (ValueError, OSError) as e:
        print("site_card_update: refused, nothing written:\n  %s" % e, file=sys.stderr)
        return 2
    changed = [n for n in files if files[n] != old.get(n)]
    if not a.check:
        site_card.write_card(card, files, version, json.dumps(meta, indent=2) + "\n")
    print("site_card_update: %s%s -> ShackBox %s (online update %d): %d files, %d from the update, %d changed, %d dropped"
          % ("would be: " if a.check else "", have, version, seq, len(files), len(new), len(changed), len(gone)))
    print("  kept from the card's release: %s" % ", ".join(n for n in files if n not in new))
    return 0


if __name__ == "__main__":
    sys.exit(main())
