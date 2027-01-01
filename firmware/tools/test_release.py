#!/usr/bin/env python3
"""Host test of tools/release.py: it packages our files and refuses Icom's.

    python3 tools/test_release.py

Made-up files only, in a temporary folder; no build or package needed.
Prints "test_release: N checks, M failed" as the C tests do (src/Makefile).
"""
import contextlib
import hashlib
import io
import re
import struct
import sys
import tempfile
import zipfile
import zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import release  # noqa: E402

checks = failed = 0


def ok(cond, what):
    global checks, failed
    checks += 1
    if not cond:
        failed += 1
        print("FAIL: " + what)


def write(path, data):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)
    return path


def tree(root):
    """A build's outputs as release.py wants them, made up: {name: path}, card files and tools."""
    card = {
        "BOOT.BIN": write(root / "src/build/BOOT.BIN", b"IC705SDB" + bytes(600)),
        "APP.BIN": write(root / "src/build/app/APP.BIN", b"IC705SDB" + b"app" * 300),
        "DSPPROG.BIN": write(root / "src/build/dsp/DSPPROG.BIN", b"\xa5" + bytes(700)),
        "WORLD.MAP": write(root / "card/WORLD.MAP", b"SBWMAP1\n" + bytes(100)),
    }
    write(root / "src/build/dsp/dsp.dump", b"08c100 s ___sharc_entry\n")
    tools = {n: write(root / "t" / n, b"tool " + n.encode()) for n in release.TOOLS}
    docs = {n: write(root / "d" / n, b"text " + n.encode()) for n in release.DOCS}
    readme = write(root / "README-INSTALL.txt", b"ShackBox {version}\n")
    return card, tools, docs, readme


def app_bytes(n, load=0x20010400, block=True, damage=None):
    """an app as tools/mkboot.py --app makes it (docs/APPS.md): @n bytes, a
    program at @load, its app block at byte 64; one byte flipped at @damage"""
    image = bytes((i * 13 + 7) & 0xFF for i in range(n - 512))
    head = struct.pack("<8sIIIII", b"IC705SDB", 1, load, len(image), load, zlib.crc32(image))
    head += struct.pack("<I", zlib.crc32(head))
    data = bytearray(head + bytes(512 - len(head)) + image)
    if block:
        b = b"SBXAPP1\0" + b"XARA".ljust(16, b"\0") + b"0.1".ljust(16, b"\0") + struct.pack("<I", 0)
        data[64:112] = b + struct.pack("<I", zlib.crc32(b))
    if damage is not None:
        data[damage] ^= 0x40
    return bytes(data)


def items_of(card, tools, docs):
    return ([(n, p, True) for n, p in card.items()] + [(n, p, False) for n, p in tools.items()]
            + [(n, p, False) for n, p in docs.items()])


@contextlib.contextmanager
def using(card, tools, docs, readme):
    """release.py's inputs pointed at the made-up tree for main()"""
    saved = release.CARD_DEFAULT, release.TOOLS, release.DOCS, release.README
    release.CARD_DEFAULT, release.TOOLS, release.DOCS, release.README = card, tools, docs, readme
    try:
        yield
    finally:
        release.CARD_DEFAULT, release.TOOLS, release.DOCS, release.README = saved


def run(argv):
    err = io.StringIO()
    with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(err):
        try:
            status = release.main(argv)
        except SystemExit as e:         # argparse's usage error
            status = e.code
    return status, err.getvalue()


def refused(items, what, expect):
    problems = release.check(items)
    ok(any(expect in p for p in problems), "%s: refused (%s), got %s" % (what, expect, problems))


def main():
    with tempfile.TemporaryDirectory() as d:
        root = Path(d)
        card, tools, docs, readme = tree(root)
        good = items_of(card, tools, docs)

        # our own files pass, and make an archive with them and nothing else
        ok(release.check(good) == [], "a clean build: no problems, got %s" % release.check(good))
        # the BBS's adventures: the pinned files and no other in the user's BBS folder
        zork = [(n, release.GAMES_FROM / n, True) for n in release.GAMES]
        ok(release.check(good + zork) == [], "Zork I, II, III and their licence: taken")
        fake = write(root / "z/ZORK1.Z3", b"\x03" + bytes(900))
        refused(good + [("BBS/ZORK1.Z3", fake, True)], "another ZORK1.Z3", "not the file a release carries")
        refused(good + [("BBS/ZORK9.Z3", fake, True)], "a file of the user's BBS folder", "private")
        out = root / "dist"
        with using(card, tools, docs, readme):
            status, err = run(["--version", "0.4.0", "--out", str(out)])
        z = out / "ShackBox-0.4.0-sdcard.zip"
        ok(status == 0 and z.is_file(), "a clean build: archive written (%s %s)" % (status, err))
        if z.is_file():
            names = zipfile.ZipFile(z).namelist()
            want = {"ShackBox-0.4.0/IC-705/" + n for n in card} | {"ShackBox-0.4.0/" + n for n in tools}
            want |= {"ShackBox-0.4.0/" + n for n in docs}
            want |= {"ShackBox-0.4.0/IC-705/" + n for n in release.GAMES}
            want |= {"ShackBox-0.4.0/README-INSTALL.txt", "ShackBox-0.4.0/SHA256SUMS.txt"}
            ok(set(names) == want, "archive's files: %s" % sorted(set(names) ^ want))
            ok(not any("FPGA" in n.upper() or n.upper().endswith(".DAT") for n in names),
               "archive: no FPGA.BIN, no .dat")
            text = zipfile.ZipFile(z).read("ShackBox-0.4.0/README-INSTALL.txt")
            ok(text == b"ShackBox 0.4.0\n", "README-INSTALL.txt: version filled in")
            sums = zipfile.ZipFile(z).read("ShackBox-0.4.0/SHA256SUMS.txt").decode()
            app = hashlib.sha256(card["APP.BIN"].read_bytes()).hexdigest()
            ok("%s  IC-705/APP.BIN\n" % app in sums, "SHA256SUMS.txt: APP.BIN's line")

        # an app: --app FILE (or APPS/ in --card) to IC-705/APPS/, in SHA256SUMS.txt
        xara = write(root / "src/build/apps/XARA.BIN", app_bytes(20000))
        with using(card, tools, docs, readme):
            status, err = run(["--version", "0.4.1", "--out", str(out), "--app", str(xara)])
        z = out / "ShackBox-0.4.1-sdcard.zip"
        ok(status == 0 and z.is_file(), "--app: archive written (%s %s)" % (status, err))
        if z.is_file():
            zf = zipfile.ZipFile(z)
            ok(zf.read("ShackBox-0.4.1/IC-705/APPS/XARA.BIN") == xara.read_bytes(), "--app: IC-705/APPS/XARA.BIN")
            ok("%s  IC-705/APPS/XARA.BIN\n" % hashlib.sha256(xara.read_bytes()).hexdigest()
               in zf.read("ShackBox-0.4.1/SHA256SUMS.txt").decode(), "--app: its SHA256SUMS.txt line")
        # a GPL app brings its licence and where its source is, and does not go out without them
        for leaf in ("DOOM.BIN", "FST4.BIN", "MSK144.BIN"):
            app = write(root / "gpl" / leaf, app_bytes(20000))
            with using(card, tools, docs, readme):
                status, err = run(["--version", "0.4.3", "--out", str(out), "--app", str(app)])
            z = out / "ShackBox-0.4.3-sdcard.zip"
            ok(status == 0 and z.is_file(), "%s: archive written (%s %s)" % (leaf, status, err))
            if z.is_file():
                zf = zipfile.ZipFile(z)
                ok(release.GPL_APPS["APPS/" + leaf].encode() in zf.read("ShackBox-0.4.3/GPL-APPS.txt"), leaf + ": its source")
                for v in "23":
                    ok(b"END OF TERMS AND CONDITIONS" in zf.read("ShackBox-0.4.3/COPYING-GPL-%s.txt" % v), leaf + ": the whole GPL " + v)
                z.unlink()
            item = ("APPS/" + leaf, app, True)
            refused(good + [item], leaf + " without its licence", "under the GPL")
            bare = write(root / "gpl/GPL-APPS.txt", b"nothing about it\n")
            refused(good + [item, ("GPL-APPS.txt", bare, False)]
                    + [(n, p, False) for n, p in release.GPL_DOCS.items() if n != "GPL-APPS.txt"],
                    leaf + " without its source", "does not say where its source is")
        with using(card, tools, docs, readme):
            run(["--version", "0.4.4", "--out", str(out)])
        ok(not any("GPL" in n for n in zipfile.ZipFile(out / "ShackBox-0.4.4-sdcard.zip").namelist()), "no GPL app: no GPL texts")
        # a card folder with APPS/ (build.py's build/card/IC-705, its DSPPROG.BIN a copy of the
        # build's, no dsp.dump beside it): every file, the app in APPS/
        cf = root / "cardfolder/IC-705"
        for n, p in card.items():
            write(cf / n, p.read_bytes())
        write(cf / "APPS/XARA.BIN", xara.read_bytes())
        with using(card, tools, docs, readme):
            status, err = run(["--version", "0.4.2", "--out", str(out), "--card", str(cf)])
        z = out / "ShackBox-0.4.2-sdcard.zip"
        ok(status == 0 and z.is_file(), "--card with APPS/ and the build's DSPPROG.BIN: written (%s %s)"
           % (status, err))
        if z.is_file():
            ok("ShackBox-0.4.2/IC-705/APPS/XARA.BIN" in zipfile.ZipFile(z).namelist(), "--card: APPS/XARA.BIN in it")
        write(cf / "DSPPROG.BIN", b"\xa5" + bytes(699) + b"x")    # not the build's, no dsp.dump
        with using(card, tools, docs, readme):
            status, err = run(["--version", "0.4.3", "--out", str(out), "--card", str(cf)])
        ok(status == 2 and "no dsp.dump" in err, "--card: a DSPPROG.BIN not the build's: refused (%s)" % err)
        write(cf / "DSPPROG.BIN", card["DSPPROG.BIN"].read_bytes())
        # apps that are not right: refused, whichever way they come
        appn = [i for i in good] + [("APPS/XARA.BIN", xara, True)]
        ok(release.check(appn) == [], "a good app passes: %s" % release.check(appn))
        for data, why in ((app_bytes(20000, block=False), "no app block"),
                          (app_bytes(20000, damage=19000), "image CRC is wrong"),
                          (app_bytes(20000, damage=80), "app block is damaged"),
                          (app_bytes(20000, damage=10), "header is damaged"),
                          (app_bytes(20000, load=0x206FFE00), "load address is out of range"),
                          (app_bytes(20000)[:-1], "size differs"),
                          (b"IC705SDB" + bytes(600), "header is damaged")):
            f = write(root / "bad/XARA.BIN", data)
            refused(good + [("APPS/XARA.BIN", f, True)], "an app: " + why, why)
        for name in ("APPS/APP.BIN", "APPS/BOOT.BIN", "APPS/xara.bin", "APPS/TOOLONGNM.BIN", "APPS/X.TXT",
                     "APPS/SUB/X.BIN"):
            refused(good + [(name, xara, True)], name, "not an app's file name")
        refused(good + [("OTHER/XARA.BIN", xara, True)], "an app outside APPS/", "not a file ShackBox puts")
        pkgapp = write(root / "bad/PKG.BIN", release.ICOM_PACKAGE_MAGIC + bytes(600))
        refused(good + [("APPS/PKG.BIN", pkgapp, True)], "a package as an app", "starts as an Icom update package")

        # Icom's files, by name, whatever is in them
        fpga = write(root / "x/FPGA.BIN", b"\xff" * 64)
        refused(good + [("FPGA.BIN", fpga, True)], "FPGA.BIN", "Icom's")
        dat = write(root / "x/705SDB40.dat", b"anything")
        refused(good + [("705SDB40.dat", dat, True)], "705SDB40.dat", "Icom's")
        for name in ("dsp.image.bin", "bootstrap.bin", "main.application.bin", "IC704_ARM.bin",
                     "IC705_EEPROM.bin", "IC553_DSP_FPGA.bin", "WLAN_FLASH.bin", "aux1.lzss.bin"):
            f = write(root / "x" / name, b"anything")
            refused(good + [(name, f, True)], name, "Icom's")

        # by content, under one of our names
        pkg = write(root / "y/APP.BIN", release.ICOM_PACKAGE_MAGIC + b"4.52-E001.00" + bytes(100))
        refused([i for i in good if i[0] != "APP.BIN"] + [("APP.BIN", pkg, True)],
                "a package renamed APP.BIN", "starts as an Icom update package")
        hook = write(root / "y/hook.bin", release.ICOM_PACKAGE_MAGIC + bytes(100))
        refused([i for i in good if i[0] != "tools/hook/hook.bin"] + [("tools/hook/hook.bin", hook, False)],
                "a package as hook.bin", "starts as an Icom update package")
        image = bytearray(b"\xff" * release.FLASH_IMAGE)
        image[0x180000:0x180008] = b"30001010"
        img = write(root / "y/WORLD.MAP", bytes(image))
        refused([i for i in good if i[0] != "WORLD.MAP"] + [("WORLD.MAP", img, True)],
                "a flash image renamed WORLD.MAP", "image of the DSP/FPGA flash")
        stock_dsp = write(root / "z/DSPPROG.BIN", b"\xa5" + b"stock" * 50)
        write(root / "z/dsp.dump", b"08c100 s ___sharc_entry\n")
        saved = dict(release.ICOM_SHA256)
        release.ICOM_SHA256[hashlib.sha256(stock_dsp.read_bytes()).hexdigest()] = "Icom's DSPPROG.BIN (test)"
        refused([i for i in good if i[0] != "DSPPROG.BIN"] + [("DSPPROG.BIN", stock_dsp, True)],
                "Icom's DSPPROG.BIN by its hash, dsp.dump and all", "Icom's DSPPROG.BIN (test)")
        release.ICOM_SHA256.clear()
        release.ICOM_SHA256.update(saved)
        ok("723e9067ac935e7d73299377912a5f04b4f18525837e3b3cabea482c96cda240" in release.ICOM_SHA256,
           "the hash of Icom's FPGA.BIN (705E140) is known")
        # the radio's put refuses the same files by their hash (src/remote/transfer.c icom_sha)
        put_c = (release.REPO / "src" / "remote" / "transfer.c").read_text()
        table = put_c.split("icom_sha[][2] = {", 1)[-1].split("};", 1)[0]
        put_sha = set(re.findall(r'"([0-9a-f]{64})"', table))
        ok(put_sha == set(release.ICOM_SHA256),
           "the console's put refuses Icom's files by the same SHA-256s as release.py "
           "(transfer.c %s, release.py %s)" % (sorted(put_sha), sorted(release.ICOM_SHA256)))

        # build.py's card folder holds FPGA.BIN and the patched package: refused, no archive
        bc = root / "build/card/IC-705"
        for n, p in card.items():
            write(bc / n, p.read_bytes())
        write(bc / "FPGA.BIN", b"\xff" * 64)
        write(bc / "705SDB40.dat", release.ICOM_PACKAGE_MAGIC + bytes(64))
        out2 = root / "dist2"
        with using(card, tools, docs, readme):
            status, err = run(["--version", "0.4.0", "--card", str(bc), "--out", str(out2)])
        ok(status == 2, "--card build/card/IC-705: refused (status %s)" % status)
        ok("FPGA.BIN" in err and "705SDB40.dat" in err, "--card: names FPGA.BIN and 705SDB40.dat: %s" % err)
        ok(not out2.exists() or not any(out2.iterdir()), "--card: no archive written")
        with using(card, tools, docs, readme):
            status, err = run(["--version", "0.4.0", "--add", str(fpga), "--out", str(out2)])
        ok(status == 2 and "Icom's" in err, "--add FPGA.BIN: refused (status %s)" % status)
        ok(not out2.exists() or not any(out2.iterdir()), "--add FPGA.BIN: no archive written")

        # the user's private files from a card: refused by name, as private, wherever they come from
        for name in ("EEPR705.BIN", "EEPR706.BIN", "EEPROM.TXT", "EECHECK.TXT", "A261216.BIN", "B270101.BIN",
                     "SETTINGS.BIN", "SETTINGS.BAK", "SETBAK.BIN", "WIFI.TXT", "RADIO.LOG", "LOG.TXT", "LOG1.TXT", "LOG3.TXT", "DMM/0001.CSV",
                     "LOG/N0CALL.ADI", "FT8.ADIF", "REC/0001.WAV", "SSTV/0001.BMP", "NAVTEX/OA01.TXT", "ACARS/ACARS.TXT", "POTA/SPOTQ.TXT", "FOX/FOX0001.CSV", "TRACK/TRK0001.GPX", "BBS/MAIL.TXT", "MEMORY.CSV", "CHIRP.CSV", "SCANNER.CSV", "REPEATER.CSV", "REPEATER.OLD", "SCANLOG.CSV", "SCANLOG1.CSV", "RECORD/REC00001.WAV",
                     "SHACKBOX/RECORD/REC00001.WAV", "SHACKBOX/SSTV/SSTV0001.BMP", "SHACKBOX/PICTURE/RAW00001.BIN",
                     "SHACKBOX/ACARS/ACARS.TXT", "SHACKBOX/ACARS/ACARS1.TXT",
                     "CALLLOG.BIN", "SAT/TLE.TXT", "SAT/SATS.TXT",
                     "SHACKBOX/CONFIG/MEMORY.CSV", "SHACKBOX/CONFIG/CALLLOG.BIN", "SHACKBOX/CONFIG/LAYOUT.JSN",
                     "SHACKBOX/CONFIG/DMM.TXT", "SHACKBOX/CONFIG/MOVING.TMP", "SHACKBOX/CONFIG/SCANNER.TMP",
                     "SHACKBOX/CONFIG/REPEATER.TMP", "MEMORY.OLD", "MEMORY.705", "CALLLOG.OLD",
                     "DMM.OLD", "SHACKBOX/LOGS/SCANLOG.CSV", "SHACKBOX/LOGS/DMM/20261216.CSV",
                     "SHACKBOX/LOGS/POTA/A261216A.ADI", "SHACKBOX/LOGS/FOX/FOX0001.CSV",
                     "SHACKBOX/LOGS/TRACK/TRK0001.CSV"):
            f = write(root / "p" / name, b"mine")
            refused(good + [(name, f, True)], name, "private")
            refused(good + [("tools/" + name, f, False)], "tools/" + name, "private")
        ok(release.private_reasons("APP.BIN") == [] and release.private_reasons("WORLD.MAP") == [],
           "our own card files are not private")
        pc = root / "privcard/IC-705"
        for n, p in card.items():
            write(pc / n, p.read_bytes())
        write(pc / "EEPR705.BIN", bytes(128))
        write(pc / "WIFI.TXT", b"SSID=home\nPASSWORD=secret\n")
        write(pc / "DMM/0001.CSV", b"1,2\n")
        out3 = root / "dist3"
        with using(card, tools, docs, readme):
            status, err = run(["--version", "0.4.0", "--card", str(pc), "--out", str(out3)])
        ok(status == 2, "--card with the user's EEPROM backup, WIFI.TXT, DMM log: refused (status %s)" % status)
        ok(all(n in err for n in ("EEPR705.BIN", "WIFI.TXT", "DMM/0001.CSV")) and "private" in err,
           "--card: names each private file: %s" % err)
        ok(not out3.exists() or not any(out3.iterdir()), "--card with private files: no archive written")

        # card files that are not what our build makes
        other = write(root / "w/NOTES.TXT", b"hello")
        refused(good + [("NOTES.TXT", other, True)], "an unknown card file", "not a file ShackBox puts")
        raw = write(root / "w/BOOT.BIN", b"\x00" * 600)
        refused([i for i in good if i[0] != "BOOT.BIN"] + [("BOOT.BIN", raw, True)],
                "BOOT.BIN without mkboot's header", "no mkboot header")
        lone = write(root / "v/DSPPROG.BIN", b"\xa5" + bytes(700))
        refused([i for i in good if i[0] != "DSPPROG.BIN"] + [("DSPPROG.BIN", lone, True)],
                "DSPPROG.BIN without dsp.dump", "no dsp.dump")
        refused([i for i in good if i[0] != "APP.BIN"], "no APP.BIN", "APP.BIN: not among")
        bmp = write(root / "w/SPLASH.BMP", b"PNG.")
        refused(good + [("SPLASH.BMP", bmp, True)], "SPLASH.BMP that is not a BMP", "not a BMP")
        with using(card, tools, docs, readme):
            status, _ = run(["--out", str(out2)])
        ok(status == 1, "no --version: usage error")
        # versions: a pre-release tag may hold hyphens, as semver's does (0.5.0-beta2.int16-appsput)
        for v in ("0.5.0", "0.5.0-beta2", "0.5.0-beta2.int16", "0.5.0-beta2.int16-appsput", "1.2.3+b.7"):
            ok(release.VERSION.fullmatch(v) is not None, "version %s: taken" % v)
        for v in ("0.5", "v0.5.0", "0.5.0-", "0.5.0 beta", "0.5.0/../x", "0.5.0-beta_2"):
            ok(release.VERSION.fullmatch(v) is None, "version %s: refused" % v)
        with using(card, tools, docs, readme):
            status, err = run(["--version", "0.5.0-beta2.int16-appsput", "--out", str(out2)])
        ok(status == 0 and (out2 / "ShackBox-0.5.0-beta2.int16-appsput-sdcard.zip").is_file(),
           "--version 0.5.0-beta2.int16-appsput: archive written (%s %s)" % (status, err))

        # FPGATEST.BIN, Open705's FPGA: a card file only as the pinned bitstream
        ft = write(root / "ft/FPGATEST.BIN", b"made-up Open705 bitstream " + bytes(300))
        ok(release.card_reasons("FPGATEST.BIN", ft, ft.read_bytes()) != [],
           "FPGATEST.BIN that is not the pinned one: refused by the card checks")
        refused(good + [("FPGATEST.BIN", ft, True)], "FPGATEST.BIN not pinned", "not the Open705 FPGA")
        saved_pin = release.FPGATEST_SHA256
        release.FPGATEST_SHA256 = hashlib.sha256(ft.read_bytes()).hexdigest()
        try:
            ok(release.check(good + [("FPGATEST.BIN", ft, True)]) == [], "the pinned FPGATEST.BIN: taken")
            with using(card, tools, docs, readme):
                status, err = run(["--version", "0.5.0", "--fpgatest", str(ft), "--out", str(root / "dist-ft")])
            zft = root / "dist-ft/ShackBox-0.5.0-sdcard.zip"
            ok(status == 0 and zipfile.ZipFile(zft).read("ShackBox-0.5.0/IC-705/FPGATEST.BIN") == ft.read_bytes(),
               "--fpgatest: IC-705/FPGATEST.BIN in the archive (%s %s)" % (status, err))
            # Icom's own FPGA.BIN under the new name is still Icom's (its name pinned, its bytes not)
            icomft = write(root / "ft2/FPGA.BIN", b"\xff" * 64)
            refused(good + [("FPGATEST.BIN", icomft, True)], "a different bitstream as FPGATEST.BIN",
                    "not the Open705 FPGA")
        finally:
            release.FPGATEST_SHA256 = saved_pin
        ok(release.FPGATEST_SHA256 == "30cca942ffe9130e79aa16b7bde6c0697637442d9c1a2e61fe381c67b72e20ec",
           "the FPGATEST.BIN pin is ShackBox's fixed5 build of VA3BPF's design (docs/PROVENANCE.md)")

        # FPGA/VA3BPF.BIN: VA3BPF's original as a spare, only its own pinned bytes; and it is
        # refused as FPGATEST.BIN (the radio loads fixed5), the fixed5 file refused as the spare
        ok(getattr(release, "VA3BPF_SHA256", None)
           == "64aeef0a5acb592c26932a5cd38c5859d08ac113ad4afdc9a50e7f5200005f65",
           "the spare's pin is VA3BPF's Open705 v0.3.0 FPGATEST.BIN (docs/PROVENANCE.md)")
        ok(getattr(release, "VA3BPF_SPARE", None) == "FPGA/VA3BPF.BIN", "the spare goes to IC-705/FPGA/VA3BPF.BIN")
        ok(release.VA3BPF_SHA256 != release.FPGATEST_SHA256, "the spare and FPGATEST.BIN: different files")
        fixed = write(root / "sp/fixed/FPGATEST.BIN", b"made-up fixed5 bitstream " + bytes(300))
        orig = write(root / "sp/orig/FPGATEST.BIN", b"made-up VA3BPF bitstream " + bytes(300))
        saved_pins = release.FPGATEST_SHA256, release.VA3BPF_SHA256
        release.FPGATEST_SHA256 = hashlib.sha256(fixed.read_bytes()).hexdigest()
        release.VA3BPF_SHA256 = hashlib.sha256(orig.read_bytes()).hexdigest()
        try:
            spare = release.VA3BPF_SPARE
            ok(release.check(good + [("FPGATEST.BIN", fixed, True), (spare, orig, True)]) == [],
               "fixed5 as FPGATEST.BIN and VA3BPF's as the spare: taken")
            refused(good + [("FPGATEST.BIN", orig, True)], "VA3BPF's original as FPGATEST.BIN",
                    "not the Open705 FPGA")
            refused(good + [("FPGATEST.BIN", orig, True)], "VA3BPF's original as FPGATEST.BIN",
                    "spare FPGA/VA3BPF.BIN")
            refused(good + [(spare, fixed, True)], "fixed5 as the spare", "not VA3BPF's original")
            refused(good + [(spare, ft, True)], "another bitstream as the spare", "not VA3BPF's original")
            refused(good + [("FPGA/OTHER.BIN", orig, True)], "VA3BPF's original under another name",
                    "not a file ShackBox puts on the card")
            refused(good + [(spare, orig, True), (spare, orig, True)], "the spare twice", "given twice")
            with using(card, tools, docs, readme):
                status, err = run(["--version", "0.5.0", "--fpgatest", str(fixed), "--va3bpf", str(orig),
                                   "--out", str(root / "dist-sp")])
            zsp = root / "dist-sp/ShackBox-0.5.0-sdcard.zip"
            ok(status == 0 and zsp.is_file(), "--fpgatest and --va3bpf: archive written (%s %s)" % (status, err))
            if zsp.is_file():
                z = zipfile.ZipFile(zsp)
                ok(z.read("ShackBox-0.5.0/IC-705/FPGATEST.BIN") == fixed.read_bytes()
                   and z.read("ShackBox-0.5.0/IC-705/FPGA/VA3BPF.BIN") == orig.read_bytes(),
                   "the archive: fixed5 as IC-705/FPGATEST.BIN, VA3BPF's as IC-705/FPGA/VA3BPF.BIN")
                sums = z.read("ShackBox-0.5.0/SHA256SUMS.txt").decode()
                ok("%s  IC-705/FPGA/VA3BPF.BIN" % release.VA3BPF_SHA256 in sums,
                   "SHA256SUMS.txt lists the spare with its pin")
            with using(card, tools, docs, readme):
                status, err = run(["--version", "0.5.0", "--va3bpf", str(fixed), "--out", str(root / "dist-sp2")])
            ok(status == 2 and "not VA3BPF's original" in err and not (root / "dist-sp2").exists(),
               "--va3bpf with the wrong file: refused, no archive (%s)" % status)
            # a card folder with the spare in FPGA/ (as site/card has it)
            cd = root / "spcard"
            for n, src in card.items():
                write(cd / n, src.read_bytes())
            write(cd / "FPGATEST.BIN", fixed.read_bytes())
            write(cd / "FPGA" / "VA3BPF.BIN", orig.read_bytes())
            with using(card, tools, docs, readme):
                status, err = run(["--version", "0.5.0", "--card", str(cd), "--out", str(root / "dist-spc")])
            ok(status == 0 and "IC-705/FPGA/VA3BPF.BIN" in " ".join(
                zipfile.ZipFile(root / "dist-spc/ShackBox-0.5.0-sdcard.zip").namelist()),
               "--card with FPGA/VA3BPF.BIN: taken (%s %s)" % (status, err))
            write(cd / "FPGA" / "VA3BPF.BIN", fixed.read_bytes())
            with using(card, tools, docs, readme):
                status, err = run(["--version", "0.5.0", "--card", str(cd), "--out", str(root / "dist-spc2")])
            ok(status == 2 and "not VA3BPF's original" in err and not (root / "dist-spc2").exists(),
               "--card with fixed5 in FPGA/VA3BPF.BIN: refused (%s)" % status)
        finally:
            release.FPGATEST_SHA256, release.VA3BPF_SHA256 = saved_pins

        # JS8JSC.BIN, the JS8 app's dictionary: optional, only the one the app itself takes, never unasked
        ok(release.JS8_DICT == "JS8JSC.BIN"
           and release.JS8_DICT_SHA256 == "174fe64bbdbcad5303ff48b644c06b9e9c1ff42acbbf1d09a1cb2d485535a667",
           "the dictionary's pin: js8jsc's file of JS8Core 3d9fc411 (docs/JS8.md)")
        head = (release.REPO / "src/app/js8_dict.h").read_text()
        ok(re.search(r"define JS8_DICT_BYTES\s+%du\b" % release.JS8_DICT_SIZE, head)
           and '"%s"' % release.JS8_DICT in (release.REPO / "src/fs/sd_paths.h").read_text(),
           "the pin's size and the file's name: the app's own (js8_dict.h, sd_paths.h)")
        jsc = write(root / "jsc/any-name.bin", b"made-up dictionary " + bytes(300))
        bad = write(root / "jsc/bad.bin", b"made-up dictionarY " + bytes(300))
        refused(good + [("JS8JSC.BIN", jsc, True)], "a made-up JS8JSC.BIN", "not the JS8 dictionary")
        saved_dict = release.JS8_DICT_SIZE, release.JS8_DICT_SHA256
        release.JS8_DICT_SIZE = len(jsc.read_bytes())
        release.JS8_DICT_SHA256 = hashlib.sha256(jsc.read_bytes()).hexdigest()
        try:
            ok(release.check(good + [("JS8JSC.BIN", jsc, True)]) == [], "the pinned dictionary: taken")
            refused(good + [("JS8JSC.BIN", bad, True)], "a damaged dictionary", "not the JS8 dictionary")
            for what, more, want in (("--js8-dict", ["--js8-dict", str(jsc)], True), ("no --js8-dict", [], False)):
                out = root / ("dist-jsc%d" % want)
                with using(card, tools, docs, readme):
                    status, err = run(["--version", "0.5.0", "--out", str(out)] + more)
                z = out / "ShackBox-0.5.0-sdcard.zip"
                names = zipfile.ZipFile(z).namelist() if z.is_file() else []
                ok(status == 0 and ("ShackBox-0.5.0/IC-705/JS8JSC.BIN" in names) == want,
                   "%s: the archive %s it (%s %s)" % (what, "has" if want else "is written without", status, err))
                if want and names:
                    ok("%s  IC-705/JS8JSC.BIN" % release.JS8_DICT_SHA256
                       in zipfile.ZipFile(z).read("ShackBox-0.5.0/SHA256SUMS.txt").decode(), "... and its SHA-256")
            with using(card, tools, docs, readme):
                status, err = run(["--version", "0.5.0", "--js8-dict", str(bad), "--out", str(root / "dist-jscb")])
            ok(status == 2 and "not the JS8 dictionary" in err and not (root / "dist-jscb").exists(),
               "--js8-dict with a damaged file: refused, no archive (%s)" % status)
        finally:
            release.JS8_DICT_SIZE, release.JS8_DICT_SHA256 = saved_dict

    print("test_release: %d checks, %d failed" % (checks, failed))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
