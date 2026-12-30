#!/usr/bin/env python3
"""The ShackBox SDK's one tool (docs/MAKE_AN_APP.md).

    python3 sdk.py compiler                 get the free ARM compiler (once)
    python3 sdk.py new MYAPP --maker NAME   a new app, in the folder MYAPP
    python3 sdk.py build MYAPP              make MYAPP/build/MYAPP.BIN
    python3 sdk.py test MYAPP               run it on this PC, with pictures
    python3 sdk.py copy MYAPP CARD          put it on the radio's SD card

On Windows type "py" for "python3". Nothing but Python 3.8 or later and that
compiler is needed; "test" needs Linux (on Windows: WSL) and gcc.

An app is a folder: its C files, app.json (its name, version and maker) and
test.txt (what "test" does). The SDK is receive only: there is no transmit
in its headers, and "build" and "copy" refuse an app marked as a
transmitter. That is a promise between us, not a lock: an app has full
control of the radio's hardware. Only run apps from people you trust.
"""
import argparse
import hashlib
import json
import os
import platform
import re
import shutil
import struct
import subprocess
import sys
import tarfile
import urllib.request
import wave
import zipfile
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent
EXE = ".exe" if os.name == "nt" else ""
PY = "py" if os.name == "nt" else "python3"    # how one starts Python here
PREFIX = "arm-none-eabi-"
LOAD = 0x20010400               # where an app starts in the radio's memory
ROOM = 0x20700000 - LOAD        # what there is for its program and data
APP_F_TX = 1                    # the header's transmit mark (lib/app_image.h)

# the compiler ShackBox is made with (GCC 9.3.1), as xPack packs it for
# every system (github.com/xpack-dev-tools, free software); each file's
# SHA-256 is xPack's own
GCC_URL = ("https://github.com/xpack-dev-tools/arm-none-eabi-gcc-xpack/releases/download/v9.3.1-1.4/"
           "xpack-arm-none-eabi-gcc-9.3.1-1.4-")
GCC_FILES = {
    "linux-x64": ("linux-x64.tar.gz", "720dd38a6abadc0286f2b3c8dbc7239c7dbfdd64bc052345d149657e5478b914"),
    "linux-arm64": ("linux-arm64.tar.gz", "c75c5f0a2bd44cf5304762977d7057956ba5976be1cad73e7f218a55f6e06495"),
    "darwin-x64": ("darwin-x64.tar.gz", "fa0882dca6eb28818896fcc892efe015a2e3aac06a9c183bb443223ac2a1512b"),
    "win32-x64": ("win32-x64.zip", "ed886282a17378996b84e553d40dd2029c76b428e4ce8bca45d15a098bc32125"),
}

# not in the SDK, and what to use for it
INSTEAD = {
    "printf": "say() in remote.h (the USB console)", "puts": "say() in remote.h", "putchar": "say() in remote.h",
    "sprintf": "format() in lib.h", "snprintf": "format() in lib.h", "strcat": "format() in lib.h",
    "malloc": "a static array", "calloc": "a static array", "realloc": "a static array", "free": "a static array",
    "fopen": "kit_file.h", "fread": "kit_file.h", "fwrite": "kit_file.h", "fclose": "kit_file.h",
    "sleep": "count the calls of update()", "usleep": "count the calls of update()",
    "atoi": "parse_number() in remote.h", "strtol": "parse_number() in remote.h",
    "main": "app_def in app_kit.h",
}
# own/, code of the app's on a task of its own (kit_task.h): what of the SDK it may call besides lib.h's and the maths
OWN_MAIN = "own_main"
OWN_MAY = re.compile(r"kit_(task_\w+|ms|lock|unlock|clock|file_\w+)$")
OWN_FRAME = 2048                # bytes of stack one function of it may take: half of what kit_task.h keeps free
OWN_FLAGS = ["-Wframe-larger-than=%d" % OWN_FRAME, "-Werror=frame-larger-than=%d" % OWN_FRAME, "-Werror=vla", "-Werror=alloca"]
TRANSMIT = re.compile(r"_tx(_|$)|^tx_|^gen_tx|^radio_want_tx|_ptt|^cw_key|^sbx_cw_(send|tick)")


class Stop(Exception):
    """what went wrong, for the person at the keyboard"""


def settings():
    try:
        return json.loads((HERE / "sdk.json").read_text(encoding="utf-8"))
    except FileNotFoundError:           # in ShackBox's repository: only "compiler" works there
        raise Stop("this is not an unpacked SDK (no sdk.json): unpack the zip and work in its folder")


def printable(text, most):
    return isinstance(text, str) and 1 <= len(text) <= most and all(" " <= c <= "~" for c in text)


def check_name(name):
    if not isinstance(name, str) or not re.fullmatch(r"[A-Z][A-Z0-9]{0,7}", name):
        raise Stop("the app's name must be 1 to 8 capital letters and digits, a letter first: MYAPP")
    return name


def check_maker(maker):
    if not printable(maker, 31) or not maker.strip() or maker != maker.strip():
        raise Stop('app.json needs "maker": who made the app, 1 to 31 plain characters. A call sign is fine.')
    if "shackbox" in re.sub(r"[^a-z0-9]", "", maker.lower()):
        raise Stop('the maker is you, not ShackBox: the radio shows "by %s" next to the app' % maker)
    return maker


def app_of(folder):
    """(folder, its app.json) of the app in @folder"""
    folder = Path(folder).resolve()
    try:
        app = json.loads((folder / "app.json").read_text(encoding="utf-8"))
    except FileNotFoundError:
        raise Stop("%s is not an app: it has no app.json" % folder)
    except ValueError as e:
        raise Stop("%s: %s" % (folder / "app.json", e))
    if not isinstance(app, dict):
        raise Stop("%s: it should look like the template's" % (folder / "app.json"))
    for key in app:
        if re.search(r"tx|transmit", key.lower()):
            raise Stop('app.json asks for "%s": the SDK is receive only' % key)
        if key not in ("name", "version", "maker"):
            raise Stop('app.json: "%s" is not known here (name, version, maker)' % key)
    check_name(app.get("name"))
    check_maker(app.get("maker"))
    if not printable(app.get("version"), 15):
        raise Stop('app.json needs "version", 1 to 15 characters: "0.1"')
    return folder, app


# ------------------------------------------------------------ the compiler

def system():
    machine = platform.machine().lower()
    kind = "arm64" if machine in ("arm64", "aarch64") else "x64" if machine in ("x86_64", "amd64") else machine
    if sys.platform == "darwin":
        return "darwin-x64"             # an Apple chip runs it through Rosetta
    if os.name == "nt":
        return "win32-x64"
    return "linux-" + kind


def find_compiler():
    """the folder with arm-none-eabi-gcc, or None: SHACKBOX_GCC, the SDK's own, the PATH"""
    places = [Path(os.environ["SHACKBOX_GCC"])] if os.environ.get("SHACKBOX_GCC") else []
    places += sorted((HERE / "compiler").glob("*/bin")) + sorted((HERE / "compiler").glob("*/*/bin"))
    for p in places:
        if (p / (PREFIX + "gcc" + EXE)).is_file():
            return p
    found = shutil.which(PREFIX + "gcc")
    return Path(found).parent if found else None


def need_compiler():
    where = find_compiler()
    if not where:
        raise Stop("there is no ARM compiler yet. Get it once with: %s sdk.py compiler" % PY)
    return where


def cmd_compiler(a):
    here = find_compiler()
    if here and not a.again:
        print("the compiler is there: %s" % here)
        return
    if system() not in GCC_FILES:
        raise Stop("no compiler for this computer (%s) here. Install arm-none-eabi-gcc 9 or later yourself." % system())
    name, sha = GCC_FILES[system()]
    to = HERE / "compiler"
    to.mkdir(exist_ok=True)
    pack = to / name
    print("getting %s%s (about 100 MB)" % (GCC_URL, name))
    digest = hashlib.sha256()
    try:
        with urllib.request.urlopen(GCC_URL + name) as r, open(pack, "wb") as f:
            for part in iter(lambda: r.read(1 << 20), b""):
                digest.update(part)
                f.write(part)
    except OSError as e:
        raise Stop("not downloaded: %s" % e)
    if digest.hexdigest() != sha:
        pack.unlink()
        raise Stop("the download is not the file it should be (its SHA-256 is wrong). It was deleted; try again.")
    print("unpacking")
    if name.endswith(".zip"):
        with zipfile.ZipFile(pack) as z:
            z.extractall(to)
    else:
        with tarfile.open(pack) as t:
            if hasattr(tarfile, "data_filter"):
                t.extractall(to, filter="data")
            else:
                t.extractall(to)
    pack.unlink()
    if not find_compiler():
        raise Stop("unpacked, but no %sgcc in %s" % (PREFIX, to))
    print("done: %s" % find_compiler())


# ------------------------------------------------------------- a new app

def cmd_new(a):
    folder = Path(a.folder)
    name = check_name(folder.name)
    check_maker(a.maker)
    source = HERE / "template" if a.like == "template" else HERE / "examples" / a.like
    if not (source / "app.json").is_file():
        have = ", ".join(sorted(p.name for p in (HERE / "examples").iterdir()))
        raise Stop("there is no example %s. There are: %s" % (a.like, have))
    if folder.exists():
        raise Stop("%s is there already" % folder)
    old = json.loads((source / "app.json").read_text(encoding="utf-8"))["name"]
    folder.mkdir(parents=True)
    for f in sorted(source.iterdir()):
        if f.is_file() and f.name != "app.json":
            data = f.read_bytes()
            if f.suffix in (".c", ".h", ".txt"):        # the old name in it, big and small
                text = data.decode("utf-8").replace(old + ".BIN", name + ".BIN").replace('"%s"' % old, '"%s"' % name)
                text = re.sub(r"\b%s\b" % old, name, text)
                text = text.replace('"%s"' % old.lower(), '"%s"' % name.lower())
                data = re.sub(r"(?m)^%s\b" % old.lower(), name.lower(), text).encode("utf-8")
            (folder / f.name).write_bytes(data)
    (folder / "app.json").write_text(
        json.dumps({"name": name, "version": "0.1", "maker": a.maker}, indent=4) + "\n", encoding="utf-8")
    print("%s is made. Now: %s sdk.py build %s" % (folder, PY, a.folder))


# --------------------------------------------------------------- the build

def run(cmd, **more):
    """a tool of ours or the compiler; its words are shown as they come"""
    r = subprocess.run([str(c) for c in cmd], **more)
    if r.returncode:
        raise Stop("stopped (see the lines above)" if not more.get("capture_output") else (r.stderr or r.stdout))
    return r


def sources(folder):
    found = sorted(folder.glob("*.c"))
    if not found:
        raise Stop("%s has no C files" % folder)
    return found


def own_sources(folder):
    return sorted((folder / "own").glob("*.c"))


def check_own(nm, page, own):
    """the page's code and own/'s keep off each other: two tasks, two stacks"""
    if not own:
        return
    (page_has, page_wants), (own_has, own_wants) = symbols(nm, page), symbols(nm, own)
    code = "TtW"
    lib = set(re.findall(r"\b(\w+)\(", (HERE / "include" / "lib.h").read_text(encoding="utf-8"))) | set(settings()["maths"])
    offered = set((HERE / "lib" / "arm" / "symbols.txt").read_text(encoding="utf-8").split())
    bad = []
    if own_has.get(OWN_MAIN) not in ("T", "W"):
        bad.append("own/ has no void %s(void): where its task starts (kit_task.h)" % OWN_MAIN)
    for n in sorted(page_wants):
        if n != OWN_MAIN and own_has.get(n, " ") in code:
            bad.append("%s is own/'s: the page may not call it, only its variables are shared (kit_task.h)" % n)
    for n in sorted(own_wants):
        if page_has.get(n, " ") in code:
            bad.append("%s is the page's: own/ may not call it (kit_task.h)" % n)
        elif n in offered and n not in lib and not OWN_MAY.match(n):
            bad.append("%s: only the page may call it, not own/ (kit_task.h)" % n)
    if bad:
        raise Stop("not built:\n  " + "\n  ".join(bad))


def compile_all(gcc, flags, files, out):
    out.mkdir(parents=True, exist_ok=True)
    objects = []
    for f in files:
        o = out / (f.stem + ".o")
        run([gcc, *flags, "-I", f.parent, "-c", f, "-o", o])
        objects.append(o)
    return objects


def symbols(nm, objects):
    """({name: its kind} defined, {names} wanted) in @objects"""
    has, wants = {}, set()
    for o in objects:
        for line in run([nm, o], capture_output=True, text=True).stdout.splitlines():
            part = line.split()
            if len(part) == 2 and part[0] in "Uwv":
                wants.add(part[1])
            elif len(part) == 3:
                has[part[2]] = part[1]
    return has, wants - set(has)


def check_calls(has, wants):
    """every name the app calls is one the SDK offers (symbols.txt)"""
    offered = set((HERE / "lib" / "arm" / "symbols.txt").read_text(encoding="utf-8").split())
    bad = []
    for n in sorted(wants - offered):
        if n.startswith("__"):          # the compiler's own helpers (a division, a double)
            continue
        if TRANSMIT.search(n):
            bad.append("%s: the SDK is receive only" % n)
        elif n in INSTEAD:
            bad.append("%s is not in the radio; use %s" % (n, INSTEAD[n]))
        else:
            bad.append("%s is not in the SDK (docs/SDK_PLAN.md says what is)" % n)
    if "app_def" not in has:
        bad.append("app_def is missing: every app has one (app_kit.h; see the template)")
    for n in sorted(set(has) & offered):
        if has[n] in "TDBRC":
            bad.append("%s is a name of the SDK's: give yours another, or make it static" % n)
    if bad:
        raise Stop("not built:\n  " + "\n  ".join(bad))


def check_stacks(tool, elf, map_file, objects):
    """the kit's two tasks that call the app have room for what it does"""
    depth = HERE / "tools" / "stack_depth.py"
    mine = set()                        # where the app's own code is, from the linker's list
    for m in re.finditer(r"^ \.text\S*\s+0x([0-9a-f]+)\s+0x([0-9a-f]+)\s+(\S.*)$",
                         map_file.read_text(encoding="utf-8", errors="replace"), re.M):
        if m.group(3) in {str(o) for o in objects}:
            mine.update(range(int(m.group(1), 16), int(m.group(1), 16) + int(m.group(2), 16)))
    at = {}
    for line in run([tool("objdump"), "-t", elf], capture_output=True, text=True).stdout.splitlines():
        part = line.split()
        if " F " in line and len(part) >= 6:
            at.setdefault(part[-1], []).append(int(part[0], 16))
    calls = sorted(n if len(where) == 1 else "%s@%x" % (n, w) for n, where in at.items() for w in where if w in mine)
    for task in ("gui_task", "listen_task"):
        if task not in at:
            continue
        cmd = [sys.executable, depth, tool("objdump"), elf, task, 32768, 3072, "--deep", "refr_obj=16,value=33"]
        r = subprocess.run([str(c) for c in cmd + (["--call", ",".join(calls)] if calls else [])],
                           capture_output=True, text=True)
        if r.returncode:
            raise Stop("not built: a function needs too much of the stack (32 KB for all of it), or calls itself.\n"
                       "Make big arrays static.\n" + r.stdout + r.stderr)


def cmd_build(a):
    folder, app = app_of(a.folder)
    where = need_compiler()

    def tool(name):
        return where / (PREFIX + name + EXE)

    flags = settings()["arm_cflags"] + ["-I", HERE / "include", "-I", HERE / "include" / "lvgl"]
    out = folder / "build"
    lib = HERE / "lib" / "arm"
    final = out / (app["name"] + ".BIN")
    if final.exists():
        final.unlink()                  # never an old one after a build that failed
    page = compile_all(tool("gcc"), flags, sources(folder), out / "arm")
    own = compile_all(tool("gcc"), flags + OWN_FLAGS, own_sources(folder), out / "arm" / "own")
    objects = page + own
    check_own(tool("nm"), page, own)
    has, wants = symbols(tool("nm"), objects)
    check_calls(has, wants)
    elf = out / "arm" / (app["name"] + ".elf")
    libm = run([tool("gcc"), *settings()["libm_flags"], "-print-file-name=libm.a"],
               capture_output=True, text=True).stdout.strip()
    run([tool("gcc"), *flags, "-T", lib / "app.ld", *objects, "-Wl,--whole-archive", lib / "libkit.a",
         "-Wl,--no-whole-archive", lib / "libshackbox_modes.a", "-Wl,--no-warn-mismatch", libm,
         "-Wl,--gc-sections", "-lgcc", "-Wl,-Map=%s" % elf.with_suffix(".map"), "-o", elf])
    check_stacks(tool, elf, elf.with_suffix(".map"), page)
    raw = elf.with_suffix(".raw")
    run([tool("objcopy"), "-O", "binary", elf, raw])
    run([sys.executable, HERE / "tools" / "mkboot.py", raw, final, "--load", hex(LOAD), "--app", app["name"],
         "--app-version", app["version"], "--maker", app["maker"]], capture_output=True, text=True)
    check_bin(final)
    at = {p[2]: int(p[0], 16) for p in (line.split() for line in run([tool("nm"), elf], capture_output=True,
                                                                     text=True).stdout.splitlines()) if len(p) == 3}
    used = at["__kit_free_start"] - LOAD
    print("%s: %s %s by %s, for SDK %s" % (final, app["name"], app["version"], app["maker"], settings()["sdk"]))
    print("%d KB of the radio's memory used, %d KB free" % (used // 1024 + 1, (ROOM - used) // 1024))


def check_bin(path):
    """the file @path is a whole SDK app, receive only: its name"""
    d = Path(path).read_bytes()
    if len(d) < 1024 or d[:8] != b"IC705SDB" or d[64:72] != b"SBXAPP1\0":
        raise Stop("%s is not a ShackBox app" % path)
    size, = struct.unpack_from("<I", d, 16)
    if len(d) != 512 + size or zlib.crc32(d[512:]) != struct.unpack_from("<I", d, 24)[0] or \
            zlib.crc32(d[:28]) != struct.unpack_from("<I", d, 28)[0] or \
            zlib.crc32(d[64:108]) != struct.unpack_from("<I", d, 108)[0]:
        raise Stop("%s is damaged: build it again" % path)
    if struct.unpack_from("<I", d, 104)[0] & APP_F_TX:
        raise Stop("%s is marked as a transmitter: the SDK is receive only" % path)
    if d[128:136] != b"SBXSDK1\0" or zlib.crc32(d[128:172]) != struct.unpack_from("<I", d, 172)[0]:
        raise Stop("%s was not made with the SDK" % path)
    return d[72:88].rstrip(b"\0").decode("ascii")


# ---------------------------------------------------------- on this PC

def audio_file(path, out, rate):
    """@path (a WAV file, @rate samples a second) as the simulator takes it"""
    try:
        with wave.open(str(path), "rb") as w:
            if (w.getframerate(), w.getnchannels(), w.getsampwidth()) != (rate, 1, 2):
                raise Stop("%s: the sound must be %d samples a second, mono, 16 bits" % (path, rate))
            out.write_bytes(w.readframes(w.getnframes()))
    except (wave.Error, EOFError) as e:
        raise Stop("%s: not a WAV file: %s" % (path, e))


def script_for(folder, script, out):
    """@script with its WAV files made ready, as the simulator reads it"""
    lines = []
    for line in script.read_text(encoding="utf-8").splitlines():
        m = re.match(r"\s*(audio|disc)\s+(\S+\.wav)\s*(#.*)?$", line, re.I)
        if m:
            word = m.group(1).lower()         # disc: the raw FM discriminator
            raw = out / (Path(m.group(2)).stem + ".raw")
            audio_file(folder / m.group(2), raw, 24000 if word == "disc" else 16000)
            line = word + " " + raw.name
        lines.append(line)
    (out / "script.txt").write_text("\n".join(lines) + "\n", encoding="utf-8")


def cmd_test(a):
    folder, app = app_of(a.folder)
    pc = HERE / "lib" / "linux-x64"
    if not sys.platform.startswith("linux") or platform.machine() != "x86_64":
        raise Stop("the test runs on Linux on a normal (x86-64) PC only. On Windows: use WSL "
                   "(docs/MAKE_AN_APP.md). build and copy work here.")
    if not shutil.which("gcc"):
        raise Stop("the test needs gcc: sudo apt install gcc")
    script = Path(a.script).resolve() if a.script else folder / "test.txt"
    if not script.is_file():
        raise Stop("%s is not there: it says what the test does (see the template's)" % script)
    out = folder / "build" / "test"
    out.mkdir(parents=True, exist_ok=True)
    for old in out.glob("*.png"):
        old.unlink()
    card = out / "card.img"
    if a.new_card or not card.exists():
        mkfat = [sys.executable, HERE / "tools" / "mkfat.py"]
        run(mkfat + ["mkfs", card, "8192"])
        run(mkfat + ["mkdir", card, "IC-705"])
    flags = settings()["pc_cflags"] + ["-include", pc / "sim_pre.h", "-I", HERE / "include",
                                       "-I", HERE / "include" / "lvgl"]
    objects = compile_all("gcc", flags, sources(folder), out / "obj") + \
        compile_all("gcc", flags, own_sources(folder), out / "obj" / "own")
    program = out / app["name"]
    run(["gcc", *objects, pc / "sim.o", pc / "libshackbox_modes.a", "-lm", "-Wl,--gc-sections", "-o", program])
    script_for(folder, script, out)
    r = subprocess.run([str(program), "-o", ".", "-c", card.name, "script.txt"], cwd=out)
    if r.returncode:
        raise Stop("the test stopped (see the lines above)" if r.returncode > 0 else
                   "the app crashed on the PC (signal %d): it would on the radio too" % -r.returncode)
    pictures = sorted(p.name for p in out.glob("*.png"))
    print("the test ran. Pictures: %s in %s" % (", ".join(pictures) or "none", out))


# --------------------------------------------------------------- the card

def cmd_copy(a):
    folder, app = app_of(a.folder)
    made = folder / "build" / (app["name"] + ".BIN")
    if not made.is_file():
        raise Stop("build it first: %s sdk.py build %s" % (PY, a.folder))
    check_bin(made)
    home = Path(a.card) / "IC-705"
    if not home.is_dir():
        raise Stop("%s is not the radio's card: it has no IC-705 folder" % a.card)
    apps = home / "APPS"
    apps.mkdir(exist_ok=True)
    to = apps / made.name
    if to.exists() and not a.replace:
        try:
            check_bin(to)
        except Stop as e:
            raise Stop("%s is there and is not an SDK app (%s). To replace it anyway: --replace" % (to, e))
    data = made.read_bytes()
    with open(to, "wb") as f:
        f.write(data)
        f.flush()
        os.fsync(f.fileno())
    if to.read_bytes() != data:
        raise Stop("%s did not come out right: try another card" % to)
    print("%s is on the card. Eject the card, put it in the radio, then MENU > DIGITAL > APPS." % to)


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--version", action="store_true", help="which SDK this is")
    sub = ap.add_subparsers(dest="cmd", metavar="compiler|new|build|test|copy")
    p = sub.add_parser("compiler", help="get the free ARM compiler (once)")
    p.add_argument("--again", action="store_true", help="get it though there is one")
    p.set_defaults(run=cmd_compiler)
    p = sub.add_parser("new", help="a new app from the template or an example")
    p.add_argument("folder", help="its folder, named as the app: MYAPP")
    p.add_argument("--maker", required=True, help="who makes it (the radio shows it); a call sign is fine")
    p.add_argument("--like", default="template", help="an example to start from (see examples)")
    p.set_defaults(run=cmd_new)
    p = sub.add_parser("build", help="make the app's NAME.BIN")
    p.add_argument("folder")
    p.set_defaults(run=cmd_build)
    p = sub.add_parser("test", help="run the app on this PC (Linux, WSL)")
    p.add_argument("folder")
    p.add_argument("--script", help="another script than the app's test.txt")
    p.add_argument("--new-card", action="store_true", help="start with an empty card")
    p.set_defaults(run=cmd_test)
    p = sub.add_parser("copy", help="put NAME.BIN on the radio's SD card")
    p.add_argument("folder")
    p.add_argument("card", help="the card: E:\\ or /Volumes/NAME or /media/you/NAME")
    p.add_argument("--replace", action="store_true", help="replace a file there that is not an SDK app")
    p.set_defaults(run=cmd_copy)
    a = ap.parse_args(argv)
    try:
        if a.version:
            print("ShackBox SDK %(package)s, SDK version %(sdk)s" % settings())
        elif not a.cmd:
            ap.print_help()
        else:
            a.run(a)
    except Stop as e:
        print("sdk: %s" % e, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
