#!/usr/bin/env python3
"""Host test of tools/site_card.py, on made-up release zips (no Icom file).

    python3 tools/test_site_card.py

Prints "test_site_card: N checks, M failed".
"""
import contextlib
import hashlib
import io
import sys
import tempfile
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import site_card  # noqa: E402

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
    "tools/hook/hook.bin": b"\x00\x00\xa0\xe1" * 40,
    "INSTALL.md": b"# guide\n",
}
# Open705's FPGA as the site ships it (the pinned file in site/card/)
FPGATEST = (Path(__file__).resolve().parents[1] / "site" / "card" / "IC-705" / "FPGATEST.BIN").read_bytes()


def make_zip(path, files, version="9.9.9", sums_of=None, top=None):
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
    with tempfile.TemporaryDirectory() as d:
        d = Path(d)
        out = d / "card"
        out.mkdir()
        (out / "README.md").write_text("keep me")
        # no FPGATEST.BIN anywhere (not in the zip, not given, none in card/): refused
        status, err = run(make_zip(d / "a.zip", FILES), "--out", out)
        ok(status == 2 and "FPGATEST.BIN" in err and not (out / "SHA256SUMS.txt").exists(),
           "no FPGATEST.BIN anywhere: refused, nothing written: %s" % err.strip())
        fp = d / "FPGATEST.BIN"
        fp.write_bytes(FPGATEST)
        status, err = run(make_zip(d / "a.zip", FILES), "--out", out, "--fpgatest", fp)
        ok(status == 0, "a good release: copied (%s) %s" % (status, err))
        ok((out / "IC-705/FPGATEST.BIN").read_bytes() == FPGATEST, "FPGATEST.BIN copied from --fpgatest")
        for n, data in FILES.items():
            if n != "INSTALL.md":
                ok((out / n).read_bytes() == data, "%s copied" % n)
        ok(not (out / "INSTALL.md").exists(), "only the card files and the hook")
        sums = (out / "SHA256SUMS.txt").read_text()
        ok(sums.count("\n") == 6 and ("%s  IC-705/FPGATEST.BIN" % site_card.FPGATEST_SHA256) in sums and all(("%s  %s" % (hashlib.sha256(FILES[n]).hexdigest(), n)) in sums
                                         for n in FILES if n != "INSTALL.md"), "SHA256SUMS.txt lists them")
        ok((out / "VERSION.txt").read_text() == "9.9.9\n", "VERSION.txt")
        ok((out / "README.md").read_text() == "keep me", "other files in card/ left alone")
        ok(not list(out.rglob("*.part")), "no .part files left")

        # with a splash, then a release without one: the old splash goes
        bmp = dict(FILES, **{"IC-705/SPLASH.BMP": b"BM" + bytes(50)})
        status, _ = run(make_zip(d / "s.zip", bmp), "--out", out)
        ok(status == 0 and (out / "IC-705/SPLASH.BMP").is_file(), "a release with SPLASH.BMP: copied")
        status, _ = run(make_zip(d / "n.zip", FILES), "--out", out)
        ok(status == 0 and not (out / "IC-705/SPLASH.BMP").exists(), "the next release without one: the old one removed")
        ok((out / "IC-705/FPGATEST.BIN").read_bytes() == FPGATEST
           and ("%s  IC-705/FPGATEST.BIN" % site_card.FPGATEST_SHA256) in (out / "SHA256SUMS.txt").read_text(),
           "a release without --fpgatest: card/'s FPGATEST.BIN kept and listed again")
        # the pinned one in the release zip itself: taken
        status, err = run(make_zip(d / "f.zip", dict(FILES, **{"IC-705/FPGATEST.BIN": FPGATEST})), "--out", out)
        ok(status == 0, "the pinned FPGATEST.BIN in the zip: taken (%s) %s" % (status, err))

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
                ("another FPGATEST.BIN given", (make_zip(d / "b8.zip", FILES), "--fpgatest", d / "other.bin"), "not the pinned")]:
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
