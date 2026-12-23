#!/usr/bin/env python3
"""tools/ui_checks_new.py checks itself and, if the simulator is built,
runs against it (docs/NIGHTLY.md).

    python3 tools/test_ui_checks_new.py

Two parts:

  1. The forbidden-command guard (always). ui_checks_new is receive only:
     it must never emit `tx`, `go`, `md`, `fpga`, `put`, `restart`, `ptt`,
     a dial, or a `ui key` that is not EXIT or the MULTI push. This part
     builds every check's console lines and fails if `forbidden_lines`
     finds one, so a check that reached for a forbidden command could not
     slip in. It also feeds the guard lines it must reject (a `tx on`, an
     `fpga` switch, a `ui dial`, a stray `ui key CALL`) and fails if the
     guard lets any through, so the guard itself cannot go quietly broken.

  2. The simulator (when src/build/sim/shackbox-sim is there). Runs
     ui_checks_new's own main against it and fails if any check failed.
     When the simulator is not built the part is skipped with a note (as
     tools/test_sim_all_pages.py needs it built first); build it with
     `make -C src sim`.

Prints "test_ui_checks_new: N checks, M failed" as the host tests do;
exit status 1 on a failure.
"""
import os
import pathlib
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ui_checks_new as uc

REPO = pathlib.Path(__file__).resolve().parent.parent
checks = failed = 0


def check(cond, what):
    global checks, failed
    checks += 1
    if not cond:
        failed += 1
        print("FAILED: " + what)


def guard_part():
    # every check's lines are receive only
    for c in uc.CHECKS:
        lines = uc.lines_for(c, 2000, 4000)
        bad = uc.forbidden_lines("\n".join(lines))
        check(not bad, "%s sends only allowed commands; forbidden: %s" % (c["name"], "; ".join(bad)))

    # the guard rejects every line a receive-only check may not send
    must_reject = [
        "tx on 2",
        "go 20000000",
        "md 209c8000 4",
        "fpga stock",
        "put APP.BIN",
        "restart",
        "ptt",
        "gen_tx unlock ft8",
        "dvtx unlock dmr",
        "radio 14080000 RTTY",   # would change the mode
        "ui dial MAIN 4",        # would turn a dial
        "ui key CALL",           # a key that is not EXIT or the MULTI push
        "ui touch",              # an ok head but it is still scanned for its head
    ]
    for line in must_reject:
        bad = uc.forbidden_lines(line)
        if line == "ui touch":   # a well-formed head, allowed; here only to prove touches are allowed
            check(not bad, "the guard allows a plain `ui touch` line")
        else:
            check(bool(bad), "the guard rejects %r" % line)

    # the guard allows the lines the checks really use
    for line in ["ui open VOICE MODES", "ui touch 190 247", "ui key EXIT",
                 "ui key MULTI_push", "ui page", "ui main", "wait 500", "shot a.png", "# a comment"]:
        check(not uc.forbidden_lines(line), "the guard allows %r" % line)


def sim_part():
    sim = REPO / "src" / "build" / "sim" / "shackbox-sim"
    if not sim.exists():
        print("test_ui_checks_new: the simulator is not built (%s); the simulator part did not run." % sim)
        print("  Build it with: make -C src sim   (see docs/NIGHTLY.md)")
        return
    out = tempfile.mkdtemp(prefix="test_ui_checks_new_")
    argv = sys.argv
    sys.argv = ["ui_checks_new", "--out", out]
    try:
        uc.checks = uc.failed = 0
        rc = uc.main()
    finally:
        sys.argv = argv
    check(uc.checks > 0, "the simulator ran the checks (%d)" % uc.checks)
    check(rc == 0 and uc.failed == 0, "every check passes in the simulator (%d failed; logs in %s)"
          % (uc.failed, out))


def main():
    guard_part()
    sim_part()
    print("test_ui_checks_new: %d checks, %d failed" % (checks, failed))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
