#!/usr/bin/env python3
"""The layout of pages found faulty on the radio, in the screen simulator
(docs/SIMULATOR.md): sim/scripts/fit_pages.txt opens each and runs the
script's "fit" (src/sim/fit.c): no key may lie partly off the screen, no
text may be covered by a box drawn over it.

    python3 tools/test_sim_fit.py [OUT]

Needs the simulator (python3 build.py --sim, or make -C src sim); without
it, it says so and counts that as one failed check, as a test that did
not run is not a pass. The shots are left in OUT (default a temporary
folder). Prints "test_sim_fit: N checks, M failed" as the host tests do;
exit status 1 on a failure.
"""
import pathlib
import re
import subprocess
import sys
import tempfile

REPO = pathlib.Path(__file__).resolve().parent.parent
SIM = REPO / "src" / "build" / "sim" / "shackbox-sim"
SCRIPT = REPO / "sim" / "scripts" / "fit_pages.txt"

checks = failed = 0


def ok(cond, what):
    global checks, failed
    checks += 1
    if not cond:
        failed += 1
        print("FAIL: " + what)


def pages(out):
    """{page: (faults, [fault lines])} from the simulator's output"""
    found, page = {}, None
    for line in out.splitlines():
        m = re.match(r"page (\S+)$", line)
        if m:
            page = m.group(1)
            found[page] = (None, [])
            continue
        m = re.match(r"fit: (\d+) faults$", line)
        if m and page:
            found[page] = (int(m.group(1)), found[page][1])
        elif line.startswith("fit: ") and page:
            found[page][1].append(line)
    return found


def main():
    if not SIM.exists():
        ok(False, "the simulator is not built (%s): make -C src sim" % SIM)
        print("test_sim_fit: %d checks, %d failed" % (checks, failed))
        return 1
    out_dir = sys.argv[1] if len(sys.argv) > 1 else tempfile.mkdtemp(prefix="sim_fit_")
    r = subprocess.run([str(SIM), "-o", out_dir, str(SCRIPT)], capture_output=True, text=True, timeout=600)
    ok(r.returncode == 0, "the script ran (%s)" % r.stderr.strip()[-300:])
    want = re.findall(r"^echo page (\S+)", SCRIPT.read_text(), re.M)
    found = pages(r.stdout)
    ok(len(want) >= 1, "the script names its pages")
    for p in want:
        n, lines = found.get(p, (None, []))
        ok(n is not None, "%s: checked" % p)
        ok(n == 0, "%s: %s faults%s" % (p, n, "".join("\n  " + x for x in lines)))
    # the check itself: what it reports is parsed (a made-up output)
    sample = "page a\nfit: off screen 1,2-3,300 \"\"\nfit: 1 faults\npage b\nfit: 0 faults\n"
    ok(pages(sample) == {"a": (1, ['fit: off screen 1,2-3,300 ""']), "b": (0, [])}, "the output read")
    print("shots in %s" % out_dir)
    print("test_sim_fit: %d checks, %d failed" % (checks, failed))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
