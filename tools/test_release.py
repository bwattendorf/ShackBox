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
import sys
import tempfile
import zipfile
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
        status = release.main(argv)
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
        out = root / "dist"
        with using(card, tools, docs, readme):
            status, err = run(["--version", "0.4.0", "--out", str(out)])
        z = out / "ShackBox-0.4.0-sdcard.zip"
        ok(status == 0 and z.is_file(), "a clean build: archive written (%s %s)" % (status, err))
        if z.is_file():
            names = zipfile.ZipFile(z).namelist()
            want = {"ShackBox-0.4.0/IC-705/" + n for n in card} | {"ShackBox-0.4.0/" + n for n in tools}
            want |= {"ShackBox-0.4.0/" + n for n in docs}
            want |= {"ShackBox-0.4.0/README-INSTALL.txt", "ShackBox-0.4.0/SHA256SUMS.txt"}
            ok(set(names) == want, "archive's files: %s" % sorted(set(names) ^ want))
            ok(not any("FPGA" in n.upper() or n.upper().endswith(".DAT") for n in names),
               "archive: no FPGA.BIN, no .dat")
            text = zipfile.ZipFile(z).read("ShackBox-0.4.0/README-INSTALL.txt")
            ok(text == b"ShackBox 0.4.0\n", "README-INSTALL.txt: version filled in")
            sums = zipfile.ZipFile(z).read("ShackBox-0.4.0/SHA256SUMS.txt").decode()
            app = hashlib.sha256(card["APP.BIN"].read_bytes()).hexdigest()
            ok("%s  IC-705/APP.BIN\n" % app in sums, "SHA256SUMS.txt: APP.BIN's line")

        # Icom's files, by name, whatever is in them
        fpga = write(root / "x/FPGA.BIN", b"\xff" * 64)
        refused(good + [("FPGA.BIN", fpga, True)], "FPGA.BIN", "Icom's")
        dat = write(root / "x/705SDB40.dat", b"anything")
        refused(good + [("Firmware/705SDB40.dat", dat, True)], "705SDB40.dat", "Icom's")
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
        write(bc / "Firmware/705SDB40.dat", release.ICOM_PACKAGE_MAGIC + bytes(64))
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
                     "SHACKBOX/CONFIG/DMM.TXT", "SHACKBOX/CONFIG/MOVING.TMP", "MEMORY.OLD", "CALLLOG.OLD",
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

    print("test_release: %d checks, %d failed" % (checks, failed))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
