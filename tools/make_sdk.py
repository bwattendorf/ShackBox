#!/usr/bin/env python3
"""ShackBox-SDK-VERSION.zip: all that is needed to write a ShackBox card app
without this source tree (docs/SDK_PLAN.md, "The package").

    python3 tools/make_sdk.py [--out DIR] [--dir DIR]

--out DIR: where the zip goes (dist). --dir DIR: the package as a folder
too. Needed: the ARM compiler (firmware/build.py says which), gcc on x86-64
Linux, and the Rust library built for both:

    cargo build --release -p shackbox-ffi
    cargo build --release -p shackbox-ffi --target armv7a-none-eabihf

Same input, same zip, byte for byte: every date is fixed, every list sorted,
and no path of this computer goes in (checked).

What goes in is a list written here, never "everything in a folder". The
headers are cut: the parts between /* SDK: private */ and /* SDK: public */
are left out, and with them everything that transmits. Then the whole is
checked (check_all): nothing of Icom's, no keys, no e-mail address, no
transmit call in a header or in the list of names an app may use."""
import argparse
import hashlib
import importlib.util
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
FW = ROOT / "firmware"
SRC = FW / "src"
VERSION = "1.0.0-rc.3"

HEADERS = ["apps/kit/app_kit.h", "apps/kit/kit_page.h", "apps/kit/kit_tune.h", "apps/kit/kit_radio.h", "apps/kit/kit_listen.h",
           "apps/kit/kit_file.h", "apps/kit/kit_task.h", "apps/kit/kit_clock.h", "apps/kit/kit_launch.h", "ui/theme.h", "ui/theme_set.h", "ui/popup.h",
           "remote/remote.h", "lib/lib.h", "drivers/input.h", "drivers/keys.h", "drivers/dials.h"]
# the receivers fed with the radio's audio, that need nothing else of ours
RECEIVERS = ["acars", "ale", "cw", "dsc", "hell", "navtex", "nwrsame", "psk", "rtty", "selcal", "sstv", "wefax", "wwv"]
# the kit's own source, to read (it is built already: lib/arm/libkit.a)
KIT = ["app_kit.c", "app_kit_sdk.c", "kit_file.c", "kit_guard.c", "kit_launch.c", "kit_listen.c", "kit_page.c", "kit_task.c", "kit_tune.c",
       "kit_radio.c", "kit_status.c", "kit_ui.c"]
DOCS = ["MAKE_AN_APP.md", "SDK_PLAN.md"]
PICTURES = ROOT / "docs" / "images" / "sdk"
EXAMPLES = ["counter", "rtty_rx", "notes", "fmdata"]

PRIVATE, PUBLIC = "SDK: private", "SDK: public"
DATE = (2026, 1, 1, 0, 0, 0)
TX_NAME = re.compile(r"_tx(_|\b)|\btx_|\bgen_tx|_ptt\b|\bsbx_cw_(send|tick|abort|busy)")


def fail(why):
    sys.exit("make_sdk: " + why)


def run(cmd, **more):
    r = subprocess.run([str(c) for c in cmd], capture_output=True, text=True, **more)
    if r.returncode:
        fail("%s failed:\n%s" % (" ".join(str(c) for c in cmd)[:200], (r.stdout + r.stderr)[-3000:]))
    return r.stdout


def cut(text, name):
    """@text without the lines from each "SDK: private" mark to its "SDK: public" one"""
    out, inside = [], False
    for n, line in enumerate(text.splitlines(True), 1):
        mark = line.strip().strip("/*# ").strip()
        if mark == PRIVATE:
            if inside:
                fail("%s:%d: private twice" % (name, n))
            inside = True
        elif mark == PUBLIC:
            if not inside:
                fail("%s:%d: public without private" % (name, n))
            inside = False
        elif not inside:
            out.append(line)
    if inside:
        fail("%s: no SDK: public after the last SDK: private" % name)
    return "".join(out)


class Package:
    def __init__(self, at):
        self.at = Path(at)

    def put(self, name, data):
        p = self.at / name
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_bytes(data.encode("utf-8") if isinstance(data, str) else data)
        return p

    def copy(self, source, name):
        return self.put(name, Path(source).read_bytes())

    def files(self):
        return sorted(p.relative_to(self.at).as_posix() for p in self.at.rglob("*") if p.is_file())


# --------------------------------------------------------- the headers

def headers(pkg, arm):
    for h in HEADERS:
        pkg.put("include/" + Path(h).name, cut((SRC / h).read_text(encoding="utf-8"), h))
    for r in RECEIVERS:
        h = "shackbox_%s.h" % r
        pkg.put("include/" + h, cut((SRC / "include" / h).read_text(encoding="utf-8"), h))
    # LVGL's: only those lvgl.h asks for, as the compiler finds them
    lv = SRC / "third_party" / "lvgl"
    text = run([arm / "arm-none-eabi-gcc", "-mcpu=cortex-a9", "-ffreestanding", "-M", "-I" + str(SRC / "gui"),
                "-I" + str(SRC / "rtos"), "-I" + str(lv), "-DLV_CONF_INCLUDE_SIMPLE", lv / "lvgl.h"])
    for f in sorted({Path(w).resolve() for w in text.replace("\\\n", " ").split()[1:]}):
        if lv.resolve() in f.parents:
            pkg.copy(f, "include/lvgl/" + f.relative_to(lv.resolve()).as_posix())
    pkg.copy(SRC / "gui" / "lv_conf.h", "include/lvgl/lv_conf.h")
    # lv_conf.h's one header of ours, down to the one line LVGL's assert needs
    pkg.put("include/lvgl/watchdog.h",
            "/* the kit's end of an app that went wrong (LVGL's assert, lv_conf.h) */\n#ifndef WATCHDOG_H\n"
            "#define WATCHDOG_H\n\nvoid __attribute__((noreturn)) rtos_recover(const char *why);\n\n#endif\n")


def offered(pkg, arm, flags):
    """the names the cut headers declare: the functions as the compiler lists
    them, the variables from its preprocessed text"""
    names = sorted(p.name for p in (pkg.at / "include").glob("*.h"))
    with tempfile.TemporaryDirectory() as t:
        c = Path(t) / "all.c"
        c.write_text("".join('#include "%s"\n' % n for n in names), encoding="utf-8")
        inc = ["-I", pkg.at / "include", "-I", pkg.at / "include" / "lvgl"]
        run([arm / "arm-none-eabi-gcc", *flags, "-Werror", *inc, "-c", c, "-o", Path(t) / "all.o",
             "-aux-info", Path(t) / "all.X"])
        funcs = set()
        for line in (Path(t) / "all.X").read_text(encoding="utf-8").splitlines():
            m = re.match(r"/\* (.*?):\d+:\w+ \*/ extern .*?(\w+) \(", line)
            if m and Path(m.group(1)).is_relative_to(pkg.at):
                funcs.add(m.group(2))
        text = run([arm / "arm-none-eabi-gcc", *flags, *inc, "-E", "-P", c])
    vars_ = set(re.findall(r"^\s*extern\s[^();{}]*?\b(\w+)\s*(?:\[[^\]]*\]\s*)*;", text, re.M))
    return funcs | vars_


# ------------------------------------------------------- the libraries

def rust_library(ld, objcopy, nm, archive, names, out):
    """@out: one object with the functions @names of the Rust library and
    what they need. The rest of it, the senders among it, is left behind."""
    r = subprocess.run([str(nm), str(archive)], capture_output=True, text=True)
    have = {p[2] for p in (line.split() for line in r.stdout.splitlines()) if len(p) == 3 and p[1] == "T"}
    missing = sorted(set(names) - have)
    if missing:
        fail("%s has no %s: build it again (cargo build --release -p shackbox-ffi)" % (archive, ", ".join(missing)))
    whole, keep = out.with_suffix(".tmp"), out.with_suffix(".keep")
    run([*ld, "-r", "--gc-sections", *[a for n in sorted(names) for a in ("-u", n)], archive, "-o", whole])
    keep.write_text("\n".join(sorted(names)) + "\n", encoding="utf-8")
    run([objcopy, "--strip-debug", "-R", ".llvmbc", "-R", ".llvmcmd", "-R", ".comment",
         "--keep-global-symbols=%s" % keep, whole, out])
    whole.unlink()
    keep.unlink()


def wanted(nm, objects):
    """the Rust library's functions the kit itself calls: kept, though no header offers them"""
    return {w for line in run([nm, "-u", *objects]).splitlines() for w in line.split()[-1:] if w.startswith("sbx_")}


def make_words(target, word, *more):
    text = run(["make", "-s", *more, target], cwd=SRC)
    line = [x for x in text.splitlines() if x.startswith(word + " ")]
    if not line:
        fail("make %s said no %s" % (target, word))
    return line[-1].split()[1:]


def libraries(pkg, arm, arm_rust, pc_rust, receivers, work):
    """the kit and the Rust library for the radio, the simulator for the PC"""
    lib = pkg.at / "lib" / "arm"
    lib.mkdir(parents=True)
    ar = arm / "arm-none-eabi-ar"
    kit = [SRC / o for o in make_words("sdk-kit", "SDK_KIT")]
    stripped = work / "kit"
    names = []
    for o in kit:
        # an archive has no folders: a name twice (LVGL's and ours) gets its folder's in front,
        # and the end stays, by which app.ld finds mmu.o and lv_port.o
        n = o.relative_to(SRC / "build" / "obj").as_posix().replace("/", ".")
        run([arm / "arm-none-eabi-objcopy", "--strip-debug", "-R", ".comment", o, _in(stripped, n)])
        names.append(n)
    run([ar, "rcsD", lib / "libkit.a", *sorted(names)], cwd=stripped)
    one = work / "arm" / "shackbox_modes.o"
    one.parent.mkdir()
    rust_library([arm / "arm-none-eabi-ld"], arm / "arm-none-eabi-objcopy", arm / "arm-none-eabi-nm", arm_rust,
                 receivers | wanted(arm / "arm-none-eabi-nm", kit), one)
    run([ar, "rcsD", lib / "libshackbox_modes.a", one.name], cwd=one.parent)
    pkg.copy(SRC / "apps" / "kit" / "app.ld", "lib/arm/app.ld")

    pc = pkg.at / "lib" / "linux-x64"
    pc.mkdir(parents=True)
    sim = [SRC / o for o in make_words("sdk-sim", "SDK_SIM", "-f", "sim/sim.mk", "SDL=0")]
    run(["gcc", "-r", "-nostdlib", "-Wl,--whole-archive", *sim, "-Wl,--no-whole-archive", "-o", work / "sim.o"])
    run(["objcopy", "--strip-debug", "-R", ".comment", "-R", ".note.gnu.property", work / "sim.o", pc / "sim.o"])
    one = work / "pc" / "shackbox_modes.o"
    one.parent.mkdir()
    rust_library(["ld"], "objcopy", "nm", pc_rust, receivers | wanted("nm", [pc / "sim.o"]), one)
    run(["ar", "rcsD", pc / "libshackbox_modes.a", one.name], cwd=one.parent)
    pkg.copy(SRC / "sim" / "include" / "sim_pre.h", "lib/linux-x64/sim_pre.h")


def _in(folder, name):
    folder.mkdir(parents=True, exist_ok=True)
    return folder / name


# ------------------------------------------------------- the rest of it

def licences(pkg):
    pkg.copy(FW / "LICENSE", "licenses/ShackBox-and-Open705-MIT.txt")
    pkg.copy(ROOT / "LICENSE", "licenses/shackbox-modes-MIT.txt")
    pkg.copy(SRC / "third_party" / "lvgl" / "LICENCE.txt", "licenses/LVGL-MIT.txt")
    pkg.copy(SRC / "third_party" / "FreeRTOS-Kernel" / "LICENSE.md", "licenses/FreeRTOS-MIT.txt")
    pkg.copy(FW / "THIRD_PARTY_NOTICES.txt", "licenses/THIRD_PARTY_NOTICES.txt")
    pkg.copy(ROOT / "sdk" / "LICENSES.txt", "licenses/README.txt")


def package(pkg, arm, arm_rust, pc_rust, work):
    flags = [f for f in make_words("sdk-flags", "SDK_CFLAGS")
             if not f.startswith("-I") and f not in ("-MMD", "-MP")] + ["-Werror=implicit-function-declaration"]
    headers(pkg, arm)
    names = offered(pkg, arm, flags)
    receivers = {n for n in names if n.startswith("sbx_")}
    libraries(pkg, arm, arm_rust, pc_rust, receivers, work)
    # what an app may call: offered, and there (LVGL's parts that are switched off are not)
    out = subprocess.run([str(arm / "arm-none-eabi-nm"), pkg.at / "lib/arm/libkit.a", pkg.at / "lib/arm/libshackbox_modes.a"],
                         capture_output=True, text=True).stdout
    there = {p[2] for p in (line.split() for line in out.splitlines()) if len(p) == 3 and p[1] in "TDBRVWC"}
    lost = sorted(n for n in names - there if not n.startswith(("lv_", "_lv_")) and n != "app_def")
    if lost:
        fail("the headers offer what no library has: " + ", ".join(lost))
    libm = [n for n in ("acosf asinf atan2 atan2f atanf ceil ceilf cos cosf exp expf fabs fabsf floor floorf fmod fmodf "
                        "log log10 log10f logf pow powf roundf sin sinf sqrt sqrtf tan tanf").split()]
    pkg.put("lib/arm/symbols.txt", "\n".join(sorted((names & there) | set(libm))) + "\n")

    pkg.put("sdk.json", json.dumps({
        "package": VERSION, "sdk": sdk_version(), "arm_cflags": flags,
        "maths": libm,
        "libm_flags": ["-mcpu=cortex-a9", "-marm", "-mfloat-abi=softfp", "-mfpu=neon"],
        "pc_cflags": ["-O1", "-g", "-Wall", "-Wextra", "-Wno-unused-parameter", "-Wno-format", "-fno-builtin",
                      "-Werror=implicit-function-declaration",
                      "-ffunction-sections", "-DSIM=1", "-DLV_CONF_INCLUDE_SIMPLE"],
    }, indent=4) + "\n")
    pkg.copy(ROOT / "sdk" / "sdk.py", "sdk.py")
    pkg.put("README.txt", (ROOT / "sdk" / "README.txt").read_text(encoding="utf-8").replace("@VERSION@", VERSION))
    pkg.put("tools/mkboot.py", cut((FW / "tools" / "mkboot.py").read_text(encoding="utf-8"), "mkboot.py"))
    pkg.copy(FW / "tools" / "stack_depth.py", "tools/stack_depth.py")
    pkg.copy(ROOT / "tools" / "mkfat.py", "tools/mkfat.py")
    for f in ("template_app.c", "level.c", "level.h"):
        pkg.copy(SRC / "apps" / "template" / f, "template/" + f)
    for f in ("app.json", "test.txt"):
        pkg.copy(ROOT / "sdk" / "template" / f, "template/" + f)
    for e in EXAMPLES:
        for f in sorted((ROOT / "sdk" / "examples" / e).iterdir()):
            if f.is_file():
                pkg.copy(f, "examples/%s/%s" % (e, f.name))
    run([sys.executable, pkg.at / "examples/rtty_rx/make_wav.py", pkg.at / "examples/rtty_rx/cq.wav"])
    run([sys.executable, pkg.at / "examples/fmdata/make_wav.py", pkg.at / "examples/fmdata/data.wav"])
    for k in KIT:
        pkg.copy(SRC / "apps" / "kit" / k, "kit/" + k)
    pkg.put("kit/README.txt", "The kit's own source, to read. It is built already: lib/arm/libkit.a. It uses parts of\n"
            "ShackBox that are not here; all of them are at https://github.com/bwattendorf/ShackBox\n")
    for d in DOCS:
        pkg.put("docs/" + d, for_zip((ROOT / "docs" / d).read_text(encoding="utf-8")))
    for p in sorted(PICTURES.glob("*.png")):
        pkg.copy(p, "docs/images/sdk/" + p.name)
    licences(pkg)


def for_zip(text):
    """a guide's links to files that are not in the zip, as links to our repository"""
    here = {d for d in DOCS}

    def link(m):
        to = m.group(1)
        if re.match(r"https?:|#|images/sdk/", to) or to.split("#")[0] in here:
            return m.group(0)
        path = os.path.normpath("docs/" + to).replace("\\", "/")
        return "](https://github.com/bwattendorf/ShackBox/blob/master/%s)" % path
    return re.sub(r"\]\(([^)\s]+)\)", link, text)


def sdk_version():
    text = (SRC / "lib" / "sdk_version.h").read_text(encoding="utf-8")
    return ".".join(re.search(r"#define SDK_%s\s+(\d+)" % n, text).group(1) for n in ("MAJOR", "MINOR"))


# ----------------------------------------------------------- the checks

E_MAIL = re.compile(rb"[A-Za-z0-9._%+-]{2,}@[A-Za-z0-9-]+\.[A-Za-z]{2,}")
KEY = re.compile(rb"-----BEGIN [A-Z ]*PRIVATE KEY|AKIA[0-9A-Z]{16}|gh[pousr]_[A-Za-z0-9]{30}|sk-[A-Za-z0-9-]{24}|"
                 rb"(?i:password|passwd|secret|api_?key)\s*[=:]\s*[\"'][^\"'%\s]{6,}")
HOME = re.compile(rb"/(?:home|Users|root)/[A-Za-z0-9._-]+")
TEXT = (".h", ".c", ".py", ".txt", ".md", ".json", ".ld")
# licence texts and LVGL's own headers keep their authors' addresses: they must stay as they are
ADDRESSES_KEPT = ("include/lvgl/src/", "licenses/THIRD_PARTY_NOTICES.txt", "licenses/LVGL-MIT.txt", "licenses/FreeRTOS-MIT.txt")


def release_tool():
    spec = importlib.util.spec_from_file_location("release", FW / "tools" / "release.py")
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


def check_all(files):
    """what is wrong with {name: bytes} as an SDK, a line each"""
    release, bad = release_tool(), []
    for name, data in sorted(files.items()):
        for why in release.icom_reasons(name, data):
            bad.append("%s: %s" % (name, why))
        for why in release.private_reasons(name):
            bad.append("%s: %s" % (name, why))
        if not name.startswith(ADDRESSES_KEPT) and E_MAIL.search(data):
            bad.append("%s: an e-mail address: %s" % (name, E_MAIL.search(data).group(0).decode()))
        if KEY.search(data):
            bad.append("%s: looks like a key or a password" % name)
        if HOME.search(data):
            bad.append("%s: a path of somebody's computer: %s" % (name, HOME.search(data).group(0).decode()))
        if name.startswith("include/") and not name.startswith("include/lvgl/"):
            code = re.sub(r"/\*.*?\*/", " ", data.decode("utf-8"), flags=re.S)
            for m in re.finditer(r"\b\w+\b", code):
                if TX_NAME.search(m.group(0)):
                    bad.append("%s: offers transmit: %s" % (name, m.group(0)))
        if name == "lib/arm/symbols.txt":
            bad += ["%s: offers transmit: %s" % (name, s) for s in data.decode().split() if TX_NAME.search(s)]
        if name.endswith(TEXT) and b"\r\n" in data:
            bad.append("%s: Windows line ends" % name)
        if name == "tools/mkboot.py" and b"--app-tx\", " in data:
            bad.append("%s: can set the transmit mark" % name)
    for need in ("sdk.py", "sdk.json", "README.txt", "lib/arm/app.ld", "lib/arm/libkit.a", "lib/arm/libshackbox_modes.a",
                 "lib/linux-x64/sim.o", "lib/linux-x64/libshackbox_modes.a", "docs/MAKE_AN_APP.md",
                 "licenses/README.txt", "template/template_app.c"):
        if need not in files:
            bad.append("%s is missing" % need)
    return bad


def write_zip(pkg, out):
    top = "ShackBox-SDK-%s/" % VERSION
    with zipfile.ZipFile(out, "w") as z:
        for name in pkg.files():
            i = zipfile.ZipInfo(top + name, DATE)
            i.create_system = 3
            i.external_attr = (0o100755 if name == "sdk.py" else 0o100644) << 16
            i.compress_type = zipfile.ZIP_DEFLATED
            z.writestr(i, (pkg.at / name).read_bytes(), compresslevel=9)


def compiler():
    found = shutil.which("arm-none-eabi-gcc")
    if not found:
        fail("no arm-none-eabi-gcc in the PATH")
    return Path(found).parent


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--out", type=Path, default=ROOT / "dist")
    ap.add_argument("--dir", type=Path, help="the package as a folder too (made anew)")
    ap.add_argument("--arm-lib", type=Path, default=os.environ.get("SBX_MODES_LIB") or
                    ROOT / "target/armv7a-none-eabihf/release/libshackbox_modes.a")
    ap.add_argument("--pc-lib", type=Path, default=ROOT / "target/release/libshackbox_modes.a")
    a = ap.parse_args(argv)
    for lib in (a.arm_lib, a.pc_lib):
        if not Path(lib).is_file():
            fail("%s is not there (cargo build: see --help)" % lib)
    with tempfile.TemporaryDirectory() as t:
        pkg = Package(Path(t).resolve() / "package")
        work = Path(t).resolve() / "work"
        work.mkdir()
        pkg.at.mkdir()
        package(pkg, compiler(), Path(a.arm_lib).resolve(), Path(a.pc_lib).resolve(), work)
        bad = check_all({n: (pkg.at / n).read_bytes() for n in pkg.files()})
        if bad:
            fail("not made:\n  " + "\n  ".join(bad[:40]))
        a.out.mkdir(parents=True, exist_ok=True)
        out = a.out / ("ShackBox-SDK-%s.zip" % VERSION)
        write_zip(pkg, out)
        if a.dir:
            shutil.rmtree(a.dir, ignore_errors=True)
            shutil.copytree(pkg.at, a.dir)
        data = out.read_bytes()
        print("%s: %d files, %.1f MB, sha256 %s" % (out, len(pkg.files()), len(data) / 1e6, hashlib.sha256(data).hexdigest()))


if __name__ == "__main__":
    main()
