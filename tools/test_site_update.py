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
import subprocess
import sys
import tempfile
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
        ok(got == ["IC-705/APP.BIN", "IC-705/DSPPROG.BIN", "IC-705/WORLD.MAP", "MANIFEST.TXT"],
           "only ShackBox's online-updatable program files and the manifest: %s" % got)
        mf = (ch / "MANIFEST.TXT").read_text() if (ch / "MANIFEST.TXT").exists() else ""
        ok(mf.startswith("SBXUPD 1\nseq 7\nversion 9.9.9\nchannel beta\nmodel IC-705\nmin-seq 1\nnotes Fixes: FM squelch.\n"),
           "the manifest's head: %r" % mf[:120])
        ok("\nsig " not in mf and mf.endswith("end\n"), "not signed")
        for n in ("IC-705/APP.BIN", "IC-705/DSPPROG.BIN"):
            ok(n in mf, "%s listed" % n)
        ok("IC-705/BOOT.BIN" not in mf, "BOOT.BIN not listed (card only)")
        ok("FPGATEST" not in mf and "hook" not in mf and ".bat" not in mf, "no FPGA, hook or Windows tool listed")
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
        status, err = run(bad, "--out", out, "--seq", 7, "--min-seq", 1, "--channel", "release")
        ok(status == 2 and not (out / "release").exists(), "a file not matching SHA256SUMS: refused: %s" % err.strip())
        # bad notes: shackbox-sign refuses, the folder taken away again
        status, err = run(z, "--out", out, "--seq", 7, "--min-seq", 1, "--channel", "release", "--notes", "two  spaces")
        ok(status == 2 and not (out / "release").exists(), "bad notes: refused, nothing left: %s" % err.strip())
        status, err = run(z, "--out", out, "--seq", 7, "--min-seq", 9, "--channel", "release")
        ok(status == 1, "--min-seq above --seq: refused")
    print("test_site_update: %d checks, %d failed" % (checks, failed))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
