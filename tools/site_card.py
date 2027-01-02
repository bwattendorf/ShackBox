#!/usr/bin/env python3
r"""Put a ShackBox release's card files on the web installer site (site/card/).

    python3 tools/site_card.py firmware/dist/ShackBox-0.5.0.zip
    python3 tools/site_card.py --out /some/copy/of/site/card ShackBox-0.5.0.zip
    python3 tools/site_card.py --firmware /path/to/firmware ShackBox-0.5.0.zip

Copies from a zip made by firmware/tools/make_release.py, after checking each
file against the zip's own SHA256SUMS.txt:

    IC-705/BOOT.BIN, APP.BIN, DSPPROG.BIN, WORLD.MAP   ShackBox's card files
    IC-705/SPLASH.BMP                                  the release's, else card/extras/SPLASH.BMP (the
                                                       site's start picture), unless --no-splash
    IC-705/APPS/NAME.BIN                               every app in the release (its SHA256SUMS.txt lists it)
    tools/hook/hook.bin                                our boot hook (site/install/js makes 705SDB40.dat with it)
    IC-705/FPGATEST.BIN                                the FPGA the radio loads: ShackBox's fixed5 build of
                                                       VA3BPF's Open705 design (MIT): from --fpgatest FILE,
                                                       else the zip, else the one already in card/; it must
                                                       be the pinned one (FPGATEST_SHA256, as
                                                       site/install/js/card.js), or nothing is written
    IC-705/FPGA/VA3BPF.BIN                             a spare for comparison testing: VA3BPF's original
                                                       Open705 FPGA: from --va3bpf FILE, else the zip, else
                                                       the one already in card/; required, and it must be
                                                       its pinned one (VA3BPF_SHA256), or nothing is written

and writes card/SHA256SUMS.txt (those files, the names as in the zip) and
card/VERSION.txt, which the page checks everything against, and
card/RELEASE.json, which fills the home page's Downloads section (home.js):

    {"version": V, "tag": T,
     "zip": {"name": "ShackBox-V.zip", "bytes": N, "sha256": H,
             "url": "https://github.com/bwattendorf/ShackBox/releases/download/T/ShackBox-V.zip",
             "page": "https://github.com/bwattendorf/ShackBox/releases/tag/T"},
     "tools": {"ShackBox-Setup.bat": H, "shackbox-setup.py": H, ...}}

H is the SHA-256 of the zip itself (as uploaded to GitHub Releases: upload
this very file) and of each Windows tool and launcher in it (DOWNLOADS,
each required and checked against the zip's SHA256SUMS.txt). T is the
release's git tag, --tag (default "v" + V). Every file goes
through firmware/tools/release.py's refusals first (Icom's names, the
package header, a DSP/FPGA flash image, the SHA-256 of Icom's FPGA.BIN and
DSPPROG.BIN) and its card checks (headers; DSPPROG.BIN's own check needs the
build folder, and make_release.py made it): the site must never hold an
Icom file.
Apps are checked as release.py checks them (an app's name, its header, app
block and image CRC). --firmware DIR takes release.py from DIR/tools (a
firmware tree; default: this checkout's firmware/).
Files a previous run put there are replaced, and a splash or app a previous
release had and this one has not is removed; nothing else in card/ is
touched. Standard library only.
An online update after the release: tools/site_card_update.py.

Exit status: 0 copied, 1 usage, 2 refused (nothing written).
"""
import argparse
import hashlib
import json
import re
import sys
import zipfile
from pathlib import Path

TOP = Path(__file__).resolve().parents[1]
release = None                          # firmware/tools/release.py, loaded by use_firmware()


def use_firmware(fw):
    """Load release.py from the firmware tree @fw."""
    global release
    sys.path.insert(0, str(Path(fw) / "tools"))
    import release as r  # noqa: E402
    release = r

CARD = ("IC-705/BOOT.BIN", "IC-705/APP.BIN", "IC-705/DSPPROG.BIN", "IC-705/WORLD.MAP")
SPLASH = "IC-705/SPLASH.BMP"
OPTIONAL = (SPLASH,)
# The site's start picture (Bruce, 2026-12-23: it had stopped showing):
# release zips seldom carry one (make_release --splash), and from 12-19
# the site's cards had none, so every card from the SD maker started
# without a picture and said nothing. It is now taken from here.
EXTRA_SPLASH = "extras/SPLASH.BMP"
HOOK = "tools/hook/hook.bin"
APPS = "IC-705/APPS/"
# the Windows tools the Downloads section lists, with their SHA-256 (in the zip, not copied here)
DOWNLOADS = ("ShackBox-Setup.bat", "shackbox-setup.py", "ShackBox-Update.bat", "tools/ic705_update.py",
             "ShackBox-EEPROM-Backup.bat", "tools/eeprom_backup.py", "README-WINDOWS.txt")
RELEASES = "https://github.com/bwattendorf/ShackBox/releases"
TAG = re.compile(r"v\d+\.\d+\.\d+([-+.][0-9A-Za-z][0-9A-Za-z.-]*)?")
FPGATEST = "IC-705/FPGATEST.BIN"
# The FPGA the radio loads: ShackBox's "fixed5" build of VA3BPF's Open705 FPGA design (MIT;
# branch fpga-fixed5): sport_in.sv pairs each transmit I with its own frame's Q, tx.sv
# re-phases its CIC only while unkeyed. Pinned here and in card.js, release.py, shackbox_setup.py.
FPGATEST_SHA256 = "30cca942ffe9130e79aa16b7bde6c0697637442d9c1a2e61fe381c67b72e20ec"
# The one before, fixed2 (up to v1.0.0-rc.3.1): what site/card/ holds until the next full release.
FPGATEST_PREV = "32ef302512a9a48f152bff6956151a8b2de36223ab05cf54f911d240a879a13a"
# The spare, for comparison testing: VA3BPF's original, Open705 v0.3.0's FPGATEST.BIN (commit
# 5c13e93; the same in 0.4.0 to 0.6.0). The radio never loads it from IC-705/FPGA/.
VA3BPF = "IC-705/FPGA/VA3BPF.BIN"
VA3BPF_SHA256 = "64aeef0a5acb592c26932a5cd38c5859d08ac113ad4afdc9a50e7f5200005f65"


def pinned(name, pin, what, option, zip_files, given, out):
    """@name's bytes: from @given (a path or None), else @zip_files, else card/ (@out);
    raises ValueError if none, or if it is not the one pinned as @pin."""
    if given is not None:
        data, where = Path(given).read_bytes(), str(given)
    elif name in zip_files:
        data, where = zip_files[name], "the zip's"
    elif (out / name).is_file():
        data, where = (out / name).read_bytes(), "card/'s"
    else:
        raise ValueError("%s: none (give %s FILE: %s, SHA-256 %s)" % (name, option, what, pin))
    if hashlib.sha256(data).hexdigest() != pin:
        raise ValueError("%s: %s is not the pinned Open705 FPGA for it (%s, SHA-256 %s)" % (name, where, what, pin))
    return data


def fpgatest(zip_files, given, out):
    """FPGATEST.BIN's bytes (fixed5's, FPGATEST_SHA256): see pinned()."""
    return pinned(FPGATEST, FPGATEST_SHA256, "ShackBox's fixed5 build of VA3BPF's Open705 FPGA", "--fpgatest",
                  zip_files, given, out)


def va3bpf(zip_files, given, out):
    """FPGA/VA3BPF.BIN's bytes (VA3BPF's original, VA3BPF_SHA256): see pinned()."""
    return pinned(VA3BPF, VA3BPF_SHA256, "VA3BPF's original Open705 v0.3.0 FPGATEST.BIN", "--va3bpf",
                  zip_files, given, out)


def splash(path):
    """@path's bytes, a BMP the radio can show; raises ValueError if not."""
    data = Path(path).read_bytes()
    why = release.card_reasons("SPLASH.BMP", Path(path), data)
    if why:
        raise ValueError("%s: %s" % (path, "; ".join(why)))
    return data


def names_in(top, names):
    """The zip's file names under @top, without it."""
    return {n[len(top) + 1:] for n in names if n.startswith(top + "/")}


def read_release(zip_path):
    """(version, {name: bytes}) of the site's files in the release zip; raises ValueError with the reasons."""
    with zipfile.ZipFile(zip_path) as z:
        names = z.namelist()
        tops = {n.split("/", 1)[0] for n in names}
        if len(tops) != 1:
            raise ValueError("not a make_release zip (one top folder ShackBox-<version>/ expected)")
        top = tops.pop()
        m = re.fullmatch(r"ShackBox-(.+)", top)
        if not m or not release.VERSION.fullmatch(m.group(1)):
            raise ValueError("not a make_release zip: top folder %r" % top)
        get = lambda n: z.read(top + "/" + n) if top + "/" + n in names else None  # noqa: E731
        sums_text = get("SHA256SUMS.txt")
        if sums_text is None:
            raise ValueError("the zip has no SHA256SUMS.txt")
        sums = {}
        for line in sums_text.decode().splitlines():
            s = re.fullmatch(r"([0-9a-f]{64}) [ *](.+)", line.strip())
            if s:
                sums[s.group(2)] = s.group(1)
        files, why = {}, []
        apps = sorted(set(k for k in sums if k.startswith(APPS))
                      | set(k[len(top) + 1:] for k in names if k.startswith(top + "/" + APPS) and not k.endswith("/")))
        fpgas = tuple(n for n in (FPGATEST, VA3BPF) if n in names_in(top, names))
        # the BBS's adventures (release.py's GAMES, by their pins); none before rc.3
        fpgas += tuple("IC-705/" + n for n in getattr(release, "GAMES", {}) if "IC-705/" + n in names_in(top, names))
        for n in CARD + (HOOK,) + OPTIONAL + tuple(apps) + fpgas:
            data = get(n)
            if data is None:
                if n not in OPTIONAL:
                    why.append("%s: missing from the zip" % n)
                continue
            if sums.get(n) != hashlib.sha256(data).hexdigest():
                why.append("%s: does not match the zip's SHA256SUMS.txt" % n)
            why += ["%s: %s" % (n, w) for w in release.icom_reasons(n, data)]
            # the card checks; DSPPROG.BIN's (a dsp.dump next to it) was made by make_release
            # when it built the zip, and Icom's own DSPPROG.BIN is refused by its SHA-256 above
            if n.startswith("IC-705/"):
                if n not in ("IC-705/DSPPROG.BIN", FPGATEST, VA3BPF):   # the FPGAs: by their pins (pinned())
                    why += ["%s: %s" % (n, w) for w in release.card_reasons(n[len("IC-705/"):], Path(n), data)]
            elif len(data) > release.HOOK_MAX:
                why.append("%s: %d bytes, more than the hook's room (%d)" % (n, len(data), release.HOOK_MAX))
            files[n] = data
        tools = {}
        for n in DOWNLOADS:
            data = get(n)
            if data is None:
                why.append("%s: missing from the zip (the Downloads section lists it)" % n)
            elif sums.get(n) != hashlib.sha256(data).hexdigest():
                why.append("%s: does not match the zip's SHA256SUMS.txt" % n)
            else:
                tools[n] = sums[n]
        if why:
            raise ValueError("\n  ".join(why))
        return m.group(1), files, tools


def release_json(version, tag, zip_path, tools):
    """card/RELEASE.json's text: the release zip and the Windows tools, for the Downloads section."""
    data = Path(zip_path).read_bytes()
    name = Path(zip_path).name
    rel = {
        "version": version,
        "tag": tag,
        "zip": {"name": name, "bytes": len(data), "sha256": hashlib.sha256(data).hexdigest(),
                "url": "%s/download/%s/%s" % (RELEASES, tag, name), "page": "%s/tag/%s" % (RELEASES, tag)},
        "tools": {n: tools[n] for n in DOWNLOADS},
    }
    return json.dumps(rel, indent=2) + "\n"


def write_card(out, files, version, meta):
    """Put @files in card/ (@out) with its SHA256SUMS.txt, VERSION.txt and RELEASE.json (@meta)."""
    for n in OPTIONAL:                      # a splash left from an earlier release must not linger
        if n not in files and (out / n).is_file():
            (out / n).unlink()
    if (out / APPS).is_dir():               # nor an app this release does not have
        for p in (out / APPS).iterdir():
            if p.is_file() and APPS + p.name not in files:
                p.unlink()
    for n, data in files.items():
        p = out / n
        p.parent.mkdir(parents=True, exist_ok=True)
        tmp = p.with_name(p.name + ".part")
        tmp.write_bytes(data)
        tmp.replace(p)
    sums = "".join("%s  %s\n" % (hashlib.sha256(d).hexdigest(), n) for n, d in files.items())
    (out / "SHA256SUMS.txt").write_text(sums, newline="\n")
    (out / "VERSION.txt").write_text(version + "\n", newline="\n")
    (out / "RELEASE.json").write_text(meta, newline="\n")


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("zip", help="a release zip from firmware/tools/make_release.py")
    ap.add_argument("--out", default=str(TOP / "site" / "card"), help="the site's card folder (site/card/)")
    ap.add_argument("--firmware", default=str(TOP / "firmware"), help="the firmware tree whose tools/release.py checks")
    ap.add_argument("--fpgatest", help="FPGATEST.BIN, ShackBox's fixed5 FPGA (the pinned one), over the zip's")
    ap.add_argument("--va3bpf", help="VA3BPF's original FPGA (the pinned one), as IC-705/FPGA/VA3BPF.BIN, over the zip's")
    ap.add_argument("--no-splash", action="store_true",
                    help="no IC-705/SPLASH.BMP, not even card/extras/SPLASH.BMP")
    ap.add_argument("--tag", help="the release's git tag on GitHub (default: v<version>)")
    a = ap.parse_args(argv)
    use_firmware(a.firmware)
    out = Path(a.out)
    try:
        version, files, tools = read_release(a.zip)
        files[FPGATEST] = fpgatest(files, a.fpgatest, out)
        files[VA3BPF] = va3bpf(files, a.va3bpf, out)
        if a.no_splash:
            files.pop(SPLASH, None)
        elif SPLASH not in files and (out / EXTRA_SPLASH).is_file():
            files[SPLASH] = splash(out / EXTRA_SPLASH)
        tag = a.tag or "v" + version
        if not TAG.fullmatch(tag):
            raise ValueError("--tag %r: not a release tag (v0.5.0, v0.5.0-beta.2)" % tag)
        if Path(a.zip).name != "ShackBox-%s.zip" % version:
            raise ValueError("%s: upload and list the zip under its own name, ShackBox-%s.zip" % (a.zip, version))
        meta = release_json(version, tag, a.zip, tools)
    except (ValueError, OSError, zipfile.BadZipFile) as e:
        print("site_card: refused, nothing written:\n  %s" % e, file=sys.stderr)
        return 2
    write_card(out, files, version, meta)
    print("site_card: ShackBox %s into %s" % (version, out))
    for n, d in files.items():
        print("  %-24s %9d bytes" % (n, len(d)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
