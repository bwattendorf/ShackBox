#!/usr/bin/env python3
r"""Lay out a ShackBox release for the online update (site/update/<channel>/),
with an UNSIGNED MANIFEST.TXT for Bruce to sign.

    python3 tools/site_update.py --seq 7 --min-seq 1 --channel beta \
        [--notes "Fixes: FM squelch."] firmware/dist/ShackBox-0.6.1.zip

From a zip made by firmware/tools/make_release.py (each file checked against
the zip's SHA256SUMS.txt and release.py's refusals, as tools/site_card.py
checks them), it copies ShackBox's own program files at their card paths:

    IC-705/BOOT.BIN, APP.BIN, DSPPROG.BIN, WORLD.MAP     always
    IC-705/APPS/NAME.BIN                                 every app in the release

into OUT/<channel>/ (default site/update/beta/) and runs

    shackbox-sign manifest --dir OUT/<channel> --seq N --version V
                           --channel C --min-seq M [--notes TEXT] --out MANIFEST.TXT

so OUT/<channel>/MANIFEST.TXT lists each file's size and SHA-256 but is NOT
signed: the radio refuses it until Bruce signs it on his own PC with the
release key (docs/RELEASE_CHECKLIST.md "Online update"):

    shackbox-sign sign --key <his secret key file> site/update/beta/MANIFEST.TXT
    shackbox-sign verify --pub <the public key file> --dir site/update/beta site/update/beta/MANIFEST.TXT

FPGATEST.BIN goes along (only the pinned build, tools/site_card.py): a radio
whose copy is the same does not fetch it. Never the splash picture, Icom's files, settings, EEPROM backups,
WIFI.TXT or logs (shackbox-sign refuses those too). Never writes into a
channel folder that already holds anything: a published release is never
changed in place (remove the old folder on purpose first).

--sign PROGRAM: the shackbox-sign to run (default target/release/shackbox-sign;
`cargo build --release -p shackbox-sign` makes it).

--prev MANIFEST: the previously published MANIFEST.TXT (or its folder). The
release number must go up with every release, so --seq is refused if it is
not higher than the published one (the channel folder's own manifest is
checked too). Omit --prev only for a first release or a deliberate downgrade.

Exit status: 0 laid out, 1 usage, 2 refused (nothing written).
"""
import argparse
import shutil
import subprocess
import sys
import zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import site_card  # noqa: E402

TOP = site_card.TOP
# The program files an online update may carry. NOT BOOT.BIN: the loader is
# installed from the card only (H1, docs/UPDATE_MANIFEST.md), so it is left
# out of the manifest here and shackbox-sign would refuse it anyway.
UPDATE = tuple(n for n in site_card.CARD if n != "IC-705/BOOT.BIN") + (site_card.FPGATEST,)  # APP, DSPPROG, WORLD.MAP


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("zip", help="a release zip from firmware/tools/make_release.py")
    ap.add_argument("--seq", type=int, required=True, help="this release's number (each one higher)")
    ap.add_argument("--min-seq", type=int, required=True, help="the oldest release that may update to it")
    ap.add_argument("--channel", choices=("release", "beta", "test"), required=True,
                    help="the folder; test: the beta builds, for radios with BETA BUILDS ON")
    ap.add_argument("--model", default="IC-705",
                    help="the radio model this release is for (M1; default IC-705)")
    ap.add_argument("--notes", help="one line the radio's page shows (1-64 ASCII characters)")
    ap.add_argument("--out", default=str(TOP / "site" / "update"), help="the site's update folder (site/update/)")
    ap.add_argument("--firmware", default=str(TOP / "firmware"), help="the firmware tree whose tools/release.py checks")
    ap.add_argument("--sign", default=str(TOP / "target" / "release" / "shackbox-sign"),
                    help="the shackbox-sign program")
    ap.add_argument("--prev", help="the previously published MANIFEST.TXT (or its folder): --seq must be higher")
    a = ap.parse_args(argv)
    if a.seq < 1 or a.min_seq < 0 or a.min_seq > a.seq:
        print("site_update: --seq must be 1 or more and --min-seq from 0 to --seq", file=sys.stderr)
        return 1
    # The release number must go up over anything already published (L1): a
    # re-used or lower seq reads to the radio as "same/older" and needs the
    # operator's explicit consent, so catch it here instead. Checks the
    # channel folder's own manifest (an in-place replace) and, for the
    # normal move-aside flow, a --prev manifest.
    out = Path(a.out) / a.channel
    # The numbers are one line over every folder: a beta build must be newer
    # than the release it is tried after, and the next release than the beta.
    said = [("the one in %s" % (Path(a.out) / c), Path(a.out) / c / "MANIFEST.TXT") for c in ("release", "beta", "test")]
    for label, where in said + [("--prev", Path(a.prev) if a.prev else None)]:
        if where is None:
            continue
        if where.is_dir():
            where = where / "MANIFEST.TXT"
        if not where.is_file():
            if label == "--prev":
                print("site_update: --prev %s is not a manifest" % a.prev, file=sys.stderr)
                return 1
            continue
        prev_seq = None
        for line in where.read_text(errors="replace").splitlines():
            if line.startswith("seq "):
                try:
                    prev_seq = int(line[4:])
                except ValueError:
                    prev_seq = None
                break
        same_ok = a.channel == "test" and str(out) not in label and label != "--prev"    # the release itself
        if prev_seq is not None and (a.seq < prev_seq or (a.seq == prev_seq and not same_ok)):
            print("site_update: refused, nothing written: --seq %d is not higher than %s (seq %d); "
                  "each release's number must go up" % (a.seq, label, prev_seq), file=sys.stderr)
            return 2
    sign = Path(a.sign)
    if not sign.is_file():
        print("site_update: no %s (cargo build --release -p shackbox-sign)" % sign, file=sys.stderr)
        return 1
    site_card.use_firmware(a.firmware)
    try:
        version, files, _ = site_card.read_release(a.zip)
    except (ValueError, OSError) as e:
        print("site_update: refused, nothing written:\n  %s" % e, file=sys.stderr)
        return 2
    take = {n: d for n, d in files.items() if n in UPDATE or (n.startswith(site_card.APPS) and n.endswith(".BIN"))}
    missing = [n for n in UPDATE if n not in take]
    if missing:
        print("site_update: refused, nothing written: missing %s" % ", ".join(missing), file=sys.stderr)
        return 2
    if out.exists() and any(out.iterdir()):
        print("site_update: refused: %s is not empty (a published release is never changed in place)" % out,
              file=sys.stderr)
        return 2
    out.mkdir(parents=True, exist_ok=True)
    for n, d in sorted(take.items()):
        p = out / n
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_bytes(d)
        z = zlib.compress(d, 9)         # beside it, packed (app/upd_net.h UPD_NET_PACKED); what it unpacks to
        if len(z) < len(d):             # is checked against the signed manifest, so it is not listed there
            (out / (n + ".DFZ")).write_bytes(z)
    cmd = [str(sign), "manifest", "--dir", str(out), "--seq", str(a.seq), "--version", version,
           "--channel", "beta" if a.channel == "test" else a.channel, "--model", a.model, "--min-seq", str(a.min_seq),
           "--out", str(out / "MANIFEST.TXT")]
    if a.notes:
        cmd += ["--notes", a.notes]
    cmd += sorted(take)
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode:
        shutil.rmtree(out)
        print("site_update: shackbox-sign refused, nothing written:\n  %s" % (r.stderr.strip() or r.stdout.strip()),
              file=sys.stderr)
        return 2
    print("site_update: %s: ShackBox %s, release %d (%s, from %d), %d files; MANIFEST.TXT NOT signed yet:"
          % (out, version, a.seq, a.channel, a.min_seq, len(take)))
    print("  shackbox-sign sign --key <the release secret key file> %s" % (out / "MANIFEST.TXT"))
    print("  shackbox-sign verify --pub <the release public key file> --dir %s %s" % (out, out / "MANIFEST.TXT"))
    return 0


if __name__ == "__main__":
    sys.exit(main())
