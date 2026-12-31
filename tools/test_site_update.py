#!/usr/bin/env python3
"""tools/site_update.py: a release zip laid out for the online update, its
manifest unsigned. A throwaway key (made here, deleted after) signs it and
shackbox-sign verify passes; the FPGA, the hook and the Windows tools are
not copied; a bad zip or a channel folder already in use is refused with
nothing written; bad notes are refused by shackbox-sign.

    python3 tools/test_site_update.py      (needs target/release/shackbox-sign)
"""
import contextlib
import io
import re
import subprocess
import sys
import tempfile
import zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import site_update  # noqa: E402
import test_site_card as tsc  # noqa: E402

SIGN = site_update.TOP / "target" / "release" / "shackbox-sign"
checks = failed = 0


def ok(cond, what):
    global checks, failed
    checks += 1
    if not cond:
        failed += 1
        print("FAIL: " + what)


def run(*argv):
    err = io.StringIO()
    with contextlib.redirect_stderr(err), contextlib.redirect_stdout(io.StringIO()):
        status = site_update.main([str(a) for a in argv])
    return status, err.getvalue()


def main():
    if not SIGN.is_file():
        print("test_site_update: no %s (cargo build --release -p shackbox-sign), 1 checks, 1 failed" % SIGN)
        return 1
    files = dict(tsc.FILES, **{"IC-705/FPGATEST.BIN": tsc.FPGATEST})
    with tempfile.TemporaryDirectory() as d:
        d = Path(d)
        z = tsc.make_zip(d / "a.zip", files)
        out = d / "update"
        status, err = run(z, "--out", out, "--seq", 7, "--min-seq", 1, "--channel", "beta",
                          "--notes", "Fixes: FM squelch.")
        ch = out / "beta"
        ok(status == 0, "laid out: %s" % err.strip())
        got = sorted(str(p.relative_to(ch)) for p in ch.rglob("*") if p.is_file())
        # BOOT.BIN is never updated online (H1): it is not copied or listed.
        plain = [n for n in got if not n.endswith(".DFZ")]
        ok(plain == ["IC-705/APP.BIN", "IC-705/DSPPROG.BIN", "IC-705/FPGATEST.BIN", "IC-705/WORLD.MAP", "MANIFEST.TXT"],
           "only ShackBox's online-updatable program files and the manifest: %s" % plain)
        packed = [n for n in got if n.endswith(".DFZ")]
        ok(packed and all(zlib.decompress((ch / n).read_bytes()) == (ch / n[:-4]).read_bytes() for n in packed),
           "each packed file unpacks to the file beside it: %s" % packed)
        ok(".DFZ" not in (ch / "MANIFEST.TXT").read_text(), "packed files are not in the manifest")
        mf = (ch / "MANIFEST.TXT").read_text() if (ch / "MANIFEST.TXT").exists() else ""
        ok(mf.startswith("SBXUPD 1\nseq 7\nversion 9.9.9\nchannel beta\nmodel IC-705\nmin-seq 1\nnotes Fixes: FM squelch.\n"),
           "the manifest's head: %r" % mf[:120])
        ok("\nsig " not in mf and mf.endswith("end\n"), "not signed")
        for n in ("IC-705/APP.BIN", "IC-705/DSPPROG.BIN"):
            ok(n in mf, "%s listed" % n)
        ok("IC-705/BOOT.BIN" not in mf, "BOOT.BIN not listed (card only)")
        ok("IC-705/FPGATEST.BIN" in mf and "FPGA/" not in mf and "FPGA.BIN" not in mf, "the pinned FPGATEST.BIN listed, no other FPGA")
        ok("hook" not in mf and ".bat" not in mf, "no hook or Windows tool listed")
        # every app the firmware builds may be in an update (LOG.BIN and
        # WINLINK.BIN were refused as a user's files, 2026-12-27)
        mk = (site_update.TOP / "firmware/build.py").read_text()
        apps = re.findall(r'"([A-Z0-9]+\.BIN)"', re.search(r"(?ms)^APPS = \((.*?)^\)", mk).group(1))
        ok(len(apps) >= 42, "build.py's apps found: %d" % len(apps))
        every = d / "every"
        for n in ["APP.BIN"] + ["APPS/" + a for a in apps]:
            (every / "IC-705" / n).parent.mkdir(parents=True, exist_ok=True)
            (every / "IC-705" / n).write_bytes(b"x")
        r = subprocess.run([str(SIGN), "manifest", "--dir", str(every), "--seq", "1", "--version", "1", "--channel",
                            "beta", "--model", "IC-705", "--min-seq", "0", "--out", str(d / "every.txt")],
                           capture_output=True, text=True)
        ok(r.returncode == 0, "every app may be in an update: %s" % r.stderr.strip())
        # signed with a throwaway key, then the firmware's own check
        sec, pub = d / "throwaway.key", d / "throwaway.pub"
        r = subprocess.run([str(SIGN), "keygen", "--out", str(sec), "--pub", str(pub)], capture_output=True)
        ok(r.returncode == 0, "throwaway keygen")
        r = subprocess.run([str(SIGN), "sign", "--key", str(sec), str(ch / "MANIFEST.TXT")], capture_output=True)
        ok(r.returncode == 0, "signed")
        r = subprocess.run([str(SIGN), "verify", "--pub", str(pub), "--dir", str(ch), str(ch / "MANIFEST.TXT")],
                           capture_output=True, text=True)
        ok(r.returncode == 0, "verify passes: %s" % (r.stdout + r.stderr).strip())
        (ch / "IC-705/APP.BIN").write_bytes(b"changed")
        r = subprocess.run([str(SIGN), "verify", "--pub", str(pub), "--dir", str(ch), str(ch / "MANIFEST.TXT")],
                           capture_output=True, text=True)
        ok(r.returncode == 1, "verify fails on a changed file")
        sec.unlink()
        # the folder in use: refused, nothing changed
        before = (ch / "MANIFEST.TXT").read_bytes()
        status, err = run(z, "--out", out, "--seq", 8, "--min-seq", 1, "--channel", "beta")
        ok(status == 2 and "not empty" in err and (ch / "MANIFEST.TXT").read_bytes() == before,
           "a channel folder in use: refused: %s" % err.strip())
        # a bad zip: refused, nothing written
        bad = tsc.make_zip(d / "b.zip", files, sums_of=dict(files, **{"IC-705/APP.BIN": b"other"}))
        status, err = run(bad, "--out", out, "--seq", 8, "--min-seq", 1, "--channel", "release")
        ok(status == 2 and not (out / "release").exists(), "a file not matching SHA256SUMS: refused: %s" % err.strip())
        # bad notes: shackbox-sign refuses, the folder taken away again
        status, err = run(z, "--out", out, "--seq", 8, "--min-seq", 1, "--channel", "release", "--notes", "two  spaces")
        ok(status == 2 and not (out / "release").exists(), "bad notes: refused, nothing left: %s" % err.strip())
        status, err = run(z, "--out", out, "--seq", 8, "--min-seq", 9, "--channel", "release")
        ok(status == 1, "--min-seq above --seq: refused")
        # L1: the release number must go up over the published one.
        out2 = d / "update2"
        status, err = run(z, "--out", out2, "--seq", 5, "--min-seq", 1, "--channel", "beta")
        ok(status == 0, "L1 first publish (seq 5): %s" % err.strip())
        # same seq, against the folder's own manifest (an in-place replace)
        status, err = run(z, "--out", out2, "--seq", 5, "--min-seq", 1, "--channel", "beta")
        ok(status == 2 and "not higher" in err, "L1 same seq refused: %s" % err.strip())
        # the move-aside flow: --prev points at the old manifest
        (out2 / "beta").rename(out2 / "beta.old")
        oldp = out2 / "beta.old"
        status, err = run(z, "--out", out2, "--seq", 4, "--min-seq", 1, "--channel", "beta", "--prev", oldp)
        ok(status == 2 and "not higher" in err, "L1 lower seq vs --prev refused: %s" % err.strip())
        status, err = run(z, "--out", out2, "--seq", 5, "--min-seq", 1, "--channel", "beta", "--prev", oldp)
        ok(status == 2 and "not higher" in err, "L1 same seq vs --prev refused")
        status, err = run(z, "--out", out2, "--seq", 6, "--min-seq", 1, "--channel", "beta", "--prev", oldp)
        ok(status == 0, "L1 higher seq vs --prev accepted: %s" % err.strip())
        # the beta builds' folder: a release may be laid there too, an older one not;
        # the next release must be newer than the beta build
        status, err = run(z, "--out", out2, "--seq", 5, "--min-seq", 1, "--channel", "test")
        ok(status == 2 and "not higher" in err and not (out2 / "test").exists(), "beta build older than the release: refused")
        status, err = run(z, "--out", out2, "--seq", 6, "--min-seq", 1, "--channel", "test")
        ok(status == 0 and "\nchannel beta\n" in (out2 / "test/MANIFEST.TXT").read_text(), "the release in test/ too: %s" % err.strip())
        (out2 / "test").rename(out2 / "test.old")
        status, err = run(z, "--out", out2, "--seq", 7, "--min-seq", 1, "--channel", "test")
        ok(status == 0, "a beta build: %s" % err.strip())
        status, err = run(z, "--out", out2, "--seq", 7, "--min-seq", 1, "--channel", "release")
        ok(status == 2 and "not higher" in err, "a release with a beta build's number: refused")
    print("test_site_update: %d checks, %d failed" % (checks, failed))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
