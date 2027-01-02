#!/usr/bin/env python3
r"""shackbox-setup: prepare a microSD card for ShackBox on an Icom IC-705.

    python3 shackbox-setup.py                 asks for what it needs
    python3 shackbox-setup.py --package 705E140.dat --card E:\
    python3 shackbox-setup.py --dry-run ...   checks everything, writes nothing
    python3 shackbox-setup.py --gui           file pickers and dialogs (tkinter)

What it does, on your own computer, with your own copy of Icom's official
firmware package (705E140.dat, from Icom's website):

  1. checks the package: its header, its own MD5 checksums, and that it is
     a version ShackBox knows (705E140.dat, by SHA-256). 705E141.dat 1.41
     and 705J140.dat 1.40 (Japanese radios), also by SHA-256, are accepted
     only with --untested (its old name --japanese-untested works too):
     they were checked on a computer, not yet installed on a radio with
     ShackBox;
  2. makes the hook package 705SDB40.dat from it with Open705's
     tools/hook/make_dat.py and our hook.bin, then checks the result
     independently: only the four places of the bootstrap that the hook
     changes differ from your package, and the hook in it is ours;
  3. checks the card (FAT32, size, not your system disk) and lays out:
         \IC-705\BOOT.BIN, APP.BIN, DSPPROG.BIN, WORLD.MAP   (from this release)
         \IC-705\FPGATEST.BIN                                 (from this release: ShackBox's
                                                              fixed5 build of VA3BPF's Open705
                                                              FPGA, MIT, pinned)
         \IC-705\FPGA\VA3BPF.BIN                              (if the release has it: VA3BPF's
                                                              original, a spare for comparison
                                                              testing, pinned)
         \IC-705\JS8JSC.BIN                                   (if the release has it: the JS8
                                                              app's dictionary, pinned)
         \IC-705\APPS\NAME.BIN                                (the release's apps, each checked)
         \IC-705\SPLASH.BMP                                   (only with --splash)
         \IC-705\705SDB40.dat                                 (made in step 2)
         \IC-705\705E140.dat                                  (your package, to go back)
     (stock's Firmware Update lists only the .dat files right in \IC-705\,
     not in a folder under it)
         \IC-705\SHA256SUMS.txt
     and makes every folder ShackBox uses where missing (\SHACKBOX\ and
     its folders, \IC-705\APPS, \IC-705\SAT: CARD_FOLDERS below), as the
     radio does at each start. It asks before replacing a file that is
     already there and different, never touches any other file (your
     EEPROM backups, SETTINGS.BIN, WIFI.TXT, logs and recordings above
     all), never deletes anything, and reads every file back to check it.

It writes nothing outside the card folder you choose, apart from a private
temporary folder for make_dat.py's output, which it deletes. 705SDB40.dat
contains Icom's code: it is for your radio only, do not pass it on.

No FPGA.BIN is made any more: the radio starts on ShackBox's FPGA
(FPGATEST.BIN, fixed5; any other FPGATEST.BIN is refused transmit until
allowed at SET > Function > TX on Test FPGA), and stock's FPGA, for SET > Function > FPGA: Stock or
when FPGATEST.BIN does not start, loads from the radio's own flash. An
FPGA.BIN already on the card is left as it is. Python 3.8 or newer,
standard library only.

Exit status: 0 done (or dry run passed), 1 usage, 2 refused or failed.
"""
import argparse
import hashlib
import os
import platform
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent

# ------------------------------------------------------------------ what we know

# Icom packages ShackBox setup has been checked with, by SHA-256 of the whole
# file. Only facts about Icom's files (sizes, hashes), no Icom data.
KNOWN_PACKAGES = {
    "132383f8388641d02d0fadaccf9878d01a1960fa77a028328f0eb33dcfbc147b": dict(
        name="705E140.dat", region="E", version="1.40", size=12279020,
        fpga_sha256="723e9067ac935e7d73299377912a5f04b4f18525837e3b3cabea482c96cda240",
        fpga_size=348812),
}
# Icom packages setup can use but that have never been installed on a radio
# with ShackBox: accepted only with --untested (or its old name
# --japanese-untested), and said to be untested.
UNTESTED_PACKAGES = {
    "2522f62211ad5fdb313e793f94bb0574a22327660bdbde47ba9124f424114e45": dict(
        name="705J140.dat", region="J", version="1.40", size=12259086,
        fpga_sha256="723e9067ac935e7d73299377912a5f04b4f18525837e3b3cabea482c96cda240",
        fpga_size=348812),
    # 705E141.dat: bootstrap MD5 the stock one, FPGA.BIN, aux1, aux2, DSP and
    # WLAN parts byte-identical to 1.40's; only Icom's main program differs.
    # Its 705SDB40.dat (this hook.bin) checked on a computer, 2026-12-17.
    "707d40103806f15d757767c0859315200a58322b6f0e32a3e7c87d8467db74c6": dict(
        name="705E141.dat", region="E", version="1.41", size=12279020,
        fpga_sha256="723e9067ac935e7d73299377912a5f04b4f18525837e3b3cabea482c96cda240",
        fpga_size=348812),
}
# Packages without the aux1+aux2 group, a zeroed MD5 placeholder in its place
# (decoder/IC705_DAT_FORMAT.md): only a hook package made from one of these may
# read 'omitted_zero_placeholder' for the auxiliary check (the same list as
# hook/make_dat.py's AUX_OMITTED_PACKAGES).
AUX_OMITTED_PACKAGES = {"2522f62211ad5fdb313e793f94bb0574a22327660bdbde47ba9124f424114e45"}   # 705J140.dat
STOCK_BOOTSTRAP_MD5 = "9f97d0004c205a5d5bb247578098e153"   # hook/make_dat.py: E/J 1.40 and 1.41
PACKAGE_MAGIC = b"D\x00wU"
MAIN_SIZE = 0x9C0000                     # the IC-705's main domain (decoder/ic705_decode.py)
BOOT = 0x10000                           # the bootstrap, first 64 KiB of the main domain
HOOK_AT, HOOK_END = 0x5000, 0xFF00       # hook/make_dat.py
# the bootstrap bytes make_dat.py changes, besides the hook at HOOK_AT
HOOK_PATCHES = ((0x0088, 4), (0x4944, 4), (0x49BC, 8))
FLASH_IMAGE = 2 * 1024 * 1024            # the DSP/FPGA flash image (tools/dsp_split.py)
FPGA_PART = ("FPGA.BIN", 0x180000, 0x200000)  # tools/dsp_split.py PARTS
# The packet BBS's adventures (firmware/src/app/bbs_game.h): Zork I, II and III as released by
# Microsoft under the MIT licence on 2025-11-20 (github.com/historicalsource/zork1,
# zork2, zork3: COMPILED/), and that licence. In the user's own BBS folder: only these
# files, by their SHA-256.
GAMES = {
    "BBS/ZORK.LIC": "98a96c38494df4963951e32b81ec4effebe4c8a812ab8d9e7d185d59e86fe2fc",
    "BBS/ZORK1.Z3": "37084966477dff679282de42974b2077156b1bd68fad92a65d4ea94d8eb64d79",
    "BBS/ZORK2.Z3": "3ae7d5558943e9721f3e4b273c8a7faec1a03a604e1ae4ee1cde472c21cb24ac",
    "BBS/ZORK3.Z3": "b637a242865d059890184164ce8dec28554cc80901dcbf26c740b2d1ed0d4eb8",
}
CARD_FILES = ("BOOT.BIN", "APP.BIN", "DSPPROG.BIN", "WORLD.MAP", "FPGATEST.BIN")
# The FPGA the radio loads, its default: ShackBox's "fixed5" build of VA3BPF's Open705 FPGA
# design (MIT; branch fpga-fixed5). The only bitstream setup puts on a card as FPGATEST.BIN;
# the same pin as tools/release.py, tools/site_card.py and site/install/js/card.js.
FPGATEST_SHA256 = "30cca942ffe9130e79aa16b7bde6c0697637442d9c1a2e61fe381c67b72e20ec"
# A spare for comparison testing, \IC-705\FPGA\VA3BPF.BIN, when the release has it: VA3BPF's
# original, the FPGATEST.BIN of Open705 v0.3.0 (commit 5c13e93; the same file in 0.4.0 to
# 0.6.0). The radio never loads it from there: to test it, copy it over FPGATEST.BIN.
VA3BPF_SPARE = "FPGA/VA3BPF.BIN"
VA3BPF_SHA256 = "64aeef0a5acb592c26932a5cd38c5859d08ac113ad4afdc9a50e7f5200005f65"
# The JS8 app's dictionary, when the release has it (tools/release.py, docs/JS8.md): the app
# works without it.
JS8_DICT = "JS8JSC.BIN"
JS8_DICT_SHA256 = "174fe64bbdbcad5303ff48b644c06b9e9c1ff42acbbf1d09a1cb2d485535a667"
MAX_CARD = 32 * 1000 ** 3                # the IC-705 takes microSD/SDHC cards up to 32 GB
HOOK_DAT = {False: ("hook.bin", "705SDB40.dat"), True: ("hook_diag.bin", "705SDB4D.dat")}


# the user's own files on the card (the same list as tools/release.py's):
# shackbox-setup never writes, replaces or deletes them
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


# Every folder ShackBox uses on the card, in the order the radio makes them
# at each start where missing (src/fs/sd_paths.c): tools/card_folders.txt's
# list (tools/test_shackbox_setup.py checks it is). Made here too, so a
# card is ready before its first start.
CARD_FOLDERS = (
    "SHACKBOX", "SHACKBOX/MAPS", "SHACKBOX/SPLASH", "SHACKBOX/SSTV", "SHACKBOX/RECORD",
    "SHACKBOX/PICTURE", "SHACKBOX/NAVTEX", "SHACKBOX/BBS", "SHACKBOX/ACARS", "SHACKBOX/POCSAG",
    "SHACKBOX/AIS", "SHACKBOX/CONFIG", "SHACKBOX/LOGS", "SHACKBOX/LOGS/DMM", "SHACKBOX/LOGS/POTA",
    "SHACKBOX/LOGS/FOX", "SHACKBOX/THEMES", "SHACKBOX/LOGS/TRACK", "SHACKBOX/WINLINK", "SHACKBOX/MORSE",
    "SHACKBOX/DSC",
    "SHACKBOX/LOGS/BOOK", "SHACKBOX/LOGS/IMPORT", "SHACKBOX/CONFIG/TQ8",
    "SHACKBOX/FONTS", "SHACKBOX/ICONS", "SHACKBOX/CONFIG/SCAN",
    "IC-705/APPS", "IC-705/SAT", "SHACKBOX/XARA",
)


def make_folders(root, log):
    """Every folder of CARD_FOLDERS in the card @root, where missing. One
    there is left as it is; a file with a folder's name is left as it is
    (said, and the folders in it not made), as the radio does. The folders
    made, as a list."""
    made, blocked = [], []
    for rel in CARD_FOLDERS:
        if any(rel.startswith(b + "/") for b in blocked):
            continue
        p = inside(root, rel)
        if p.is_dir():
            continue
        if p.exists():
            log("   left as it is: \\%s is a file, not a folder (the radio says so too)" % rel.replace("/", "\\"))
            blocked.append(rel)
            continue
        p.mkdir()
        made.append(rel)
    if made:
        log("   made %d folder(s): %s" % (len(made), ", ".join("\\" + m.replace("/", "\\") for m in made)))
    return made


def is_private(rel):
    """True if @rel (a path on the card) is one of the user's private files."""
    if rel.replace("\\", "/").upper().removeprefix("IC-705/") in GAMES:    # ours, in the BBS folder
        return False
    parts = rel.replace("\\", "/").upper().split("/")
    return any(re.fullmatch(p, parts[-1]) for p in PRIVATE_NAMES) or bool(PRIVATE_DIRS & set(parts[:-1]))


class SetupError(Exception):
    """A reason to stop: the message says what is wrong and what to do."""


# ------------------------------------------------------------------ where things are

def find_tools(base=HERE):
    """The release's pieces next to this file: the release zip's layout
    (shackbox-setup.py, tools/, IC-705/) or the firmware repository's
    (tools/shackbox_setup.py, decoder/, hook/, build/card/IC-705/)."""
    layouts = [
        dict(decoder=base / "tools" / "decoder", make_dat=base / "tools" / "hook" / "make_dat.py",
             hook_dir=base / "tools" / "hook", dsp_split=base / "tools" / "dsp_split.py",
             card=base / "IC-705", sums=base / "SHA256SUMS.txt", top=base),
        dict(decoder=base.parent / "decoder", make_dat=base.parent / "hook" / "make_dat.py",
             hook_dir=base.parent / "hook", dsp_split=base / "dsp_split.py",
             card=base.parent / "build" / "card" / "IC-705", sums=None, top=base.parent),
    ]
    for t in layouts:
        if (t["decoder"] / "ic705_decode.py").is_file() and t["make_dat"].is_file():
            return t
    raise SetupError("cannot find tools/decoder and tools/hook next to %s: run it from the unzipped "
                     "ShackBox folder, with its files where the zip put them" % base)


def decoder(tools):
    """decoder/ic705_decode.py and extract_streams.py (sq6emm, MIT), imported from the release."""
    d = str(tools["decoder"])
    if d not in sys.path:
        sys.path.insert(0, d)
    import extract_streams
    import ic705_decode
    return extract_streams, ic705_decode


# ------------------------------------------------------------------ 1. the package

def u32(data, at):
    return struct.unpack_from("<I", data, at)[0]


def package_region(name, data):
    """'E', 'J' or None, from the header's version text, else from the file name."""
    m = re.match(rb"\d\.\d\d-([EJ])\d{3}\.\d\d", data[4:16])
    if m:
        return m.group(1).decode()
    m = re.fullmatch(r"705([EJ])\d{3}\.dat", Path(name).name, re.I)
    return m.group(1).upper() if m else None


def check_package(path, tools, untested_ok=False, known=None, untested=None, japanese_untested=False):
    """Check @path is an official IC-705 package ShackBox can use: one in
    @known, or one in @untested if @untested_ok (--untested; @japanese_untested
    is its old name). Returns (data, info); raises SetupError with the reason
    otherwise."""
    untested_ok = untested_ok or japanese_untested
    known = KNOWN_PACKAGES if known is None else known
    untested = UNTESTED_PACKAGES if untested is None else untested
    path = Path(path)
    if not path.is_file():
        raise SetupError("%s: no such file" % path)
    size = path.stat().st_size
    if not 1024 * 1024 <= size <= 64 * 1024 * 1024:
        raise SetupError("%s: %d bytes; Icom's IC-705 package is about 12 MB (705E140.dat: 12,279,020 "
                         "bytes). Pick the .dat file from Icom's download, not the zip or the folder" % (path, size))
    data = path.read_bytes()
    if data[:4] != PACKAGE_MAGIC:
        raise SetupError("%s: not an Icom IC-705 update package (no package header). Use the .dat file "
                         "from Icom's official IC-705 firmware download" % path)
    extract_streams, _ = decoder(tools)
    try:
        extract_streams.parse(data)
    except ValueError as e:
        raise SetupError("%s: the package's own checksums do not match (%s): the download is damaged "
                         "or the file was changed. Download it again from Icom" % (path, e))
    digest = hashlib.sha256(data).hexdigest()
    region = package_region(path.name, data)
    info = known.get(digest)
    if info:
        return data, dict(info, sha256=digest, tested=True)
    info = untested.get(digest)
    if info and info["region"] == region and u32(data, 0x38) == MAIN_SIZE \
            and bootstrap_md5(data, tools) == STOCK_BOOTSTRAP_MD5:
        if not untested_ok:
            raise SetupError("%s %s Only if you accept that, and have a full backup, run again with --untested%s"
                             % (path.name, untested_why(info), " (or its old name --japanese-untested)"
                                if region == "J" else ""))
        return data, dict(info, sha256=digest, tested=False)
    names = ", ".join(["%s (SHA-256 %s...)" % (v["name"], k[:16]) for k, v in known.items()]
                      + ["%s (SHA-256 %s..., untested)" % (v["name"], k[:16]) for k, v in untested.items()])
    raise SetupError(
        "%s: not a package version ShackBox setup knows (SHA-256 %s). It knows only: %s. A newer or older "
        "Icom version has not been checked with ShackBox's boot hook, and a wrong hook can leave a radio "
        "that does not start. Use 705E140.dat (1.40, export radios) if you have it. 705E141.dat (1.41, "
        "export radios) and 705J140.dat (1.40, Japanese radios) are accepted as UNTESTED packages with "
        "--untested: checked on a computer, not yet installed on a radio with ShackBox. Or wait for a "
        "ShackBox release that lists your version" % (path.name, digest, names))


def untested_why(info):
    """Why the untested package @info (from UNTESTED_PACKAGES) needs --untested."""
    if info["region"] == "J":
        return ("looks like the Japanese package (705J...). ShackBox has NEVER been tried on a Japanese radio "
                "or with this package: band limits, menus and the boot hook are unchecked.")
    return ("is Icom's version %s, UNTESTED: checked on a computer, not yet installed on a radio with "
            "ShackBox." % info["version"])


def bootstrap_md5(data, tools):
    """MD5 of the decoded 64 KiB bootstrap of package @data (the check make_dat.py makes)."""
    _, d = decoder(tools)
    boot, _ = d.feedback_reverse(data[0x64:0x64 + BOOT], 0x64)
    return hashlib.md5(boot).hexdigest()


# ------------------------------------------------------------------ 2. FPGA.BIN

def make_fpga(data, info, tools):
    """Not part of the run any more (FPGA.BIN is optional: stock's FPGA is in the
    radio's flash); kept, with its checks, for whoever makes FPGA.BIN by hand.
    FPGA.BIN from package @data: decode the DSP part to the 2 MiB flash image
    (as decoder/ic705_decode.py does) and cut the bitstream out (as tools/dsp_split.py does)."""
    extract_streams, d = decoder(tools)
    parts = {p["name"]: p for p in extract_streams.parse(data)["parts"]}
    dsp = parts["dsp"]
    cipher = data[dsp["offset"]:dsp["offset"] + dsp["size"]]
    iv = ((cipher[0] ^ 255) - 0x4B) & 255
    stream, _ = d.feedback_decode(cipher, 0x64, iv)
    try:
        image, _ = d.lzss_decode(stream, dsp["target_size_field"])
    except ValueError as e:
        raise SetupError("the package's DSP/FPGA image does not decode (%s)" % e)
    if len(image) != FLASH_IMAGE:
        raise SetupError("the package's DSP/FPGA image is %d bytes, not 2 MiB" % len(image))
    name, start, end = FPGA_PART
    tag = image[start:start + 8]
    if not re.fullmatch(rb"\d{8}", tag):
        raise SetupError("no FPGA bitstream tag at %#x in the package's DSP/FPGA image" % start)
    fpga = image[start + 8:end].rstrip(b"\xff")
    if not fpga:
        raise SetupError("the FPGA bitstream in the package is empty")
    want = info.get("fpga_sha256")
    if want and hashlib.sha256(fpga).hexdigest() != want:
        raise SetupError("FPGA.BIN made from %s is not the expected one (SHA-256 %s); nothing written"
                         % (info["name"], hashlib.sha256(fpga).hexdigest()))
    return fpga, tag.decode()


# ------------------------------------------------------------------ 3. the hook package

def run_make_dat(package, hook, out, tools):
    """Open705's hook/make_dat.py, as hook/build.sh runs it. Returns its output text."""
    r = subprocess.run([sys.executable, str(tools["make_dat"]), str(package), str(hook), str(out)],
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT, universal_newlines=True)
    if r.returncode != 0 or not Path(out).is_file():
        raise SetupError("make_dat.py refused or failed, no hook package made:\n  " + r.stdout.strip())
    return r.stdout.strip()


def check_hook_package(orig, new, hook, tools, stock_md5=None, aux_omitted=None):
    """Independent check of a hook package @new made from @orig with @hook:
    returns [] if good, else the reasons. Everything outside the main domain
    is unchanged; inside it only the bootstrap's four patched places differ;
    the hook in it is @hook; its checksums hold, every container check True
    (the auxiliary one may read 'omitted_zero_placeholder' only if @orig's
    SHA-256 is in @aux_omitted, AUX_OMITTED_PACKAGES by default)."""
    extract_streams, d = decoder(tools)
    stock_md5 = stock_md5 or STOCK_BOOTSTRAP_MD5
    aux_omitted = AUX_OMITTED_PACKAGES if aux_omitted is None else aux_omitted
    why = []
    if len(new) != len(orig):
        return ["its size differs from the package's (%d, %d)" % (len(new), len(orig))]
    try:
        container = extract_streams.parse(new)["checks"]
    except ValueError as e:
        why.append("its checksums do not hold (%s)" % e)
    else:
        no_aux_ok = hashlib.sha256(orig).hexdigest() in aux_omitted
        if any(v is not True and not (k == "auxiliary" and v == "omitted_zero_placeholder" and no_aux_ok)
               for k, v in container.items()):
            why.append("its container checks do not all hold (%s); only a package known to have no aux "
                       "parts (705J140.dat 1.40) may read omitted_zero_placeholder" % container)
    main = u32(orig, 0x38)
    lo, hi = 0x64, 0x64 + main + 16          # main domain and its MD5
    if new[:lo] != orig[:lo] or new[hi:] != orig[hi:]:
        why.append("bytes outside the bootstrap's domain changed (header, aux, DSP or WLAN)")
    if HOOK_AT + len(hook) > HOOK_END:
        why.append("the hook is %d bytes, more than the room for it" % len(hook))
    ob, oiv = d.feedback_reverse(orig[lo:lo + BOOT], 0x64)
    nb, niv = d.feedback_reverse(new[lo:lo + BOOT], 0x64)
    if hashlib.md5(ob).hexdigest() != stock_md5:
        why.append("the package's own bootstrap is not the stock one")
    obody, _ = d.feedback_decode(orig[lo:lo + main], 0x64, oiv)
    nbody, _ = d.feedback_decode(new[lo:lo + main], 0x64, niv)
    if nbody[:BOOT] != nb:
        why.append("the new bootstrap does not decode the same both ways")
    if obody[BOOT:] != nbody[BOOT:]:
        why.append("the firmware after the bootstrap changed")
    allowed = set()
    for at, n in HOOK_PATCHES + ((HOOK_AT, len(hook)),):
        allowed.update(range(at, at + n))
    changed = [i for i in range(BOOT) if ob[i] != nb[i]]
    stray = [i for i in changed if i not in allowed]
    if stray:
        why.append("%d bootstrap bytes changed outside the hook's places (first at %#x)" % (len(stray), stray[0]))
    if nb[HOOK_AT:HOOK_AT + len(hook)] != hook:
        why.append("the hook in the package is not this release's hook.bin")
    return why


def make_hook_package(pkg_path, data, tools, diag=False, runner=run_make_dat):
    """(name, bytes, make_dat's line) of the hook package made from the package at @pkg_path."""
    hook_name, dat_name = HOOK_DAT[diag]
    hook_path = tools["hook_dir"] / hook_name
    if not hook_path.is_file():
        raise SetupError("%s is missing from this release (tools/hook/%s)" % (hook_name, hook_name))
    hook = hook_path.read_bytes()
    with tempfile.TemporaryDirectory(prefix="shackbox-setup-") as tmp:
        out = Path(tmp) / dat_name
        line = runner(Path(pkg_path), hook_path, out, tools)
        new = out.read_bytes()
    why = check_hook_package(data, new, hook, tools)
    if why:
        raise SetupError("the hook package failed its check, nothing written:\n  " + "\n  ".join(why))
    return dat_name, new, line


# ------------------------------------------------------------------ 4. the card

def detect_fs(folder):
    """(file system name or None, volume root) of the drive holding @folder."""
    folder = os.path.abspath(folder)
    system = platform.system()
    try:
        if system == "Windows":
            import ctypes
            k = ctypes.windll.kernel32
            root = ctypes.create_unicode_buffer(261)
            if not k.GetVolumePathNameW(folder, root, 261):
                return None, folder
            fs = ctypes.create_unicode_buffer(261)
            if not k.GetVolumeInformationW(root.value, None, 0, None, None, None, fs, 261):
                return None, root.value
            return fs.value, root.value
        if system == "Darwin":
            out = subprocess.run(["/sbin/mount"], stdout=subprocess.PIPE, universal_newlines=True).stdout
            best = ("", None)
            for line in out.splitlines():
                m = re.match(r".* on (.*) \(([^,)]+)", line)
                if m and (folder == m.group(1) or folder.startswith(m.group(1).rstrip("/") + "/")) \
                        and len(m.group(1)) > len(best[0]):
                    best = (m.group(1), m.group(2))
            if best[1] == "msdos":
                r = subprocess.run(["diskutil", "info", best[0]], stdout=subprocess.PIPE,
                                   universal_newlines=True).stdout
                if "FAT32" in r:
                    return "FAT32", best[0]
            return best[1], best[0] or "/"
        best = ("", None)
        with open("/proc/self/mounts") as f:
            for line in f:
                p = line.split()
                if len(p) < 3:
                    continue
                mnt = p[1].replace("\\040", " ")
                if (folder == mnt or folder.startswith(mnt.rstrip("/") + "/")) and len(mnt) >= len(best[0]):
                    best = (mnt, p[2])
        return best[1], best[0] or "/"
    except (OSError, AttributeError, ValueError):
        return None, folder


def system_drive_roots():
    roots = {os.path.abspath(os.sep)}
    if platform.system() == "Windows":
        roots.add(os.path.abspath(os.environ.get("SystemDrive", "C:") + "\\"))
    return {r.lower() for r in roots}


def check_card(root, any_folder=False, detect=detect_fs, usage=shutil.disk_usage):
    """Check the card at @root. Returns warnings; raises SetupError for a card
    the radio cannot boot from, or a folder that is not a card."""
    root = Path(root)
    if not root.is_dir():
        raise SetupError("%s: no such folder. Give the SD card's drive (E:\\) or mount point "
                         "(/Volumes/NO NAME, /media/you/CARD)" % root)
    warn = []
    fs, vol = detect(str(root))
    if any_folder:
        warn.append("--any-folder: not checked as an SD card (file system %s); copy the IC-705 folder "
                    "to a FAT32 card's top level yourself" % (fs or "unknown"))
        return warn
    if os.path.abspath(str(vol)).lower() in system_drive_roots():
        raise SetupError("%s is on your system disk (%s), not an SD card. Pick the card's drive; "
                         "to write into an ordinary folder on purpose, add --any-folder" % (root, vol))
    f = (fs or "").lower()
    if f == "fat32":
        pass
    elif f in ("vfat", "msdos"):
        warn.append("file system %s: FAT, but FAT32 or FAT16 cannot be told apart here; the radio "
                    "needs FAT32 (or FAT16)" % fs)
    elif f in ("fat", "fat16"):
        warn.append("file system FAT16: the boot hook reads it, but Icom and ShackBox expect FAT32; "
                    "format the card FAT32 if anything fails")
    elif not f:
        raise SetupError("cannot tell the file system of %s. Format the card FAT32 and try again, or add "
                         "--any-folder to write into an ordinary folder" % root)
    else:
        raise SetupError("%s is %s. The radio boots only from FAT32 (or FAT16). Format the card FAT32 "
                         "(cards over 32 GB come as exFAT; see INSTALL.md, 'The card')" % (root, fs))
    try:
        total = usage(str(root)).total
        if total > MAX_CARD:
            warn.append("the card holds %.0f GB: the IC-705 takes cards up to 32 GB; a larger card may "
                        "not work" % (total / 1e9))
    except OSError:
        pass
    return warn


def inside(root, rel):
    """@root/@rel, refused if it would leave @root."""
    root = Path(os.path.realpath(str(root)))
    p = Path(os.path.realpath(str(root / rel)))
    if p != root and root not in p.parents:
        raise SetupError("refusing to write %s: outside the card folder %s" % (p, root))
    return p


def read_sums(path):
    sums = {}
    for line in Path(path).read_text().splitlines():
        m = re.fullmatch(r"([0-9a-f]{64}) [ *](.+)", line.strip())
        if m:
            sums[m.group(2)] = m.group(1)
    return sums


APPS_DIR = "APPS"                       # \IC-705\APPS\NAME.BIN: the apps (docs/APPS.md)
APP_NAME = re.compile(r"[A-Z0-9_-]{1,8}\.BIN")
APP_MIN, APP_MAX = 0x20010200, 0x20700000   # where an app may load (src/board/ic705/board.h)


def app_reasons(data):
    """Why @data is not an app as the radio takes one (its header, app block
    and image CRC, as src/lib/app_image.c checks them): "" if it is."""
    if len(data) < 512 + 4:
        return "too short for an app"
    magic, version, load, size, entry, image_crc, header_crc = struct.unpack_from("<8s6I", data)
    if magic != b"IC705SDB":
        return "no mkboot header (IC705SDB)"
    if version != 1 or zlib.crc32(data[:28]) != header_crc:
        return "its header is damaged"
    if size != len(data) - 512:
        return "its size differs from its header's"
    if (load & 511 or load < APP_MIN or load > APP_MAX or size > APP_MAX - load
            or entry < load or entry >= load + size or entry & 3):
        return "its load address is out of range for an app"
    block = data[64:112]
    if block[:8] != b"SBXAPP1\0":
        return "not a ShackBox app (no app block)"
    if zlib.crc32(block[:44]) != struct.unpack_from("<I", block, 44)[0]:
        return "its app block is damaged"
    for text in (block[8:24], block[24:40]):
        t = text.rstrip(b"\0")
        if not t or len(t) > 15 or b"\0" in t or any(c < 0x20 or c > 0x7E for c in t):
            return "its app name or version is not readable"
    if struct.unpack_from("<I", block, 40)[0] & ~1:
        return "its app block has flags this ShackBox does not know"
    if zlib.crc32(data[512:]) != image_crc:
        return "its image CRC is wrong"
    return ""


def release_files(tools, splash=None):
    """{name in \\IC-705\\: bytes} of the release's own card files, checked against SHA256SUMS.txt."""
    card = tools["card"]
    sums = read_sums(tools["sums"]) if tools.get("sums") and Path(tools["sums"]).is_file() else None
    files = {}
    for n in CARD_FILES:
        p = card / n
        if not p.is_file():
            raise SetupError("%s is missing from this release (%s)" % (n, p))
        data = p.read_bytes()
        if sums is not None and sums.get("IC-705/" + n) != hashlib.sha256(data).hexdigest():
            raise SetupError("%s does not match the release's SHA256SUMS.txt: the download or unzip is "
                             "damaged. Download the release again" % n)
        files[n] = data
    digest = hashlib.sha256(files["FPGATEST.BIN"]).hexdigest()
    if digest != FPGATEST_SHA256:
        why = "" if digest != VA3BPF_SHA256 else (" (it is VA3BPF's original, which goes on the card only as "
                                                  "the spare %s)" % VA3BPF_SPARE)
        raise SetupError("FPGATEST.BIN in this release is not the Open705 FPGA ShackBox ships (fixed5, SHA-256 "
                         "%s)%s: refused. Download the release again" % (FPGATEST_SHA256, why))
    spare = card / VA3BPF_SPARE
    if spare.is_file() or (sums is not None and "IC-705/" + VA3BPF_SPARE in sums):
        if not spare.is_file():
            raise SetupError("%s is missing from this release (%s)" % (VA3BPF_SPARE, spare))
        data = spare.read_bytes()
        if sums is not None and sums.get("IC-705/" + VA3BPF_SPARE) != hashlib.sha256(data).hexdigest():
            raise SetupError("%s does not match the release's SHA256SUMS.txt (or is not in it): the download "
                             "or unzip is damaged. Download the release again" % VA3BPF_SPARE)
        if hashlib.sha256(data).hexdigest() != VA3BPF_SHA256:
            raise SetupError("%s in this release is not VA3BPF's original Open705 FPGA (SHA-256 %s): refused. "
                             "Download the release again" % (VA3BPF_SPARE, VA3BPF_SHA256))
        files[VA3BPF_SPARE] = data
    jsc = card / JS8_DICT
    if jsc.is_file() or (sums is not None and "IC-705/" + JS8_DICT in sums):
        if not jsc.is_file():
            raise SetupError("%s is missing from this release (%s)" % (JS8_DICT, jsc))
        data = jsc.read_bytes()
        if sums is not None and sums.get("IC-705/" + JS8_DICT) != hashlib.sha256(data).hexdigest():
            raise SetupError("%s does not match the release's SHA256SUMS.txt (or is not in it): the download "
                             "or unzip is damaged. Download the release again" % JS8_DICT)
        if hashlib.sha256(data).hexdigest() != JS8_DICT_SHA256:
            raise SetupError("%s in this release is not the JS8 dictionary the app takes (SHA-256 %s): refused. "
                             "Download the release again" % (JS8_DICT, JS8_DICT_SHA256))
        files[JS8_DICT] = data
    for n, pin in GAMES.items():            # a release before rc.3 has none
        p = card / n
        if not p.is_file() and (sums is None or "IC-705/" + n not in sums):
            continue
        if not p.is_file():
            raise SetupError("%s is missing from this release (%s)" % (n, p))
        data = p.read_bytes()
        if hashlib.sha256(data).hexdigest() != pin or (sums is not None and sums.get("IC-705/" + n) != pin):
            raise SetupError("%s in this release is not the file ShackBox ships (SHA-256 %s): the download or "
                             "unzip is damaged. Download the release again" % (n, pin))
        files[n] = data
    apps = card / APPS_DIR
    names = set(p.name for p in apps.iterdir() if p.is_file()) if apps.is_dir() else set()
    if sums is not None:
        names |= set(k[len("IC-705/APPS/"):] for k in sums if k.startswith("IC-705/APPS/"))
    for n in sorted(names):
        rel = APPS_DIR + "/" + n
        if not APP_NAME.fullmatch(n) or n in ("APP.BIN", "BOOT.BIN"):
            raise SetupError("%s in this release: not an app's file name (APPS/NAME.BIN, NAME 1 to 8 of "
                             "A-Z 0-9 _ -)" % rel)
        p = apps / n
        if not p.is_file():
            raise SetupError("%s is missing from this release (%s)" % (rel, p))
        data = p.read_bytes()
        if sums is not None and sums.get("IC-705/" + rel) != hashlib.sha256(data).hexdigest():
            raise SetupError("%s does not match the release's SHA256SUMS.txt (or is not in it): the download "
                             "or unzip is damaged. Download the release again" % rel)
        why = app_reasons(data)
        if why:
            raise SetupError("%s in this release is not an app ShackBox takes: %s" % (rel, why))
        files[rel] = data
    if splash:
        data = Path(splash).read_bytes()
        if data[:2] != b"BM":
            raise SetupError("%s is not a BMP picture (480 x 272 BMP for SPLASH.BMP)" % splash)
        files["SPLASH.BMP"] = data
    return files


def plan(root, files):
    """[(relative path, bytes, state)] with state new / same / replace."""
    out = []
    for rel, data in files:
        if is_private(rel):
            raise SetupError("refusing to write %s: it is the user's private file (EEPROM backup, settings, "
                             "Wi-Fi, logs, recordings), never touched" % rel)
        p = inside(root, rel)
        if not p.exists():
            state = "new"
        elif p.is_file() and p.read_bytes() == data:
            state = "same"
        else:
            state = "replace"
        out.append((rel, data, state))
    return out


def write_card(root, steps, log):
    """Write the planned files and read each back. Raises SetupError on a mismatch."""
    for rel, data, state in steps:
        if state == "same":
            continue
        if is_private(rel):
            raise SetupError("refusing to write %s: the user's private file" % rel)
        p = inside(root, rel)
        p.parent.mkdir(parents=True, exist_ok=True)
        tmp = inside(root, rel + ".part")
        with open(str(tmp), "wb") as f:
            f.write(data)
            f.flush()
            os.fsync(f.fileno())
        os.replace(str(tmp), str(p))
        log("   wrote %-28s %9d bytes" % (rel, len(data)))
    bad = []
    for rel, data, _ in steps:
        got = inside(root, rel).read_bytes()
        if hashlib.sha256(got).digest() != hashlib.sha256(data).digest():
            bad.append(rel)
    if bad:
        raise SetupError("read back differs for %s: the card may be failing or was removed. Format it, "
                         "or try another card" % ", ".join(bad))


# ------------------------------------------------------------------ talking to the user

class Ui:
    """Console prompts; the GUI subclass uses tkinter dialogs."""

    def __init__(self, interactive):
        self.interactive = interactive
        self.lines = []

    def log(self, text=""):
        self.lines.append(text)
        print(text)

    def ask_path(self, question, folder=False):
        if not self.interactive:
            return None
        try:
            a = input(question + " ").strip().strip('"').strip("'")
        except EOFError:
            return None
        return a or None

    def confirm(self, question):
        if not self.interactive:
            return False
        try:
            return input(question + " [y/N] ").strip().lower() in ("y", "yes")
        except EOFError:
            return False

    def done(self, ok):
        pass


class GuiUi(Ui):
    def __init__(self):
        super().__init__(True)
        import tkinter
        from tkinter import filedialog, messagebox
        self.tk, self.fd, self.mb = tkinter, filedialog, messagebox
        self.root = tkinter.Tk()
        self.root.withdraw()

    def ask_path(self, question, folder=False):
        self.mb.showinfo("ShackBox setup", question)
        if folder:
            p = self.fd.askdirectory(title=question)
        else:
            p = self.fd.askopenfilename(title=question, filetypes=[("Icom package", "*.dat"), ("All", "*")])
        return p or None

    def confirm(self, question):
        return self.mb.askyesno("ShackBox setup", question)

    def done(self, ok):
        w = self.tk.Toplevel(self.root)
        w.title("ShackBox setup: " + ("done" if ok else "stopped"))
        t = self.tk.Text(w, width=100, height=40)
        t.insert("end", "\n".join(self.lines))
        t.pack(fill="both", expand=True)
        self.tk.Button(w, text="Close", command=self.root.destroy).pack()
        w.protocol("WM_DELETE_WINDOW", self.root.destroy)
        self.root.mainloop()


NEXT_STEPS = r"""
Next steps (INSTALL.md has them in full, with pictures):

  1. Eject the card safely, put it in the radio (power off).
  2. Full battery or a steady DC supply. Then on the radio:
       MENU > SET > SD Card > Firmware Update, choose {dat}, confirm.
     Do not touch the radio or its power while it updates. It restarts
     into Icom's stock firmware when done.
  3. POWER DOWN FULLY: switch off, and unplug the USB cable and the DC
     supply. Icom's firmware never fully switches off while either is
     plugged in.
  4. Tap POWER (a SHORT press): ShackBox starts. If Icom's firmware starts
     instead: battery off for about 30 seconds, then tap POWER again.
  5. Check your way back once: switch off, switch on HOLDING POWER (about
     half a second): Icom's stock firmware starts. Then power down fully
     and tap POWER again.
  6. Copy the EEPROM backup ShackBox made at its first start
     (\IC-705\EEPR705.BIN, EEPR706.BIN) off the card (INSTALL.md, step 4).

After every update by card reader: power down fully and tap POWER again.
Transmit is OFF until you turn it on, then stays as you left it; Max TX
Power 100 % (INSTALL.md, step 9, before you turn it on). ShackBox starts on its FPGA (FPGATEST.BIN: ShackBox's fixed5
build of VA3BPF's Open705 FPGA) and transmits on it; with any other
FPGATEST.BIN transmit is refused until you allow it at SET > Function >
TX on Test FPGA. To use stock's FPGA, choose
SET > Function > FPGA: Stock and restart. To compare with VA3BPF's original
FPGA (\IC-705\FPGA\VA3BPF.BIN, when on the card), copy it over
\IC-705\FPGATEST.BIN and restart; copy fixed5 back the same way
(INSTALL.md).

To go back to stock completely: MENU > SET > SD Card > Firmware Update,
choose {stock} (it is on the card in \IC-705\).
"""


# ------------------------------------------------------------------ the whole run

def run(a, ui, tools=None, known=None, runner=run_make_dat, detect=detect_fs, usage=shutil.disk_usage):
    tools = tools or find_tools()
    log = ui.log
    log("ShackBox setup%s" % (" (dry run: nothing is written to the card)" if a.dry_run else ""))
    log("ShackBox is not made, supported or endorsed by Icom. You use it at your own risk.")

    package = a.package or ui.ask_path("Icom's official IC-705 package (705E140.dat, from Icom's website):")
    if not package:
        raise SetupError("no package given (--package 705E140.dat)")
    log("\n1. Checking %s" % package)
    data, info = check_package(package, tools, getattr(a, "untested", False)
                               or getattr(a, "japanese_untested", False), known)
    if info["tested"]:
        log("   %s, version %s (%s): known, SHA-256 %s" % (info["name"], info["version"], info["region"],
                                                           info["sha256"]))
    else:
        log("   %s, version %s (%s): NOT TESTED (--untested): checked on a computer, not yet installed on "
            "a radio with ShackBox. SHA-256 %s" % (Path(package).name, info["version"], info["region"],
                                                   info["sha256"]))

    log("\n2. Making the hook package (this takes a minute or two)")
    dat_name, dat, line = make_hook_package(package, data, tools, a.diag, runner)
    log("   make_dat.py: " + line.splitlines()[-1] if line else "   make_dat.py: done")
    log("   check: only the hook's four places in the bootstrap differ from your package: OK")

    root = a.card or ui.ask_path("The SD card's drive or folder (for example E:\\ or /Volumes/NO NAME):",
                                 folder=True)
    if not root:
        raise SetupError("no card given (--card E:\\)")
    root = Path(root)
    if root.name.upper() == "IC-705":
        root = root.parent
    log("\n3. The card: %s" % root)
    for w in check_card(root, a.any_folder, detect, usage):
        log("   warning: " + w)
    files = [("IC-705/" + n, d) for n, d in release_files(tools, a.splash).items()]
    log("   FPGATEST.BIN: ShackBox's fixed5 build of VA3BPF's Open705 FPGA, SHA-256 as pinned; no FPGA.BIN "
        "needed (stock's is in the radio)")
    if any(rel == "IC-705/" + VA3BPF_SPARE for rel, _ in files):
        log("   FPGA\\VA3BPF.BIN: VA3BPF's original FPGA, a spare for comparison testing, SHA-256 as pinned")
    if any(rel == "IC-705/" + JS8_DICT for rel, _ in files):
        log("   JS8JSC.BIN: the JS8 app's dictionary, SHA-256 as pinned (JS8 works without it: delete it if you like)")
    files.append(("IC-705/" + dat_name, dat))   # stock lists only \IC-705\*.dat
    stock_name = info["name"] if info["tested"] else Path(package).name
    if not a.no_stock_copy:
        files.append(("IC-705/" + stock_name, data))
    sums = "".join("%s  %s\n" % (hashlib.sha256(d).hexdigest(), rel[len("IC-705/"):]) for rel, d in files)
    files.append(("IC-705/SHA256SUMS.txt", sums.encode()))
    steps = plan(root, files)
    need = sum(len(d) for _, d, s in steps if s != "same")
    try:
        free = usage(str(root)).free
        if need > free:
            raise SetupError("the card has %d bytes free, %d are needed" % (free, need))
    except OSError:
        pass
    for rel, d, state in steps:
        log("   %-8s %-30s %9d bytes" % (state, "\\" + rel.replace("/", "\\"), len(d)))
    replace = [rel for rel, _, s in steps if s == "replace"]
    if a.dry_run:
        log("\nDry run: everything checked, nothing written.")
        return 0
    if replace and not a.yes:
        if not ui.confirm("%d file(s) on the card will be replaced: %s. Replace them?"
                          % (len(replace), ", ".join(replace))):
            raise SetupError("not replacing files already on the card; nothing written (add --yes "
                             "to replace them)")
    log("\n4. Writing and reading back")
    write_card(root, steps, log)
    log("   every file read back and matches; \\IC-705\\SHA256SUMS.txt lists them")
    make_folders(root, log)
    log(NEXT_STEPS.format(dat=dat_name, stock=stock_name if not a.no_stock_copy else "705E140.dat (copy it there)"))
    if not info["tested"]:
        log("REMEMBER: %s has never been tried on a radio with ShackBox. Make the full backup first."
            % Path(package).name)
    return 0


def parse_args(argv):
    ap = argparse.ArgumentParser(prog="shackbox-setup", description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--package", help="your official Icom package, 705E140.dat")
    ap.add_argument("--card", help="the SD card's drive or mount point (E:\\, /Volumes/NO NAME)")
    ap.add_argument("--dry-run", action="store_true", help="check everything, write nothing")
    ap.add_argument("--yes", action="store_true", help="replace files already on the card without asking")
    ap.add_argument("--splash", help="your own 480 x 272 BMP as SPLASH.BMP")
    ap.add_argument("--diag", action="store_true",
                    help="make the diagnostic hook package 705SDB4D.dat instead (blinks why on the POWER LED)")
    ap.add_argument("--untested", "--japanese-untested", dest="untested", action="store_true",
                    help="accept an untested package (705E141.dat 1.41, 705J140.dat 1.40): checked on a "
                         "computer, not yet installed on a radio with ShackBox")
    ap.add_argument("--no-stock-copy", action="store_true",
                    help="do not copy your package to \\IC-705\\ (it is there to go back to stock)")
    ap.add_argument("--any-folder", action="store_true",
                    help="write into any folder, not checked as an SD card (copy it to the card yourself)")
    ap.add_argument("--gui", action="store_true", help="use file pickers and dialogs (needs tkinter)")
    return ap.parse_args(argv)


def main(argv=None, **inject):
    a = parse_args(argv)
    if a.gui or (sys.stdin is None and not (a.package and a.card)):
        try:
            ui = GuiUi()
        except Exception as e:                      # no tkinter, no display
            print("shackbox-setup: no GUI (%s); using the console" % e, file=sys.stderr)
            ui = Ui(sys.stdin is not None and sys.stdin.isatty())
    else:
        ui = Ui(sys.stdin is not None and sys.stdin.isatty())
    try:
        status = run(a, ui, **inject)
    except SetupError as e:
        ui.log("\nshackbox-setup: stopped: %s" % e)
        ui.done(False)
        return 2
    ui.done(True)
    return status


if __name__ == "__main__":
    sys.exit(main())
