#!/usr/bin/env python3
"""sim/fake_tq8.c must never reach a radio build.

fake_tq8.c stands in for the tq8 C interface (shackbox_tq8.h) in the
simulator only: it does no real reading or sealing, so a radio that linked it
would "load" a certificate that is not real (docs/LOGGING_DESIGN.md B5). The
radio links the Rust tq8 library instead.

This guard checks that:
  1. fake_tq8.c lives under firmware/src/sim/ (only sim/sim.mk's wildcard
     sim/*.c compiles it; the radio Makefile and build.py never wildcard
     sim/);
  2. no radio build file (src/Makefile, apps/pages.mk, build.py) names
     fake_tq8 in a source list;
  3. fake_tq8.c actually defines the sbx_tq8_* entry points (a real stand-in)
     and carries the "never a radio build" warning;
  4. the random numbers that seal a key come from the Wi-Fi module's generator
     in a radio build and from nowhere else.
"""
import re
import shutil
import subprocess
import sys
from pathlib import Path

SRC = Path(__file__).resolve().parent.parent / "src"
REPO_FW = SRC.parent

checks = 0
fails = 0


def ok(cond, msg):
    global checks, fails
    checks += 1
    if not cond:
        fails += 1
        print("FAIL:", msg)


fake = SRC / "sim" / "fake_tq8.c"
ok(fake.exists(), "firmware/src/sim/fake_tq8.c is there")

# 1. it lives under sim/ and nowhere else
others = [p for p in SRC.rglob("fake_tq8.c") if p != fake]
ok(not others, "fake_tq8.c exists only under sim/ (%s)" % ", ".join(str(p) for p in others))

# 2. no radio build file names it in a source list
RUNNER = "rt test_fake_tq8_guard python3 ../tools/test_fake_tq8_guard.py; \\"
for rel in ("Makefile", "apps/pages.mk"):
    txt = (SRC / rel).read_text(errors="replace").replace("test_fake_tq8_guard", "")    # this test's own line
    # the only acceptable mention would be a comment; there is none today
    # (the one line of make test that runs this very check is not a source)
    named = [l.strip() for l in txt.splitlines() if "fake_tq8" in l]
    if rel == "Makefile":
        named = [l for l in named if l != RUNNER]
    ok(not named, "%s does not name fake_tq8 (radio sources)" % rel)
    # and the radio Makefile must not wildcard sim/*.c into a radio list
    if rel == "Makefile":
        ok(not re.search(r"(APP_SRC|BOOT_SRC|GUI|COMMON)\b[^\n]*\bsim/", txt),
           "Makefile does not pull sim/ into a radio source list")
bp = REPO_FW / "build.py"
if bp.exists():
    ok("fake_tq8" not in bp.read_text(errors="replace"), "build.py does not name fake_tq8")

# 3. it is a real stand-in and warns against shipping
body = fake.read_text(errors="replace") if fake.exists() else ""
for sym in ("sbx_tq8_file_kind", "sbx_tq8_p12_info", "sbx_tq8_p12_seal",
            "sbx_tq8_seal", "sbx_tq8_open_seal", "sbx_tq8_p12_password_state",
            "sbx_tq8_sealed_len", "sbx_tq8_p12_cert_der", "sbx_tq8_cert_info_der",
            "sbx_tq8_file_cert"):
    ok(re.search(r"\b%s\b\s*\(" % sym, body) is not None,
       "fake_tq8.c defines %s (a stand-in for the library)" % sym)
ok(re.search(r"never\b.*\bradio build", body, re.I | re.S) is not None,
   "fake_tq8.c carries the 'never a radio build' warning")

# 4. the random numbers a key is sealed with (apps/kit/kit_random.h): one
# source in the radio's code, the Wi-Fi module's true random number generator,
# strong (two do not link), and nothing else to fall back to; the simulator's
# deterministic one only in fake_tq8.c, which no compiler takes without SIM
DEF = re.compile(r"^int kit_random_source\(", re.M)
defs = sorted(str(p.relative_to(SRC)).replace("\\", "/") for p in SRC.rglob("*.c")
              if "third_party" not in p.parts and DEF.search(p.read_text(errors="replace")))
ok([d for d in defs if not d.startswith("tests/")] == ["apps/kit/kit_wifi.c", "sim/fake_tq8.c"],
   "kit_random_source: kit_wifi.c's and the simulator's only (%s)" % ", ".join(defs))
ok(re.search(r"^#if !SIM\n#error ", body, re.M) is not None and body.index("#error") < body.index("#include"),
   "fake_tq8.c does not compile without SIM")
kw = (SRC / "apps/kit/kit_wifi.c").read_text()
src_fn = kw[kw.index("int kit_random_source("):]
src_fn = src_fn[:src_fn.index("\n}\n")]
ok("wifi_random(" in src_fn, "kit_wifi.c's source is the module's (wifi_random)")
wf = (SRC / "wifi/wifi.c").read_text()
ok("nwp_random(rnd_buf" in wf and "SL_NETUTIL_TRUE_RANDOM" in (SRC / "wifi/nwp.c").read_text(),
   "wifi_random's bytes are SL_NETUTIL_TRUE_RANDOM's")
kr = (SRC / "apps/kit/kit_random.c").read_text()
for f in (kr, src_fn, (SRC / "apps/logsend/logsend_tq8.c").read_text(), (SRC / "apps/logsend/logsend_ui.c").read_text()):
    ok(not re.search(r"\brand\(|\bsrand|xorshift|lfsr|__weak|weak\)|ticks\(\)", re.sub(r"/\*.*?\*/", "", f, flags=re.S)),
       "no weaker random numbers, no weak symbol")
ok("weak" not in (SRC / "apps/kit/kit_random.h").read_text().replace("Not weak", "").replace("weaker", ""),
   "kit_random.h declares it strong")
mk = (SRC / "apps/pages.mk").read_text()
page = re.search(r"^LOGSEND_PAGE\s*:?=((?:.*\\\n)*.*)$", mk, re.M).group(1)
ok("$(KIT_WIFI_SRC)" in page and "apps/kit/kit_random.c" in page, "LOGSEND links the module's driver and the check")
ok("sim/" not in page, "LOGSEND's page has nothing of the simulator's")

# 5. the program itself, when it has been built: the module's call is in it,
# the simulator's stand-ins are not
elf = SRC / "build" / "apps" / "LOGSEND.elf"
nm = shutil.which("arm-none-eabi-nm") or shutil.which("nm")
if elf.exists() and nm:
    names = subprocess.run([nm, str(elf)], capture_output=True, text=True).stdout
    for want in ("kit_random_source", "wifi_random", "nwp_random", "sl_NetUtilGet", "kit_random_good"):
        ok(re.search(r" [Tt] %s$" % want, names, re.M) is not None, "LOGSEND.elf has %s" % want)
    ok(not re.search(r" [Ww] kit_random_source$", names, re.M), "LOGSEND.elf's source is strong")
    ok("SBXFAKEP12" not in elf.read_bytes().decode("latin-1"), "LOGSEND.elf has nothing of fake_tq8.c")
else:
    print("test_fake_tq8_guard: LOGSEND.elf not built: its symbols not looked at")

print("test_fake_tq8_guard %d checks, %d failed" % (checks, fails))
sys.exit(1 if fails else 0)
