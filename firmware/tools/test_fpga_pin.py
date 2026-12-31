#!/usr/bin/env python3
"""The FPGA design the firmware transmits on without asking is the one the
release ships (Bruce, 2026-12-26): drivers/tx_guard.h's TXG_RELEASE_FPGA_*,
the firmware's one pin, against the release tool's (tools/release.py, which
refuses to pack another FPGATEST.BIN), the installer's (shackbox_setup.py)
and the site card's (../tools/site_card.py). With SBX_FPGATEST_BIN naming
the file: its size and SHA-256 too."""
import hashlib
import os
import pathlib
import re
import sys

HERE = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import release                          # noqa: E402

checks = fails = 0


def ok(cond, what):
    global checks, fails
    checks += 1
    if not cond:
        fails += 1
        print("FAIL: " + what)


def py_pin(path):
    m = re.findall(r'^FPGATEST_SHA256 = "([0-9a-f]{64})"$', path.read_text(encoding="utf-8"), flags=re.M)
    return m[0] if len(m) == 1 else None


SRC = HERE.parent / "src"
h = (SRC / "drivers" / "tx_guard.h").read_text(encoding="utf-8")
pin = re.findall(r'^#define TXG_RELEASE_FPGA_SHA256 "([0-9a-f]{64})"$', h, flags=re.M)
size = re.findall(r"^#define TXG_RELEASE_FPGA_SIZE\s+(\d+)u$", h, flags=re.M)
ok(len(pin) == 1 and len(size) == 1, "tx_guard.h: one pin, 64 lower-case hex digits, and its size")
pin, size = (pin + [""])[0], int((size + ["0"])[0])
ok(release.FPGATEST_SHA256 == pin, "tools/release.py ships %s, the firmware's pin is %s" % (release.FPGATEST_SHA256, pin))
ok(py_pin(HERE / "shackbox_setup.py") == pin, "tools/shackbox_setup.py's pin is the firmware's")
card = HERE.parent.parent / "tools" / "site_card.py"
if card.exists():
    ok(py_pin(card) == pin, "../tools/site_card.py's pin is the firmware's")
    prev = re.findall(r'^#define TXG_PREV_FPGA_SHA256\s+"([0-9a-f]{64})"$', h, flags=re.M)
    sc = re.findall(r'^FPGATEST_PREV = "([0-9a-f]{64})"$', card.read_text(encoding="utf-8"), flags=re.M)
    u7 = re.findall(r'^#define TXG_U7_FPGA_SHA256\s+"([0-9a-f]{64})"$', h, flags=re.M)
    ok(u7 == ["900e892532ba74b9a223672c534ee7c32782f4cba76d257f147eac1f37d26659"] and u7[0] not in (pin, prev[0]), "update 7's design (fixed4) is still taken")
    ok(len(prev) == 1 and prev == sc and prev[0] != pin, "the design before it: the same in tx_guard.h and site_card.py")
# in one place in the firmware's sources
seen = [p.relative_to(SRC).as_posix() for d in ("app", "apps", "boot", "drivers", "lib", "remote", "rtos", "ui", "wifi")
        for p in sorted((SRC / d).rglob("*.[ch]")) if pin and pin in p.read_text(encoding="utf-8", errors="replace")]
ok(seen == ["drivers/tx_guard.h"], "the pin is in drivers/tx_guard.h only: %s" % seen)
path = os.environ.get("SBX_FPGATEST_BIN")
if path and os.path.exists(path):
    data = pathlib.Path(path).read_bytes()
    ok(len(data) == size and hashlib.sha256(data).hexdigest() == pin, "%s is the pinned file" % path)

print("test_fpga_pin: %d checks, %d failed" % (checks, fails))
sys.exit(1 if fails else 0)
