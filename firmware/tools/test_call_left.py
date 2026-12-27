#!/usr/bin/env python3
"""The voc task ends the call being received wherever it leaves a mode's
receiver (app/voc_cmd.c, drivers/call_rx.h call_rx_left): in the two places
that empty the receiver's ring for another one. test_call_path.c tests what
call_rx_left does.

    python3 tools/test_call_left.py
"""
import pathlib
import re

SRC = pathlib.Path(__file__).resolve().parent.parent / "src"
checks = failed = 0


def check(ok, what):
    global checks, failed
    checks += 1
    if not ok:
        failed += 1
        print("FAIL:", what)


text = (SRC / "app/voc_cmd.c").read_text(encoding="utf-8")
for cond in (r"if \(l != listen_on\) \{", r"if \(m != link_mode\) \{"):
    m = re.search(cond + r"(.*?)rx_start\(\)", text, re.S)
    check(m, f"voc_cmd.c has {cond}")
    check(m and "call_rx_left();" in m.group(1), f"{cond}: the call ended before the new receiver starts")
print(f"test_call_left: {checks} checks, {failed} failed")
