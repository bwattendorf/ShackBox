#!/usr/bin/env python3
"""Host test of tools/shackbox_setup.py (shackbox-setup in the release).

    python3 tools/test_shackbox_setup.py

Made-up packages and card files only, in a temporary folder: no Icom file
is read or needed. The made-up package has Icom's container layout (header,
MD5 checksums, the autokey byte transform, LZSS) so the real decoder runs
on it, with made-up contents. Prints "test_shackbox_setup: N checks, M
failed" as tools/test_release.py does.
"""
import argparse
import contextlib
import hashlib
import importlib.util
import io
import os
import random
import shutil
import struct
import sys
import tempfile
from collections import namedtuple
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import shackbox_setup as S  # noqa: E402

REPO = HERE.parent
sys.path.insert(0, str(REPO / "decoder"))
import ic705_decode as D  # noqa: E402

checks = failed = 0


def ok(cond, what):
    global checks, failed
    checks += 1
    if not cond:
        failed += 1
        print("FAIL: " + what)


def write(path, data):
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)
    return path


# ------------------------------------------------------------------ a made-up package

MAIN = 0x20000          # a small main domain: the real one is 0x9C0000


def lzss_literal(data):
    """LZSS with every byte a literal: the decoder's format, no compression."""
    out = bytearray()
    for i in range(0, len(data), 8):
        chunk = data[i:i + 8]
        out.append(0xFF)
        out += chunk
    return bytes(out)


def fake_bootstrap(rng):
    boot = bytearray(rng.getrandbits(8) for _ in range(S.BOOT))
    boot[0x88:0x8C] = struct.pack("<I", 0x9BC)
    boot[0x4944:0x4948] = struct.pack("<I", 0xEBFFFF2A)
    boot[0x49BC:0x49C4] = b"\xff" * 8
    boot[S.HOOK_AT:] = b"\xff" * (S.BOOT - S.HOOK_AT)
    boot[0x4F00:0x4F10] = b"SX4075 V0.10-000"
    return boot


def fake_image(fpga):
    """A made-up 2 MiB DSP/FPGA flash image holding @fpga as the bitstream."""
    img = bytearray(b"\xff" * S.FLASH_IMAGE)
    img[0x40000:0x40008] = b"30601120"
    img[0x40008:0x40108] = bytes(range(256))
    img[0x180000:0x180008] = b"30001010"
    img[0x180008:0x180008 + len(fpga)] = fpga
    return bytes(img)


def seal(header, body, iv, dsp_stream, wlan, dsp_target, aux=(b"", b"")):
    """Icom's container around a made-up main @body, @aux = (aux1, aux2) parts
    (none: the zeroed placeholder, as 705J140.dat), DSP stream and WLAN bytes."""
    main_stored, _ = D.feedback_encode(bytes(body), 0x64, iv)
    div = 0x37
    dsp_stored, _ = D.feedback_encode(dsp_stream, 0x64, div)
    h = bytearray(header)
    struct.pack_into("<I", h, 0x38, len(main_stored))
    struct.pack_into("<IIII", h, 0x44, len(aux[0]), len(aux[0]), len(aux[1]), len(aux[1]))
    struct.pack_into("<II", h, 0x54, len(dsp_stored), dsp_target)
    struct.pack_into("<II", h, 0x5C, len(wlan), len(wlan))
    group = aux[0] + aux[1]
    out = bytearray(h) + main_stored + hashlib.md5(main_stored).digest()
    out += group + (hashlib.md5(group).digest() if group else bytes(16))
    out += dsp_stored + hashlib.md5(dsp_stored).digest() + wlan + hashlib.md5(wlan).digest() + b"@u"
    return bytes(out)


Fake = namedtuple("Fake", "data body iv dsp_stream wlan header dsp_target aux")


def fake_package(region="E", seed=1, fpga=b"\x5a\x3c" * 900, main=MAIN, aux=True):
    rng = random.Random(seed)
    header = bytearray(0x64)
    header[:4] = S.PACKAGE_MAGIC
    header[4:16] = b"4.52-%s001.00" % region.encode()
    body = fake_bootstrap(rng) + bytearray(rng.getrandbits(8) for _ in range(main - S.BOOT))
    iv = 0x42
    dsp_stream = lzss_literal(fake_image(fpga))
    wlan = bytes(rng.getrandbits(8) for _ in range(4096))
    parts = (bytes(rng.getrandbits(8) for _ in range(300)), bytes(rng.getrandbits(8) for _ in range(200))) \
        if aux else (b"", b"")
    data = seal(header, body, iv, dsp_stream, wlan, S.FLASH_IMAGE, parts)
    return Fake(data, body, iv, dsp_stream, wlan, header, S.FLASH_IMAGE, parts)


def apply_hook(fake, hook, stray=None, body_change=None, header_change=False):
    """What make_dat.py does, on a made-up package; with faults on request."""
    body = bytearray(fake.body)
    body[0x88:0x8C] = struct.pack("<I", 0x9C4)
    body[0x49BC:0x49C4] = struct.pack("<II", 0xE51FF004, 0x18005000)
    body[0x4944:0x4948] = struct.pack("<I", 0xEB00001C)
    body[S.HOOK_AT:S.HOOK_AT + len(hook)] = hook
    if stray is not None:
        body[stray] ^= 1
    if body_change is not None:
        body[body_change] ^= 1
    header = bytearray(fake.header)
    if header_change:
        header[0x30] ^= 1
    return seal(header, body, fake.iv, fake.dsp_stream, fake.wlan, fake.dsp_target, fake.aux)


# ------------------------------------------------------------------ the run, with made-up parts

# a made-up Open705 bitstream, pinned for the tests as S.FPGATEST_SHA256 pins fixed4's
FAKE_FPGATEST = b"made-up Open705 bitstream " + bytes(200)
# a made-up spare, pinned for the tests as S.VA3BPF_SHA256 pins VA3BPF's original
FAKE_VA3BPF = b"made-up VA3BPF bitstream " + bytes(200)


def layout(root, hook=b"\xe1\xa0\x00\x00" * 40):
    """A release folder: made-up card files, SHA256SUMS.txt, the real decoder, a made-up hook.bin."""
    files = {
        "BOOT.BIN": b"IC705SDB" + bytes(300),
        "APP.BIN": b"IC705SDB" + b"app" * 200,
        "DSPPROG.BIN": b"\xa5" + bytes(200),
        "WORLD.MAP": b"SBWMAP1\n" + bytes(64),
        "FPGATEST.BIN": FAKE_FPGATEST,
    }
    rel = root / "release"
    for n, d in files.items():
        write(rel / "IC-705" / n, d)
    write(rel / "SHA256SUMS.txt", "".join("%s  IC-705/%s\n" % (hashlib.sha256(d).hexdigest(), n)
                                          for n, d in files.items()).encode())
    write(rel / "tools/hook/hook.bin", hook)
    write(rel / "tools/hook/hook_diag.bin", hook + b"\x00\x00\xa0\xe1")
    tools = dict(decoder=REPO / "decoder", make_dat=REPO / "hook" / "make_dat.py",
                 hook_dir=rel / "tools/hook", dsp_split=HERE / "dsp_split.py",
                 card=rel / "IC-705", sums=rel / "SHA256SUMS.txt", top=rel)
    return tools, files


def fat32(folder):
    return "FAT32", folder


class Usage:
    def __init__(self, total=16 * 10 ** 9, free=15 * 10 ** 9):
        self.total, self.free = total, free

    def __call__(self, path):
        return self


def args(**kw):
    a = dict(package=None, card=None, dry_run=False, yes=False, splash=None, diag=False,
             japanese_untested=False, no_stock_copy=False, any_folder=False, gui=False)
    a.update(kw)
    return argparse.Namespace(**a)


class QuietUi(S.Ui):
    def __init__(self, answer=False):
        super().__init__(False)
        self.answer, self.asked = answer, []

    def log(self, text=""):
        self.lines.append(text)

    def confirm(self, question):
        self.asked.append(question)
        return self.answer


def everything(root):
    return sorted(str(p.relative_to(root)) for p in Path(root).rglob("*"))


def main():
    with tempfile.TemporaryDirectory() as d:
        root = Path(d)
        fpga = b"\x5a\x3c" * 900
        fake = fake_package(fpga=fpga)
        pkg = write(root / "pkgs/705E140.dat", fake.data)
        saved_pin = S.FPGATEST_SHA256
        ok(saved_pin == "900e892532ba74b9a223672c534ee7c32782f4cba76d257f147eac1f37d26659",
           "the FPGATEST.BIN pin is ShackBox's fixed4 build of VA3BPF's design")
        saved_spare = getattr(S, "VA3BPF_SHA256", None)
        ok(saved_spare == "64aeef0a5acb592c26932a5cd38c5859d08ac113ad4afdc9a50e7f5200005f65"
           and getattr(S, "VA3BPF_SPARE", None) == "FPGA/VA3BPF.BIN",
           "the spare's pin is VA3BPF's Open705 v0.3.0 FPGATEST.BIN, as \\IC-705\\FPGA\\VA3BPF.BIN")
        S.FPGATEST_SHA256 = hashlib.sha256(FAKE_FPGATEST).hexdigest()
        S.VA3BPF_SHA256 = hashlib.sha256(FAKE_VA3BPF).hexdigest()
        tools, files = layout(root)
        hook = (tools["hook_dir"] / "hook.bin").read_bytes()
        known = {hashlib.sha256(fake.data).hexdigest(): dict(
            name="705E140.dat", region="E", version="1.40", size=len(fake.data),
            fpga_sha256=hashlib.sha256(fpga).hexdigest(), fpga_size=len(fpga))}
        stock = hashlib.md5(bytes(fake.body[:S.BOOT])).hexdigest()

        def runner(package, hook_path, out, tools_):
            write(out, apply_hook(fake, Path(hook_path).read_bytes()))
            return "%s: hook %d bytes" % (out, Path(hook_path).stat().st_size)

        saved_md5 = S.STOCK_BOOTSTRAP_MD5
        S.STOCK_BOOTSTRAP_MD5 = stock

        def go(a, ui=None, detect=fat32, usage=Usage(), known_=known, runner_=runner):
            ui = ui or QuietUi()
            try:
                status = S.run(a, ui, tools=tools, known=known_, runner=runner_, detect=detect, usage=usage)
                return status, "\n".join(ui.lines), ui
            except S.SetupError as e:
                return 2, str(e), ui

        # ---- the package
        ok(S.package_region("x.dat", b"D\x00wU4.52-E001.00") == "E", "region E from the header")
        ok(S.package_region("x.dat", b"D\x00wU4.52-J001.00") == "J", "region J from the header")
        ok(S.package_region("705J140.dat", b"D\x00wU????????????") == "J", "region J from the name")
        data, info = S.check_package(pkg, tools, known=known)
        ok(info["tested"] and info["name"] == "705E140.dat", "a known package passes: %s" % info)
        for what, blob, expect in [
                ("too small", b"D\x00wU" + bytes(1000), "bytes; Icom's IC-705 package is about 12 MB"),
                ("not a package", b"PK\x03\x04" + bytes(2 * 1024 * 1024), "not an Icom IC-705 update package"),
                ("damaged", fake.data[:5000] + bytes([fake.data[5000] ^ 1]) + fake.data[5001:], "damaged"),
                ("unknown version", fake.data, "not a package version ShackBox setup knows"),
                ("unknown version: advice for both regions", fake.data, "705E140.dat (1.40, export radios)"),
                ("unknown version: 1.41 and J 1.40 as untested", fake.data,
                 "705E141.dat (1.41, export radios) and 705J140.dat (1.40, Japanese radios) are accepted as "
                 "UNTESTED packages with --untested")]:
            p = write(root / "bad" / (what.replace(" ", "_") + ".dat"), blob)
            try:
                S.check_package(p, tools, known={} if what.startswith("unknown version") else known)
                ok(False, "%s: refused" % what)
            except S.SetupError as e:
                ok(expect in str(e), "%s: refused with '%s': %s" % (what, expect, e))
        try:
            S.check_package(root / "nothing.dat", tools, known=known)
            ok(False, "a missing package: refused")
        except S.SetupError as e:
            ok("no such file" in str(e), "a missing package: %s" % e)

        # the real lists: 705E140.dat tested; 705J140.dat 1.40 untested, the one package without aux parts
        J140 = "2522f62211ad5fdb313e793f94bb0574a22327660bdbde47ba9124f424114e45"
        ok([v["name"] for v in S.KNOWN_PACKAGES.values()] == ["705E140.dat"], "tested: 705E140.dat only")
        ok(J140 in S.UNTESTED_PACKAGES and S.UNTESTED_PACKAGES[J140]["name"] == "705J140.dat"
           and S.UNTESTED_PACKAGES[J140]["region"] == "J", "untested: 705J140.dat 1.40, by SHA-256")
        ok(S.AUX_OMITTED_PACKAGES == {J140}, "without aux parts: 705J140.dat 1.40 only")
        spec = importlib.util.spec_from_file_location("make_dat", REPO / "hook" / "make_dat.py")
        make_dat = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(make_dat)
        ok(set(make_dat.AUX_OMITTED_PACKAGES) == S.AUX_OMITTED_PACKAGES, "the same list as make_dat.py's")
        ok(make_dat.STOCK_BOOTSTRAP_MD5 == saved_md5, "the same stock bootstrap MD5 as make_dat.py's")

        # Japanese (made up, laid out as 705J140.dat: no aux parts): only with
        # --japanese-untested, only by its SHA-256, and said to be untested
        jfake = fake_package(region="J", seed=2, fpga=fpga, aux=False)
        jpkg = write(root / "pkgs/705J140.dat", jfake.data)
        jsha = hashlib.sha256(jfake.data).hexdigest()
        untested = {jsha: dict(name="705J140.dat", region="J", version="1.40", size=len(jfake.data),
                               fpga_sha256=hashlib.sha256(fpga).hexdigest(), fpga_size=len(fpga))}
        saved_main = S.MAIN_SIZE
        S.MAIN_SIZE = MAIN
        S.STOCK_BOOTSTRAP_MD5 = hashlib.md5(bytes(jfake.body[:S.BOOT])).hexdigest()
        try:
            S.check_package(jpkg, tools, known=known, untested=untested)
            ok(False, "J without --japanese-untested: refused")
        except S.SetupError as e:
            ok("--japanese-untested" in str(e) and "NEVER" in str(e), "J refused, names the flag: %s" % e)
        _, jinfo = S.check_package(jpkg, tools, japanese_untested=True, known=known, untested=untested)
        ok(jinfo["region"] == "J" and jinfo["tested"] is False and jinfo["version"] == "1.40",
           "J with the flag: accepted as untested")
        jf, _ = S.make_fpga(jfake.data, jinfo, tools)
        ok(jf == fpga, "J: FPGA.BIN made, its SHA-256 checked")
        try:
            S.make_fpga(jfake.data, dict(jinfo, fpga_sha256="0" * 64), tools)
            ok(False, "J: FPGA.BIN with an unexpected hash: refused")
        except S.SetupError as e:
            ok("not the expected one" in str(e), "J: FPGA.BIN with an unexpected hash: %s" % e)
        try:
            S.check_package(jpkg, tools, japanese_untested=True, known=known, untested={})
            ok(False, "a J package not on the list: refused even with the flag")
        except S.SetupError as e:
            ok("not a package version" in str(e), "a J package not on the list: refused even with the flag: %s" % e)
        try:
            S.check_package(jpkg, tools, japanese_untested=True, known=known)
            ok(False, "a J package not on the real list: refused even with the flag")
        except S.SetupError as e:
            ok("not a package version" in str(e) and "705J140.dat (SHA-256 2522f62211ad5fdb..., untested)" in str(e),
               "a J package not on the real list: refused even with the flag, the list named: %s" % e)
        try:
            S.check_package(jpkg, tools, japanese_untested=True, known=known,
                            untested={jsha: dict(untested[jsha], region="E")})
            ok(False, "a J package listed as another region: refused")
        except S.SetupError as e:
            ok("not a package version" in str(e), "a J package listed as another region: refused")

        # the hook package's container checks: no aux parts only for a package on the list
        jhook = apply_hook(jfake, hook)
        ok(S.check_hook_package(jfake.data, jhook, hook, tools, aux_omitted={jsha}) == [],
           "J: a good hook package, no aux parts, its SHA-256 on the list: passes")
        why = S.check_hook_package(jfake.data, jhook, hook, tools)
        ok(any("container checks" in w and "omitted_zero_placeholder" in w for w in why),
           "J: no aux parts, its SHA-256 not on the real list: caught: %s" % why)
        why = S.check_hook_package(jfake.data, jhook, hook, tools, aux_omitted={J140, hashlib.sha256(fake.data).hexdigest()})
        ok(any("container checks" in w for w in why), "J: no aux parts, other packages on the list: caught: %s" % why)
        S.STOCK_BOOTSTRAP_MD5 = stock
        efake_noaux = fake_package(seed=1, fpga=fpga, aux=False)
        why = S.check_hook_package(efake_noaux.data, apply_hook(efake_noaux, hook), hook, tools)
        ok(any("container checks" in w for w in why), "an E package without aux parts: caught: %s" % why)
        ok(S.check_hook_package(fake.data, apply_hook(fake, hook), hook, tools, aux_omitted=set()) == [],
           "E with aux parts: every check True, passes with an empty list")

        # a whole J run, as --japanese-untested runs it
        def jrunner(package, hook_path, out, tools_):
            write(out, apply_hook(jfake, Path(hook_path).read_bytes()))
            return "%s: hook %d bytes" % (out, Path(hook_path).stat().st_size)
        saved_lists = S.UNTESTED_PACKAGES, S.AUX_OMITTED_PACKAGES
        S.UNTESTED_PACKAGES, S.AUX_OMITTED_PACKAGES = untested, {jsha}
        S.STOCK_BOOTSTRAP_MD5 = hashlib.md5(bytes(jfake.body[:S.BOOT])).hexdigest()
        jcard = root / "jcard"
        jcard.mkdir()
        status, out, _ = go(args(package=str(jpkg), card=str(jcard)), runner_=jrunner)
        ok(status == 2 and "--japanese-untested" in out and not any(jcard.iterdir()),
           "a J run without the flag: refused, nothing written")
        status, out, _ = go(args(package=str(jpkg), card=str(jcard), japanese_untested=True), runner_=jrunner)
        jic = jcard / "IC-705"
        ok(status == 0 and (jic / "705J140.dat").read_bytes() == jfake.data
           and not (jic / "FPGA.BIN").exists() and (jic / "FPGATEST.BIN").read_bytes() == FAKE_FPGATEST
           and S.check_hook_package(jfake.data, (jic / "705SDB40.dat").read_bytes(), hook, tools) == [],
           "a J run with the flag: done, 705J140.dat and 705SDB40.dat on the card (%s) %s" % (status, out[-300:]))
        ok("NOT TESTED" in out and "never been tried" in out and "SHA-256 as pinned" in out,
           "a J run: said to be untested, FPGATEST.BIN hash checked")
        S.AUX_OMITTED_PACKAGES = set()
        jcard2 = root / "jcard2"
        jcard2.mkdir()
        status, out, _ = go(args(package=str(jpkg), card=str(jcard2), japanese_untested=True), runner_=jrunner)
        ok(status == 2 and "container checks" in out and not any(jcard2.iterdir()),
           "a J run, the package not on the no-aux list: refused at the hook check, nothing written")
        S.UNTESTED_PACKAGES, S.AUX_OMITTED_PACKAGES = saved_lists
        S.STOCK_BOOTSTRAP_MD5 = stock

        S.MAIN_SIZE = saved_main
        S.STOCK_BOOTSTRAP_MD5 = stock
        try:
            S.check_package(jpkg, tools, japanese_untested=True, known=known, untested=untested)
            ok(False, "J of another layout: refused even with the flag")
        except S.SetupError as e:
            ok("not a package version" in str(e), "J of another layout: %s" % e)

        # Export 1.41 (made up, laid out as 705E141.dat: aux parts as 1.40's): an
        # untested package like 705J140.dat, only with --untested (or its old
        # name --japanese-untested), only by its SHA-256, said to be untested
        E141 = "707d40103806f15d757767c0859315200a58322b6f0e32a3e7c87d8467db74c6"
        ok(E141 in S.UNTESTED_PACKAGES and S.UNTESTED_PACKAGES[E141]["name"] == "705E141.dat"
           and S.UNTESTED_PACKAGES[E141]["region"] == "E" and S.UNTESTED_PACKAGES[E141]["version"] == "1.41"
           and S.UNTESTED_PACKAGES[E141]["size"] == 12279020
           and S.UNTESTED_PACKAGES[E141]["fpga_sha256"] == S.KNOWN_PACKAGES[
               "132383f8388641d02d0fadaccf9878d01a1960fa77a028328f0eb33dcfbc147b"]["fpga_sha256"],
           "the real untested list: 705E141.dat 1.41, by SHA-256, the same FPGA.BIN as 1.40")
        ok(sorted(S.UNTESTED_PACKAGES) == sorted([J140, E141]), "untested: 705J140.dat 1.40 and 705E141.dat 1.41 only")
        ok(E141 not in S.AUX_OMITTED_PACKAGES and E141 not in S.KNOWN_PACKAGES, "705E141.dat: has aux parts, not tested")
        efake = fake_package(region="E", seed=3, fpga=fpga)
        epkg = write(root / "pkgs/705E141.dat", efake.data)
        esha = hashlib.sha256(efake.data).hexdigest()
        euntested = {esha: dict(name="705E141.dat", region="E", version="1.41", size=len(efake.data),
                                fpga_sha256=hashlib.sha256(fpga).hexdigest(), fpga_size=len(fpga))}
        S.MAIN_SIZE = MAIN
        S.STOCK_BOOTSTRAP_MD5 = hashlib.md5(bytes(efake.body[:S.BOOT])).hexdigest()
        try:
            S.check_package(epkg, tools, known=known, untested=euntested)
            ok(False, "E 1.41 without --untested: refused")
        except S.SetupError as e:
            ok("--untested" in str(e) and "705E141.dat" in str(e) and "1.41" in str(e)
               and "checked on a computer, not yet installed on a radio with ShackBox" in str(e),
               "E 1.41 refused, names the package and the flag, says why: %s" % e)
        _, einfo = S.check_package(epkg, tools, untested_ok=True, known=known, untested=euntested)
        ok(einfo["name"] == "705E141.dat" and einfo["version"] == "1.41" and einfo["region"] == "E"
           and einfo["tested"] is False, "E 1.41 with --untested: accepted as untested: %s" % einfo)
        _, einfo2 = S.check_package(epkg, tools, japanese_untested=True, known=known, untested=euntested)
        ok(einfo2 == einfo, "E 1.41 with the old name --japanese-untested: the same")
        other = fake_package(region="E", seed=4, fpga=fpga)
        opkg = write(root / "pkgs/other/705E141.dat", other.data)
        for what, kw in [("--untested", dict(untested_ok=True)), ("--japanese-untested", dict(japanese_untested=True))]:
            try:
                S.check_package(opkg, tools, known=known, untested=euntested, **kw)
                ok(False, "an unknown E package with %s: refused" % what)
            except S.SetupError as e:
                ok("not a package version ShackBox setup knows" in str(e),
                   "an unknown E package, even named 705E141.dat, with %s: refused: %s" % (what, e))
        try:
            S.check_package(epkg, tools, untested_ok=True, known=known)
            ok(False, "a made-up E 1.41 not on the real list: refused even with the flag")
        except S.SetupError as e:
            ok("not a package version" in str(e) and "705E141.dat (SHA-256 707d40103806f15d..., untested)" in str(e),
               "a made-up E 1.41 not on the real list: refused, the list named: %s" % e)
        try:
            S.check_package(epkg, tools, untested_ok=True, known=known,
                            untested={esha: dict(euntested[esha], region="J")})
            ok(False, "an E package listed as another region: refused")
        except S.SetupError as e:
            ok("not a package version" in str(e), "an E package listed as another region: refused")

        # a whole E 1.41 run, as --untested runs it
        def erunner(package, hook_path, out, tools_):
            write(out, apply_hook(efake, Path(hook_path).read_bytes()))
            return "%s: hook %d bytes" % (out, Path(hook_path).stat().st_size)
        saved_lists = S.UNTESTED_PACKAGES, S.AUX_OMITTED_PACKAGES
        S.UNTESTED_PACKAGES = euntested
        ecard = root / "ecard"
        ecard.mkdir()
        status, out, _ = go(args(package=str(epkg), card=str(ecard)), runner_=erunner)
        ok(status == 2 and "--untested" in out and not any(ecard.iterdir()),
           "an E 1.41 run without the flag: refused, nothing written")
        status, out, _ = go(args(package=str(epkg), card=str(ecard), untested=True), runner_=erunner)
        eic = ecard / "IC-705"
        ok(status == 0 and (eic / "705E141.dat").read_bytes() == efake.data
           and not (eic / "FPGA.BIN").exists() and (eic / "FPGATEST.BIN").read_bytes() == FAKE_FPGATEST
           and S.check_hook_package(efake.data, (eic / "705SDB40.dat").read_bytes(), hook, tools) == [],
           "an E 1.41 run with the flag: done, 705E141.dat and 705SDB40.dat on the card (%s) %s" % (status, out[-300:]))
        ok("705E141.dat, version 1.41 (E): NOT TESTED" in out
           and "checked on a computer, not yet installed on a radio with ShackBox" in out
           and "SHA-256 as pinned" in out and "REMEMBER: 705E141.dat" in out,
           "an E 1.41 run: said to be untested, FPGATEST.BIN hash checked: %s" % out)
        S.UNTESTED_PACKAGES, S.AUX_OMITTED_PACKAGES = saved_lists
        S.MAIN_SIZE = saved_main
        S.STOCK_BOOTSTRAP_MD5 = stock
        for argv in (["--untested"], ["--japanese-untested"]):
            ok(S.parse_args(argv).untested is True, "%s: sets untested" % argv[0])
        ok(S.parse_args([]).untested is False, "no flag: untested is off")

        # ---- FPGA.BIN
        f, tag = S.make_fpga(fake.data, info, tools)
        ok(f == fpga and tag == "30001010", "FPGA.BIN cut from the made-up package (%d bytes, %s)" % (len(f), tag))
        try:
            S.make_fpga(fake.data, dict(info, fpga_sha256="0" * 64), tools)
            ok(False, "FPGA.BIN with an unexpected hash: refused")
        except S.SetupError as e:
            ok("not the expected one" in str(e), "FPGA.BIN with an unexpected hash: %s" % e)

        # ---- the hook package's check
        good = apply_hook(fake, hook)
        ok(S.check_hook_package(fake.data, good, hook, tools) == [], "a good hook package passes: %s"
           % S.check_hook_package(fake.data, good, hook, tools))
        for what, new, h, expect in [
                ("a stray bootstrap byte", apply_hook(fake, hook, stray=0x1234), hook, "outside the hook's places"),
                ("the firmware changed", apply_hook(fake, hook, body_change=0x18000), hook, "after the bootstrap"),
                ("the header changed", apply_hook(fake, hook, header_change=True), hook, "outside the bootstrap's domain"),
                ("another hook", good, hook[:-4] + b"\x00\x00\x00\x00", "not this release's hook.bin"),
                ("a different size", good + b"\x00", hook, "size differs"),
                ("a broken checksum", good[:0x200] + bytes([good[0x200] ^ 1]) + good[0x201:], hook, "checksums")]:
            why = S.check_hook_package(fake.data, new, h, tools)
            ok(any(expect in w for w in why), "%s: caught ('%s'): %s" % (what, expect, why))
        ok(any("not the stock one" in w for w in S.check_hook_package(fake.data, good, hook, tools,
                                                                       stock_md5="0" * 32)),
           "a package without the stock bootstrap: caught")

        def bad_runner(package, hook_path, out, tools_):
            write(out, apply_hook(fake, Path(hook_path).read_bytes(), stray=0x100))
            return "x"
        try:
            S.make_hook_package(pkg, fake.data, tools, runner=bad_runner)
            ok(False, "a bad hook package from make_dat: refused")
        except S.SetupError as e:
            ok("failed its check" in str(e), "a bad hook package from make_dat: %s" % e)

        # ---- the card
        card = root / "card"
        card.mkdir()
        ok(S.check_card(card, detect=fat32, usage=Usage()) == [], "FAT32, 16 GB: no warnings")
        w = S.check_card(card, detect=fat32, usage=Usage(total=64 * 10 ** 9))
        ok(any("32 GB" in x for x in w), "64 GB card: warned: %s" % w)
        w = S.check_card(card, detect=lambda f: ("vfat", f), usage=Usage())
        ok(any("FAT32 or FAT16 cannot be told apart" in x for x in w), "vfat: warned")
        for fs, expect in [("exFAT", "Format the card FAT32"), ("NTFS", "Format the card FAT32"),
                           ("ext4", "Format the card FAT32"), (None, "cannot tell the file system")]:
            try:
                S.check_card(card, detect=lambda f, fs=fs: (fs, f), usage=Usage())
                ok(False, "%s: refused" % fs)
            except S.SetupError as e:
                ok(expect in str(e), "%s: refused: %s" % (fs, e))
        try:
            S.check_card(card, detect=lambda f: ("FAT32", os.path.abspath(os.sep)), usage=Usage())
            ok(False, "the system disk: refused")
        except S.SetupError as e:
            ok("system disk" in str(e), "the system disk: refused: %s" % e)
        try:
            S.check_card(root / "nope", detect=fat32, usage=Usage())
            ok(False, "a missing card folder: refused")
        except S.SetupError as e:
            ok("no such folder" in str(e), "a missing card folder: %s" % e)
        ok(S.check_card(card, any_folder=True, detect=lambda f: ("ext4", "/"), usage=Usage()) != [],
           "--any-folder: passes, with a warning")
        for rel in ("../outside.txt", "IC-705/../../outside.txt"):
            try:
                S.inside(card, rel)
                ok(False, "%s: refused" % rel)
            except S.SetupError:
                ok(True, "")
        ok(S.inside(card, "IC-705/APP.BIN") == Path(os.path.realpath(str(card))) / "IC-705" / "APP.BIN",
           "a path inside the card: allowed")

        # ---- a whole run
        before = everything(root)
        status, out, _ = go(args(package=str(pkg), card=str(card), dry_run=True))
        ok(status == 0 and "nothing written" in out, "dry run: passes (%s) %s" % (status, out[-300:]))
        ok(everything(root) == before, "dry run: nothing written anywhere")

        siblings = sorted(os.listdir(root))
        status, out, _ = go(args(package=str(pkg), card=str(card)))
        ok(status == 0, "a run: done (%s): %s" % (status, out[-500:]))
        ok(sorted(os.listdir(root)) == siblings, "a run: nothing written next to the card folder")
        ic = card / "IC-705"
        want = {"BOOT.BIN", "APP.BIN", "DSPPROG.BIN", "WORLD.MAP", "FPGATEST.BIN", "SHA256SUMS.txt",
                "705SDB40.dat", "705E140.dat", "APPS", "SAT"}
        got = {p.relative_to(ic).as_posix() for p in ic.rglob("*")}
        ok(got == want, "the card's files: %s" % sorted(got ^ want))
        ok(sorted(p.name for p in ic.glob("*.dat")) == ["705E140.dat", "705SDB40.dat"]
           and not [p for p in ic.rglob("*.dat") if p.parent != ic],
           "both packages right in \\IC-705\\, none in a folder (stock's Firmware Update lists only "
           "\\IC-705\\*.dat: found on the radio 2026-12-23)")
        ok(sorted(os.listdir(card)) == ["IC-705", "SHACKBOX"], "only \\IC-705\\ and \\SHACKBOX\\ at the card's top")
        shack = {p.relative_to(card).as_posix() for p in (card / "SHACKBOX").rglob("*")} | {"SHACKBOX"}
        ok(shack == {f for f in S.CARD_FOLDERS if f.startswith("SHACKBOX")}
           and all((card / f).is_dir() and not any((card / f).iterdir()) for f in S.CARD_FOLDERS
                   if f not in ("SHACKBOX", "SHACKBOX/LOGS", "SHACKBOX/CONFIG")),
           "every folder the radio uses made, empty, nothing else in \\SHACKBOX: %s" % sorted(shack))
        ok("made %d folder(s)" % len(S.CARD_FOLDERS) in out, "the folders made are said")
        listed = [ln.strip() for ln in (HERE / "card_folders.txt").read_text().splitlines()
                  if ln.strip() and not ln.startswith("#")]
        ok(list(S.CARD_FOLDERS) == listed,
           "CARD_FOLDERS is tools/card_folders.txt's list (the radio's: test_sd_layout.c): %s"
           % sorted(set(S.CARD_FOLDERS) ^ set(listed)))
        ok(not (ic / "FPGA.BIN").exists() and "Making FPGA.BIN" not in out,
           "no FPGA.BIN made or written (stock's FPGA is in the radio's flash)")
        ok((ic / "FPGATEST.BIN").read_bytes() == FAKE_FPGATEST, "FPGATEST.BIN, the release's, on the card")
        ok("SET > Function > FPGA: Stock" in out and "TX on Test FPGA" in out,
           "next steps: transmit on Open705's FPGA refused, Stock one choice away")
        ok((ic / "705E140.dat").read_bytes() == fake.data, "the stock package on the card, to go back")
        ok(S.check_hook_package(fake.data, (ic / "705SDB40.dat").read_bytes(), hook, tools) == [],
           "705SDB40.dat on the card passes the check")
        for n, blob in files.items():
            ok((ic / n).read_bytes() == blob, "%s on the card" % n)
        sums = S.read_sums(ic / "SHA256SUMS.txt")
        ok(len(sums) == 7 and all(hashlib.sha256((ic / n).read_bytes()).hexdigest() == h for n, h in sums.items()),
           "SHA256SUMS.txt lists every file, and each matches: %s" % sorted(sums))
        ok(not list(card.rglob("*.part")), "no .part files left")
        ok("SET > SD Card > Firmware Update" in out and "HOLDING POWER" in out, "next steps printed")

        # again: everything the same, nothing to ask
        write(ic / "SETTINGS.BIN", b"mine")
        ui = QuietUi()
        status, out, ui = go(args(package=str(pkg), card=str(card)), ui=ui)
        ok(status == 0 and not ui.asked, "a second run: nothing to replace, nothing asked")
        ok("folder(s)" not in out, "a second run: no folder made")
        # a different file on the card: asked; no -> nothing written
        write(ic / "BOOT.BIN", b"IC705SDB old")
        status, out, ui = go(args(package=str(pkg), card=str(card)), ui=QuietUi(answer=False))
        ok(status == 2 and ui.asked and "BOOT.BIN" in ui.asked[0], "a file to replace: asked first")
        ok((ic / "BOOT.BIN").read_bytes() == b"IC705SDB old", "answered no: BOOT.BIN left as it was")
        status, out, ui = go(args(package=str(pkg), card=str(card)), ui=QuietUi(answer=True))
        ok(status == 0 and (ic / "BOOT.BIN").read_bytes() == files["BOOT.BIN"], "answered yes: replaced")
        write(ic / "BOOT.BIN", b"IC705SDB old")
        status, out, ui = go(args(package=str(pkg), card=str(card), yes=True))
        ok(status == 0 and not ui.asked and (ic / "BOOT.BIN").read_bytes() == files["BOOT.BIN"],
           "--yes: replaced without asking")
        ok((ic / "SETTINGS.BIN").read_bytes() == b"mine", "other files on the card are left alone")

        # the user's private files on the card are left exactly as they are, through every kind of run
        private = {"IC-705/EEPR705.BIN": b"cal" * 50, "IC-705/EEPR706.BIN": b"cal2" * 40,
                   "IC-705/EEPROM.TXT": b"crc", "IC-705/EECHECK.TXT": b"261216",
                   "IC-705/A261216.BIN": b"old", "IC-705/B261216.BIN": b"old2",
                   "IC-705/SETTINGS.BIN": b"set", "IC-705/SETTINGS.BAK": b"setb", "IC-705/WIFI.TXT": b"SSID=x",
                   "IC-705/RADIO.LOG": b"log", "IC-705/LOG.TXT": b"0.001 I boot\n", "IC-705/LOG2.TXT": b"old\n", "IC-705/DMM/0001.CSV": b"1,2", "IC-705/N0CALL.ADI": b"<eor>",
                   "IC-705/REC/0001.WAV": b"RIFF", "IC-705/NAVTEX/OA01.TXT": b"ZCZC OA01", "IC-705/POTA/SPOTQ.TXT": b"POTA XX-0001",
                   "IC-705/FOX/FOX0001.CSV": b"time,lat,lon",
                   "IC-705/TRACK/TRK0001.GPX": b"<gpx>",
                   "IC-705/CHIRP.CSV": b"Location,Name,Frequency\r\n",
                   "IC-705/SCANNER.CSV": b"155.1,FM,A,FIRE\r\n", "IC-705/REPEATER.CSV": b"Frequency,Lat,Lon\n",
                   "IC-705/SCANLOG.CSV": b"utc\r\n",
                   "IC-705/SAT/TLE.TXT": b"ISS", "IC-705/SAT/SATS.TXT": b"25544",
                   "SHACKBOX/RECORD/REC00001.WAV": b"RIFF", "SHACKBOX/SSTV/SSTV0001.BMP": b"BM",
                   "SHACKBOX/BBS/MSG00001.TXT": b"# mail", "SHACKBOX/PICTURE/RAW00001.BIN": b"raw",
                   "SHACKBOX/NAVTEX/OA01.TXT": b"ZCZC OA01",
                   "IC-705/ACARS/ACARS.TXT": b"N0SBX1", "SHACKBOX/ACARS/ACARS.TXT": b"N0SBX1",
                   "SHACKBOX/ACARS/ACARS1.TXT": b"N0SBX2",
                   "SHACKBOX/CONFIG/MEMORY.CSV": b"CH,FREQUENCY", "SHACKBOX/CONFIG/CALLLOG.BIN": b"IC705LOG",
                   "SHACKBOX/CONFIG/HOME.CSV": b"#pin", "SHACKBOX/CONFIG/MOVING.TMP": b"CH",
                   "IC-705/MEMORY.OLD": b"CH,FREQUENCY", "IC-705/MEMORY.705": b"Group,CH", "IC-705/CALLLOG.OLD": b"IC705LOG",
                   "SHACKBOX/LOGS/SCANLOG.CSV": b"utc\r\n", "SHACKBOX/LOGS/DMM/20261216.CSV": b"1,2",
                   "SHACKBOX/LOGS/POTA/H261216.ADI": b"<eor>", "SHACKBOX/LOGS/FOX/FOX0001.CSV": b"time",
                   "SHACKBOX/LOGS/TRACK/TRK0001.CSV": b"time"}
        for rel, blob in private.items():
            write(card / rel, blob)
        stamps = {rel: os.stat(str(card / rel)).st_mtime_ns for rel in private}
        for a_ in (args(package=str(pkg), card=str(card), dry_run=True), args(package=str(pkg), card=str(card), yes=True),
                   args(package=str(pkg), card=str(card), yes=True, diag=True, splash=str(write(root / "s.bmp", b"BM1")))):
            status, out, _ = go(a_)
            ok(status == 0, "a run with private files on the card: done (%s) %s" % (status, out[-200:]))
            ok(all((card / rel).read_bytes() == blob for rel, blob in private.items()),
               "private files: contents untouched")
            ok(all(os.stat(str(card / rel)).st_mtime_ns == stamps[rel] for rel in private),
               "private files: not rewritten")
        for rel in private:
            ok(S.is_private(rel), "%s: known as private" % rel)
        for rel in ("IC-705/APP.BIN", "IC-705/FPGA.BIN", "IC-705/705SDB40.dat", "IC-705/SHA256SUMS.txt"):
            ok(not S.is_private(rel), "%s: not private" % rel)
        try:
            S.plan(card, [("IC-705/WIFI.TXT", b"x")])
            ok(False, "a plan to write WIFI.TXT: refused")
        except S.SetupError as e:
            ok("private" in str(e), "a plan to write WIFI.TXT: refused: %s" % e)
        ok((card / "IC-705/WIFI.TXT").read_bytes() == b"SSID=x", "WIFI.TXT still the user's")

        # the card given as its IC-705 folder; --diag; --no-stock-copy; --splash
        card2 = root / "card2"
        (card2 / "IC-705").mkdir(parents=True)
        bmp = write(root / "splash.bmp", b"BM" + bytes(100))
        status, out, _ = go(args(package=str(pkg), card=str(card2 / "IC-705"), diag=True, no_stock_copy=True,
                                 splash=str(bmp)))
        got = {p.relative_to(card2).as_posix() for p in card2.rglob("*") if p.is_file()}
        ok(status == 0 and "IC-705/705SDB4D.dat" in got and "IC-705/SPLASH.BMP" in got
           and "IC-705/705E140.dat" not in got and not (card2 / "IC-705" / "IC-705").exists(),
           "--diag, --no-stock-copy, --splash, card given as IC-705: %s %s" % (status, sorted(got)))
        notbmp = write(root / "splash.png", b"\x89PNG")
        status, out, _ = go(args(package=str(pkg), card=str(card2), splash=str(notbmp), yes=True))
        ok(status == 2 and "not a BMP" in out, "a SPLASH.BMP that is not a BMP: refused")

        # the release's apps (IC-705/APPS/*.BIN, each in its SHA256SUMS.txt): on the card in
        # \IC-705\APPS, sorted, after the release's other files, in the card's SHA256SUMS.txt
        import test_release as TR

        def apps_release(name, apps, unlisted=()):
            r2 = root / name
            shutil.copytree(str(tools["top"]), str(r2))
            for n, d in apps.items():
                write(r2 / "IC-705" / "APPS" / n, d)
            listed = dict(files)
            listed.update({"APPS/" + n: d for n, d in apps.items() if n not in unlisted})
            write(r2 / "SHA256SUMS.txt", "".join("%s  IC-705/%s\n" % (hashlib.sha256(d).hexdigest(), n)
                                                  for n, d in listed.items()).encode())
            return dict(tools, card=r2 / "IC-705", sums=r2 / "SHA256SUMS.txt", top=r2)

        def go_with(t, a):
            ui = QuietUi()
            try:
                return S.run(a, ui, tools=t, known=known, runner=runner, detect=fat32, usage=Usage()), \
                    "\n".join(ui.lines)
            except S.SetupError as e:
                return 2, str(e)
        # the BBS's adventures: on the card in the user's own BBS folder, by their pins
        def games_release(name, games):
            t = apps_release(name, {})
            for n, d in games.items():
                write(t["card"] / n, d)
            with open(t["sums"], "a") as f:
                f.write("".join("%s  IC-705/%s\n" % (hashlib.sha256(d).hexdigest(), n) for n, d in games.items()))
            return t
        games = {n: (REPO / "card" / n).read_bytes() for n in S.GAMES}
        card5 = root / "card5"
        mail = write(card5 / "IC-705/BBS/MSG00001.TXT", b"From: N0CALL\r\n")
        status, out = go_with(games_release("rel-games", games), args(package=str(pkg), card=str(card5)))
        ok(status == 0 and all((card5 / "IC-705" / n).read_bytes() == d for n, d in games.items())
           and (card5 / "IC-705/BBS/MSG00001.TXT").read_bytes() == b"From: N0CALL\r\n",
           "Zork on the card, the mail there untouched (%s %s)" % (status, out[-300:]))
        status, out = go_with(games_release("rel-games2", dict(games, **{"BBS/ZORK2.Z3": b"\x03other"})),
                              args(package=str(pkg), card=str(card5)))
        ok(status == 2 and "not the file ShackBox ships" in out, "another ZORK2.Z3: refused (%s %s)" % (status, out[-200:]))
        ok(not S.is_private("IC-705/BBS/ZORK1.Z3") and S.is_private("IC-705/BBS/MSG00001.TXT")
           and S.is_private("IC-705/BBS/MYGAME.Z3"), "the pinned games are ours, the rest of BBS the user's")
        good_apps = {"XARA.BIN": TR.app_bytes(20000), "HAMCLOCK.BIN": TR.app_bytes(9000)}
        card4 = root / "card4"
        card4.mkdir()
        status, out = go_with(apps_release("rel-apps", good_apps), args(package=str(pkg), card=str(card4)))
        ok(status == 0 and all((card4 / "IC-705/APPS" / n).is_file() and (card4 / "IC-705/APPS" / n).read_bytes() == d for n, d in good_apps.items()),
           "the release's apps: on the card in IC-705/APPS (%s %s)" % (status, out[-300:]))
        sums4 = (card4 / "IC-705/SHA256SUMS.txt").read_text() if status == 0 else ""
        ok([ln.split("  ", 1)[1] for ln in sums4.splitlines()][:7] ==
           ["BOOT.BIN", "APP.BIN", "DSPPROG.BIN", "WORLD.MAP", "FPGATEST.BIN", "APPS/HAMCLOCK.BIN", "APPS/XARA.BIN"],
           "the apps after the release's files, sorted, in the card's SHA256SUMS.txt: %r" % sums4[:400])
        ok("%s  APPS/XARA.BIN\n" % hashlib.sha256(good_apps["XARA.BIN"]).hexdigest() in sums4,
           "APPS/XARA.BIN's line in the card's SHA256SUMS.txt")
        for i, (what, apps, unlisted, why) in enumerate((
                ("a damaged app", {"XARA.BIN": TR.app_bytes(20000, damage=19000)}, (), "image CRC is wrong"),
                ("not an app", {"XARA.BIN": TR.app_bytes(20000, block=False)}, (), "no app block"),
                ("an app's block damaged", {"XARA.BIN": TR.app_bytes(20000, damage=80)}, (), "app block is damaged"),
                ("APPS/APP.BIN", {"APP.BIN": TR.app_bytes(20000)}, (), "not an app's file name"),
                ("APPS/README.TXT", {"README.TXT": b"hi"}, (), "not an app's file name"),
                ("an app not in SHA256SUMS.txt", {"XARA.BIN": good_apps["XARA.BIN"]}, ("XARA.BIN",),
                 "SHA256SUMS.txt"))):
            card5 = root / ("card5-%d" % i)
            card5.mkdir()
            status, out = go_with(apps_release("rel-bad-%d" % i, apps, unlisted), args(package=str(pkg), card=str(card5)))
            ok(status == 2 and why in out and everything(card5) == [],
               "%s: refused before the card is touched (%s %r)" % (what, status, out[-300:]))
        t6 = apps_release("rel-changed", good_apps)
        write(t6["card"] / "APPS" / "XARA.BIN", TR.app_bytes(20001))
        card6 = root / "card6"
        card6.mkdir()
        status, out = go_with(t6, args(package=str(pkg), card=str(card6)))
        ok(status == 2 and "does not match" in out and everything(card6) == [],
           "an app changed since the release was made: refused (%r)" % out[-200:])

        # refusals stop before the card is touched
        card3 = root / "card3"
        card3.mkdir()
        status, out, _ = go(args(package=str(pkg), card=str(card3)), detect=lambda f: ("exFAT", f))
        ok(status == 2 and "exFAT" in out and not any(card3.iterdir()), "exFAT card: refused, nothing written")
        status, out, _ = go(args(package=str(pkg), card=str(card3)), known_={})
        ok(status == 2 and not any(card3.iterdir()), "unknown package: refused, nothing written")
        status, out, _ = go(args(package=str(pkg), card=str(card3)), usage=Usage(free=1000))
        ok(status == 2 and "free" in out and not any(card3.iterdir()), "card full: refused, nothing written")
        good_app = (tools["card"] / "APP.BIN").read_bytes()
        write(tools["card"] / "APP.BIN", good_app + b"x")
        status, out, _ = go(args(package=str(pkg), card=str(card3)))
        ok(status == 2 and "SHA256SUMS" in out and not any(card3.iterdir()),
           "a damaged release file: refused, nothing written")
        write(tools["card"] / "APP.BIN", good_app)
        # FPGATEST.BIN: required, and only the pinned one (even with a matching SHA256SUMS.txt)
        (tools["card"] / "FPGATEST.BIN").rename(tools["card"] / "FPGATEST.away")
        status, out, _ = go(args(package=str(pkg), card=str(card3)))
        ok(status == 2 and "FPGATEST.BIN is missing" in out and not any(card3.iterdir()),
           "a release without FPGATEST.BIN: refused, nothing written")
        (tools["card"] / "FPGATEST.away").rename(tools["card"] / "FPGATEST.BIN")
        S.FPGATEST_SHA256 = "0" * 64
        status, out, _ = go(args(package=str(pkg), card=str(card3)))
        ok(status == 2 and "not the Open705 FPGA" in out and not any(card3.iterdir()),
           "an FPGATEST.BIN that is not the pinned one: refused, nothing written")
        S.FPGATEST_SHA256 = hashlib.sha256(FAKE_FPGATEST).hexdigest()

        # the spare \IC-705\FPGA\VA3BPF.BIN, VA3BPF's original: copied when the release has it,
        # only its own pinned bytes; VA3BPF's refused as FPGATEST.BIN, fixed4's refused as the spare
        def spare_release(name, fpgatest=FAKE_FPGATEST, spare=FAKE_VA3BPF, listed=True, present=True):
            r2 = root / name
            shutil.copytree(str(tools["top"]), str(r2))
            write(r2 / "IC-705" / "FPGATEST.BIN", fpgatest)
            if present:
                write(r2 / "IC-705" / "FPGA" / "VA3BPF.BIN", spare)
            sums = dict(files, **{"FPGATEST.BIN": fpgatest})
            if listed:
                sums["FPGA/VA3BPF.BIN"] = spare
            write(r2 / "SHA256SUMS.txt", "".join("%s  IC-705/%s\n" % (hashlib.sha256(d).hexdigest(), n)
                                                  for n, d in sums.items()).encode())
            return dict(tools, card=r2 / "IC-705", sums=r2 / "SHA256SUMS.txt", top=r2)
        card9 = root / "card9"
        card9.mkdir()
        status, out = go_with(spare_release("rel-spare"), args(package=str(pkg), card=str(card9)))
        ok(status == 0 and (card9 / "IC-705/FPGA/VA3BPF.BIN").is_file()
           and (card9 / "IC-705/FPGA/VA3BPF.BIN").read_bytes() == FAKE_VA3BPF
           and (card9 / "IC-705/FPGATEST.BIN").read_bytes() == FAKE_FPGATEST,
           "a release with the spare: fixed4 as FPGATEST.BIN, VA3BPF's as FPGA\\VA3BPF.BIN (%s %s)"
           % (status, out[-300:]))
        sums9 = S.read_sums(card9 / "IC-705/SHA256SUMS.txt") if status == 0 else {}
        ok(sums9.get("FPGA/VA3BPF.BIN") == hashlib.sha256(FAKE_VA3BPF).hexdigest(),
           "the spare in the card's SHA256SUMS.txt")
        ok("VA3BPF's original FPGA, a spare" in out and "copy it over" in out,
           "the spare is said, and how to switch to it")
        for i, (what, kw, why) in enumerate((
                ("VA3BPF's original as FPGATEST.BIN", dict(fpgatest=FAKE_VA3BPF), "spare FPGA/VA3BPF.BIN"),
                ("fixed4 as the spare", dict(spare=FAKE_FPGATEST), "not VA3BPF's original"),
                ("another bitstream as the spare", dict(spare=b"another " + bytes(200)), "not VA3BPF's original"),
                ("the spare not in SHA256SUMS.txt", dict(listed=False), "SHA256SUMS.txt"),
                ("the spare listed but missing", dict(present=False), "FPGA/VA3BPF.BIN is missing"))):
            card10 = root / ("card10-%d" % i)
            card10.mkdir()
            status, out = go_with(spare_release("rel-spare-bad-%d" % i, **kw), args(package=str(pkg), card=str(card10)))
            ok(status == 2 and why in out and everything(card10) == [],
               "%s: refused before the card is touched (%s %r)" % (what, status, out[-300:]))
        # the JS8 app's dictionary: copied when the release has it, only the pinned one; without it as before
        import release
        ok((S.JS8_DICT, S.JS8_DICT_SHA256) == (release.JS8_DICT, release.JS8_DICT_SHA256),
           "JS8JSC.BIN: release.py's pin")
        jsc = b"made-up dictionary " + bytes(300)
        saved_dict, S.JS8_DICT_SHA256 = S.JS8_DICT_SHA256, hashlib.sha256(jsc).hexdigest()

        def dict_release(name, data=jsc, listed=jsc):
            t = spare_release(name)
            if data is not None:
                write(t["card"] / "JS8JSC.BIN", data)
            if listed is not None:
                with open(t["sums"], "a") as f:
                    f.write("%s  IC-705/JS8JSC.BIN\n" % hashlib.sha256(listed).hexdigest())
            return t
        for i, (what, data, listed, why) in enumerate((
                ("the dictionary", jsc, jsc, None),
                ("no dictionary", None, None, None),
                ("a damaged dictionary", jsc + b"x", jsc, "does not match"),
                ("another dictionary", b"other", b"other", "not the JS8 dictionary"),
                ("a dictionary not in SHA256SUMS.txt", jsc, None, "does not match"),
                ("a dictionary listed but missing", None, jsc, "JS8JSC.BIN is missing"))):
            cardj = root / ("card-j%d" % i)
            cardj.mkdir()
            status, out = go_with(dict_release("rel-j%d" % i, data, listed), args(package=str(pkg), card=str(cardj)))
            if why:
                ok(status == 2 and why in out and everything(cardj) == [],
                   "%s: refused before the card is touched (%s %r)" % (what, status, out[-300:]))
            else:
                f = cardj / "IC-705/JS8JSC.BIN"
                ok(status == 0 and f.is_file() == (data is not None) and (data is None or f.read_bytes() == jsc)
                   and ("JS8JSC.BIN: the JS8 app's dictionary" in out) == (data is not None),
                   "%s: the card laid out (%s %r)" % (what, status, out[-300:]))
        S.JS8_DICT_SHA256 = saved_dict
        # an FPGA.BIN the user already has on the card: left as it is, never deleted
        card8 = root / "card8"
        write(card8 / "IC-705/FPGA.BIN", b"the user's own stock FPGA.BIN")
        status, out, _ = go(args(package=str(pkg), card=str(card8)))
        ok(status == 0 and (card8 / "IC-705/FPGA.BIN").read_bytes() == b"the user's own stock FPGA.BIN"
           and "FPGA.BIN" not in S.read_sums(card8 / "IC-705/SHA256SUMS.txt"),
           "an FPGA.BIN already on the card: kept as it is, not in SHA256SUMS.txt (%s)" % out[-200:])
        (tools["hook_dir"] / "hook.bin").rename(tools["hook_dir"] / "hook.away")
        status, out, _ = go(args(package=str(pkg), card=str(card3)))
        ok(status == 2 and "hook.bin is missing" in out, "no hook.bin: refused")
        (tools["hook_dir"] / "hook.away").rename(tools["hook_dir"] / "hook.bin")
        status, out, _ = go(args(card=str(card3)))
        ok(status == 2 and "no package given" in out, "no package, not interactive: refused")

        # files where folders go: left as they are, said, what is in them not made, the rest made
        card7 = root / "card7"
        write(card7 / "SHACKBOX/LOGS", b"mine")
        write(card7 / "IC-705/SAT", b"also mine")
        write(card7 / "SHACKBOX/MORSE/MY.TXT", b"kept")
        said = []
        made = S.make_folders(card7, said.append)
        ok((card7 / "SHACKBOX/LOGS").read_bytes() == b"mine" and (card7 / "IC-705/SAT").read_bytes() == b"also mine"
           and (card7 / "SHACKBOX/MORSE/MY.TXT").read_bytes() == b"kept", "files where folders go: left as they are")
        ok(sum("left as it is" in s for s in said) == 2, "... each said: %s" % said)
        ok(not any(m.startswith("SHACKBOX/LOGS") or m == "IC-705/SAT" for m in made)
           and set(made) == set(S.CARD_FOLDERS) - {"SHACKBOX", "SHACKBOX/MORSE", "IC-705/SAT"}
           - {f for f in S.CARD_FOLDERS if f.startswith("SHACKBOX/LOGS")},
           "... nothing made in them, every other folder made: %s" % made)
        ok(S.make_folders(card7, said.append) == [], "again: nothing made")

        # main() with the usual arguments, quietly
        with contextlib.redirect_stdout(io.StringIO()):
            status = S.main(["--package", str(pkg), "--card", str(card3), "--dry-run"], tools=tools,
                            known=known, runner=runner, detect=fat32, usage=Usage())
        ok(status == 0, "main --dry-run: status 0 (%s)" % status)

        # the real tools are found next to the script, in the repository's layout
        t = S.find_tools()
        ok((t["decoder"] / "ic705_decode.py").is_file() and t["make_dat"].is_file(), "find_tools: the repository")
        S.STOCK_BOOTSTRAP_MD5 = saved_md5
        S.FPGATEST_SHA256 = saved_pin
        S.VA3BPF_SHA256 = saved_spare

    print("test_shackbox_setup: %d checks, %d failed" % (checks, failed))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
