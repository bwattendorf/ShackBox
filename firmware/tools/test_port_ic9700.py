#!/usr/bin/env python3
"""The IC-9700's files are in no program for a radio (docs/ports/IC9700_GAP.md).

They are a description and transmit band tables, for tests and the simulator
only. This reads the build's own files: nothing that goes into BOOT.BIN,
APP.BIN or a card app may name them, make BOARD=ic9700 must stop, and the
band tables must refuse to compile without SBX_PORT_IC9700, which only the
tests' line may set."""
import pathlib
import re
import subprocess
import sys
import tempfile

SRC = pathlib.Path(__file__).resolve().parent.parent / "src"
checks = failed = 0


def check(ok, what):
    global checks, failed
    checks += 1
    if not ok:
        failed += 1
        print("test_port_ic9700.py: " + what)


def main():
    # the Makefiles: only comments and the tests' own lines
    for f in [SRC / "Makefile", *SRC.glob("board/*/build.mk"), *SRC.glob("apps/*/*.mk")]:
        for n, line in enumerate(f.read_text().replace("\\\n", " ").splitlines(), 1):
            if line.lstrip().startswith("#"):
                continue
            if "ic9700" in line.lower() or "radio_desc" in line:
                check(line.startswith(("TESTS +=", "export TEST_SRC_")) or "tools/test_port_ic9700.py" in line,
                      f"{f.name}:{n}: outside the tests: {line.strip()[:80]}")
    # the sources: who includes them
    for f in SRC.rglob("*.[chS]"):
        rel = f.relative_to(SRC).as_posix()
        if rel.startswith(("third_party/", "build/", "tests/", "sim/", "board/ic9700/", "board/radio_desc",
                           "board/ic705/radio_desc")):
            continue
        # comments may (wifi/tci.c credits OpenHamShack-9700's board/ic9700/tci.c)
        text = re.sub(r"/\*.*?\*/|//[^\n]*", "", f.read_text(errors="replace"), flags=re.S)
        for word in ("SBX_PORT_IC9700", "board/ic9700", "radio_desc.h"):
            if word in text:
                check(False, f"{rel} names {word}")
    check(True, "")
    # no such board to build
    check(not (SRC / "board/ic9700/build.mk").exists(), "board/ic9700/build.mk exists")
    r = subprocess.run(["make", "-s", "-n", "BOARD=ic9700", "boot"], cwd=SRC, capture_output=True, text=True)
    check(r.returncode != 0 and "unknown BOARD" in r.stderr, "make BOARD=ic9700 did not stop")
    # the tables refuse
    with tempfile.TemporaryDirectory() as d:
        cc = ["gcc", "-Iinclude", "-Idrivers", "-Itests/host", "-c", "board/ic9700/tx_bands.c", "-o", d + "/x.o"]
        r = subprocess.run(cc, cwd=SRC, capture_output=True, text=True)
        check(r.returncode != 0 and "not in any build" in r.stderr, "tx_bands.c compiled without SBX_PORT_IC9700")
        r = subprocess.run(cc + ["-DSBX_PORT_IC9700"], cwd=SRC, capture_output=True, text=True)
        check(r.returncode == 0, "tx_bands.c does not compile with it: " + r.stderr[:200])
    print(f"test_port_ic9700.py: {checks} checks, {failed} failed")
    return failed != 0


if __name__ == "__main__":
    sys.exit(main())
