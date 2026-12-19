#!/usr/bin/env python3
"""tools/stack_depth.py on made-up disassembly: frames added (pushes,
vpushes, every "sub sp, sp, #N"), the deepest call chain followed (bl,
blx, a tail branch into another function; not a branch inside one),
callbacks (--via) added on top, rtos_recover and --stop not followed,
recursion and a run-time frame refused; then a task over its stack
refused and one inside it passed; STACK read from a #define.

    python3 tools/test_stack_depth.py

Prints "test_stack_depth.py: N checks, M failed" as the C tests do.
"""
import os
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import stack_depth as S  # noqa: E402

checks = failed = 0


def ok(cond, what):
    global checks, failed
    checks += 1
    if not cond:
        failed += 1
        print("FAIL: " + what)


def dis(funcs):
    """objdump -d's text for {name: [instruction, ...]}"""
    out, at = [], 0x20100000
    for name, insns in funcs.items():
        out += ["", "%08x <%s>:" % (at, name)]
        for i in insns:
            out.append("%8x:\t%s" % (at, i))
            at += 4
    return out


def refused(lines, task, why):
    try:
        S.check(lines, task, 1 << 20, 0)
    except SystemExit as e:
        return why in str(e)
    return False


CODE = dis({
    "task": ["push\t{r4, r5, r6, r7, r8, r9, sl, fp, lr}",      # 36
             "sub\tsp, sp, #148",                                # 184
             "bl\t20200000 <small>",
             "bleq\t20200100 <big>",
             "b\t20100008 <task+0x8>",                           # inside: not a call
             "blx\tr3"],                                         # through a register
    "small": ["push\t{r4, lr}", "sub\tsp, sp, #8", "bx\tlr"],    # 16
    "big": ["push\t{r4, r5, r6, r7, r8, r9, sl, fp, lr}",        # 36
            "add\tfp, sp, #28",
            "sub\tsp, sp, #360",
            "sub\tsp, sp, #7168",                                # 7564
            "bl\t20300000 <new>",
            "sub\tsp, fp, #28",                                  # the epilogue: not a frame
            "pop\t{r4, r5, r6, r7, r8, r9, sl, fp, pc}"],
    "new": ["push\t{r4, r5, r6, r7, r8, r9, sl, fp, lr}", "vpush\t{d8-d15}",   # 36 + 64
            "sub\tsp, sp, #708", "sub\tsp, sp, #9216",           # 10024
            "b\t20400000 <leaf>"],                               # a tail call
    "leaf": ["str\tlr, [sp, #-4]!", "sub\tsp, sp, #12", "bx\tlr"],   # 16
    "cb": ["push\t{r4, r5, r6, lr}", "bl\t20500000 <rtos_recover>"],  # 16
    "rtos_recover": ["push\t{r4, lr}", "bl\t20600000 <deep>"],   # 8, not followed
    "deep": ["sub\tsp, sp, #65536"],
    "loop_a": ["push\t{lr}", "bl\t1 <loop_b>"],
    "loop_b": ["push\t{lr}", "bl\t1 <loop_a>"],
    "vla": ["push\t{fp, lr}", "sub\tsp, sp, r3"],
})

f = S.parse(CODE)
ok(f["task"][0] == 184 and f["task"][1] == {"small", "big"} and f["task"][2] == 1,
   "task: 184 bytes, small and big called, one call through a register: %r" % (f["task"],))
ok(f["big"][0] == 7564, "big: push, two subs; not the epilogue's sub sp, fp: %d" % f["big"][0])
ok(f["new"][0] == 10024 and f["new"][1] == {"leaf"}, "new: vpush of 8 d-registers, a tail call: %r" % (f["new"],))
ok(f["leaf"][0] == 16, "leaf: str lr, [sp, #-4]! and a sub: %d" % f["leaf"][0])
used, path = S.depth(f, "task")
ok(used == 184 + 7564 + 10024 + 16 and path == ["task", "big", "new", "leaf"],
   "task's deepest chain: %d %r" % (used, path))
ok(S.depth(f, "cb") == (24, ["cb", "rtos_recover"]), "rtos_recover not followed: %r" % (S.depth(f, "cb"),))
ok(S.depth(f, "task", stop=["big"])[0] == 184 + 7564, "--stop: only its own frame")
ok(refused(CODE, "loop_a", "recursion"), "recursion: no bound")
ok(refused(CODE, "vla", "run time"), "a frame sized at run time: no bound")

worst = 184 + 7564 + 10024 + 16 + 24
bad, text = S.check(CODE, "task", 12288, 1024, via=["cb"])
ok(bad == 1 and "at most %d bytes of 12288" % worst in text, "over 12 KB: refused (%s)" % text)
bad, text = S.check(CODE, "task", worst + 1024, 1024, via=["cb"])
ok(bad == 0, "inside it with the margin: passed (%s)" % text)
bad, text = S.check(CODE, "task", worst + 1023, 1024, via=["cb"])
ok(bad == 1, "a byte short of the margin: refused (%s)" % text)
bad, text = S.check(CODE, "nothing", 1 << 20, 0)
ok(bad == 1 and "no function nothing" in text, "an unknown task: refused (%s)" % text)

with tempfile.TemporaryDirectory() as d:
    src = os.path.join(d, "x_rx.c")
    Path(src).write_text("#define STACKY  1\n#define STACK   6144   /* words */\n")
    ok(S.stack_bytes(src + ":STACK") == 24576 and S.stack_bytes("12288") == 12288,
       "STACK from its #define (words), or bytes")
    try:
        S.stack_bytes(src + ":NONE")
        ok(False, "no such #define: refused")
    except SystemExit as e:
        ok("no #define NONE" in str(e), "no such #define: refused")

print("test_stack_depth.py: %d checks, %d failed" % (checks, failed))
sys.exit(1 if failed else 0)
