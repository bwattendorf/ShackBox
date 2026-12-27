#!/usr/bin/env python3
"""tools/mkboot.py --app: a ShackBox app's header (docs/APPS.md,
src/lib/app_image.h). Without --app the file is byte for byte what it
was (BOOT.BIN and APP.BIN unchanged); with it, the same header and the
app block at byte 64, the same 48 bytes src/tests/test_app_image.c
expects of the firmware's own maker; bad names and versions refused.

    python3 tools/test_mkboot_app.py

Prints "test_mkboot_app: N checks, M failed" as the C tests do (src/Makefile).
"""
import re
import struct
import subprocess
import sys
import tempfile
import zlib
from pathlib import Path

MKBOOT = Path(__file__).resolve().parent / "mkboot.py"
checks = failed = 0

# tools/mkboot.py --app XARA --app-version 0.1 --app-tx: as test_app_image.c
XARA_BLOCK = bytes.fromhex("534258415050310058415241000000000000000000000000"
                           "302e3100000000000000000000000000010000005a56aee1")


def ok(cond, what):
    global checks, failed
    checks += 1
    if not cond:
        failed += 1
        print("FAIL: " + what)


def mk(d, image, *args):
    raw, out = Path(d) / "in.raw", Path(d) / "out.bin"
    raw.write_bytes(image)
    if out.exists():
        out.unlink()
    r = subprocess.run([sys.executable, str(MKBOOT), str(raw), str(out), "--load", "0x20010400", *args],
                       capture_output=True, text=True)
    return r.returncode, out.read_bytes() if out.exists() else b""


def main():
    image = bytes((i * 7 + 3) & 255 for i in range(5000))
    with tempfile.TemporaryDirectory() as d:
        rc, plain = mk(d, image)
        ok(rc == 0 and len(plain) == 512 + len(image), "a plain image made")
        head = struct.pack("<8sIIIII", b"IC705SDB", 1, 0x20010400, len(image), 0x20010400, zlib.crc32(image))
        head += struct.pack("<I", zlib.crc32(head))
        ok(plain[:32] == head and plain[32:512] == bytes(480) and plain[512:] == image,
           "without --app: the header as before, the rest of the 512 bytes zero")

        rc, app = mk(d, image, "--app", "XARA", "--app-version", "0.1", "--app-tx")
        ok(rc == 0, "an app made")
        ok(app[:64] == plain[:64], "with --app: the first 64 bytes as without (BOOT.BIN's checks unchanged)")
        ok(app[64:112] == XARA_BLOCK, "the app block as the firmware's app_block_make makes it")
        ok(app[112:116] == bytes([2, 0, 0, 0]),
           "byte 112: an app of this kit takes the code plug channel (bit 1); bit 0, a development build's, never again")
        h = (MKBOOT.parent.parent / "src/lib/app_image.h").read_text(encoding="utf-8")
        ok(re.search(r"#define APP_K_CP\s+2u\b", h) is not None, "app_image.h: the same bit")
        ok(app[116:512] == bytes(396) and app[512:] == image, "the rest of the header zero, the image as given")
        blk = app[64:112]
        ok(zlib.crc32(blk[:44]) == struct.unpack("<I", blk[44:])[0], "the block's CRC over its first 44 bytes")

        rc, app0 = mk(d, image, "--app", "HAMCLOCK", "--app-version", "2")
        ok(rc == 0 and app0[64:72] == b"SBXAPP1\0" and app0[104:108] == bytes(4),
           "no --app-tx: flags 0")
        ok(app0[72:88] == b"HAMCLOCK".ljust(16, b"\0") and app0[88:104] == b"2".ljust(16, b"\0"),
           "name and version NUL padded to 16")

        # the SDK's block (src/tests/test_app_image.c test_sdk expects the same bytes)
        rc, sdk = mk(d, image, "--app", "DEMO", "--app-version", "1.0", "--maker", "K1ABC")
        blk = sdk[128:176]
        ok(rc == 0 and blk[:44] == b"SBXSDK1\0\1\0\0\0K1ABC".ljust(44, b"\0"), "--maker: the SDK block at byte 128")
        ok(zlib.crc32(blk[:44]) == struct.unpack("<I", blk[44:])[0], "the SDK block's CRC")
        ok(sdk[:64] == plain[:64] and sdk[176:512] == bytes(336) and sdk[512:] == image, "the rest as without it")
        v = (MKBOOT.parent.parent / "src/lib/sdk_version.h").read_text(encoding="utf-8")
        ver = tuple(int(re.search(r"#define SDK_%s (\d+)" % w, v).group(1)) for w in ("MAJOR", "MINOR"))
        ok(struct.unpack("<HH", blk[8:12]) == ver, "the SDK version of sdk_version.h")

        for args, what in ((["--app", ""], "an empty name"),
                           (["--app", "X", "--maker", ""], "an empty maker"),
                           (["--app", "X", "--maker", "M" * 32], "a maker of 32"),
                           (["--app", "X", "--maker", "M", "--app-tx"], "an SDK app with the transmit mark"),
                           (["--maker", "M"], "a maker with no app"),
                           (["--app", "A" * 16], "a name of 16"),
                           (["--app", "X", "--app-version", "1\n"], "a version not printable"),
                           (["--app", "X\u00e9"], "a name not ASCII")):
            rc, out = mk(d, image, *args)
            ok(rc != 0 and out == b"", f"refused: {what}")

    print(f"test_mkboot_app: {checks} checks, {failed} failed")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
