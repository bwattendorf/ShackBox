#!/usr/bin/env python3
r"""Package a ShackBox release: dist/ShackBox-<version>-sdcard.zip.

    python3 tools/release.py --version 0.4.0

Builds nothing: run `python3 build.py --test` first. Takes the build's
outputs and puts in the archive only what ShackBox may pass on
(docs/LICENSES.md):

    IC-705/BOOT.BIN, APP.BIN, DSPPROG.BIN, WORLD.MAP   copy to \IC-705\ on the card
    IC-705/FPGATEST.BIN                                the FPGA the radio loads: ShackBox's fixed5 build of
                                                       VA3BPF's Open705 design (MIT), only with --fpgatest
                                                       (make_release.py needs it), and only the pinned one
    IC-705/FPGA/VA3BPF.BIN                             a spare: VA3BPF's original Open705 FPGA, for
                                                       comparison testing; only with --va3bpf, and only
                                                       its pinned one
    IC-705/JS8JSC.BIN                                  the JS8 app's JSC dictionary, made from JS8Core
                                                       (docs/JS8.md, THIRD_PARTY_NOTICES.txt); only with
                                                       --js8-dict (leave it out and JS8 works without it),
                                                       and only the pinned one
    IC-705/SPLASH.BMP                                  only with --splash (your own picture)
    IC-705/APPS/NAME.BIN                               ShackBox's apps (docs/APPS.md): --app, or APPS/ in --card
    tools/dsp_split.py, tools/decoder/                 to make FPGA.BIN from your own package
    tools/hook/make_dat.py, tools/hook/hook.bin        to make 705SDB40.dat from your own package
    README-INSTALL.txt, THIRD_PARTY_NOTICES.txt, LICENSE.txt, SHA256SUMS.txt
    GPL-APPS.txt, COPYING-GPL-2.txt, COPYING-GPL-3.txt only with a GPL app (GPL_APPS): its source and licence

It refuses, and writes no archive, if any input is Icom's or made from
Icom's firmware: FPGA.BIN, an update package (.dat, or anything with the
package header), a DSP/FPGA flash image or what the decoder cuts out of a
package, a backup of the radio's chips, or a file with the SHA-256 of
Icom's FPGA.BIN or DSPPROG.BIN. It refuses the user's private files
from a card (EEPROM backups, settings, WIFI.TXT, logs, recordings) the
same way. It also refuses card files it does not know, and card files
that are not what our build makes (BOOT.BIN and APP.BIN with mkboot's header, DSPPROG.BIN with the build's dsp.dump next
to it or the same bytes as the build's DSPPROG.BIN that has one, WORLD.MAP with its header, SPLASH.BMP a BMP,
an app in APPS/ with an app's name and its header, app block and image CRC right, as the radio checks them,
FPGATEST.BIN the pinned fixed5 bitstream, FPGATEST_SHA256; FPGA/VA3BPF.BIN
VA3BPF's original, VA3BPF_SHA256; JS8JSC.BIN the pinned dictionary,
JS8_DICT_SHA256).

    --card DIR      take every file in DIR as the card's (e.g. build/card/IC-705);
                    refused if DIR holds FPGA.BIN or a .dat, as build.py's has
    --add FILE      one more card file (checked the same way)
    --app FILE      an app (e.g. src/build/apps/XARA.BIN), to IC-705/APPS/ (checked the same way)
    --fpgatest FILE ShackBox's fixed5 FPGATEST.BIN, to IC-705/ (refused unless it is the pinned one)
    --va3bpf FILE   VA3BPF's original FPGATEST.BIN, to IC-705/FPGA/VA3BPF.BIN (refused unless it is
                    the pinned one)
    --js8-dict FILE the JS8 app's dictionary, to IC-705/JS8JSC.BIN (refused unless it is the pinned one)
    --self-check    check the refusals on made-up files (tools/test_release.py)

Exit status: 0 written, 1 usage, 2 refused.
"""
import argparse
import hashlib
import io
import re
import struct
import sys
import zipfile
import zlib
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]

# card files our build makes, and where it makes them
CARD_DEFAULT = {
    "BOOT.BIN": REPO / "src" / "build" / "BOOT.BIN",
    "APP.BIN": REPO / "src" / "build" / "app" / "APP.BIN",
    "DSPPROG.BIN": REPO / "src" / "build" / "dsp" / "DSPPROG.BIN",
    "WORLD.MAP": REPO / "card" / "WORLD.MAP",
}
# The FPGA the radio loads, its default (SET > Function > FPGA): ShackBox's "fixed5"
# build of VA3BPF's Open705 FPGA design (MIT), 334,962 bytes. ShackBox's changes:
# rtl/sport_in.sv pairs each transmit I sample with the same frame's Q (the opposite
# sideband: -14.0 dB before, -110.1 dB after, in simulation; bench measurement
# pending), and rtl/tx.sv re-phases and clears its CIC only while unkeyed. Source:
# branch fpga-fixed5. The only bitstream a release may carry as FPGATEST.BIN; the
# same pin as tools/site_card.py and site/install/js/card.js (docs/PROVENANCE.md).
FPGATEST = "FPGATEST.BIN"
FPGATEST_SHA256 = "30cca942ffe9130e79aa16b7bde6c0697637442d9c1a2e61fe381c67b72e20ec"
# A spare on the card, for comparison testing: VA3BPF's original Open705 FPGA, the
# FPGATEST.BIN of Open705 v0.3.0 (commit 5c13e93; the same file in 0.4.0 to 0.6.0),
# 332,684 bytes (its opposite sideband only 14-34 dB down). The firmware never
# loads it from here: to test it, copy it over FPGATEST.BIN. Only this file.
VA3BPF_SPARE = "FPGA/VA3BPF.BIN"
VA3BPF_SHA256 = "64aeef0a5acb592c26932a5cd38c5859d08ac113ad4afdc9a50e7f5200005f65"
# The JS8 app's JSC dictionary (src/app/js8_dict.h, which has its size and CRC-32),
# made by tools/js8jsc from JS8Core 3d9fc411 (MIT: THIRD_PARTY_NOTICES.txt; its rights
# are open, docs/JS8.md). Optional, not in git, and never taken unasked: a release
# without --js8-dict has none, and JS8 works as it did before there was one.
JS8_DICT = "JS8JSC.BIN"
JS8_DICT_SIZE = 3748919
JS8_DICT_SHA256 = "174fe64bbdbcad5303ff48b644c06b9e9c1ff42acbbf1d09a1cb2d485535a667"
# The packet BBS's adventures (src/app/bbs_game.h): Zork I, II and III as released by
# Microsoft under the MIT licence on 2025-11-20 (github.com/historicalsource/zork1,
# zork2, zork3: COMPILED/), and that licence. In the user's own BBS folder: only these
# files, by their SHA-256.
GAMES = {
    "BBS/ZORK.LIC": "98a96c38494df4963951e32b81ec4effebe4c8a812ab8d9e7d185d59e86fe2fc",
    "BBS/ZORK1.Z3": "37084966477dff679282de42974b2077156b1bd68fad92a65d4ea94d8eb64d79",
    "BBS/ZORK2.Z3": "3ae7d5558943e9721f3e4b273c8a7faec1a03a604e1ae4ee1cde472c21cb24ac",
    "BBS/ZORK3.Z3": "b637a242865d059890184164ce8dec28554cc80901dcbf26c740b2d1ed0d4eb8",
}
GAMES_FROM = REPO / "card"
CARD_ALLOWED = set(CARD_DEFAULT) | set(GAMES) | {"SPLASH.BMP", FPGATEST, VA3BPF_SPARE, JS8_DICT}
APPS_DIR = "APPS"                       # IC-705/APPS/NAME.BIN: the apps (src/lib/app_image.h, docs/APPS.md)
APP_NAME = re.compile(r"[A-Z0-9_-]{1,8}\.BIN")
APP_MIN, APP_MAX = 0x20010200, 0x20700000   # src/board/ic705/board.h: where an app may load

# tools for the user's own computer: archive name -> source
TOOLS = {
    "tools/dsp_split.py": REPO / "tools" / "dsp_split.py",
    "tools/hook/make_dat.py": REPO / "hook" / "make_dat.py",
    "tools/hook/hook.bin": REPO / "hook" / "hook.bin",
    "tools/decoder/ic705_decode.py": REPO / "decoder" / "ic705_decode.py",
    "tools/decoder/ic705_codec.py": REPO / "decoder" / "ic705_codec.py",
    "tools/decoder/extract_streams.py": REPO / "decoder" / "extract_streams.py",
    "tools/decoder/LICENSE": REPO / "decoder" / "LICENSE",
}
DOCS = {
    "THIRD_PARTY_NOTICES.txt": REPO / "THIRD_PARTY_NOTICES.txt",
    "LICENSE.txt": REPO / "LICENSE",
}
README = REPO / "docs" / "README-INSTALL.txt"
# Card apps under the GPL, programs of their own from their own public repositories (Bruce, 2026-12-28
# and 12-30): with one of them in the archive go the licence's text and where the source is
GPL_APPS = {
    "APPS/DOOM.BIN": "https://github.com/bwattendorf/ShackBox-DOOM",
    "APPS/FST4.BIN": "https://github.com/bwattendorf/ShackBox-FST4",
    "APPS/MSK144.BIN": "https://github.com/bwattendorf/ShackBox-MSK144",
}
GPL_DOCS = {
    "GPL-APPS.txt": REPO / "GPL-APPS.txt",
    "COPYING-GPL-2.txt": REPO / "COPYING-GPL-2.txt",
    "COPYING-GPL-3.txt": REPO / "COPYING-GPL-3.txt",
}

HOOK_MAX = 0xFF00 - 0x5000              # hook/make_dat.py: HOOK_AT..HOOK_END

# Icom's own files, by name (upper case): the update package and what
# decoder/ic705_decode.py and tools/dsp_split.py make of it, and the
# backups of the radio's chips (docs/install.md)
ICOM_NAMES = [
    r"FPGA\.BIN", r".*\.DAT", r"DSP\.IMAGE\.BIN", r"WLAN\.IMAGE\.BIN", r"BOOTSTRAP\.(BIN|ELF)",
    r"LOADER\.(BIN|ELF)", r"MAIN\.(APPLICATION\.BIN|ELF)", r"AUX\d.*", r".*\.LZSS\.BIN",
    r".*\.CLEAR\.BIN", r"MANIFEST\.JSON", r"IC704_ARM.*", r"IC70[56]_EEPROM.*", r"IC553.*",
    r"WLAN_FLASH.*",
]
ICOM_PACKAGE_MAGIC = b"D\x00wU"         # the first bytes of 705E140.dat and of a patched one
FLASH_IMAGE = 2 * 1024 * 1024           # IC553, the DSP/FPGA flash (tools/dsp_split.py)
FLASH_TAGS = (0x040000, 0x180000)
# SHA-256 of what tools/dsp_split.py cuts from 705E140.dat
ICOM_SHA256 = {
    "723e9067ac935e7d73299377912a5f04b4f18525837e3b3cabea482c96cda240": "Icom's FPGA.BIN (705E140)",
    "00ff825b4fccbe3793020d003db910aa27ade0e3e568c85ec41db1f8b108fe47": "Icom's DSPPROG.BIN (705E140)",
}

# the user's own files on a card: never packed, whatever folder they come from.
# EEPROM backups (c/open705/eebackup.c: EEPR705/706.BIN, EEPROM.TXT,
# EECHECK.TXT, dated A/B<YYMMDD>.BIN), settings, Wi-Fi password, logs (the
# card log LOG.TXT, LOG1-3.TXT, src/lib/log_card.h),
# contacts, recordings, pictures, NAVTEX and ACARS messages (README, "How it starts"). Matched on
# the upper-case path.
PRIVATE_NAMES = [
    r"EEPR70[56]\.BIN", r"EEPROM\.TXT", r"EECHECK\.TXT", r"[AB]\d{6}\.BIN", r"SETTINGS\.(BIN|BAK)",
    r"SETBAK\.BIN", r"WIFI\.TXT", r".*\.LOG", r"LOG\d?\.TXT", r".*\.ADIF?", r"CALLLOG\.BIN",
    r"(MEMORY|MPAD|DTMF|RPT|HOME|CHIRP|SCANNER|SCANLOG1?|REPEATER|MEMEXT)\.CSV",
    # \IC-705's copies once moved into \SHACKBOX\CONFIG (docs/SD_LAYOUT.md), and one on its way
    r"(MEMORY|MPAD|DTMF|RPT|HOME|CHIRP|SCANNER|CALLLOG|DMM|LAYOUT|REPEATER|MEMEXT)\.OLD", r"(SCANNER|REPEATER|MOVING)\.TMP", r"MEMORY\.705",
]
# SAT: the satellites the operator follows (TLE.TXT, SATS.TXT); RECORD: \SHACKBOX\RECORD,
# where recordings go now; CONFIG: \SHACKBOX\CONFIG, the files you edit (MEMORY.CSV and
# the like); LOGS: \SHACKBOX\LOGS, the logs (docs/SD_LAYOUT.md); the other new folders
# have the old names
PRIVATE_DIRS = {"DMM", "REC", "RECORD", "BBS", "SSTV", "NAVTEX", "ACARS", "POTA", "FOX", "TRACK", "PICTURE", "LOG", "LOGS", "SAT",
                "CONFIG"}

VERSION = re.compile(r"\d+\.\d+\.\d+([-+.][0-9A-Za-z][0-9A-Za-z.-]*)?")
ZIP_TIME = (2026, 1, 1, 0, 0, 0)        # fixed, so the same inputs make the same archive


def icom_reasons(name, data):
    """Why the file @name with @data is Icom's or made from Icom's firmware: [] if no reason is seen."""
    why = []
    base = Path(name).name.upper()
    if any(re.fullmatch(p, base) for p in ICOM_NAMES):
        why.append("its name is one of Icom's files or of the radio's backups")
    if data[:4] == ICOM_PACKAGE_MAGIC:
        why.append("it starts as an Icom update package does")
    if len(data) == FLASH_IMAGE and any(re.fullmatch(rb"\d{8}", data[a:a + 8]) for a in FLASH_TAGS):
        why.append("it is an image of the DSP/FPGA flash")
    known = ICOM_SHA256.get(hashlib.sha256(data).hexdigest())
    if known:
        why.append("it is " + known)
    return why


def private_reasons(name):
    """Why @name is one of the user's private files from a card: [] if it is not."""
    if name in GAMES:                       # the one kind of ours in the BBS folder
        return []
    parts = Path(name).as_posix().upper().split("/")
    if any(re.fullmatch(p, parts[-1]) for p in PRIVATE_NAMES) or PRIVATE_DIRS & set(parts[:-1]):
        return ["the user's private file (EEPROM backup, settings, Wi-Fi, logs or recordings): never packed"]
    return []


def app_reasons(data):
    """Why @data is not an app as the radio takes one (src/lib/app_image.c
    app_image_check, src/remote/card.c check_header): [] if it is."""
    if len(data) < 512 + 4:
        return ["too short for an app"]
    magic, version, load, size, entry, image_crc, header_crc = struct.unpack_from("<8s6I", data)
    if magic != b"IC705SDB":
        return ["no mkboot header (IC705SDB): not our build's"]
    if version != 1 or zlib.crc32(data[:28]) != header_crc:
        return ["its header is damaged"]
    if size != len(data) - 512:
        return ["its size differs from its header's"]
    if (load & 511 or load < APP_MIN or load > APP_MAX or size > APP_MAX - load
            or entry < load or entry >= load + size or entry & 3):
        return ["its load address is out of range for an app"]
    block = data[64:112]
    if block[:8] != b"SBXAPP1\0":
        return ["not a ShackBox app (no app block)"]
    if zlib.crc32(block[:44]) != struct.unpack_from("<I", block, 44)[0]:
        return ["its app block is damaged"]
    for text in (block[8:24], block[24:40]):
        t = text.rstrip(b"\0")
        if not t or len(t) > 15 or b"\0" in t or any(c < 0x20 or c > 0x7E for c in t):
            return ["its app name or version is not readable"]
    if struct.unpack_from("<I", block, 40)[0] & ~1:
        return ["its app block has flags this ShackBox does not know"]
    if zlib.crc32(data[512:]) != image_crc:
        return ["its image CRC is wrong"]
    return []


def card_reasons(name, path, data):
    """Why the card file @name (from @path) is not one our build makes: [] if it is."""
    if name.startswith(APPS_DIR + "/"):
        leaf = name[len(APPS_DIR) + 1:]
        if not APP_NAME.fullmatch(leaf) or leaf in ("APP.BIN", "BOOT.BIN"):
            return ["not an app's file name (APPS/NAME.BIN, NAME 1 to 8 of A-Z 0-9 _ -; not APP.BIN or "
                    "BOOT.BIN)"]
        return app_reasons(data)
    if name not in CARD_ALLOWED:
        return ["not a file ShackBox puts on the card (%s, %s/NAME.BIN)"
                % (", ".join(sorted(CARD_ALLOWED)), APPS_DIR)]
    if name in ("BOOT.BIN", "APP.BIN") and data[:8] != b"IC705SDB":
        return ["no mkboot header (IC705SDB): not our build's"]
    if name == "WORLD.MAP" and data[:8] != b"SBWMAP1\n":
        return ["no world map header (SBWMAP1)"]
    if name == "SPLASH.BMP" and data[:2] != b"BM":
        return ["not a BMP"]
    digest = hashlib.sha256(data).hexdigest()
    if name == FPGATEST and digest != FPGATEST_SHA256:
        why = ("not the Open705 FPGA a release ships as FPGATEST.BIN (ShackBox's fixed5 build of VA3BPF's "
               "design, SHA-256 %s)" % FPGATEST_SHA256)
        if digest == VA3BPF_SHA256:
            why += "; it is VA3BPF's original: that goes on the card only as the spare %s" % VA3BPF_SPARE
        return [why]
    if name == VA3BPF_SPARE and digest != VA3BPF_SHA256:
        return ["not VA3BPF's original Open705 FPGA (the v0.3.0 FPGATEST.BIN, SHA-256 %s): the only file "
                "a release carries as %s" % (VA3BPF_SHA256, VA3BPF_SPARE)]
    if name in GAMES and digest != GAMES[name]:
        return ["not the file a release carries as %s (SHA-256 %s)" % (name, GAMES[name])]
    if name == JS8_DICT and (len(data) != JS8_DICT_SIZE or digest != JS8_DICT_SHA256):
        return ["not the JS8 dictionary the app takes (%d bytes, SHA-256 %s; tools/js8jsc makes it)"
                % (JS8_DICT_SIZE, JS8_DICT_SHA256)]
    if name == "DSPPROG.BIN":
        dump = path.parent / "dsp.dump"
        built = CARD_DEFAULT["DSPPROG.BIN"]     # a card folder's copy of the build's own (build/card)
        if not (dump.is_file() and "___sharc_entry" in dump.read_text(errors="replace")) and not (
                built.is_file() and built.read_bytes() == data and (built.parent / "dsp.dump").is_file()
                and "___sharc_entry" in (built.parent / "dsp.dump").read_text(errors="replace")):
            return ["no dsp.dump from tools/sharc/build_dsp.py next to it: not shown to be our SHARC program"]
    return []


def collect(args):
    """[(name in the archive, source path, is a card file)]"""
    items = []
    if args.card:
        card = Path(args.card)
        if not card.is_dir():
            raise SystemExit("release: %s is not a folder" % card)
        for f in sorted(card.rglob("*")):
            if f.is_file():
                items.append((f.relative_to(card).as_posix(), f, True))
    else:
        items += [(n, p, True) for n, p in CARD_DEFAULT.items()]
    if args.splash:
        items.append(("SPLASH.BMP", Path(args.splash), True))
    for a in args.add or []:
        items.append((Path(a).name, Path(a), True))
    for a in getattr(args, "app", None) or []:
        items.append((APPS_DIR + "/" + Path(a).name, Path(a), True))
    if getattr(args, "fpgatest", None):
        items.append((FPGATEST, Path(args.fpgatest), True))
    if getattr(args, "va3bpf", None):
        items.append((VA3BPF_SPARE, Path(args.va3bpf), True))
    if getattr(args, "js8_dict", None):
        items.append((JS8_DICT, Path(args.js8_dict), True))
    here = {n for n, _, _ in items}
    items += [(n, GAMES_FROM / n, True) for n in GAMES if n not in here]
    items += [(n, p, False) for n, p in TOOLS.items()]
    items += [(n, p, False) for n, p in DOCS.items()]
    if here & set(GPL_APPS):
        items += [(n, p, False) for n, p in GPL_DOCS.items()]
    return items


def check(items):
    """Every reason not to package @items: [] if they may all go out."""
    problems, seen = [], set()
    for name, path, is_card in items:
        if not path.is_file():
            problems.append("%s: missing (%s); build first" % (name, path))
            continue
        data = path.read_bytes()
        for why in icom_reasons(name, data):
            problems.append("%s (%s): Icom's, may not be shipped: %s" % (name, path, why))
        for why in private_reasons(name):
            problems.append("%s (%s): private, may not be shipped: %s" % (name, path, why))
        if is_card:
            if name in seen:
                problems.append("%s: given twice" % name)
            seen.add(name)
            for why in card_reasons(name, path, data):
                problems.append("%s (%s): %s" % (name, path, why))
        elif name == "tools/hook/hook.bin" and len(data) > HOOK_MAX:
            problems.append("%s: %d bytes, more than the hook's room (%d)" % (name, len(data), HOOK_MAX))
    gpl = [n for n, _, is_card in items if is_card and n in GPL_APPS]
    texts = {n: p for n, p, is_card in items if not is_card and n in GPL_DOCS and p.is_file()}
    if gpl and len(texts) < len(GPL_DOCS):
        problems.append("%s: under the GPL, and its licence or source notice is not in the archive (%s)"
                        % (", ".join(gpl), ", ".join(sorted(GPL_DOCS))))
    elif gpl:
        notice = texts["GPL-APPS.txt"].read_text(encoding="utf-8")
        problems += ["%s: GPL-APPS.txt does not say where its source is (%s)" % (n, GPL_APPS[n])
                     for n in gpl if GPL_APPS[n] not in notice or n.split("/")[1] not in notice]
    if not any(is_card and n == "APP.BIN" for n, _, is_card in items):
        problems.append("APP.BIN: not among the card files")
    return problems


def write_zip(out, version, items, readme):
    """Write the archive to @out (via a temporary file, so a failure leaves none)."""
    files = [("IC-705/" + n if is_card else n, p.read_bytes()) for n, p, is_card in items]
    files.append(("README-INSTALL.txt", readme.read_text().replace("{version}", version).encode()))
    sums = "".join("%s  %s\n" % (hashlib.sha256(d).hexdigest(), n) for n, d in files)
    files.append(("SHA256SUMS.txt", sums.encode()))
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w", zipfile.ZIP_DEFLATED) as z:
        for n, d in files:
            info = zipfile.ZipInfo("ShackBox-%s/%s" % (version, n), ZIP_TIME)
            info.compress_type = zipfile.ZIP_DEFLATED
            info.external_attr = 0o644 << 16
            z.writestr(info, d)
    out.parent.mkdir(parents=True, exist_ok=True)
    tmp = out.with_name(out.name + ".part")
    tmp.write_bytes(buf.getvalue())
    tmp.replace(out)
    return files


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--version", help="the release's version, e.g. 0.4.0")
    ap.add_argument("--card", help="take the card files from this folder")
    ap.add_argument("--add", action="append", help="one more card file")
    ap.add_argument("--app", action="append", help="an app, to IC-705/APPS/ (src/build/apps/XARA.BIN)")
    ap.add_argument("--splash", help="SPLASH.BMP to include (your own picture)")
    ap.add_argument("--fpgatest", help="FPGATEST.BIN: ShackBox's fixed5 FPGA (the pinned SHA-256)")
    ap.add_argument("--va3bpf", help="VA3BPF's original FPGATEST.BIN, the spare IC-705/FPGA/VA3BPF.BIN "
                                     "(the pinned SHA-256)")
    ap.add_argument("--js8-dict", help="the JS8 app's dictionary, IC-705/JS8JSC.BIN (the pinned SHA-256)")
    ap.add_argument("--out", default=str(REPO / "dist"), help="where the archive goes (dist/)")
    ap.add_argument("--self-check", action="store_true", help="run tools/test_release.py")
    a = ap.parse_args(argv)
    if a.self_check:
        sys.path.insert(0, str(Path(__file__).resolve().parent))
        import test_release
        return test_release.main()
    if not a.version or not VERSION.fullmatch(a.version):
        print("release: --version X.Y.Z is needed", file=sys.stderr)
        return 1
    items = collect(a)
    problems = check(items)
    out = Path(a.out) / ("ShackBox-%s-sdcard.zip" % a.version)
    if problems:
        print("release: refused, no archive written:", file=sys.stderr)
        for p in problems:
            print("  " + p, file=sys.stderr)
        return 2
    files = write_zip(out, a.version, items, README)
    print("%s: %d files" % (out, len(files)))
    for n, d in files:
        print("  %-36s %9d bytes" % (n, len(d)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
