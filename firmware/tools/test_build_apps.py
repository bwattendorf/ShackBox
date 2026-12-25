#!/usr/bin/env python3
"""build.py's apps (docs/APPS.md): every app in src/Makefile's APPS list is
one build.py knows and puts on the card (XARA.BIN and HAMCLOCK.BIN, each
picked by the call its library needs; FREEDV.BIN always, docs/FREEDV.md); each is built on its own make, so
that a link failure of one is named and fails the build (the others are
still tried). subprocess is stood in for: nothing is compiled.

Usage: python3 tools/test_build_apps.py; prints "test_build_apps N checks,
M failed" as the host tests do; exit status 1 on a failure.
"""
import importlib.util
import io
import pathlib
import re
import subprocess
import sys
import tempfile
from contextlib import redirect_stdout

REPO = pathlib.Path(__file__).resolve().parent.parent


def load_build():
    spec = importlib.util.spec_from_file_location("build_under_test", REPO / "build.py")
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


class Done:
    def __init__(self, returncode=0, stdout=""):
        self.returncode = returncode
        self.stdout = stdout


def main():
    checks = failed = 0

    def check(ok, what):
        nonlocal checks, failed
        checks += 1
        if not ok:
            failed += 1
            print(f"test_build_apps: {what}")

    build = load_build()
    # src/Makefile's apps, all known to build.py
    mk = (REPO / "src" / "Makefile").read_text()
    m = re.search(r"^APPS\s*:=\s*(.*)$", mk, re.M)
    in_make = re.findall(r"apps/(\w+\.BIN)", m.group(1)) if m else []
    # ShackBox's own pages, from their list (src/apps/pages.mk)
    pages = re.search(r"^PAGE_APPS\s*:=\s*(.*)$", (REPO / "src" / "apps" / "pages.mk").read_text(), re.M)
    tx = re.search(r"^TX_PAGE_APPS\s*:=\s*(.*)$", (REPO / "src" / "apps" / "pages.mk").read_text(), re.M)
    check(tx and "$(TX_PAGE_APPS:%=$(OUT)/apps/%.BIN)" in mk, "src/Makefile's APPS has the pages that transmit")
    pages = [p + ".BIN" for p in (pages.group(1) + " " + tx.group(1)).split()] if pages and tx else []
    check(pages and "$(PAGE_APPS:%=$(OUT)/apps/%.BIN)" in mk, "src/Makefile's APPS has the page apps")
    in_make += pages
    # the app to copy: built with --test, not one of the card's
    tm = re.search(r"^TEMPLATE_APPS\s*:=\s*(.*)$", (REPO / "src" / "apps" / "pages.mk").read_text(), re.M)
    check(tm and [a + ".BIN" for a in tm.group(1).split()] == list(build.TEMPLATE_APPS), "the template apps are the makefile's")
    check(not set(build.TEMPLATE_APPS) & {a[0] for a in build.APPS}, "the template is not on the card")
    check(set(in_make) == {"XARA.BIN", "HAMCLOCK.BIN", "MAP.BIN", "FREEDV.BIN", "JS8.BIN", "CWSKIM.BIN", "WEFAX.BIN", "JT9.BIN", "NWRSAME.BIN", "ALE.BIN"} | set(pages), f"src/Makefile APPS: {in_make}")
    known = [a[0] for a in getattr(build, "APPS", ())]
    for name in in_make:
        check(name in known, f"{name} is in src/Makefile's APPS but build.py does not build it")

    # the call an app waits for is one of the library's (its C headers): one
    # of the firmware's own is never in it, and the app was left off the card
    heads = "".join(h.read_text(encoding="utf-8") for h in sorted((REPO / "src" / "include").glob("shackbox_*.h")))
    check(heads, "the library's headers are found")
    for name, symbol, _ in build.APPS:
        check(symbol is None or re.search(rf"\b{symbol}\s*\(", heads), f"{name} waits for {symbol}, not a call of the library")

    made = []

    def fake_run(cmd, env=None, capture_output=False, text=False, **kw):
        cmd = [str(c) for c in cmd]
        if cmd[0] == "arm-none-eabi-nm":
            return Done(0, nm_out)
        made.append(cmd[-1])
        return Done(2 if cmd[-1].endswith(fail_app) else 0)

    with tempfile.NamedTemporaryFile(suffix=".a") as lib:
        env = {"SBX_MODES_LIB": lib.name}
        real = subprocess.run
        build.subprocess.run = fake_run
        try:
            # a library with both calls: both apps
            nm_out = "00000000 T sbx_xara_heap_add\n00000000 T sbx_lookup_cache_find\n00000000 T sbx_mapfile_open2\n00000000 T sbx_js8_init\n00000000 T sbx_skimalert_feed\n00000000 T sbx_wefax_work_init\n00000000 T sbx_jt9_finish\n00000000 T sbx_nwr_init\n00000000 T sbx_ale_work_init\n" + "".join(f"00000000 T {a[1]}\n" for a in build.APPS if a[0] in pages and a[1])
            fail_app = "-"
            with redirect_stdout(io.StringIO()):
                apps = build.app_images(env)
            check(sorted(apps) == sorted(["CWSKIM.BIN", "FREEDV.BIN", "HAMCLOCK.BIN", "MAP.BIN", "JS8.BIN", "JT9.BIN", "NWRSAME.BIN", "WEFAX.BIN", "XARA.BIN", "ALE.BIN"] + pages), f"every call: {apps}")
            # one without XARA's heap: HAMCLOCK.BIN still, XARA.BIN named
            nm_out = "00000000 T sbx_lookup_cache_find\n"
            out = io.StringIO()
            with redirect_stdout(out):
                apps = build.app_images(env)
            check([a for a in apps if a not in pages] == ["HAMCLOCK.BIN", "FREEDV.BIN"], f"no XARA heap: {apps}")
            check("XARA.BIN not built" in out.getvalue(), "XARA.BIN left out without saying so")
            # neither call: FREEDV.BIN still (it needs no library call), the
            # other two named
            nm_out = ""
            out = io.StringIO()
            with redirect_stdout(out):
                apps = build.app_images(env)
            check([a for a in apps if a not in pages] == ["FREEDV.BIN"], f"neither call: {apps}")
            check("XARA.BIN not built" in out.getvalue() and "HAMCLOCK.BIN not built" in out.getvalue(),
                  "XARA.BIN or HAMCLOCK.BIN left out without saying so")
            # each app on its own make; all built: the list back
            if hasattr(build, "build_apps"):
                made.clear()
                with redirect_stdout(io.StringIO()):
                    got = build.build_apps(env, "2", ["XARA.BIN", "HAMCLOCK.BIN"])
                check(got == ["XARA.BIN", "HAMCLOCK.BIN"], f"build_apps: {got}")
                check(made == ["build/apps/XARA.BIN", "build/apps/HAMCLOCK.BIN"], f"made {made}")
                # HAMCLOCK.BIN fails to link: XARA.BIN still made, the build
                # fails naming HAMCLOCK.BIN
                made.clear()
                fail_app = "HAMCLOCK.BIN"
                out = io.StringIO()
                why = ""
                try:
                    with redirect_stdout(out):
                        build.build_apps(env, "2", ["HAMCLOCK.BIN", "XARA.BIN"])
                except SystemExit as e:
                    why = str(e.code)
                check("HAMCLOCK.BIN" in why, f"a failed app does not stop the build by name: {why!r}")
                check("XARA.BIN" not in why, f"XARA.BIN named as failed: {why!r}")
                check("build/apps/XARA.BIN" in made, "XARA.BIN not tried after HAMCLOCK.BIN failed")
                check("HAMCLOCK.BIN FAILED" in out.getvalue(), "no FAILED line for HAMCLOCK.BIN")
            else:
                check(False, "build.py has no build_apps: the apps are one make, a failure not named")
        finally:
            build.subprocess.run = real
    print(f"test_build_apps {checks} checks, {failed} failed")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
