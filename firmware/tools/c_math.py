#!/usr/bin/env python3
"""C code must get C's own maths functions, never shackbox-modes' ones.

shackbox-modes is built hard-float: its floorf, sinf, cosf ... take and give
their numbers in VFP registers. The firmware's C is softfp: in r0. Rust's
library has them as weak symbols, so a link that meets it before libm takes
them for the C code too, without a word (--no-warn-mismatch), and every call
gives rubbish: FREEDV.BIN's codec2 stopped at its first floorf on the radio
(2026-12-25). So FREEDV.BIN links a copy of the library with its maths
functions renamed (all its own calls with them), and every link is checked.

  c_math.py --rename NM OBJCOPY LIB OUT   LIB with its maths functions renamed
  c_math.py --check NM ELF OBJECT...      1 if a C object's maths call has a weak (Rust's) function
  c_math.py --self-test                   the check's own test
"""
import re
import subprocess
import sys
import tempfile
from pathlib import Path

MATH = re.compile(
    r"^(?:a?(?:sin|cos|tan)h?|atan2|exp(?:2|10|m1)?|log(?:2|10|1p|b)?|pow|sqrt|cbrt|hypot|fabs|floor|ceil|"
    r"round(?:even)?|trunc|l?l?r(?:int|ound)|nearbyint|fmod|remainder|remquo|fma|fmin|fmax|fdim|copysign|"
    r"ldexp|frexp|modf|ilogb|scalbl?n|sincos|[tl]gamma|erfc?|nextafter|j[01n]|y[01n])f?$")
PREFIX = "sbx_rust_"


def run(*cmd):
    return subprocess.run(cmd, capture_output=True, text=True, check=True).stdout.splitlines()


def weak(nm_lines):
    """the maths functions an nm listing defines weakly"""
    parts = (line.split() for line in nm_lines)
    return {p[-1] for p in parts if len(p) >= 2 and p[-2] in ("W", "V") and MATH.match(p[-1]) and len(p) > 2}


def wanted(nm_lines):
    """the maths functions an nm -u listing asks for"""
    return {line.split()[-1] for line in nm_lines if line.split() and MATH.match(line.split()[-1])}


def wrong(elf_lines, object_lines):
    return sorted(weak(elf_lines) & wanted(object_lines))


def rename(nm, objcopy, lib, out):
    names = sorted({n for n in (line.split()[-1] for line in run(nm, "--defined-only", lib) if line.split())
                    if MATH.match(n)})
    with tempfile.TemporaryDirectory() as d:
        table = Path(d) / "names"
        table.write_text("".join("%s %s%s\n" % (n, PREFIX, n) for n in names))
        subprocess.run([objcopy, "--redefine-syms=" + str(table), lib, out], check=True)
    left = weak(run(nm, out))
    if not names or left:
        sys.exit("c_math: %s: %d functions renamed, left: %s" % (out, len(names), sorted(left)))
    print("c_math: %d maths functions of the library renamed for C code to have libm's" % len(names))


def self_test():
    checks = failed = 0

    def ok(cond, what):
        nonlocal checks, failed
        checks += 1
        if not cond:
            failed += 1
            print("FAIL: " + what)

    calls = ["         U floorf", "         U strcmp", "         U cosf"]
    ok(wrong(["200b5ce0 W floorf", "200b5e28 W cosf"], calls) == ["cosf", "floorf"], "Rust's floorf and cosf found")
    ok(wrong(["200b5ce0 T floorf", "200b5e28 T cosf"], calls) == [], "libm's own are right")
    ok(wrong(["200b5ce0 W fmodf"], calls) == [], "a weak one no C code calls is Rust's own business")
    ok(wrong(["200b5ce0 W strcmp"], calls) == [], "not a maths function")
    ok(wrong(["200b5ce0 W sbx_rust_floorf", "2 T floorf", "3 T cosf"], calls) == [], "renamed")
    for n in ("floorf", "sin", "atan2f", "log10f", "sqrtf", "acosf", "round", "lroundf", "fabs", "hypotf", "powf"):
        ok(MATH.match(n), n + " is a maths function")
    for n in ("memcpy", "sbx_js8_init", "logs", "power", "rounds", "__aeabi_fmul", "floor_id"):
        ok(not MATH.match(n), n + " is not")
    print("test_c_math: %d checks, %d failed" % (checks, failed))
    return 1 if failed else 0


def main(argv):
    if argv == ["--self-test"]:
        return self_test()
    if len(argv) == 5 and argv[0] == "--rename":
        rename(*argv[1:])
        return 0
    if len(argv) > 3 and argv[0] == "--check":
        bad = wrong(run(argv[1], argv[2]), run(argv[1], "-u", *argv[3:]))
        if bad:
            print("c_math: %s: C code calls the Rust library's hard-float %s" % (argv[2], ", ".join(bad)))
        return 1 if bad else 0
    print(__doc__)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
