"""Wrap a flat ARM program as BOOT.BIN for the SD-boot hook.

    python3 mkboot.py app.bin BOOT.BIN [--load 0x20100000] [--entry ADDR]

Writes a 512-byte header (magic IC705SDB, version 1, load address, image size,
entry, CRC-32 of the image, CRC-32 of the header) followed by the image. The
hook loads the file to load - 512 and jumps to the entry. Copy the result to
\\IC-705\\BOOT.BIN on the card.

    python3 mkboot.py xara.raw XARA.BIN --load 0x20010400 --app XARA --app-version 0.1 [--app-tx]

--app makes a ShackBox app (docs/APPS.md, src/lib/app_image.h): the same
header with an app block at byte 64 (magic SBXAPP1, the name and version
the APPS page shows, flags, its CRC-32) and at byte 112 what the app
holds itself to (APP_K_*). Copy it to \\IC-705\\APPS.

--maker NAME adds the SDK block at byte 128 (docs/SDK_PLAN.md): the SDK
version the app was built for (src/lib/sdk_version.h) and who made it, for
an app that is not one of ShackBox's own. Never with --app-tx: the SDK is
receive only. The SDK has this file with the parts between the lines
"# SDK: private" and "# SDK: public" cut out (../tools/make_sdk.py).
"""
import argparse
import struct
import sys
import zlib
from pathlib import Path

APP_BLOCK_AT = 64
APP_F_TX = 1
APP_KNOWS_AT = 112
APP_K_CP = 2          # app_kit.c takes the code plug channel ShackBox is on (app/cp_kit.h); bit 0: spent

SDK_BLOCK_AT = 128
SDK_VERSION = (1, 0)  # src/lib/sdk_version.h (tools/test_mkboot_app.py checks)
MAKER_MAX = 31


def app_block(name, version, flags):
    """The app block (src/lib/app_image.c app_block_make): 48 bytes."""
    def text(t, what):
        if not 1 <= len(t) <= 15 or any(not " " <= c <= "~" for c in t):
            sys.exit(f"mkboot: the app's {what} must be 1 to 15 printable ASCII characters")
        return t.encode("ascii").ljust(16, b"\0")
    block = b"SBXAPP1\0" + text(name, "name") + text(version, "version") + struct.pack("<I", flags)
    return block + struct.pack("<I", zlib.crc32(block))


def sdk_block(maker, version=SDK_VERSION):
    """The SDK block (src/lib/app_image.c sdk_block_make): 48 bytes."""
    if not 1 <= len(maker) <= MAKER_MAX or any(not " " <= c <= "~" for c in maker):
        sys.exit(f"mkboot: the maker must be 1 to {MAKER_MAX} printable ASCII characters")
    block = b"SBXSDK1\0" + struct.pack("<HH", *version) + maker.encode("ascii").ljust(32, b"\0")
    return block + struct.pack("<I", zlib.crc32(block))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("image", type=Path)
    ap.add_argument("out", type=Path)
    ap.add_argument("--load", type=lambda s: int(s, 0), default=0x20100000)
    ap.add_argument("--entry", type=lambda s: int(s, 0), help="default: the load address")
    ap.add_argument("--app", help="a ShackBox app: the name its page shows")
    ap.add_argument("--app-version", default="1", help="the app's version, as its page shows it")
    # SDK: private
    ap.add_argument("--app-tx", action="store_true", help="the app has a transmit path")
    # SDK: public
    ap.add_argument("--maker", help="an SDK app: who made it")
    a = ap.parse_args()
    app_tx = getattr(a, "app_tx", False)
    if a.maker is not None and (a.app is None or app_tx):
        sys.exit("mkboot: --maker is for an app (--app) made with the SDK, which is receive only (no --app-tx)")
    image = a.image.read_bytes()
    entry = a.load if a.entry is None else a.entry
    if a.load % 512 or not 0x20010200 <= a.load or a.load + len(image) > 0x20800000:
        sys.exit("mkboot: load address must be 512-aligned with the image inside 0x20010200..0x20800000")
    if not a.load <= entry < a.load + len(image) or entry % 4:
        sys.exit("mkboot: entry must be word-aligned inside the image")
    head = struct.pack("<8sIIIII", b"IC705SDB", 1, a.load, len(image), entry, zlib.crc32(image))
    head += struct.pack("<I", zlib.crc32(head))
    if a.app is not None:
        head = head.ljust(APP_BLOCK_AT, b"\0") + app_block(a.app, a.app_version, APP_F_TX if app_tx else 0)
        head = head.ljust(APP_KNOWS_AT, b"\0") + struct.pack("<I", APP_K_CP)
    if a.maker is not None:
        head = head.ljust(SDK_BLOCK_AT, b"\0") + sdk_block(a.maker)
    a.out.write_bytes(head + bytes(512 - len(head)) + image)
    print(f"{a.out}: {len(image)} bytes at {a.load:#x}, entry {entry:#x}")


if __name__ == "__main__":
    main()
