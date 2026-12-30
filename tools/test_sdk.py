#!/usr/bin/env python3
"""The ShackBox SDK, as somebody else gets it: make_sdk.py makes the zip,
it is unpacked in an empty folder outside this repository, and the template
and the four examples are built and run there with nothing but the zip, the
ARM compiler and gcc.

Also: the same zip twice, byte for byte; nothing of Icom's, no keys, no
personal data and no transmit in it, and the check that says so finds each
of them when it is put in; sdk.py refuses what it must.

Needs what make_sdk.py needs (x86-64 Linux, arm-none-eabi-gcc in the PATH,
both builds of the Rust library).  python3 tools/test_sdk.py [--keep DIR]"""
import argparse
import importlib.util
import json
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import zipfile
import zlib
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
checks = failed = 0


def ok(cond, what):
    global checks, failed
    checks += 1
    if not cond:
        failed += 1
        print("FAIL: " + what)


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


make_sdk = load("make_sdk", ROOT / "tools" / "make_sdk.py")
release = load("release", ROOT / "firmware" / "tools" / "release.py")


def test_cut():
    text = "a\n/* SDK: private */\nsecret\n/* SDK: public */\nb\n"
    ok(make_sdk.cut(text, "t") == "a\nb\n", "cut: the private part and its marks are gone")
    ok(make_sdk.cut("x\n    # SDK: private\n y\n    # SDK: public\nz\n", "t") == "x\nz\n", "cut: Python's marks")
    for bad in ("/* SDK: private */\nx\n", "/* SDK: public */\n", "/* SDK: private */\n/* SDK: private */\n"):
        try:
            make_sdk.cut(bad, "t")
            ok(False, "cut: took marks that do not pair: %r" % bad)
        except SystemExit:
            ok(True, "")


def test_check_finds(files):
    """what must never be in the zip is found when it is put there"""
    def found(name, data, word):
        bad = make_sdk.check_all({**files, name: data})
        ok(any(b.startswith(name) and word in b for b in bad), "check_all: %s in %s not found: %s" % (word, name, bad[:3]))

    ok(make_sdk.check_all(files) == [], "check_all: the zip itself is clean")
    found("lib/FPGA.BIN", b"x", "Icom")
    found("lib/x.bin", release.ICOM_PACKAGE_MAGIC + bytes(100), "Icom")
    found("lib/705E140.dat", b"x", "Icom")
    found("docs/WIFI.TXT", b"x", "private")
    found("docs/EEPR705.BIN", b"x", "private")
    found("docs/a.md", b"write to somebody" + b"@example.org", "e-mail")
    found("docs/a.md", b"-----BEGIN RSA PRIVATE" + b" KEY-----", "key")
    found("tools/a.py", b"pass" + b"word = 'hunter2hunter2'", "key")
    found("lib/arm/libkit.a", files["lib/arm/libkit.a"] + b"/home/" + b"someone/src/x.c", "computer")
    found("lib/arm/libkit.a", files["lib/arm/libkit.a"] + b"/Users/" + b"someone/src/x.c", "computer")
    found("include/new.h", b"int gen_tx_ask(int kind);\n", "transmit")
    found("include/new.h", b"int sbx_rtty_tx_init(int rate);\n", "transmit")
    found("lib/arm/symbols.txt", b"say\nradio_want_tx\n", "transmit")
    found("README.txt", b"a\r\n", "line ends")
    less = dict(files)
    del less["licenses/README.txt"]
    ok(any("missing" in b for b in make_sdk.check_all(less)), "check_all: a missing licence list not found")


def test_contents(files):
    for part in ("LVGL-MIT", "FreeRTOS-MIT", "ShackBox-and-Open705-MIT", "shackbox-modes-MIT", "THIRD_PARTY_NOTICES"):
        ok("licenses/%s.txt" % part in files, "the licence %s" % part)
    names = set(files["lib/arm/symbols.txt"].decode().split())
    for n in ("app_kit_exit", "kit_page_shell", "kit_rx_tune", "kit_listen", "kit_file_write", "say", "format", "ui_text",
              "lv_label_set_text", "sbx_rtty_rx_init", "ui_font_bold_18"):
        ok(n in names, "symbols.txt offers %s" % n)
    ok("KIT_LISTEN_DISC" in files["include/kit_listen.h"].decode() and "KIT_DISC_12K5" in files["include/kit_radio.h"].decode(),
       "the headers offer the raw FM discriminator")
    for n in ("gen_tx_ask", "radio_want_tx", "tx_guard_check", "tx_guard_set_rx_page", "scope_rx_sample", "fat_write", "xTaskCreate", "sbx_rtty_tx_init", "cw_key_send",
              "settings_get", "log_write"):
        ok(n not in names, "symbols.txt offers %s, which is private" % n)
    kit = files["lib/arm/libkit.a"]
    ok(b"OpenDMR" not in kit and b"codec2" not in kit.lower(), "no vocoder in the kit")
    guide = files["docs/MAKE_AN_APP.md"].decode()
    ok("not a lock" in guide, "the guide says that this is not a lock")
    for n in ("images/sdk/" + p.split("/")[-1] for p in files if p.startswith("docs/images/")):
        ok(n in guide, "the guide shows %s" % n)


class Sdk:
    """the unpacked zip and its sdk.py"""

    def __init__(self, at, gcc):
        self.at = at
        # nothing of this repository in the environment
        self.env = {"PATH": "/usr/bin:/bin", "HOME": str(at), "SHACKBOX_GCC": str(gcc), "LC_ALL": "C.UTF-8"}

    def __call__(self, *args, env=None):
        r = subprocess.run([sys.executable, str(self.at / "sdk.py"), *[str(a) for a in args]], cwd=self.at,
                           env=env or self.env, capture_output=True, text=True)
        return r.returncode, r.stdout + r.stderr

    def refused(self, what, word, *args, env=None):
        code, text = self(*args, env=env)
        ok(code == 1 and word in text and "Traceback" not in text, "%s: wanted a refusal with %r, got %d:\n%s" %
           (what, word, code, text[-600:]))


def built(sdk, folder, name, maker):
    """@folder builds without a warning, and its .BIN is what the radio takes"""
    code, text = sdk("build", folder)
    ok(code == 0, "%s does not build:\n%s" % (name, text[-2000:]))
    if code:
        return
    ok("warning" not in text, "%s: a warning:\n%s" % (name, text[-2000:]))
    data = (sdk.at / folder / "build" / (name + ".BIN")).read_bytes()
    ok(release.app_reasons(data) == [], "%s.BIN: %s" % (name, release.app_reasons(data)))
    ok(data[72:88].rstrip(b"\0").decode() == name, "%s.BIN has its name" % name)
    ok(struct.unpack_from("<I", data, 104)[0] == 0, "%s.BIN is receive only" % name)
    ok(data[128:136] == b"SBXSDK1\0" and maker.encode() in data[136:176], "%s.BIN has the SDK's block and its maker" % name)
    for place in (sdk.at / folder / "build").rglob("*.map"):
        text = place.read_text()        # (the compiler may be in the repository: sdk/compiler)
        ok("libkit.a" in text and not any(str(ROOT / d) in text for d in ("firmware", "target", "crates")),
           "%s was linked with something of the repository's" % name)


def example(sdk, folder, name, maker, says, pictures):
    built(sdk, folder, name, maker)
    code, text = sdk("test", folder)
    ok(code == 0, "%s: its test stopped:\n%s" % (name, text[-2000:]))
    ok("warning" not in text, "%s on the PC: a warning:\n%s" % (name, text[-2000:]))
    for s in says:
        ok(s in text, "%s: its test does not say %r:\n%s" % (name, s, text[-1500:]))
    ok("app EXIT" in text, "%s: EXIT does not end it" % name)
    for p in pictures:
        png = sdk.at / folder / "build" / "test" / p
        ok(png.is_file() and png.read_bytes()[:24][16:] == struct.pack(">II", 480, 272), "%s: the picture %s" % (name, p))


def test_notes_again(sdk):
    """the file is on the card: the next start reads it"""
    code, text = sdk("test", "examples/notes")
    ok(code == 0 and "NOTES: 1\n14074.000 USB" in text and "NOTES: 2\n14074.000 USB\n14074.000 USB" in text,
       "NOTES does not read what it saved:\n" + text)
    code, text = sdk("test", "examples/notes", "--new-card")
    ok(code == 0 and "NOTES: 0" in text and "NOTES: 2" not in text, "--new-card is not an empty card:\n" + text)


def test_guide(sdk):
    """the guide's pictures are what the examples draw now, and its "whole app" is one"""
    for made, shown in (("template", "start"), ("examples/counter", "counter"), ("examples/rtty_rx", "rtty"),
                        ("examples/notes", "notes"), ("examples/fmdata", "fmdata")):
        png = sdk.at / made / "build/test" / (shown + ".png")
        ok(png.is_file() and png.read_bytes() == (ROOT / "docs/images/sdk" / (shown + ".png")).read_bytes(),
           "docs/images/sdk/%s.png is not what the example draws now" % shown)
    code = (sdk.at / "docs/MAKE_AN_APP.md").read_text().split("```c\n")[1].split("```")[0]
    at = sdk.at / "guide"
    at.mkdir()
    (at / "myapp.c").write_text(code)
    (at / "app.json").write_text('{"name": "MYAPP", "version": "0.1", "maker": "W1BAW"}')
    (at / "test.txt").write_text("wait 500\nfit\nshot start.png\nui key EXIT\nwait 100\n")
    example(sdk, "guide", "MYAPP", "W1BAW", [], ["start.png"])


def test_words(sdk):
    code, text = sdk("--version")
    ok(code == 0 and "SDK version %s" % make_sdk.sdk_version() in text and make_sdk.VERSION in text, "--version: " + text)
    code, text = sdk()
    ok(code == 0 and "sdk.py new MYAPP" in text, "no command: the help: " + text)
    r = subprocess.run([sys.executable, str(ROOT / "sdk/sdk.py"), "--version"], capture_output=True, text=True)
    ok(r.returncode == 1 and "unpack the zip" in r.stderr, "in the repository: " + r.stdout + r.stderr)


def test_new(sdk):
    """an app of one's own from nothing, and the same .BIN from the same source"""
    code, text = sdk("new", "MYAPP", "--maker", "W1BAW")
    ok(code == 0, "new: " + text)
    example(sdk, "MYAPP", "MYAPP", "W1BAW", ["MYAPP: audio"], ["start.png", "tuned.png"])
    ok("TEMPLATE" not in (sdk.at / "MYAPP" / "template_app.c").read_text(), "new: the template's name is left in it")
    first = (sdk.at / "MYAPP/build/MYAPP.BIN").read_bytes()
    shutil.copytree(sdk.at / "MYAPP", sdk.at / "else where" / "MYAPP", ignore=shutil.ignore_patterns("build"))
    code, text = sdk("build", "else where/MYAPP")
    ok(code == 0 and (sdk.at / "else where/MYAPP/build/MYAPP.BIN").read_bytes() == first,
       "the same source in another folder (with a space) makes another file: " + text)
    code, text = sdk("new", "MYRX", "--maker", "W1BAW", "--like", "rtty_rx")
    ok(code == 0, "new --like: " + text)
    example(sdk, "MYRX", "MYRX", "W1BAW", ["MYRX: 31 characters", "CQ CQ DE W1BAW"], ["rtty.png"])
    sdk.refused("new over an app", "there already", "new", "MYAPP", "--maker", "W1BAW")
    sdk.refused("a small name", "capital", "new", "myapp2", "--maker", "W1BAW")
    sdk.refused("a long name", "capital", "new", "TOOLONGNAME", "--maker", "W1BAW")
    sdk.refused("no such example", "counter", "new", "APP9", "--maker", "W1BAW", "--like", "nothing")
    sdk.refused("ShackBox as the maker", "not ShackBox", "new", "APP9", "--maker", "Shack-Box team")


def changed(sdk, name, change=None, **app):
    """an app from the template with @change done to its C file and @app to its app.json"""
    at = sdk.at / "refuse" / name
    shutil.copytree(sdk.at / "template", at, ignore=shutil.ignore_patterns("build"))
    j = {"name": "TEMPLATE", "version": "0.1", "maker": "W1BAW", **app}
    (at / "app.json").write_text(json.dumps({k: v for k, v in j.items() if v is not None}))
    if change:
        c = at / "template_app.c"
        c.write_text(c.read_text() + change)
    return at


def test_refusals(sdk):
    use = "\nint %s();\nvoid use_it(void);\nvoid use_it(void)\n{\n    %s();\n}\n"
    for n in ("gen_tx_ask", "radio_want_tx", "sbx_rtty_tx_init", "cw_key_send", "kit_tx_ask"):
        sdk.refused("a call of " + n, "%s: the SDK is receive only" % n, "build", changed(sdk, n, use % (n, n)))
    sdk.refused("the FAT code", "fat_write is not in the SDK", "build", changed(sdk, "FAT", use % ("fat_write", "fat_write")))
    sdk.refused("malloc", "a static array", "build",
                changed(sdk, "MALLOC", "\nvoid *malloc(unsigned);\nvoid *use_it(void);\nvoid *use_it(void)\n{\n"
                                       "    return malloc(9);\n}\n"))
    # the C library's maths and the clock: linked, and right on the PC (12:00 UTC at the start, sdk_sim.c)
    maths = changed(sdk, "MATHS", """
volatile float two = 2.0f, thousand = 1000.0f;
void use_it(void)
{
    static int once;
    uint64_t ms;

    if (!once && kit_clock(&ms) == KIT_CLOCK_GPS && (once = 1) != 0)
        say("MATHS %d %d %d at %d\\n", (int)(sqrtf(two) * 1000), (int)(log10f(thousand) * 1000 + 0.5f),
            (int)fmod((double)thousand + 0.5, 7.0), (int)(ms / 3600000u % 24));
}
""")
    c = maths / "template_app.c"
    c.write_text(c.read_text().replace('#include "theme.h"\n', '#include "theme.h"\n#include <math.h>\n#include "remote.h"\n#include "kit_clock.h"\nvoid use_it(void);\n')
                 .replace("static void update(void)\n{\n", "static void update(void)\n{\n    use_it();\n"))
    for how in ("build", "test"):
        code, text = sdk(how, maths)
        why = "\n".join(sorted({n[-200:] for n in text.splitlines() if "undefined" in n or "multiple" in n})) or text[-400:]
        ok(code == 0, "an app with sqrtf, log10f, fmod and kit_clock: %s: %s" % (how, why))
    ok("MATHS 1414 3000 6 at 12" in text, "maths and the clock on the PC: %s" % text[-400:])
    big = changed(sdk, "STACK", "\nvoid use_it(void)\n{\n    char big[40000];\n\n    memset(big, 'a', sizeof big - 1);\n"
                                "    big[sizeof big - 1] = 0;\n    say(\"%s\", big);\n}\n")
    c = big / "template_app.c"
    c.write_text(c.read_text().replace('#include "theme.h"\n', '#include "theme.h"\n#include "lib.h"\nvoid use_it(void);\n')
                 .replace("static void update(void)\n{\n", "static void update(void)\n{\n    use_it();\n"))
    sdk.refused("a big stack", "too much of the stack", "build", big)
    sdk.refused("a call of a function no header has", "implicit declaration", "build",
                changed(sdk, "NOHEAD", "\nvoid use_it(void);\nvoid use_it(void)\n{\n    kit_rx_hello();\n}\n"))
    sdk.refused("a name of the kit's", "is a name of the SDK's", "build",
                changed(sdk, "NAME", "\nint kit_rx_count(void)\n{\n    return 1;\n}\n"))
    sdk.refused("transmit in app.json", "receive only", "build", changed(sdk, "TXKEY", transmit=True))
    sdk.refused("tx in app.json", "receive only", "build", changed(sdk, "TXKEY2", app_tx=1))
    sdk.refused("no maker", "maker", "build", changed(sdk, "NOMAKER", maker=None))
    sdk.refused("ShackBox as maker", "not ShackBox", "build", changed(sdk, "SBX", maker="shackbox"))
    sdk.refused("a long version", "version", "build", changed(sdk, "VER", version="1" * 16))
    broken = changed(sdk, "BROKEN")
    ok(sdk("build", broken)[0] == 0, "the unchanged copy does not build")
    with open(broken / "template_app.c", "a") as f:
        f.write("\nthis is not C\n")
    sdk.refused("not C", "stopped", "build", broken)
    ok(not (broken / "build/TEMPLATE.BIN").exists(), "the old .BIN is left after a build that failed")
    sdk.refused("not an app", "app.json", "build", sdk.at / "docs")
    none = {**sdk.env, "SHACKBOX_GCC": "/nowhere"}
    if not (Path("/usr/bin/arm-none-eabi-gcc").exists() or Path("/bin/arm-none-eabi-gcc").exists()):
        sdk.refused("no compiler", "sdk.py compiler", "build", changed(sdk, "NOGCC"), env=none)
    tool = [sys.executable, str(sdk.at / "tools/mkboot.py"), str(sdk.at / "README.txt"), str(sdk.at / "x.BIN"), "--load",
            "0x20010400", "--app", "X", "--app-version", "1"]
    ok(subprocess.run(tool + ["--app-tx"], capture_output=True).returncode != 0, "the SDK's mkboot.py sets the transmit mark")


OWN_C = """#include "kit_task.h"
#include "kit_listen.h"
#include "lib.h"
#include "own.h"

int own_turns, own_sum;

int down(int n)
{
    char pad[200];

    memset(pad, n, sizeof pad);
    return n ? down(n - 1) + pad[n %% 200] - n + 1 : 0;
}

void own_main(void)
{
    for (;;) {
        int s = down(own_deep);

        kit_lock();
        own_sum = s;
        own_turns++;
        kit_unlock();
        kit_task_sleep(10);
%s    }
}
"""


def own_app(sdk, name, page="", more=""):
    """an app whose own/ calls itself, which the page may not"""
    at = changed(sdk, name, """
int own_deep = 20;
void use_it(void)
{
    static int once, n;

    if (!once) {
        once = 1;
        say("OWN %d\\n", kit_task(own_main, 32));
    } else if (own_turns > 5 && !n++) {
        say("OWN sum %d, state %d, spare %d\\n", own_sum, kit_task_state(), kit_task_spare() > 8192);
        own_deep = 130;                 /* more than there is */
    } else if (kit_task_state() == KIT_TASK_NO_STACK && n < 1000000) {
        n = 1000000;
        say("OWN stopped\\n");
    }
PAGE}
""".replace("PAGE", page))
    (at / "own").mkdir()
    (at / "own/own.h").write_text("extern int own_turns, own_sum, own_deep;\nvoid own_main(void);\nint down(int n);\n")
    (at / "own/own.c").write_text(OWN_C % more)
    c = at / "template_app.c"
    c.write_text(c.read_text().replace('#include "theme.h"\n', '#include "theme.h"\n#include "remote.h"\n#include "kit_task.h"\n'
                                       '#include "own/own.h"\nvoid use_it(void);\n')
                 .replace("static void update(void)\n{\n", "static void update(void)\n{\n    use_it();\n"))
    return at


def test_own(sdk):
    """code on a task of its own (own/): runs, is stopped before its stack is full, and keeps off the page"""
    at = own_app(sdk, "OWN")
    for how in ("build", "test"):
        code, text = sdk(how, at)
        ok(code == 0 and "warning" not in text, "an app with own/: %s:\n%s" % (how, text[-1200:]))
    for s in ("OWN 0", "OWN sum 20, state 1, spare 1", "OWN stopped"):
        ok(s in text, "own/ on the PC does not say %r:\n%s" % (s, text[-800:]))
    sdk.refused("the page calling own/", "down is own/'s", "build", own_app(sdk, "OWN2", page="    down(2);\n"))
    sdk.refused("own/ with a big array", "stopped", "build",
                own_app(sdk, "OWN3", more="        { volatile char big[3000]; big[own_deep] = 1; }\n"))
    sdk.refused("own/ calling the page", "use_it is the page's", "build",
                own_app(sdk, "OWN4", more="        { void use_it(void); use_it(); }\n"))
    sdk.refused("own/ drawing", "only the page may call it", "build",
                own_app(sdk, "OWN5", more="        { void lv_label_set_text(void *, const char *); lv_label_set_text(0, 0); }\n"))
    none = own_app(sdk, "OWN6")
    f = none / "own/own.c"
    f.write_text(f.read_text().replace("void own_main(void)", "void other_main(void);\nvoid other_main(void)"))
    sdk.refused("own/ without own_main", "own/ has no void own_main", "build", none)


def test_copy(sdk):
    card = sdk.at / "card"
    app = changed(sdk, "COPY")
    sdk.refused("copy before build", "build it first", "copy", app, card)
    sdk("build", app)
    made = app / "build/TEMPLATE.BIN"
    good = made.read_bytes()
    card.mkdir()
    sdk.refused("not the radio's card", "IC-705", "copy", app, card)
    (card / "IC-705").mkdir()
    code, text = sdk("copy", app, card)
    to = card / "IC-705/APPS/TEMPLATE.BIN"
    ok(code == 0 and to.read_bytes() == good, "copy: " + text)
    ok(sdk("copy", app, card)[0] == 0, "copy over an older one of the same kind")
    to.write_bytes(b"something else")
    sdk.refused("copy over another file", "--replace", "copy", app, card)
    ok(sdk("copy", app, card, "--replace")[0] == 0 and to.read_bytes() == good, "copy --replace")

    marked = bytearray(good)            # a transmitter's mark, with its check sum right
    struct.pack_into("<I", marked, 104, 1)
    struct.pack_into("<I", marked, 108, zlib.crc32(bytes(marked[64:108])))
    ok(release.app_reasons(bytes(marked)) == [], "the marked file is a whole app")
    made.write_bytes(marked)
    sdk.refused("the transmit mark", "marked as a transmitter", "copy", app, card)
    made.write_bytes(good[:-5] + b"\xff" + good[-4:])
    sdk.refused("a damaged file", "damaged", "copy", app, card)
    made.write_bytes(good[:3000])
    sdk.refused("a cut file", "damaged", "copy", app, card)
    ok(to.read_bytes() == good, "a refused copy changed the card")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--keep", type=Path, help="leave the unpacked SDK, with what was built, here")
    a = ap.parse_args()
    gcc = shutil.which("arm-none-eabi-gcc")
    if not gcc:
        sys.exit("test_sdk: no arm-none-eabi-gcc in the PATH")
    test_cut()
    with tempfile.TemporaryDirectory(prefix="sdk test ") as t:
        t = Path(t).resolve()
        ok(ROOT not in t.parents, "the test's folder is inside the repository")
        for n in ("one", "two"):        # one after the other: they share the build folder
            r = subprocess.run([sys.executable, str(ROOT / "tools/make_sdk.py"), "--out", str(t / n)], cwd=t,
                               capture_output=True, text=True, env={**os.environ, "TZ": "Asia/Tokyo" if n == "two" else "UTC"})
            if r.returncode:
                sys.exit("test_sdk: 1 checks, 1 failed\n" + r.stdout + r.stderr)
        zips = [next((t / n).glob("ShackBox-SDK-*.zip")) for n in ("one", "two")]
        ok(zips[0].read_bytes() == zips[1].read_bytes(), "made twice, two different zips")
        with zipfile.ZipFile(zips[0]) as z:
            top = zips[0].stem + "/"
            ok(all(n.startswith(top) and ".." not in n for n in z.namelist()), "everything is in one folder")
            files = {n[len(top):]: z.read(n) for n in z.namelist()}
            z.extractall(t / "empty")
        test_check_finds(files)
        test_contents(files)
        sdk = Sdk(t / "empty" / zips[0].stem, Path(gcc).parent)
        ex = "SDK example"
        with ThreadPoolExecutor(max_workers=4) as pool:
            jobs = [
                pool.submit(example, sdk, "examples/counter", "COUNTER", ex,
                            ["COUNTER: 3\n", "COUNTER: 2\n", "COUNTER: 42\n", "COUNTER: 0\n"], ["counter.png"]),
                pool.submit(example, sdk, "examples/rtty_rx", "RTTYRX", ex, ["RYRYRY CQ CQ DE W1BAW W1BAW K"], ["rtty.png"]),
                pool.submit(example, sdk, "examples/notes", "NOTES", ex, ["NOTES: 0", "NOTES: 1\n14074.000 USB"], ["notes.png"]),
                pool.submit(example, sdk, "examples/fmdata", "FMDATA", ex, [" 0 lost, centre 500, swing 12000"], ["fmdata.png"]),
                pool.submit(example, sdk, "template", "TEMPLATE", "YOUR NAME", ["TEMPLATE: audio"], ["start.png", "tuned.png"]),
                pool.submit(test_new, sdk), pool.submit(test_refusals, sdk), pool.submit(test_copy, sdk), pool.submit(test_own, sdk),
            ]
            for j in jobs:
                j.result()
        test_guide(sdk)
        test_words(sdk)
        test_notes_again(sdk)
        if a.keep:
            shutil.copytree(sdk.at, a.keep, dirs_exist_ok=True)
    print("test_sdk: %d checks, %d failed" % (checks, failed))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
