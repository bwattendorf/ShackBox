#!/usr/bin/env python3
"""Host test of tools/site_card.py, on made-up release zips (no Icom file).

    python3 tools/test_site_card.py

Prints "test_site_card: N checks, M failed".
"""
import contextlib
import hashlib
import struct
import io
import json
import sys
import tempfile
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import site_card  # noqa: E402

TOP = Path(__file__).resolve().parents[1]

checks = failed = 0


def ok(cond, what):
    global checks, failed
    checks += 1
    if not cond:
        failed += 1
        print("FAIL: " + what)


FILES = {
    "IC-705/BOOT.BIN": b"IC705SDB" + bytes(300),
    "IC-705/APP.BIN": b"IC705SDB" + b"app" * 200,
    "IC-705/DSPPROG.BIN": b"\xa5" + bytes(200),
    "IC-705/WORLD.MAP": b"SBWMAP1\n" + bytes(64),
    "IC-705/JS8JSC.BIN": b"made-up dictionary",
    "tools/hook/hook.bin": b"\x00\x00\xa0\xe1" * 40,
    "INSTALL.md": b"# guide\n",
    "ShackBox-Setup.bat": b"@echo off\r\nrem setup\r\n",
    "shackbox-setup.py": b"print('setup')\n",
    "ShackBox-Update.bat": b"@echo off\r\nrem update\r\n",
    "tools/ic705_update.py": b"print('update')\n",
    "ShackBox-EEPROM-Backup.bat": b"@echo off\r\nrem eeprom\r\n",
    "tools/eeprom_backup.py": b"print('eeprom')\n",
    "README-WINDOWS.txt": b"ShackBox on Windows\r\n",
}
# (the JS8 dictionary is in the release's zip only: the site's card is in git, docs/JS8.md)
NOT_COPIED = {"INSTALL.md", "IC-705/JS8JSC.BIN"} | set(site_card.DOWNLOADS)
# made-up FPGAs, pinned for the tests as site_card.py pins fixed2's (FPGATEST.BIN) and
# VA3BPF's original (the spare FPGA/VA3BPF.BIN); the real pins are checked in main()
REAL_PINS = site_card.FPGATEST_SHA256, getattr(site_card, "VA3BPF_SHA256", None)
FPGATEST = b"made-up fixed2 bitstream " + bytes(300)
VA3BPF = b"made-up VA3BPF bitstream " + bytes(300)
site_card.FPGATEST_SHA256 = hashlib.sha256(FPGATEST).hexdigest()
site_card.VA3BPF_SHA256 = hashlib.sha256(VA3BPF).hexdigest()


def make_zip(path, files, version="9.9.9", sums_of=None, top=None):
    """the zip under its release name, ShackBox-<version>.zip, in a folder named after @path"""
    path = path.parent / path.stem / ("ShackBox-%s.zip" % version)
    path.parent.mkdir(parents=True, exist_ok=True)
    sums_of = files if sums_of is None else sums_of
    sums = "".join("%s  %s\n" % (hashlib.sha256(d).hexdigest(), n) for n, d in sums_of.items())
    with zipfile.ZipFile(path, "w") as z:
        for n, d in list(files.items()) + [("SHA256SUMS.txt", sums.encode())]:
            z.writestr("%s/%s" % (top or "ShackBox-" + version, n), d)
    return path


def run(*argv):
    err = io.StringIO()
    with contextlib.redirect_stderr(err), contextlib.redirect_stdout(io.StringIO()):
        status = site_card.main([str(a) for a in argv])
    return status, err.getvalue()


def main():
    real = TOP / "site/card/extras/SPLASH.BMP"
    data = real.read_bytes() if real.is_file() else b""
    ok(data[:2] == b"BM" and struct.unpack("<i", data[18:22])[0] == 480
       and abs(struct.unpack("<i", data[22:26])[0]) == 272 and struct.unpack("<H", data[28:30])[0] == 16,
       "site/card/extras/SPLASH.BMP: the site's start picture, a 480 x 272 16-bit BMP")
    ok(REAL_PINS == ("32ef302512a9a48f152bff6956151a8b2de36223ab05cf54f911d240a879a13a",
                     "64aeef0a5acb592c26932a5cd38c5859d08ac113ad4afdc9a50e7f5200005f65"),
       "the pins: FPGATEST.BIN is ShackBox's fixed2, FPGA/VA3BPF.BIN is VA3BPF's v0.3.0 original: %s" % (REAL_PINS,))
    with tempfile.TemporaryDirectory() as d:
        d = Path(d)
        out = d / "card"
        out.mkdir()
        (out / "README.md").write_text("keep me")
        # no FPGATEST.BIN anywhere (not in the zip, not given, none in card/): refused
        sp = d / "VA3BPF.BIN"
        sp.write_bytes(VA3BPF)
        status, err = run(make_zip(d / "a.zip", FILES), "--out", out, "--va3bpf", sp)
        ok(status == 2 and "FPGATEST.BIN" in err and not (out / "SHA256SUMS.txt").exists(),
           "no FPGATEST.BIN anywhere: refused, nothing written: %s" % err.strip())
        fp = d / "FPGATEST.BIN"
        fp.write_bytes(FPGATEST)
        # no spare anywhere: refused too (the site's card always carries VA3BPF's original)
        status, err = run(make_zip(d / "a.zip", FILES), "--out", out, "--fpgatest", fp)
        ok(status == 2 and "FPGA/VA3BPF.BIN: none" in err and "--va3bpf" in err
           and not (out / "SHA256SUMS.txt").exists(), "no FPGA/VA3BPF.BIN anywhere: refused, nothing written: %s"
           % err.strip())
        # VA3BPF's original as FPGATEST.BIN, fixed2 as the spare: refused, nothing written
        status, err = run(make_zip(d / "a.zip", FILES), "--out", out, "--fpgatest", sp, "--va3bpf", sp)
        ok(status == 2 and "FPGATEST.BIN" in err and "not the pinned" in err and not (out / "SHA256SUMS.txt").exists(),
           "VA3BPF's original as FPGATEST.BIN: refused: %s" % err.strip())
        status, err = run(make_zip(d / "a.zip", FILES), "--out", out, "--fpgatest", fp, "--va3bpf", fp)
        ok(status == 2 and "FPGA/VA3BPF.BIN" in err and "not the pinned" in err
           and not (out / "SHA256SUMS.txt").exists(), "fixed2 as the spare: refused: %s" % err.strip())
        status, err = run(make_zip(d / "a.zip", FILES), "--out", out, "--fpgatest", fp, "--va3bpf", sp)
        ok(status == 0, "a good release: copied (%s) %s" % (status, err))
        ok((out / "IC-705/FPGATEST.BIN").read_bytes() == FPGATEST, "FPGATEST.BIN copied from --fpgatest")
        ok((out / "IC-705/FPGA/VA3BPF.BIN").read_bytes() == VA3BPF, "FPGA/VA3BPF.BIN copied from --va3bpf")
        for n, data in FILES.items():
            if n not in NOT_COPIED:
                ok((out / n).read_bytes() == data, "%s copied" % n)
        ok(not any((out / n).exists() for n in NOT_COPIED), "only the card files and the hook")
        sums = (out / "SHA256SUMS.txt").read_text()
        ok(sums.count("\n") == 7 and ("%s  IC-705/FPGATEST.BIN" % site_card.FPGATEST_SHA256) in sums
           and ("%s  IC-705/FPGA/VA3BPF.BIN" % site_card.VA3BPF_SHA256) in sums and all(("%s  %s" % (hashlib.sha256(FILES[n]).hexdigest(), n)) in sums
                                         for n in FILES if n not in NOT_COPIED), "SHA256SUMS.txt lists them")
        # RELEASE.json: the Downloads section's version, zip and tools, with their SHA-256
        za = d / "a" / "ShackBox-9.9.9.zip"
        rel = json.loads((out / "RELEASE.json").read_text())
        ok(rel["version"] == "9.9.9" and rel["tag"] == "v9.9.9", "RELEASE.json: version and tag")
        ok(rel["zip"] == {"name": "ShackBox-9.9.9.zip", "bytes": za.stat().st_size,
                          "sha256": hashlib.sha256(za.read_bytes()).hexdigest(),
                          "url": "https://github.com/bwattendorf/ShackBox/releases/download/v9.9.9/ShackBox-9.9.9.zip",
                          "page": "https://github.com/bwattendorf/ShackBox/releases/tag/v9.9.9"},
           "RELEASE.json: the zip's name, size, SHA-256 and GitHub Releases links: %s" % rel["zip"])
        ok(rel["tools"] == {n: hashlib.sha256(FILES[n]).hexdigest() for n in site_card.DOWNLOADS},
           "RELEASE.json: every Windows tool and launcher with its SHA-256")
        status, err = run(make_zip(d / "t.zip", FILES), "--out", out, "--tag", "v9.9.9-beta.1")
        rel = json.loads((out / "RELEASE.json").read_text())
        ok(status == 0 and rel["tag"] == "v9.9.9-beta.1" and "/download/v9.9.9-beta.1/" in rel["zip"]["url"],
           "--tag: the links use it (%s)" % err)
        ok((out / "VERSION.txt").read_text() == "9.9.9\n", "VERSION.txt")
        ok((out / "README.md").read_text() == "keep me", "other files in card/ left alone")
        ok(not list(out.rglob("*.part")), "no .part files left")

        # with a splash, then a release without one: the old splash goes
        bmp = dict(FILES, **{"IC-705/SPLASH.BMP": b"BM" + bytes(50)})
        status, _ = run(make_zip(d / "s.zip", bmp), "--out", out)
        ok(status == 0 and (out / "IC-705/SPLASH.BMP").is_file(), "a release with SPLASH.BMP: copied")
        status, _ = run(make_zip(d / "n.zip", FILES), "--out", out)
        ok(status == 0 and not (out / "IC-705/SPLASH.BMP").exists(), "the next release without one: the old one removed")

        # the site's own start picture, card/extras/SPLASH.BMP (it had stopped
        # reaching the cards: none in the zips, so none on any card)
        pic = b"BM" + bytes(60)
        (out / "extras").mkdir(exist_ok=True)
        (out / "extras/SPLASH.BMP").write_bytes(pic)
        status, err = run(make_zip(d / "e.zip", FILES), "--out", out)
        ok(status == 0 and (out / "IC-705/SPLASH.BMP").read_bytes() == pic
           and "IC-705/SPLASH.BMP" in (out / "SHA256SUMS.txt").read_text(),
           "no splash in the zip: card/extras/SPLASH.BMP goes on the card and in SHA256SUMS (%s)" % err)
        status, _ = run(make_zip(d / "z.zip", bmp), "--out", out)
        ok(status == 0 and (out / "IC-705/SPLASH.BMP").read_bytes() == bmp["IC-705/SPLASH.BMP"],
           "the zip's own splash wins over card/extras/")
        status, _ = run(make_zip(d / "x.zip", FILES), "--out", out, "--no-splash")
        ok(status == 0 and not (out / "IC-705/SPLASH.BMP").exists()
           and "SPLASH" not in (out / "SHA256SUMS.txt").read_text(), "--no-splash: none on the card")
        (out / "extras/SPLASH.BMP").write_bytes(b"PNG not a bmp")
        status, _ = run(make_zip(d / "b.zip", FILES), "--out", out)
        ok(status == 2, "card/extras/SPLASH.BMP that is not a BMP: refused")
        (out / "extras/SPLASH.BMP").unlink()
        ok((out / "IC-705/FPGATEST.BIN").read_bytes() == FPGATEST
           and ("%s  IC-705/FPGATEST.BIN" % site_card.FPGATEST_SHA256) in (out / "SHA256SUMS.txt").read_text(),
           "a release without --fpgatest: card/'s FPGATEST.BIN kept and listed again")
        ok((out / "IC-705/FPGA/VA3BPF.BIN").read_bytes() == VA3BPF
           and ("%s  IC-705/FPGA/VA3BPF.BIN" % site_card.VA3BPF_SHA256) in (out / "SHA256SUMS.txt").read_text(),
           "a release without --va3bpf: card/'s FPGA/VA3BPF.BIN kept and listed again")
        # the pinned ones in the release zip itself: taken
        status, err = run(make_zip(d / "f.zip", dict(FILES, **{"IC-705/FPGATEST.BIN": FPGATEST,
                                                               "IC-705/FPGA/VA3BPF.BIN": VA3BPF})), "--out", out)
        ok(status == 0, "the pinned FPGATEST.BIN and FPGA/VA3BPF.BIN in the zip: taken (%s) %s" % (status, err))

        before = {p: p.read_bytes() for p in out.rglob("*") if p.is_file()}
        for what, z, expect in [
                ("a damaged file", make_zip(d / "b1.zip", dict(FILES, **{"IC-705/APP.BIN": b"IC705SDBx"}), sums_of=FILES),
                 "does not match"),
                ("no hook", make_zip(d / "b2.zip", {k: v for k, v in FILES.items() if "hook" not in k}), "missing"),
                ("an Icom package as APP.BIN", make_zip(d / "b3.zip", dict(FILES, **{"IC-705/APP.BIN": b"D\x00wU" + bytes(99)})),
                 "Icom update package"),
                ("not our boot stage", make_zip(d / "b4.zip", dict(FILES, **{"IC-705/BOOT.BIN": b"MZ" + bytes(99)})),
                 "IC705SDB"),
                ("a hook too big", make_zip(d / "b5.zip", dict(FILES, **{"tools/hook/hook.bin": bytes(0xFF00 - 0x5000 + 1)})),
                 "hook's room"),
                ("not a release zip", make_zip(d / "b6.zip", FILES, top="something"), "not a make_release zip"),
                ("another FPGATEST.BIN in the zip", make_zip(d / "b7.zip", dict(FILES, **{"IC-705/FPGATEST.BIN": FPGATEST + b"\0"})),
                 "not the pinned"),
                ("another FPGATEST.BIN given", (make_zip(d / "b8.zip", FILES), "--fpgatest", d / "other.bin"), "not the pinned"),
                ("VA3BPF's original as FPGATEST.BIN in the zip",
                 make_zip(d / "b13.zip", dict(FILES, **{"IC-705/FPGATEST.BIN": VA3BPF})), "not the pinned"),
                ("fixed2 as the spare in the zip",
                 make_zip(d / "b14.zip", dict(FILES, **{"IC-705/FPGA/VA3BPF.BIN": FPGATEST})), "not the pinned"),
                ("another spare given", (make_zip(d / "b15.zip", FILES), "--va3bpf", d / "other.bin"), "not the pinned"),
                ("no Windows launcher", make_zip(d / "b9.zip", {k: v for k, v in FILES.items() if k != "ShackBox-Update.bat"}),
                 "ShackBox-Update.bat: missing"),
                ("a damaged Windows tool", make_zip(d / "b10.zip", dict(FILES, **{"tools/ic705_update.py": b"x"}), sums_of=FILES),
                 "tools/ic705_update.py: does not match"),
                ("a bad tag", (make_zip(d / "b11.zip", FILES), "--tag", "latest"), "not a release tag"),
                ("a zip under another name", d / "b12.zip", "under its own name")]:
            if not (d / "b12.zip").exists():
                (d / "b12.zip").write_bytes(make_zip(d / "b12src.zip", FILES).read_bytes())
            (d / "other.bin").write_bytes(FPGATEST[:-1])
            status, err = run(*(z if isinstance(z, tuple) else (z,)), "--out", out)
            ok(status == 2 and expect in err, "%s: refused ('%s'): %s" % (what, expect, err.strip()))
        ok({p: p.read_bytes() for p in out.rglob("*") if p.is_file()} == before, "refused: nothing written")
        status, err = run(d / "nothing.zip", "--out", out)
        ok(status == 2, "a missing zip: refused")
    print("test_site_card: %d checks, %d failed" % (checks, failed))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
