#!/usr/bin/env python3
"""Host test of tools/make_release.py: the easy-install archive holds what
shackbox-setup and the guide need, and still refuses Icom's files.

    python3 tools/test_make_release.py

Made-up files only, in a temporary folder. Prints "test_make_release: N
checks, M failed" as the other tests do.
"""
import contextlib
import hashlib
import io
import sys
import tempfile
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import make_release as M  # noqa: E402
import release  # noqa: E402
import test_release as TR  # noqa: E402

checks = failed = 0


def ok(cond, what):
    global checks, failed
    checks += 1
    if not cond:
        failed += 1
        print("FAIL: " + what)


write = TR.write

GUIDE = (b"# Installing ShackBox {version}\n\n![The start screen](images/start-screen.png)\n\n"
         b"See [the README](../README.md), [Icom](https://www.icomjapan.com/) and [step 3](#step-3).\n"
         b"![Time](images/time-set.png) and again ![x](images/start-screen.png)\n")


@contextlib.contextmanager
def using(root):
    """release.py's and make_release.py's inputs pointed at a made-up tree."""
    card, tools, docs, readme = TR.tree(root)
    extra = {n: write(root / "e" / n, b"extra " + n.encode()) for n in M.EXTRA_TOOLS}
    setup = write(root / "s/shackbox_setup.py", b"#!/usr/bin/env python3\nprint('setup')\n")
    guide = write(root / "docs/INSTALL.md", GUIDE)
    for img in ("start-screen.png", "time-set.png"):
        write(root / "docs/images" / img, b"\x89PNG fake " + img.encode())
    # a made-up FPGATEST.BIN, pinned for the test as release.FPGATEST_SHA256 pins fixed5's;
    # a made-up spare, pinned as release.VA3BPF_SHA256 pins VA3BPF's (not at its default place)
    fpga = write(root / "fw/card/FPGATEST.BIN", b"made-up Open705 bitstream " + bytes(300))
    spare = write(root / "orig/VA3BPF.BIN", b"made-up VA3BPF bitstream " + bytes(300))
    saved_r = (release.CARD_DEFAULT, release.TOOLS, release.DOCS, release.README, release.FPGATEST_SHA256,
               getattr(release, "VA3BPF_SHA256", None))
    saved_m = M.SETUP, M.EXTRA_TOOLS, M.INSTALL_MD, M.DOCS_DIR, M.FPGATEST_DEFAULT, getattr(M, "VA3BPF_DEFAULT", None)
    release.CARD_DEFAULT, release.TOOLS, release.DOCS, release.README = card, tools, docs, readme
    release.FPGATEST_SHA256 = hashlib.sha256(fpga.read_bytes()).hexdigest()
    release.VA3BPF_SHA256 = hashlib.sha256(spare.read_bytes()).hexdigest()
    M.SETUP, M.EXTRA_TOOLS, M.INSTALL_MD, M.DOCS_DIR = setup, extra, guide, root / "docs"
    M.FPGATEST_DEFAULT = fpga
    M.VA3BPF_DEFAULT = root / "fw/card/FPGA/VA3BPF.BIN"
    try:
        yield card, tools, docs, extra, setup, guide
    finally:
        (release.CARD_DEFAULT, release.TOOLS, release.DOCS, release.README, release.FPGATEST_SHA256,
         release.VA3BPF_SHA256) = saved_r
        M.SETUP, M.EXTRA_TOOLS, M.INSTALL_MD, M.DOCS_DIR, M.FPGATEST_DEFAULT, M.VA3BPF_DEFAULT = saved_m


# commands a launcher must never run: downloads, other programs, admin rights
FORBIDDEN = ("powershell", "curl", "wget", "bitsadmin", "invoke-webrequest", "certutil -urlcache", "runas",
             "start ", "msiexec", "reg ", "schtasks", "del ", "rmdir", "format ")


def launcher_checks(name, text, tool, names, p):
    """The Windows launcher @name (its archive text): CRLF, finds Python 3 (py -3, then python),
    names python.org, runs @tool next to it with the user's arguments, pauses, nothing else."""
    lines = text.split("\r\n")
    ok("\r\n" in text and "\n" not in text.replace("\r\n", ""), "%s: CRLF line ends only" % name)
    ok(lines[0].lower() == "@echo off", "%s: @echo off first" % name)
    code = [ln.strip() for ln in lines if ln.strip() and not ln.strip().lower().startswith(("rem", "echo", "::"))]
    ok('set "TOOL=%s"' % tool in code and any(ln.endswith('"%TOOL%" %*') for ln in code),
       "%s: runs %s with the user's arguments (%%*)" % (name, tool))
    first_py = next((i for i, ln in enumerate(code) if ln.startswith("py -3")), None)
    first_python = next((i for i, ln in enumerate(code) if "python -c" in ln), None)
    ok(first_py is not None and first_python is not None and first_py < first_python,
       "%s: tries the py launcher, then python" % name)
    ok("sys.version_info >= (3, 8)" in text, "%s: asks for Python 3.8 or newer" % name)
    ok("https://www.python.org/downloads/" in text, "%s: says where to get Python" % name)
    ok(any(ln.lower() == "pause" for ln in code), "%s: pauses at the end" % name)
    ok(not any(f in ln.lower() for ln in code for f in FORBIDDEN),
       "%s: runs nothing but Python and the tool (no download, no admin)" % name)
    ok(all(ln.lower().startswith("echo") or "pip" not in ln.lower() for ln in code + [""]),
       "%s: pip only named, never run" % name)
    ok(p + tool.replace("%HERE%", "").replace("\\", "/") in names, "%s: its tool is in the archive" % name)


def run(argv):
    err = io.StringIO()
    with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(err):
        try:
            status = M.main(argv)
        except SystemExit as e:         # argparse's usage error
            status = e.code
    return status, err.getvalue()


def main():
    with tempfile.TemporaryDirectory() as d:
        root = Path(d)
        with using(root) as (card, tools, docs, extra, setup, guide):
            out = root / "dist"
            status, err = run(["--version", "0.5.0", "--out", str(out)])
            z = out / "ShackBox-0.5.0.zip"
            ok(status == 0 and z.is_file(), "a clean build: archive written (%s %s)" % (status, err))
            zf = zipfile.ZipFile(z)
            names = set(zf.namelist())
            p = "ShackBox-0.5.0/"
            want = {p + "IC-705/" + n for n in card} | {p + n for n in tools} | {p + n for n in docs}
            want |= {p + n for n in extra} | {p + "IC-705/" + n for n in release.GAMES}
            want |= {p + n for n in ("shackbox-setup.py", "INSTALL.md", "INSTALL.txt", "README-WINDOWS.txt",
                                     "ShackBox-Setup.bat", "ShackBox-Update.bat", "ShackBox-EEPROM-Backup.bat",
                                     "IC-705/FPGATEST.BIN", "images/start-screen.png", "images/time-set.png",
                                     "SHA256SUMS.txt")}
            ok(names == want, "archive's files: %s" % sorted(names ^ want))
            ok(not any(Path(n).name.upper() == "FPGA.BIN" or n.upper().endswith(".DAT") for n in names),
               "no FPGA.BIN, no .dat")
            ok([n for n in names if "FPGA" in n.upper()] == [p + "IC-705/FPGATEST.BIN"],
               "the only FPGA file is IC-705/FPGATEST.BIN")
            ok(hashlib.sha256(zf.read(p + "IC-705/FPGATEST.BIN")).hexdigest() == release.FPGATEST_SHA256,
               "FPGATEST.BIN: the pinned one")
            ok(not [n for n in names if release.icom_reasons(n, zf.read(n))],
               "no file in the archive looks like Icom's")
            ok(p + "README-INSTALL.txt" not in names, "the guide is INSTALL.md/.txt, not the old README-INSTALL")
            for n in ("tools/decoder/LICENSE", "tools/hook/make_dat.py", "tools/hook/hook.bin",
                      "tools/hook/hook_diag.bin", "tools/dsp_split.py", "THIRD_PARTY_NOTICES.txt", "LICENSE.txt"):
                ok(p + n in names, "%s in the archive" % n)
            ok(zf.read(p + "shackbox-setup.py") == setup.read_bytes(), "shackbox-setup.py is tools/shackbox_setup.py")
            md = zf.read(p + "INSTALL.md").decode()
            ok(md.startswith("# Installing ShackBox 0.5.0"), "INSTALL.md: version filled in")
            txt = zf.read(p + "INSTALL.txt").decode()
            ok("[picture: images/start-screen.png: The start screen]" in txt, "INSTALL.txt: pictures written out")
            ok("Icom (https://www.icomjapan.com/)" in txt and "step 3" in txt and "](#" not in txt,
               "INSTALL.txt: links written out")
            ok("\r\n" in txt, "INSTALL.txt: Windows line ends, for Notepad")
            for bat, tool in (("ShackBox-Setup.bat", "%HERE%shackbox-setup.py"),
                              ("ShackBox-Update.bat", "%HERE%tools\\ic705_update.py"),
                              ("ShackBox-EEPROM-Backup.bat", "%HERE%tools\\eeprom_backup.py")):
                text = zf.read(p + bat).decode()
                ok(text.replace("\r\n", "\n") == M.WINDOWS[bat].read_bytes().decode().replace("\r\n", "\n"),
                   "%s is tools/windows/%s" % (bat, bat))
                launcher_checks(bat, text, tool, names, p)
            rw = zf.read(p + "README-WINDOWS.txt").decode()
            ok("ShackBox 0.5.0 on Windows" in rw and "{version}" not in rw, "README-WINDOWS.txt: version filled in")
            ok("\r\n" in rw and "\n" not in rw.replace("\r\n", ""), "README-WINDOWS.txt: CRLF, for Notepad")
            ok("certutil -hashfile" in rw and "Get-FileHash" in rw, "README-WINDOWS.txt: how to check a SHA-256")
            for bat in ("ShackBox-Setup.bat", "ShackBox-Update.bat", "ShackBox-EEPROM-Backup.bat"):
                ok(bat in rw, "README-WINDOWS.txt names %s" % bat)
            lines = zf.read(p + "SHA256SUMS.txt").decode().splitlines()
            listed = {ln.split("  ", 1)[1]: ln.split("  ", 1)[0] for ln in lines}
            ok(set(listed) == {n[len(p):] for n in names} - {"SHA256SUMS.txt"}, "SHA256SUMS.txt lists every file")
            ok(all(hashlib.sha256(zf.read(p + n)).hexdigest() == h for n, h in listed.items()),
               "SHA256SUMS.txt: every hash matches")
            ok(listed.get("IC-705/APP.BIN") == hashlib.sha256(card["APP.BIN"].read_bytes()).hexdigest(),
               "SHA256SUMS.txt: IC-705/APP.BIN as shackbox-setup reads it")
            info = zf.getinfo(p + "shackbox-setup.py")
            ok((info.external_attr >> 16) & 0o111, "shackbox-setup.py is executable in the archive")
            first = zf.read(p + "IC-705/APP.BIN")
            status, _ = run(["--version", "0.5.0", "--out", str(root / "dist-again")])
            ok((root / "dist-again/ShackBox-0.5.0.zip").read_bytes() == z.read_bytes(),
               "the same inputs make the same archive")
            ok(first == card["APP.BIN"].read_bytes(), "APP.BIN copied as it is")

            # the apps: --app, or APPS/ in a card folder as build.py leaves it after
            # build.py --test (build/card/IC-705: its DSPPROG.BIN a copy of the build's,
            # no dsp.dump beside it), in IC-705/APPS/ and SHA256SUMS.txt
            xara = write(root / "src/build/apps/XARA.BIN", TR.app_bytes(30000))
            bca = root / "build-apps/card/IC-705"
            for n, f in card.items():
                write(bca / n, f.read_bytes())
            write(bca / "APPS/XARA.BIN", xara.read_bytes())
            for args, what in ((["--app", str(xara)], "--app"), (["--card", str(bca)], "--card with APPS/")):
                outa = root / ("dist-" + what[2:5])
                status, err = run(["--version", "0.5.0-beta2.t"] + args + ["--out", str(outa)])
                za = outa / "ShackBox-0.5.0-beta2.t.zip"
                ok(status == 0 and za.is_file(), "%s: archive written (%s %s)" % (what, status, err))
                if za.is_file():
                    zfa = zipfile.ZipFile(za)
                    pa = "ShackBox-0.5.0-beta2.t/"
                    ok(zfa.read(pa + "IC-705/APPS/XARA.BIN") == xara.read_bytes(), "%s: IC-705/APPS/XARA.BIN" % what)
                    ok("%s  IC-705/APPS/XARA.BIN" % hashlib.sha256(xara.read_bytes()).hexdigest()
                       in zfa.read(pa + "SHA256SUMS.txt").decode().splitlines(), "%s: its SHA256SUMS.txt line" % what)
            bad = write(root / "bad/XARA.BIN", TR.app_bytes(30000, damage=29000))
            status, err = run(["--version", "0.5.0", "--app", str(bad), "--out", str(root / "dist-bad")])
            ok(status == 2 and "image CRC is wrong" in err and not (root / "dist-bad").exists(),
               "--app with a damaged app: refused, nothing written (%s)" % err)

            # FPGATEST.BIN: required, and only the pinned one
            fp = M.FPGATEST_DEFAULT
            fp.rename(fp.with_name("away.bin"))
            status, err = run(["--version", "0.5.0", "--out", str(root / "dist-nofpga")])
            ok(status == 2 and "FPGATEST.BIN: missing" in err and "fixed5" in err and "fpga-fixed5" in err
               and not (root / "dist-nofpga").exists(), "no FPGATEST.BIN: refused, says where it comes from")
            fp.with_name("away.bin").rename(fp)
            other = write(root / "other/FPGATEST.BIN", b"another bitstream " + bytes(300))
            status, err = run(["--version", "0.5.0", "--fpgatest", str(other), "--out", str(root / "dist-other")])
            ok(status == 2 and "not the Open705 FPGA" in err and not (root / "dist-other").exists(),
               "an FPGATEST.BIN that is not the pinned one: refused (%s)" % err.strip()[:200])
            status, err = run(["--version", "0.5.0", "--fpgatest", str(fp), "--out", str(root / "dist-given")])
            ok(status == 0 and zipfile.ZipFile(root / "dist-given/ShackBox-0.5.0.zip").read(
                "ShackBox-0.5.0/IC-705/FPGATEST.BIN") == fp.read_bytes(), "--fpgatest FILE: taken")

            # JS8JSC.BIN, the JS8 app's dictionary: only when it is asked for, only the pinned one
            jsc = write(root / "jsc/JS8JSC.BIN", b"made-up dictionary " + bytes(300))
            write(root / "fw/card/JS8JSC.BIN", jsc.read_bytes())
            saved_dict = release.JS8_DICT_SIZE, release.JS8_DICT_SHA256
            status, err = run(["--version", "0.5.0", "--js8-dict", str(jsc), "--out", str(root / "dist-j0")])
            ok(status == 2 and "not the JS8 dictionary" in err and not (root / "dist-j0").exists(),
               "--js8-dict, not the pinned file: refused (%s)" % err[:200])
            release.JS8_DICT_SIZE = len(jsc.read_bytes())
            release.JS8_DICT_SHA256 = hashlib.sha256(jsc.read_bytes()).hexdigest()
            try:
                for more, want in ((["--js8-dict", str(jsc)], True), ([], False)):
                    out = root / ("dist-j1%d" % want)
                    status, err = run(["--version", "0.5.0", "--out", str(out)] + more)
                    z = out / "ShackBox-0.5.0.zip"
                    names = zipfile.ZipFile(z).namelist() if z.is_file() else []
                    ok(status == 0 and ("ShackBox-0.5.0/IC-705/JS8JSC.BIN" in names) == want,
                       "%s: JS8JSC.BIN %s the release (%s %s)" % (more[:1], "in" if want else "not in", status, err))
            finally:
                release.JS8_DICT_SIZE, release.JS8_DICT_SHA256 = saved_dict

            # the spare FPGA/VA3BPF.BIN, VA3BPF's original: optional, only its own pinned file
            orig = root / "orig/VA3BPF.BIN"
            status, err = run(["--version", "0.5.0", "--va3bpf", str(orig), "--out", str(root / "dist-sp")])
            zsp = root / "dist-sp/ShackBox-0.5.0.zip"
            ok(status == 0 and zsp.is_file(), "--va3bpf FILE: archive written (%s %s)" % (status, err))
            if zsp.is_file():
                zs = zipfile.ZipFile(zsp)
                ok(zs.read("ShackBox-0.5.0/IC-705/FPGA/VA3BPF.BIN") == orig.read_bytes()
                   and zs.read("ShackBox-0.5.0/IC-705/FPGATEST.BIN") == fp.read_bytes(),
                   "--va3bpf: the spare as IC-705/FPGA/VA3BPF.BIN, FPGATEST.BIN still fixed5's")
                ok(sorted(n for n in zs.namelist() if "FPGA" in n.upper())
                   == ["ShackBox-0.5.0/IC-705/FPGA/VA3BPF.BIN", "ShackBox-0.5.0/IC-705/FPGATEST.BIN"],
                   "with the spare: the FPGA files are FPGATEST.BIN and FPGA/VA3BPF.BIN only")
            status, err = run(["--version", "0.5.0", "--fpgatest", str(orig), "--out", str(root / "dist-swap")])
            ok(status == 2 and "not the Open705 FPGA" in err and "spare FPGA/VA3BPF.BIN" in err
               and not (root / "dist-swap").exists(), "VA3BPF's original as FPGATEST.BIN: refused (%s)" % err[:200])
            status, err = run(["--version", "0.5.0", "--va3bpf", str(fp), "--out", str(root / "dist-swap2")])
            ok(status == 2 and "not VA3BPF's original" in err and not (root / "dist-swap2").exists(),
               "fixed5 as the spare: refused (%s)" % err[:200])
            status, err = run(["--version", "0.5.0", "--va3bpf", str(other), "--out", str(root / "dist-swap3")])
            ok(status == 2 and "not VA3BPF's original" in err and not (root / "dist-swap3").exists(),
               "another bitstream as the spare: refused")
            # at its default place it is taken without --va3bpf; a wrong one there is refused
            write(M.VA3BPF_DEFAULT, orig.read_bytes())
            status, err = run(["--version", "0.5.0", "--out", str(root / "dist-spd")])
            ok(status == 0 and zipfile.ZipFile(root / "dist-spd/ShackBox-0.5.0.zip").read(
                "ShackBox-0.5.0/IC-705/FPGA/VA3BPF.BIN") == orig.read_bytes(), "card/FPGA/VA3BPF.BIN: taken")
            write(M.VA3BPF_DEFAULT, b"not it " + bytes(300))
            status, err = run(["--version", "0.5.0", "--out", str(root / "dist-spd2")])
            ok(status == 2 and "not VA3BPF's original" in err and not (root / "dist-spd2").exists(),
               "a wrong card/FPGA/VA3BPF.BIN: refused")
            M.VA3BPF_DEFAULT.unlink()

            # the Icom refusals still apply, to every kind of file in it
            out2 = root / "dist2"
            fpga = write(root / "x/FPGA.BIN", b"\xff" * 64)
            status, err = run(["--version", "0.5.0", "--add", str(fpga), "--out", str(out2)])
            ok(status == 2 and "Icom's" in err and not out2.exists(), "--add FPGA.BIN: refused, nothing written")
            bc = root / "build/card/IC-705"
            for n, f in card.items():
                write(bc / n, f.read_bytes())
            write(bc / "FPGA.BIN", b"\xff" * 64)
            write(bc / "705SDB40.dat", release.ICOM_PACKAGE_MAGIC + bytes(64))
            status, err = run(["--version", "0.5.0", "--card", str(bc), "--out", str(out2)])
            ok(status == 2 and "FPGA.BIN" in err and "705SDB40.dat" in err and not out2.exists(),
               "--card build/card/IC-705 with FPGA.BIN and the hook package: refused")
            # Icom's package passed off as one of the new pieces
            for key, holder in (("tools/eeprom_backup.py", M.EXTRA_TOOLS), ("tools/hook/hook_diag.bin", M.EXTRA_TOOLS),
                                ("ShackBox-Update.bat", M.WINDOWS), ("README-WINDOWS.txt", M.WINDOWS)):
                good = holder[key]
                holder[key] = write(root / "y" / Path(key).name, release.ICOM_PACKAGE_MAGIC + bytes(80))
                status, err = run(["--version", "0.5.0", "--out", str(out2)])
                ok(status == 2 and "starts as an Icom update package" in err and not out2.exists(),
                   "a package as %s: refused (%s)" % (key, err.strip()[:200]))
                holder[key] = good
            saved = M.SETUP
            M.SETUP = write(root / "y/setup.py", release.ICOM_PACKAGE_MAGIC + bytes(80))
            status, err = run(["--version", "0.5.0", "--out", str(out2)])
            ok(status == 2 and "shackbox-setup.py" in err, "a package as shackbox-setup.py: refused")
            M.SETUP = saved
            img = root / "docs/images/time-set.png"
            keep = img.read_bytes()
            image = bytearray(b"\xff" * release.FLASH_IMAGE)
            image[0x180000:0x180008] = b"30001010"
            img.write_bytes(bytes(image))
            status, err = run(["--version", "0.5.0", "--out", str(out2)])
            ok(status == 2 and "image of the DSP/FPGA flash" in err, "a flash image as a picture: refused")
            img.write_bytes(keep)
            # pieces missing, or too big
            hd = M.EXTRA_TOOLS["tools/hook/hook_diag.bin"]
            hd.rename(hd.with_name("away"))
            status, err = run(["--version", "0.5.0", "--out", str(out2)])
            ok(status == 2 and "hook_diag.bin: missing" in err, "no hook_diag.bin: refused")
            hd.with_name("away").rename(hd)
            big = hd.read_bytes()
            hd.write_bytes(bytes(release.HOOK_MAX + 1))
            status, err = run(["--version", "0.5.0", "--out", str(out2)])
            ok(status == 2 and "more than the hook's room" in err, "a hook_diag.bin too big: refused")
            hd.write_bytes(big)
            img.rename(img.with_name("away.png"))
            status, err = run(["--version", "0.5.0", "--out", str(out2)])
            ok(status == 2 and "images/time-set.png: missing" in err, "a picture INSTALL.md shows is missing: refused")
            img.with_name("away.png").rename(img)
            status, _ = run(["--out", str(out2)])
            ok(status == 1, "no --version: usage error")
            ok(not out2.exists(), "no archive from any refused run")

        ok(M.images_of("![a](images/x.png) ![b](images/x.png) ![c](images/y.jpg)") == ["images/x.png", "images/y.jpg"],
           "images_of: each picture once")
    # the real notices name the FPGA the release ships, with its licence and pin
    notices = release.DOCS["THIRD_PARTY_NOTICES.txt"].read_text(encoding="utf-8")
    ok("FPGATEST.BIN" in notices and release.FPGATEST_SHA256 in notices and "The Open705 authors" in notices,
       "THIRD_PARTY_NOTICES.txt: FPGATEST.BIN, its SHA-256 and Open705's MIT notice")
    ok("JS8JSC.BIN" in notices and release.JS8_DICT_SHA256 in notices and "JS8Call (Official)" in notices,
       "THIRD_PARTY_NOTICES.txt: JS8JSC.BIN, its SHA-256 and its copyright lines")
    ok("VA3BPF.BIN" in notices and getattr(release, "VA3BPF_SHA256", "-") in notices,
       "THIRD_PARTY_NOTICES.txt: the spare FPGA/VA3BPF.BIN and its SHA-256")
    # every ported crate's own licence file, whole, and what the outside crates and FREEDV.BIN bring
    flat = " ".join(notices.split())
    ported = sorted((release.REPO.parent / "crates").glob("*/LICENSE*"))
    ok(len(ported) >= 5, "the ported crates' licence files are found")
    for lic in ported:
        ok(" ".join(lic.read_text(encoding="utf-8").split()) in flat,
           "THIRD_PARTY_NOTICES.txt: the whole of crates/%s/%s" % (lic.parent.name, lic.name))
    for name in ("miniz_oxide", "adler2", "num-complex", "num-traits", "newlib"):
        ok(name in notices, "THIRD_PARTY_NOTICES.txt: " + name)
    ok("codec2" in notices and "GNU LESSER GENERAL PUBLIC LICENSE" in notices and
       "END OF TERMS AND CONDITIONS" in notices, "THIRD_PARTY_NOTICES.txt: codec2 (FREEDV.BIN) and the whole LGPL-2.1")

    print("test_make_release: %d checks, %d failed" % (checks, failed))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
