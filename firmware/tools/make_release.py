#!/usr/bin/env python3
r"""Package the easy-install release: dist/ShackBox-<version>.zip.

    python3 tools/make_release.py --version 0.4.0

Builds nothing: run `python3 build.py --test` first, and build the hooks
(`sh hook/build.sh`, `DIAG=1 sh hook/build.sh`). The archive is what a
user unzips and runs shackbox-setup from (docs/INSTALL.md):

    IC-705/BOOT.BIN, APP.BIN, DSPPROG.BIN, WORLD.MAP   ShackBox's card files (tools/release.py's checks)
    IC-705/FPGATEST.BIN                                the FPGA the radio loads: ShackBox's fixed2 build
                                                       of VA3BPF's Open705 design (MIT): --fpgatest FILE,
                                                       FPGATEST.BIN in --card, else card/FPGATEST.BIN;
                                                       required, and only the pinned one
                                                       (release.FPGATEST_SHA256)
    IC-705/FPGA/VA3BPF.BIN                             a spare for comparison testing: VA3BPF's original
                                                       Open705 FPGA: --va3bpf FILE, FPGA/VA3BPF.BIN in
                                                       --card, else card/FPGA/VA3BPF.BIN if it is there;
                                                       optional, and only its pinned one
                                                       (release.VA3BPF_SHA256)
    IC-705/JS8JSC.BIN                                  the JS8 app's dictionary: --js8-dict FILE, or
                                                       JS8JSC.BIN in --card; optional, never taken unasked,
                                                       and only the pinned one (release.JS8_DICT_SHA256)
    IC-705/SPLASH.BMP                                  only with --splash (your own picture)
    IC-705/APPS/NAME.BIN                               the apps: --app FILE, or APPS/ in --card
    shackbox-setup.py                                  makes 705SDB40.dat from the user's own Icom
                                                       package and lays out the card (no FPGA.BIN)
    ShackBox-Setup.bat, ShackBox-Update.bat,           Windows launchers (../tools/windows/): find
    ShackBox-EEPROM-Backup.bat, README-WINDOWS.txt     Python 3, run the tool, pause; CRLF
    tools/dsp_split.py, tools/decoder/ (with LICENSE)  the manual way, and FPGA.BIN for whoever wants it
    tools/hook/make_dat.py, hook.bin, hook_diag.bin    the hook package tool and our hooks
    tools/ic705_update.py, tools/eeprom_backup.py      updating over USB/Wi-Fi, the EEPROM backup
    INSTALL.md, INSTALL.txt, images/                   the guide (docs/INSTALL.md of the repository)
    THIRD_PARTY_NOTICES.txt, LICENSE.txt, SHA256SUMS.txt

No Icom code or data, ever: every file goes through tools/release.py's
refusals (Icom's names, the package header, a DSP/FPGA flash image, the
SHA-256 of Icom's FPGA.BIN and DSPPROG.BIN), and the card files through its
card checks. Any refusal: no archive is written.

    --card DIR, --add FILE, --app FILE, --splash BMP   as tools/release.py
    --fpgatest FILE                        FPGATEST.BIN, ShackBox's fixed2 FPGA (default card/FPGATEST.BIN,
                                           not in git: fpga-builds/fixed2/FPGATEST.BIN, made from branch
                                           fpga-fixed2)
    --va3bpf FILE                          the spare FPGA/VA3BPF.BIN (default card/FPGA/VA3BPF.BIN if there,
                                           not in git: the FPGATEST.BIN asset of VA3BPF's Open705 v0.3.0
                                           release)
    --js8-dict FILE                        JS8JSC.BIN, the JS8 app's dictionary (not in git: tools/js8jsc
                                           makes it, docs/JS8.md); to ship a release without it, leave this out
    --self-check                           run tools/test_make_release.py

Exit status: 0 written, 1 usage, 2 refused.
"""
import argparse
import hashlib
import io
import re
import sys
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import release  # noqa: E402

REPO = release.REPO                      # firmware/
TOP = REPO.parent                        # the ShackBox repository

SETUP = REPO / "tools" / "shackbox_setup.py"
# more files for the user's computer, besides release.TOOLS
EXTRA_TOOLS = {
    "tools/hook/hook_diag.bin": REPO / "hook" / "hook_diag.bin",
    "tools/ic705_update.py": REPO / "tools" / "ic705_update.py",
    "tools/eeprom_backup.py": TOP / "tools" / "eeprom_backup" / "eeprom_backup.py",
}
INSTALL_MD = TOP / "docs" / "INSTALL.md"
DOCS_DIR = TOP / "docs"
# The FPGA the radio loads, a required card file of every release (only the pinned one,
# release.FPGATEST_SHA256: ShackBox's fixed2 build). Not in git (*.BIN): put fixed2's file here.
FPGATEST_DEFAULT = REPO / "card" / release.FPGATEST
# The spare, VA3BPF's original (only release.VA3BPF_SHA256): taken if it is here. Not in git.
VA3BPF_DEFAULT = REPO / "card" / release.VA3BPF_SPARE
# the Windows launchers and their note, at the archive's top (CRLF, {version} filled in)
WINDOWS_DIR = TOP / "tools" / "windows"
WINDOWS = {n: WINDOWS_DIR / n for n in ("ShackBox-Setup.bat", "ShackBox-Update.bat",
                                        "ShackBox-EEPROM-Backup.bat", "README-WINDOWS.txt")}
IMAGE = re.compile(r"\]\((images/[A-Za-z0-9_.\-/]+\.(?:png|jpg))\)")


def images_of(md):
    """The pictures INSTALL.md shows, in order, each once."""
    seen = []
    for m in IMAGE.findall(md):
        if m not in seen:
            seen.append(m)
    return seen


def to_text(md):
    """INSTALL.txt: INSTALL.md for a plain text editor (pictures and links written out)."""
    t = re.sub(r"!\[([^\]]*)\]\(([^)]+)\)", r"[picture: \2: \1]", md)
    t = re.sub(r"(?<!!)\[([^\]]+)\]\((https?://[^)]+)\)", r"\1 (\2)", t)
    t = re.sub(r"(?<!!)\[([^\]]+)\]\(#[^)]+\)", r"\1", t)
    t = re.sub(r"(?<!!)\[([^\]]+)\]\(([^)]+)\)", r"\1 (\2)", t)
    t = re.sub(r"<img [^>]*src=\"([^\"]+)\"[^>]*alt=\"([^\"]*)\"[^>]*>", r"[picture: \1: \2]", t)
    t = t.replace("**", "").replace("`", "")
    return t.replace("\r\n", "\n").replace("\n", "\r\n")


def collect(a):
    """[(name in the archive, source path, is a card file)] of everything but the made texts."""
    items = release.collect(a)                     # card files, release.TOOLS, release.DOCS
    if not any(is_card and n == release.FPGATEST for n, _, is_card in items):
        items.append((release.FPGATEST, FPGATEST_DEFAULT, True))
    if not any(is_card and n == release.VA3BPF_SPARE for n, _, is_card in items) and VA3BPF_DEFAULT.is_file():
        items.append((release.VA3BPF_SPARE, VA3BPF_DEFAULT, True))
    items.append(("shackbox-setup.py", SETUP, False))
    items += [(n, p, False) for n, p in EXTRA_TOOLS.items()]
    items += [(n, p, False) for n, p in WINDOWS.items()]
    items.append(("INSTALL.md", INSTALL_MD, False))
    if INSTALL_MD.is_file():
        for img in images_of(INSTALL_MD.read_text(encoding="utf-8")):
            items.append((img, DOCS_DIR / img, False))
    return items


def check(items):
    """release.check (Icom's files, card files, hook size), plus the diagnostic hook's size."""
    problems = release.check(items)
    for name, path, _ in items:
        if name == "tools/hook/hook_diag.bin" and path.is_file() and path.stat().st_size > release.HOOK_MAX:
            problems.append("%s: %d bytes, more than the hook's room (%d)" % (name, path.stat().st_size,
                                                                              release.HOOK_MAX))
    if not any(n == "INSTALL.md" for n, _, _ in items):
        problems.append("INSTALL.md: missing")
    fpga = [p for n, p, is_card in items if is_card and n == release.FPGATEST]
    if not fpga:
        problems.append("%s: not among the card files (--fpgatest FILE: ShackBox's fixed2 build of "
                        "VA3BPF's Open705 FPGA, SHA-256 %s)" % (release.FPGATEST, release.FPGATEST_SHA256))
    elif not fpga[0].is_file():
        problems.append("(%s is the FPGA the radio loads: ShackBox's fixed2 build of VA3BPF's Open705 "
                        "design, made from branch fpga-fixed2, SHA-256 %s; --fpgatest FILE, or put it at %s)"
                        % (release.FPGATEST, release.FPGATEST_SHA256, FPGATEST_DEFAULT))
    for n in WINDOWS:
        if not any(m == n for m, _, _ in items):
            problems.append("%s: missing" % n)
    return problems


def write_zip(out, version, items):
    files = []
    for n, p, is_card in items:
        data = p.read_bytes()
        if n == "INSTALL.md":
            md = data.decode("utf-8").replace("{version}", version)
            data = md.encode("utf-8")
            files.append(("INSTALL.txt", to_text(md).encode("utf-8")))
        if n in WINDOWS:                       # cmd.exe and Notepad: CRLF; the version filled in
            text = data.decode("utf-8").replace("\r\n", "\n").replace("{version}", version)
            data = text.replace("\n", "\r\n").encode("utf-8")
        files.append(("IC-705/" + n if is_card else n, data))
    # the made files go through the same refusals as the copied ones
    for n, d in files:
        why = release.icom_reasons(n, d)
        if why:
            raise SystemExit("make_release: %s: %s" % (n, "; ".join(why)))
    files.sort(key=lambda f: (not f[0].startswith(("INSTALL", "README-WINDOWS", "ShackBox-", "shackbox-setup")),
                              f[0]))
    sums = "".join("%s  %s\n" % (hashlib.sha256(d).hexdigest(), n) for n, d in files)
    files.append(("SHA256SUMS.txt", sums.encode()))
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w", zipfile.ZIP_DEFLATED) as z:
        for n, d in files:
            info = zipfile.ZipInfo("ShackBox-%s/%s" % (version, n), release.ZIP_TIME)
            info.compress_type = zipfile.ZIP_DEFLATED
            info.external_attr = (0o755 if n.endswith(".py") else 0o644) << 16
            z.writestr(info, d)
    out.parent.mkdir(parents=True, exist_ok=True)
    tmp = out.with_name(out.name + ".part")
    tmp.write_bytes(buf.getvalue())
    tmp.replace(out)
    return files


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--version", help="the release's version, e.g. 0.4.0")
    ap.add_argument("--card", help="take the card files from this folder")
    ap.add_argument("--add", action="append", help="one more card file")
    ap.add_argument("--app", action="append", help="an app, to IC-705/APPS/ (src/build/apps/XARA.BIN)")
    ap.add_argument("--splash", help="SPLASH.BMP to include (your own picture)")
    ap.add_argument("--fpgatest", help="FPGATEST.BIN, ShackBox's fixed2 FPGA (default: card/FPGATEST.BIN)")
    ap.add_argument("--va3bpf", help="VA3BPF's original FPGA, the spare FPGA/VA3BPF.BIN "
                                     "(default: card/FPGA/VA3BPF.BIN if there)")
    ap.add_argument("--js8-dict", help="JS8JSC.BIN, the JS8 app's dictionary (default: none in the release)")
    ap.add_argument("--out", default=str(REPO / "dist"), help="where the archive goes (dist/)")
    ap.add_argument("--self-check", action="store_true", help="run tools/test_make_release.py")
    a = ap.parse_args(argv)
    if a.self_check:
        import test_make_release
        return test_make_release.main()
    if not a.version or not release.VERSION.fullmatch(a.version):
        print("make_release: --version X.Y.Z is needed", file=sys.stderr)
        return 1
    items = collect(a)
    problems = check(items)
    if problems:
        print("make_release: refused, no archive written:", file=sys.stderr)
        for p in problems:
            print("  " + p, file=sys.stderr)
        return 2
    out = Path(a.out) / ("ShackBox-%s.zip" % a.version)
    files = write_zip(out, a.version, items)
    print("%s: %d files" % (out, len(files)))
    for n, d in files:
        print("  %-40s %9d bytes" % (n, len(d)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
