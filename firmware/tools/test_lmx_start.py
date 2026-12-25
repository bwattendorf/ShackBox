#!/usr/bin/env python3
"""The V/UHF LO's set-up at the start, as a test of the sources' order.

    python3 tools/test_lmx_start.py [SRC]

The sub-CPU sets up the LMX2571 (the LO from 25 MHz up) at its radio init.
sublink_start() asks for it right after PWRS, before the FPGA, the SHARC,
the stock GPIO and REFV; after a power-off that set-up did not hold, and
V/UHF heard nothing until a warm restart [HW, 2026-12-18]. So radio.c asks
for the radio init again (sub_lmx_init: sublink_radio_init(), register 13
bit 0), and this checks that it does, where:

  - radio_init() calls sub_lmx_init() after stock_outputs() and ref_start()
    (the GPIO and REFV, the LMX's reference trim);
  - radio_init() calls rf_init() (the front end's DACs and frames) again
    after all of these;
  - sub_lmx_init() calls sublink_radio_init(), then forgets the frequency
    sent (sub_sent = 0xFFFFFFFF), so that it goes to the sub-CPU again;
  - main.c's dsp_task calls radio_init() before its first radio_set().

Reads the sources (SRC, default src/ next to this folder), comments taken
out; builds and runs nothing. Prints "test_lmx_start: N checks, M failed"
as the C tests do (src/Makefile).
"""
import re
import sys
from pathlib import Path

checks = failed = 0


def check(cond, what):
    global checks, failed
    checks += 1
    if not cond:
        failed += 1
        print("FAIL test_lmx_start: " + what)


def code(path):
    """@path's text without its comments (strings kept)"""
    t = path.read_text(encoding="utf-8", errors="replace")
    t = re.sub(r"/\*.*?\*/", lambda m: " " * len(m.group(0)), t, flags=re.S)
    return re.sub(r"//[^\n]*", "", t)


def body(text, name):
    """the body of the function @name (its definition, not a declaration)"""
    m = re.search(r"\b" + name + r"\s*\([^;{)]*\)\s*\{", text)
    if not m:
        return ""
    depth, i = 1, m.end()
    while i < len(text) and depth:
        depth += {"{": 1, "}": -1}.get(text[i], 0)
        i += 1
    return text[m.end():i]


def at(text, call):
    """where @call( first is in @text, -1 if nowhere"""
    m = re.search(r"\b" + re.escape(call) + r"\s*\(", text)
    return m.start() if m else -1


def main():
    src = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parents[1] / "src"
    radio = code(src / "drivers" / "radio.c")
    init = body(radio, "radio_init")
    check(init != "", "radio.c: radio_init() not found")
    lmx = at(init, "sub_lmx_init")
    check(lmx >= 0, "radio_init() does not call sub_lmx_init(): the V/UHF LO is set up "
                    "only by sublink_start(), before the radio is")
    for before in ("stock_outputs", "ref_start"):
        p = at(init, before)
        check(p >= 0 and lmx > p, "radio_init(): sub_lmx_init() not after %s()" % before)

    # the front end's DACs and frames: set up (again) once all of it is up
    # (2026-12-25: every V/UHF signal gone after a cold start, back with
    # rf_init() alone, on beta.3 and beta.4)
    rf = [m.start() for m in re.finditer(r"\brf_init\s*\(", init)]
    for before in ("stock_outputs", "ref_start", "sub_lmx_init"):
        check(rf and rf[-1] > at(init, before) >= 0, "radio_init(): no rf_init() after %s()" % before)

    sub = body(radio, "sub_lmx_init")
    ask = at(sub, "sublink_radio_init")
    check(ask >= 0, "sub_lmx_init() does not call sublink_radio_init()")
    forget = re.search(r"\bsub_sent\s*=\s*0xFFFFFFFF", sub)
    check(forget is not None and forget.start() > ask,
          "sub_lmx_init(): the frequency not sent again after the radio init (sub_sent)")

    main_c = code(src / "app" / "main.c")
    task = body(main_c, "dsp_task")
    ri, rs = at(task, "radio_init"), at(task, "radio_set")
    check(ri >= 0 and rs >= 0 and ri < rs, "dsp_task: radio_init() not before the first radio_set()")

    print("test_lmx_start: %d checks, %d failed" % (checks, failed))
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
