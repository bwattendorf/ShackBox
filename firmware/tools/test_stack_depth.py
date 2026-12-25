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
import re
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

# --call: called through a pointer from the task's top: its own frame and
# the deepest of them, only if that is more than the code's own chain
bad, text = S.check(CODE, "cb", 24, 0, call=["leaf"])
ok(bad == 1 and "at most 32 bytes" in text and "cb > leaf" in text, "--call: cb's 16 and leaf's 16 (%s)" % text)
bad, text = S.check(CODE, "task", worst, 24, call=["leaf", "cb"])
ok(bad == 0 and "at most %d bytes" % (worst - 24) in text, "--call: the code's own chain is deeper (%s)" % text)
bad, text = S.check(CODE, "cb", 1 << 20, 0, call=["leaf", "none"])
ok(bad == 1 and "no function none (--call)" in text, "--call: an unknown one refused (%s)" % text)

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

# two static functions of one name (start() in two files): two functions,
# each call to the one its address names, never one with both's callees
TWO = ["", "20000000 <a_task>:", "20000000:\tpush\t{lr}", "20000004:\tbl\t20000100 <start>",
       "", "20000100 <start>:", "20000100:\tpush\t{lr}", "20000104:\tbx\tlr",
       "", "20000200 <start>:", "20000200:\tpush\t{r4, lr}", "20000204:\tbl\t20000300 <huge>",
       "", "20000300 <huge>:", "20000300:\tsub\tsp, sp, #9000",
       "", "20000400 <b_task>:", "20000400:\tpush\t{lr}", "20000404:\tb\t20000208 <start+0x8>"]
f2 = S.parse(TWO)
ok(S.depth(f2, "a_task") == (8, ["a_task", "start@20000100"]),
   "two start()s: a_task calls its own, not the other's huge: %r" % (S.depth(f2, "a_task"),))
ok(S.depth(f2, "b_task")[0] == 4 + 8 + 9000, "a branch into the other start(): that one (%r)" % (S.depth(f2, "b_task"),))

# --deep F=N: a recursion through F taken N deep (the loop's frames N - 1
# more times); through no listed function it is still an error
REC = dis({"draw_task": ["push\t{lr}", "bl\t1 <redraw>"],
           "redraw": ["push\t{r4, lr}", "sub\tsp, sp, #40", "bl\t1 <obj>", "bl\t1 <leaf2>"],
           "obj": ["push\t{r4, r5, r6, lr}", "bl\t1 <redraw>"],
           "leaf2": ["sub\tsp, sp, #100"]})
fr = S.parse(REC)
used, path = S.depth(fr, "draw_task", deep={"redraw": 5})
ok(used == 4 + 48 + 100 + (48 + 16) * 4, "--deep redraw=5: the loop four times more: %d %r" % (used, path))
used, path = S.depth(fr, "draw_task", deep={"obj": 5})
ok(used == 4 + 48 + 100 + (48 + 16) * 4, "--deep: any function of the loop names it: %d" % used)
ok(refused(REC, "draw_task", "recursion"), "a recursion not listed: no bound")
used, path = S.depth(fr, "draw_task", deep={"~edra": 5})
ok(used == 4 + 48 + 100 + (48 + 16) * 4, "--deep ~edra=5: by a part of the name: %d" % used)
try:
    S.depth(fr, "draw_task", deep={"~nowhere": 5})
    ok(0, "--deep ~PART of no function in the loop: still no bound")
except SystemExit:
    ok(1, "")

# --all: every xTaskCreate found under a source folder, each against its
# own stack (a number, a #define in its file or a header), tests/ and the
# others not looked in; one over, one unreadable, one with no bound: each
# a failure; one not linked: said, not counted
with tempfile.TemporaryDirectory() as d:
    def put(rel, text):
        path = Path(d) / rel
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text)
    put("app/sizes.h", "#define BIG_STACK (5 * 1024)   /* words */\n")
    put("app/a.c", '#define STACK   2048   /* words: 8 kB */\n'
                   'void f(void) { xTaskCreate(task, "a", STACK, 0, 1, &t); }\n')
    put("app/b.c", 'void g(void) {\n    xTaskCreate(small, "b",\n                512, 0, 3, 0);\n'
                   '    xTaskCreate(big, "c", BIG_STACK, b, 1, 0);\n}\n')
    put("app/c.c", 'void h(void) { xTaskCreate(loop_a, "d", 4096u, 0, 1, 0); '
                   'xTaskCreate(cb, "e", WHO_KNOWS, 0, 1, 0); xTaskCreate(gone, "f", 64, 0, 1, 0); }\n')
    put("tests/test_x.c", 'xTaskCreate(task, "x", 1, 0, 1, 0);\n')
    put("apps/kit/k.c", 'xTaskCreate(task, "k", 1, 0, 1, 0);\n')
    tasks = S.tasks_in(d)
    ok(sorted((t[0], t[2]) for t in tasks) == [("big", 5120), ("cb", None), ("gone", 64), ("loop_a", 4096),
                                               ("small", 512), ("task", 2048)],
       "--all: the tasks and their stacks in words: %r" % sorted(tasks))
    ok(S.words("(10 * 1024)", {}) == 10240 and S.words("VOC_STACK", {"VOC_STACK": "8192"}) == 8192
       and S.words("A + B", {"A": "B * 2", "B": "3"}) == 9 and S.words("sizeof x", {}) is None,
       "--all: stack sizes read")
    bad, text = S.check_all(CODE, tasks, 1024)
    out = "\n".join(text)
    ok(bad == 3, "--all: three fail (task over, cb unread, loop_a no bound): %d\n%s" % (bad, out))
    ok("stack_depth: c (app/b.c): task big at most 17604 bytes of 20480" in out, "--all: big inside its stack")
    ok("FAIL a (app/a.c): task task at most 17788 bytes of 8192" in out, "--all: the task over its stack said (%s)" % out)
    ok("FAIL d (app/c.c): recursion" in out, "--all: no bound said")
    ok("FAIL task e (cb, app/c.c): its stack size not read" in out, "--all: an unread stack said")
    ok("task f (gone, app/c.c): not linked" in out, "--all: a task not linked said")
    ok("stack_depth: b (app/b.c): task small at most 16 bytes of 2048" in out, "--all: a task inside its stack")
    bad, text = S.check_all(CODE, [t for t in tasks if t[0] in ("small", "task")], 1024,
                            {"task": ["cb"]})
    ok(bad == 1 and "at most %d bytes" % worst in "\n".join(text), "--all: --via TASK=F adds F (%s)" % text)

# every task a page app makes is held against its stack at its link
# (src/apps/pages.mk, src/Makefile page_app): its own by NAME_STACK, the
# kit's that send or listen by NAME_TXLIB and NAME_DISC, the gui task always
SRC = Path(__file__).resolve().parent.parent / "src"
mk = re.sub(r"\\\n", " ", (SRC / "apps" / "pages.mk").read_text())
# (the station page's files, which the page apps link, are the Makefile's own)
mk += "\n" + re.search(r"^KIT_STATION_SRC := .*$", re.sub(r"\\\n", " ", (SRC / "Makefile").read_text()), re.M).group(0)
var = {k: v.split() for k, v in re.findall(r"^(\w+)\s*:=\s*(.*)$", mk, re.M)}
apps = var["PAGE_APPS"] + var["TX_PAGE_APPS"] + var["TEMPLATE_APPS"]
ok(len(apps) > 10, "the page apps found: %s" % apps)
for a in apps:
    files = [f for w in var[a + "_PAGE"] for f in (var[w[2:-1]] if w.startswith("$(") else [w]) if f.endswith(".c")]
    made = {fn for f in files if not f.startswith(("apps/kit/", "wifi/"))
            for fn in re.findall(r"xTaskCreate\(\s*(\w+)", (SRC / f).read_text(errors="replace"))}
    named = {var[a + "_STACK"][0]} if a + "_STACK" in var else set()
    ok(made == named, "%s.BIN: its tasks %s, NAME_STACK's %s" % (a, sorted(made), sorted(named)))
    for part, name in (("apps/kit/kit_tx.c", "_TXLIB"), ("apps/kit/kit_disc.c", "_DISC")):
        ok((part in files) == bool(var.get(a + name)), "%s.BIN: %s with %s" % (a, part, a + name))
rules = (SRC / "Makefile").read_text()
rules = rules[rules.index("define page_calls"):rules.index("$(eval $(call page_app,")]
ok("gui_task apps/kit/app_kit_big.c:APP_KIT_GUI_STACK" in rules and "$$(foreach s,$$(page_stacks_$(1))" in rules
   and "wifi_task;8192;2048" in rules and "kit_tx_task;" in rules and "kit_disc_task;" in rules, "src/Makefile page_app: each of them checked at the link")

# and the apps with a screen of their own: the gui task and their own task
whole = re.sub(r"\\\n", " ", (SRC / "Makefile").read_text())
for a in ("XARA", "HAMCLOCK", "FREEDV", "JS8", "CWSKIM", "WEFAX", "JT9"):
    m = re.search(r"\$\(call image,apps/%s\.BIN,.*" % a, whole)
    line = m.group(0) if m else ""
    ok("$(call app_stacks,%s,gui_build gui_tick" % a in line, "%s.BIN: its gui task checked" % a)
    ok(a == "HAMCLOCK" or re.search(r"\b\w+_task \S+\s+\d+", line), "%s.BIN: its own task checked" % a)

# the radio task's calls by pointer named to the build's check (src/Makefile
# DSP_VIA): a D-STAR key-up's went unseen, deeper than its stack (2026-12-25)
mk = (SRC / "Makefile").read_text(encoding="utf-8")
via = re.search(r"^DSP_VIA := (\S+)$", mk, re.M)
via = via.group(1).split(",") if via else []
ok("--via dsp_task=$(DSP_VIA)" in mk, "Makefile: STACK_CHECK with the dsp task's calls by pointer")
hooks = set()
for f in sorted((SRC / "app").glob("*.c")):
    hooks |= set(re.findall(r"\bradio_(?:tx_check|tx_dv|tx_cc|cp_leave|dmr_cc|net_poll|net_ptt) = ([a-z]\w*);", f.read_text(encoding="utf-8")))
ok(len(hooks) >= 7 and hooks <= set(via), "Makefile DSP_VIA: every one set in app/: %s" % sorted(hooks - set(via)))
# every function pointer of the radio task's in radio.h is one of those looked for here
ptrs = set(re.findall(r"^extern [^;\n]*\(\*\s*(?:volatile )?radio_(\w+)\)\(", (SRC / "drivers" / "radio.h").read_text(encoding="utf-8"), re.M))
ok(ptrs == {"tx_check", "tx_dv", "tx_cc", "cp_leave", "dmr_cc", "net_poll", "net_ptt"}, "radio.h's pointers: %s" % sorted(ptrs))
# an app's radio task: cp_kit.c's; the settings saved: settings_card's
ok(re.search(r"^kit_dsp = .* --via left,", mk, re.M) is not None
   and "radio_cp_leave = left;" in (SRC / "app" / "cp_kit.c").read_text(encoding="utf-8"), "Makefile kit_dsp: cp_kit.c's left()")
card = set()
for f in sorted((SRC / "app").glob("*.c")):
    card |= set(re.findall(r"\bsettings_card = ([a-z]\w*);", f.read_text(encoding="utf-8")))
ok(card and all("--via %s=%s" % (t, c) in mk for t in ("remote_task", "power_task") for c in card),
   "Makefile: what saves the settings calls %s" % sorted(card))
ok(re.search(r"^app_stacks = .*(\\\n.*)*&& \$\(call kit_dsp,\$\(1\)\)", mk, re.M) is not None and "$$(call kit_dsp,$(1)) &&" in mk
   and mk.count("$(call app_stacks,") == mk.count("\n$(eval $(call image,apps/"), "Makefile: every app's radio task checked")
m = re.search(r"^STACK_CHECK := --all \. (\d+) ", mk, re.M)
ok(m is not None and int(m.group(1)) >= 2048 and re.search(r"^kit_dsp = .*KIT_DSP_STACK 2048 ", mk, re.M) is not None,
   "Makefile: 2 kB wanted left over")

print("test_stack_depth.py: %d checks, %d failed" % (checks, failed))
sys.exit(1 if failed else 0)
