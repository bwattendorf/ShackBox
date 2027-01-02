#!/usr/bin/env python3
"""Host test of tools/site_card_update.py, on a made-up site signed with the
TEST ONLY key of firmware/tools/upd_testsign.py (never the release key).

    python3 tools/test_site_card_update.py

Prints "test_site_card_update: N checks, M failed".
"""
import contextlib
import hashlib
import io
import json
import shutil
import struct
import sys
import tempfile
import zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import site_card  # noqa: E402
import site_card_update as U  # noqa: E402

site_card.use_firmware(site_card.TOP / "firmware")
import upd_testsign as E  # noqa: E402

checks = failed = 0


def ok(cond, what):
    global checks, failed
    checks += 1
    if not cond:
        failed += 1
        print("FAIL: " + what)


def sha(d):
    return hashlib.sha256(d).hexdigest()


def app(text):
    """An app as mkboot.py --app makes it."""
    image, load = (text * 400)[:2000], 0x20010400
    d = bytearray(512) + image
    d[:28] = struct.pack("<8s5I", b"IC705SDB", 1, load, len(image), load, zlib.crc32(image))
    d[28:32] = struct.pack("<I", zlib.crc32(d[:28]))
    d[64:108] = struct.pack("<8s16s16sI", b"SBXAPP1\0", b"XARA", b"0.1", 0)
    d[108:112] = struct.pack("<I", zlib.crc32(d[64:108]))
    return bytes(d)


FPGA_OLD, FPGA_NEW, SPARE = b"old fpga" * 30, b"new fpga" * 30, b"spare fpga" * 30
site_card.FPGATEST_SHA256, site_card.VA3BPF_SHA256 = sha(FPGA_NEW), sha(SPARE)
CARD = {
    "IC-705/BOOT.BIN": b"IC705SDB" + bytes(300),
    "IC-705/APP.BIN": b"IC705SDB" + b"old" * 99,
    "IC-705/DSPPROG.BIN": b"\xa5" + bytes(200),
    "IC-705/WORLD.MAP": b"SBWMAP1\n" + bytes(64),
    "tools/hook/hook.bin": b"\x00\x00\xa0\xe1" * 40,
    "IC-705/SPLASH.BMP": b"BM" + bytes(50),
    "IC-705/APPS/XARA.BIN": app(b"old"),
    "IC-705/FPGATEST.BIN": FPGA_OLD,
    "IC-705/FPGA/VA3BPF.BIN": SPARE,
}
NEW = {
    "IC-705/APP.BIN": b"IC705SDB" + b"new" * 99,
    "IC-705/DSPPROG.BIN": b"\xa5" + bytes(201),
    "IC-705/WORLD.MAP": CARD["IC-705/WORLD.MAP"],
    "IC-705/FPGATEST.BIN": FPGA_NEW,
    "IC-705/APPS/XARA.BIN": app(b"new"),
    "IC-705/APPS/ZED.BIN": app(b"zed"),
}


def put(root, files):
    for n, d in files.items():
        p = root / n
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_bytes(d)


def sign(folder, files, version="9.9.9-rc.1.4", seq=9, channel="beta", model="IC-705", key="test"):
    body = ("SBXUPD 1\nseq %d\nversion %s\nchannel %s\nmodel %s\nmin-seq 0\n" % (seq, version, channel, model)
            + "".join("file %s %d %s\n" % (n, len(d), sha(d)) for n, d in files.items()) + "end\n").encode()
    (folder / "MANIFEST.TXT").write_bytes(body + b"sig " + E.sign(E.secret_of(key), body).hex().encode() + b"\n")


def make(top, card=CARD, new=NEW, version="9.9.9-rc.1", js_pin=None, **manifest):
    """A site with @card as the last release and @new as the beta update; returns it."""
    shutil.rmtree(top, ignore_errors=True)
    put(top / "card", card)
    (top / "card" / "SHA256SUMS.txt").write_text("".join("%s  %s\n" % (sha(d), n) for n, d in card.items()))
    (top / "card" / "VERSION.txt").write_text(version + "\n")
    (top / "card" / "RELEASE.json").write_text(json.dumps({"version": version, "zip": {"name": "z"}, "tools": {}}))
    (top / "card" / "README.md").write_text("keep me")
    put(top / "install" / "js", {"card.js": (
        "export const FPGATEST_SHA256 = '%s';\nexport const VA3BPF_SHA256 = '%s';\n"
        % (js_pin or sha(FPGA_NEW), sha(SPARE))).encode()})
    put(top / "update" / "beta", new)
    put(top / "update" / "beta", {"IC-705/APP.BIN.DFZ": b"packed"})
    sign(top / "update" / "beta", new, **manifest)
    return top


def run(site, *argv):
    err, out = io.StringIO(), io.StringIO()
    with contextlib.redirect_stderr(err), contextlib.redirect_stdout(out):
        status = U.main(["--site", str(site)] + list(argv))
    return status, err.getvalue() + out.getvalue()


def tree(site):
    return {p.relative_to(site).as_posix(): p.read_bytes() for p in site.rglob("*") if p.is_file()}


def main():
    order = ["1.0.0-beta.3", "1.0.0-rc.3", "1.0.0-rc.3.4", "1.0.0-rc.3.10", "1.0.0-rc.4", "1.0.0-rc.10", "1.0.0", "1.0.1"]
    ok(sorted(order[::-1], key=U.version_key) == order, "versions in SemVer's order")
    real = U.trusted_keys(site_card.TOP / "firmware")
    ok(real and all(len(k) == 32 for k in real), "the firmware's public keys read")
    # RFC 8032 7.1, TEST 2
    pub = bytes.fromhex("3d4017c3e843895a92b70aa74d1b7ebc9c982ccf2ec4968cc0cd55f12af4660c")
    sig = bytes.fromhex("92a009a9f0d4cab8720e820b5f642540a2b27b5416503f8fb3762223ebdb69da"
                        "085ac1e43e15996e458f3613d0f11d8c387b2eaeb4302aeeb00d291612bb0c00")
    ok(U.signed_by(pub, b"\x72", sig), "Ed25519: RFC 8032's test 2 verifies")
    ok(not U.signed_by(pub, b"\x73", sig) and not U.signed_by(pub, b"\x72", sig[:-1] + b"\x01")
       and not U.signed_by(real[0], b"\x72", sig), "Ed25519: another message, signature or key does not")

    U.trusted_keys = lambda fw: [E.public(E.secret_of("test"))]
    with tempfile.TemporaryDirectory() as d:
        site = Path(d) / "site"
        make(site)
        before = tree(site)
        status, out = run(site, "--check")
        ok(status == 0 and "would be" in out and tree(site) == before, "--check: says it, writes nothing: " + out)
        status, out = run(site)
        after = tree(site)
        want = dict(CARD, **NEW)
        ok(status == 0 and all(after["card/" + n] == x for n, x in want.items()), "a good update: on the card: " + out)
        ok(after["card/SHA256SUMS.txt"].decode() == "".join("%s  %s\n" % (sha(x), n) for n, x in want.items()),
           "SHA256SUMS.txt: every file, the card's order, the new app last")
        ok(after["card/VERSION.txt"] == b"9.9.9-rc.1.4\n", "VERSION.txt: the update's")
        rel = json.loads(after["card/RELEASE.json"])
        ok(rel == {"version": "9.9.9-rc.1", "zip": {"name": "z"}, "tools": {}, "card": {"version": "9.9.9-rc.1.4", "update": 9}},
           "RELEASE.json: the zip's facts stay, the card's are added: %s" % rel)
        ok(after["card/README.md"] == b"keep me" and not any(n.endswith((".DFZ", ".part")) for n in after if n.startswith("card/"))
           and "card/MANIFEST.TXT" not in after, "nothing else touched, no packed copy, no manifest")
        ok({n: x for n, x in after.items() if n.startswith("update/")} == {n: x for n, x in before.items() if n.startswith("update/")},
           "site/update is only read")
        status, out = run(site)
        ok(status == 0 and "0 changed" in out and tree(site) == after, "a second run: nothing changes: " + out)
        make(site, new={n: x for n, x in NEW.items() if "XARA" not in n})
        ok(run(site, "--drop-apps")[0] == 0 and not (site / "card/IC-705/APPS/XARA.BIN").exists()
           and "XARA" not in (site / "card/SHA256SUMS.txt").read_text(), "--drop-apps: an app the update has not got goes")

        beta = site / "update" / "beta"
        swap = lambda p, x: lambda: (site / p).write_bytes(x)  # noqa: E731
        man = beta / "MANIFEST.TXT"
        lang = {"SHACKBOX/LANG/DE.TXT": b"x"}
        for what, kw, after_make, expect in [
                ("unsigned", {}, lambda: man.write_bytes(man.read_bytes().split(b"sig ")[0]), "not a signed manifest"),
                ("signed by another key", {"key": "other"}, None, "not signed by the release key"),
                ("a manifest changed after signing", {}, lambda: man.write_bytes(man.read_bytes().replace(b"seq 9", b"seq 8")),
                 "not signed by the release key"),
                ("a damaged update file", {}, swap("update/beta/IC-705/APP.BIN", b"IC705SDB" + b"nEw" * 99), "not the manifest's file"),
                ("a cut update file", {}, swap("update/beta/IC-705/DSPPROG.BIN", b"\xa5"), "not the manifest's file"),
                ("an update file missing", {}, lambda: (beta / "IC-705/APPS/ZED.BIN").unlink(), "in the manifest, not in"),
                ("a file the manifest does not list", {}, swap("update/beta/IC-705/APPS/ODD.BIN", app(b"odd")), "not in the manifest"),
                ("no FPGATEST.BIN in the update", {"new": {n: x for n, x in NEW.items() if "FPGA" not in n}}, None,
                 "FPGATEST.BIN: not in the update"),
                ("a file the installer does not know", {"new": dict(NEW, **lang)}, None, "does not put this file"),
                ("another radio", {"model": "IC-7300"}, None, "model IC-7300"),
                ("another channel", {"channel": "release"}, None, "channel release"),
                ("an older update", {"version": "9.9.9-rc.1", "card_version": "9.9.9-rc.2"}, None, "already 9.9.9-rc.2"),
                ("an app the update has not got", {"new": {n: x for n, x in NEW.items() if "XARA" not in n}}, None, "--drop-apps"),
                ("a damaged BOOT.BIN on the card", {}, swap("card/IC-705/BOOT.BIN", b"IC705SDB"), "card/IC-705/BOOT.BIN: missing, or not"),
                ("no hook on the card", {}, lambda: (site / "card/tools/hook/hook.bin").unlink(), "hook.bin: missing"),
                ("no BOOT.BIN in the card's sums", {"card": {n: x for n, x in CARD.items() if "BOOT" not in n}}, None,
                 "BOOT.BIN: not on the card"),
                ("the page's pin is another FPGA's", {"js_pin": sha(FPGA_OLD)}, None, "pinned in site/install/js/card.js"),
                ("another FPGA in the update", {"new": dict(NEW, **{"IC-705/FPGATEST.BIN": FPGA_OLD})}, None,
                 "pinned in tools/site_card.py"),
                ("another spare", {"card": dict(CARD, **{"IC-705/FPGA/VA3BPF.BIN": b"x"})}, None, "VA3BPF_SHA256"),
                ("a signed app that is no app", {"new": dict(NEW, **{"IC-705/APPS/ZED.BIN": bytes(900)})}, None, "no mkboot header"),
                ("a damaged app, signed", {"new": dict(NEW, **{"IC-705/APPS/ZED.BIN": app(b"zed")[:-1] + b"!"})}, None, "CRC"),
                ("an Icom package as APP.BIN", {"new": dict(NEW, **{"IC-705/APP.BIN": b"D\x00wU" + bytes(99)})}, None, "Icom update package"),
                ("another game", {"card": dict(CARD, **{"IC-705/BBS/ZORK1.Z3": b"x"})}, None, "BBS/ZORK1.Z3"),
                ("a hook too big", {"card": dict(CARD, **{"tools/hook/hook.bin": bytes(0xFF00 - 0x5000 + 1)})}, None, "hook's room")]:
            kw = dict(kw)
            m = {k: kw.pop(k) for k in ("version", "seq", "channel", "model", "key") if k in kw}
            make(site, version=kw.pop("card_version", "9.9.9-rc.1"), **kw)
            sign(beta, kw.get("new", NEW), **m)
            if after_make:
                after_make()
            before = tree(site)
            status, out = run(site)
            ok(status == 2 and expect in out and tree(site) == before, "%s: refused ('%s'), nothing written: %s" % (what, expect, out.strip()))
        try:
            with contextlib.redirect_stderr(io.StringIO()):
                U.main(["--channel", "test"])
            ok(False, "--channel test: refused")
        except SystemExit:
            ok(True, "")
    print("test_site_card_update: %d checks, %d failed" % (checks, failed))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
