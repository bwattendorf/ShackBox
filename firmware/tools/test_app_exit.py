#!/usr/bin/env python3
"""Every card app (firmware/build.py APPS) hands the radio back able to
receive when it closes.

Closing an app reloads BOOT.BIN -> APP.BIN (apps/kit/app_kit.c card_poll:
start_boot_home), so ShackBox starts from nothing and re-inits the FPGA, the
DSP, the radio, the scope, Bluetooth and GPS from its settings (app/main.c),
and the frequency and mode come back through the launch block or keep_tune
(apps/kit/app_kit.c dsp_task). So almost everything an app changes is undone
by the reload, not by the app.

The two things that OUTLIVE that reload and so the app itself must put back:

  * The Wi-Fi module. It stays powered across the reload, and a module not
    stopped first fails its calibration on ShackBox's quick restart
    (wifi/wifi.c start(), note on -4110). So an app that links the module
    must leave it on EXIT (kit_wifi_leave: stopped, left powered for the
    restart, off_asked==2) and turn it off on POWER (kit_wifi_off,
    off_asked==1). An app sets both app_def.leaving and app_def.switching_off
    for that.

  * The FM discriminator's keying block. While an app listens on the
    discriminator (apps/kit/kit_disc.c voc_link_listen) every keying is
    refused (tx_guard rx-page on). The app must let the listener go when its
    page closes, so the block is lifted.

And every app must be closable at all: a page app on kit_page_shell (its EXIT
and POWER keys are the kit's), or one that calls app_kit_exit itself.

This runs over every app in the list, so a new app is checked by itself. It
reads source only; it changes nothing, least of all on the transmit path.
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent          # firmware/
SRC = ROOT / "src"

checks = failed = 0


def ok(cond, what):
    global checks, failed
    checks += 1
    if not cond:
        failed += 1
        print("test_app_exit: FAILED: " + what)


# --------------------------------------------------------------- the Makefiles

def _join_cont(text):
    return re.sub(r"\\\n", " ", text)


def make_vars(*files):
    """VAR := ... (and += ...) from the Makefiles, line continuations joined,
    comments dropped. The last plain assignment wins; += appends."""
    d = {}
    for f in files:
        for line in _join_cont(f.read_text()).splitlines():
            line = line.split("#", 1)[0]
            m = re.match(r"\s*([A-Za-z_][A-Za-z0-9_]*)\s*(:?=|\+=)\s*(.*)$", line)
            if not m:
                continue
            name, op, val = m.group(1), m.group(2), m.group(3).strip()
            d[name] = (d.get(name, "") + " " + val) if op == "+=" and name in d else val
    return d


def expand(var, d):
    """The text of a make variable with every $(VAR) we know spliced in. Make
    functions ($(filter-out ...), $(wildcard ...), $(shell ...)) are left as
    they are after their inner $(VAR) is spliced; good enough to list the .c
    files a program links."""
    text = d.get(var, "")
    prev = None
    while prev != text:
        prev = text
        text = re.sub(r"\$\(([A-Za-z_][A-Za-z0-9_]*)\)",
                      lambda m: d.get(m.group(1), "") if m.group(1) in d else m.group(0), text)
    return text


def c_files(text):
    return set(re.findall(r"[\w./-]+\.c", text))


def bin_to_var(d, makefile_text, pages_text):
    """Each card app's BIN -> the make variable that lists its sources: from
    the image rules (own-screen apps) and the page_app macro (PAGE_APPS and
    TX_PAGE_APPS, whose var is NAME_PAGE)."""
    bv = {}
    # an own-screen app's image rule names its source var as either
    # $(call objs,$(FOO_SRC)) or $(sort $(call objs,$(FOO_SRC))) (some apps
    # sort for a deterministic link order), so the $(sort ...) wrapper is
    # optional here.
    for m in re.finditer(r"image,apps/(\w+)\.BIN,(?:\$\(sort\s+)?\$\(call objs,\$\((\w+)\)\)", makefile_text):
        bv[m.group(1)] = m.group(2)
    for name in expand("PAGE_APPS", d).split() + expand("TX_PAGE_APPS", d).split():
        bv[name] = name + "_PAGE"
    return bv


def apps_from_build_py():
    """The BIN names in build.py's APPS tuple (not TEMPLATE_APPS, not BOOT)."""
    text = (ROOT / "build.py").read_text()
    m = re.search(r"(?m)^APPS\s*=\s*\((.*?)\n\)", text, re.S)
    return re.findall(r'\("([A-Z0-9]+)\.BIN"', m.group(1)) if m else []


# ----------------------------------------------------------- an app's app_def

def app_def_text(app_c):
    m = re.search(r"struct app_def app_def\s*=\s*\{(.*?)\n\};", app_c, re.S)
    return m.group(1) if m else None


def def_field(body, field):
    """.field = VALUE, -> VALUE (stripped of a leading &), or None."""
    m = re.search(r"\.%s\s*=\s*([^,\n]+)" % re.escape(field), body or "")
    return m.group(1).strip().lstrip("&").strip() if m else None


def dir_of(files):
    """The app's own folder, from its apps/<dir>/<name>_app.c source."""
    for f in sorted(files):
        m = re.match(r"apps/([a-z0-9]+)/[a-z0-9_]+_app\.c$", f)
        if m:
            return m.group(1)
    return None


# ------------------------------------------------------------- the predicates

# a null listener given back to the discriminator: voc_link_listen(0), or a
# ternary that ends in 0 (dpmr/p25t: voc_link_listen(on ? &l : 0))
RELEASE = re.compile(r"voc_link_listen\(\s*(?:0\b|[^);]*\b0\b)[^);]*\)")


def wifi_ok(fields, dir_src):
    """Both exit paths clean the module: app_def.leaving (EXIT) and
    app_def.switching_off (POWER), and the app actually calls the leave and
    the off somewhere in its folder."""
    has_hooks = def_field(fields, "leaving") and def_field(fields, "switching_off")
    leaves = "kit_wifi_leave" in dir_src or "wifi_leave_wait" in dir_src
    offs = "kit_wifi_off" in dir_src or "wifi_off_wait" in dir_src
    return bool(has_hooks) and leaves and offs


def disc_ok(fields, app_c, dir_src):
    """A page app (its close runs the page's .closed) that gives the listener
    back when the page closes."""
    page = def_field(fields, "shell") == "kit_page_shell"
    has_closed = ".closed" in app_c                     # the kit_page struct's close hook
    return page and has_closed and RELEASE.search(dir_src) is not None


def closable(fields, dir_src):
    return def_field(fields, "shell") == "kit_page_shell" or "app_kit_exit" in dir_src


# ------------------------------------------------------------------- the self-check

# the predicates have teeth: a Wi-Fi app that forgets a hook, or a
# discriminator app that never gives the listener back, is rejected
GOOD_WIFI = (".leaving = leaving, .switching_off = kit_wifi_off,", "kit_wifi_leave(); kit_wifi_off();")
BAD_WIFI_NO_OFF = (".leaving = kit_wifi_leave,", "kit_wifi_leave();")              # no switching_off
BAD_WIFI_NO_LEAVE = (".switching_off = kit_wifi_off,", "kit_wifi_off();")          # no leaving
GOOD_DISC = (".shell = &kit_page_shell, .closed = x,", "voc_link_listen(0);")
BAD_DISC_NO_REL = (".shell = &kit_page_shell, .closed = x,", "voc_link_listen(&l);")  # never 0
BAD_DISC_NO_PAGE = (".closed = x,", "voc_link_listen(0);")                          # not a page app

ok(wifi_ok(*GOOD_WIFI), "self-check: a Wi-Fi app with both hooks and both calls passes")
ok(not wifi_ok(*BAD_WIFI_NO_OFF), "self-check: a Wi-Fi app with no switching_off is caught")
ok(not wifi_ok(*BAD_WIFI_NO_LEAVE), "self-check: a Wi-Fi app with no leaving is caught")
ok(disc_ok(GOOD_DISC[0], GOOD_DISC[0], GOOD_DISC[1]), "self-check: a disc app that gives the listener back passes")
ok(not disc_ok(BAD_DISC_NO_REL[0], BAD_DISC_NO_REL[0], BAD_DISC_NO_REL[1]),
   "self-check: a disc app that never gives the listener back is caught")
ok(not disc_ok(BAD_DISC_NO_PAGE[0], BAD_DISC_NO_PAGE[0], BAD_DISC_NO_PAGE[1]),
   "self-check: a disc app that is not a page app is caught")
ok(RELEASE.search("voc_link_listen(on ? &listener : 0);") is not None, "self-check: the ternary release is seen")
ok(RELEASE.search("voc_link_listen(&listener);") is None, "self-check: the start call is not a release")
ok(closable("void x; app_kit_exit();", "app_kit_exit();"), "self-check: an app that calls app_kit_exit is closable")
ok(not closable(".foo = 1,", "nothing here"), "self-check: an app with no way out is caught")


# ---------------------------------------------------------------------- the run

MK = _join_cont((SRC / "Makefile").read_text())
PAGES = _join_cont((SRC / "apps" / "pages.mk").read_text())
D = make_vars(SRC / "Makefile", SRC / "apps" / "pages.mk")
BV = bin_to_var(D, MK, PAGES)
APPS = apps_from_build_py()

ok(len(APPS) >= 30, "the card apps are found in build.py: %d" % len(APPS))

n_wifi = n_disc = 0
for b in APPS:
    var = BV.get(b)
    ok(var is not None, "%s: its sources are found in a Makefile" % b)
    if not var:
        continue
    files = c_files(expand(var, D))
    dd = dir_of(files)
    ok(dd is not None, "%s: its folder is found (apps/<dir>/..._app.c)" % b)
    if not dd:
        continue
    folder = SRC / "apps" / dd
    app_cs = sorted(folder.glob("*_app.c"))
    ok(len(app_cs) == 1, "%s: one *_app.c in apps/%s" % (b, dd))
    if not app_cs:
        continue
    app_c = app_cs[0].read_text()
    body = app_def_text(app_c)
    ok(body is not None, "%s: a struct app_def in %s" % (b, app_cs[0].name))
    dir_src = "".join(f.read_text() for f in folder.glob("*.c"))

    ok(closable(body, dir_src),
       "%s: can be closed (kit_page_shell or app_kit_exit), else EXIT does nothing" % b)

    if "wifi/wifi.c" in files:
        n_wifi += 1
        ok(wifi_ok(body, dir_src),
           "%s uses Wi-Fi: it must set app_def.leaving (-> kit_wifi_leave) and "
           "app_def.switching_off (-> kit_wifi_off), or ShackBox's restart cannot bring the module back" % b)

    if "apps/kit/kit_disc.c" in files:
        n_disc += 1
        ok(disc_ok(body, app_c, dir_src),
           "%s listens on the discriminator: it must be a page app and give the listener back on close "
           "(voc_link_listen with a null listener), or keying stays refused" % b)

ok(n_wifi >= 4, "the Wi-Fi apps are seen: %d" % n_wifi)
ok(n_disc >= 5, "the discriminator apps are seen: %d" % n_disc)

print("test_app_exit: %d apps, %d on Wi-Fi, %d on the discriminator" % (len(APPS), n_wifi, n_disc))
print("test_app_exit: %d checks, %d failed" % (checks, failed))
sys.exit(1 if failed else 0)
