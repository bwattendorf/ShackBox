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
import struct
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
for at, want in ((0x20202020, set()), (0x20202030, {"f"})):     # an address that is four spaces is text
    code = ["%08x <g>:" % 0x20100000, "20100000:\tmovw\tr0, #%d\t; 0x%x" % (at & 0xFFFF, at & 0xFFFF),
            "20100004:\tmovt\tr0, #%d\t; 0x%x" % (at >> 16, at >> 16), "%08x <f>:" % at]
    ok(set(S.addresses(code, None)[0]) == want, "a function at 0x%08x: held %s" % (at, sorted(S.addresses(code, None)[0])))
def elf_of(funcs, words, at=0x20300000):
    """a small ELF: @words in one section at @at (in no object), and @funcs
    {name: address} as its symbols"""
    names, syms = b"\0", bytes(16)
    for name, a in funcs.items():
        syms += struct.pack("<IIIBBH", len(names), a, 8, 0x12, 0, 1)
        names += name.encode() + b"\0"
    body = [struct.pack("<%dI" % len(words), *words), syms, names]
    off, heads = 52, [struct.pack("<10I", *[0] * 10)]
    for typ, flags, addr, link, data in ((1, 2, at, 0, body[0]), (2, 0, 0, 3, body[1]), (3, 0, 0, 0, body[2])):
        heads.append(struct.pack("<10I", 0, typ, flags, addr, off, len(data), link, 0, 4, 0))
        off += len(data)
    head = bytearray(52)
    struct.pack_into("<I", head, 32, off)
    struct.pack_into("<HH", head, 46, 40, 4)
    return bytes(head) + b"".join(body) + b"".join(heads)


# a function's address whose four bytes are all of a text (#161)
FUN = {"compare": 0x20223568, "free": 0x20223234}
fun = [line for f, a in FUN.items() for line in ("%08x <%s>:" % (a, f), "%08x:\tbx\tlr" % a, "")]
TEXT = struct.unpack("<4I", b"is a long format")
for what, words, want in (
        ("LVGL's {compare, 0, free}, texts around it", TEXT + (0, FUN["compare"], 0, FUN["free"]) + TEXT, {"compare", "free"}),
        ("two side by side", TEXT + (0, FUN["compare"], FUN["free"]) + TEXT, {"compare", "free"}),
        ("a table's one, no text next to it", (0x20300001, FUN["compare"], 0x80), {"compare"}),
        ("the same letters in a text", TEXT + (FUN["compare"],) + TEXT, set()),
        ("two texts' letters, far apart", TEXT + (FUN["compare"],) + TEXT + (FUN["free"],) + TEXT, set())):
    held = set(S.addresses(fun, elf_of(FUN, words))[0])
    ok(held == want, "%s: held %s" % (what, sorted(held)))


def elf_with(at, data, funcs):
    """an ELF file of one section of constants, @data at @at in no object,
    and the functions' symbols"""
    names, syms = b"\0", struct.pack("<IIIBBH", 0, 0, 0, 0, 0, 0)
    for name, a in funcs:
        syms += struct.pack("<IIIBBH", len(names), a, 4, 0x12, 0, 1)
        names += name.encode() + b"\0"
    out, secs = b"\0" * 52, [(0,) * 10]
    for kind, flags, addr, link, body in ((1, 2, at, 0, data), (2, 0, 0, 3, syms), (3, 0, 0, 0, names)):
        secs.append((0, kind, flags, addr, len(out), len(body), link, 0, 4, 0))
        out += body + b"\0" * (-len(body) % 4)
    head = bytearray(out)
    struct.pack_into("<I", head, 32, len(out))
    struct.pack_into("<HH", head, 46, 40, len(secs))
    return bytes(head) + b"".join(struct.pack("<10I", *s) for s in secs)


# a function's address among constants of no name, all its bytes letters:
# a pointer (LVGL's image caches, as rc3 had them on 2026-12-29) or a text
LETTERS = [("cmp", 0x20223234), ("free", 0x20223220), ("cmp2", 0x20223568), ("lu", 0x2022756C)]
code = [x for n, a in LETTERS for x in ("%08x <%s>:" % (a, n), "%x:\tbx\tlr" % a)]
for what, data, want in (
        ("beside a text", b"IMAGE_HEADER\0\0\0\0" + struct.pack("<III", 0x20223234, 0, 0x20223220) +
         b"IMAGE\0\0\0" + struct.pack("<II", 0x20223568, 0) + b"NEXT\0\0\0\0", {"cmp", "free", "cmp2"}),
        ("in a row", b"IMAGE\0\0\0" + struct.pack("<III", 0x20223234, 0x20223220, 0x20223568) +
         b"NEXT\0\0\0\0", {"cmp", "free", "cmp2"}),
        ("a format's letters", b'{"bytes": %lu" of %lu"}\0', set()),
        ("a format's, the word before a function's too", b'one %lu" 42" 2 3 4 5\0\0\0\0', set())):
    got = set(S.addresses(code, elf_with(0x203BD340, data, LETTERS))[0])
    ok(got == want, "%s: %s" % (what, sorted(got)))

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

# --calls: the calls through a pointer, said in a file. HOOKS: a task whose
# hook starts something deep; a table of commands; an event's callback that
# sends an event; drawing told apart from the rest
HOOKS = dis({
    "h_task": ["push\t{lr}", "bl\t1 <flat>", "blx\tr3"],                 # 4
    "flat": ["sub\tsp, sp, #200"],
    "ready": ["push\t{r4, lr}", "bl\t1 <start_job>"],                    # 8
    "start_job": ["sub\tsp, sp, #100", "bl\t1 <planner>"],
    "planner": ["sub\tsp, sp, #7104"],
    "t_task": ["push\t{lr}", "bx\tr3"],
    "cmd_a": ["sub\tsp, sp, #16"],
    "cmd_b": ["sub\tsp, sp, #500"],
    "e_task": ["push\t{lr}", "bl\t1 <send>", "bl\t1 <paint>"],
    "send": ["sub\tsp, sp, #20", "blx\tr2"],
    "on_click": ["sub\tsp, sp, #1000", "bl\t1 <send>"],
    "on_draw": ["sub\tsp, sp, #30"],
    "paint": ["sub\tsp, sp, #4000", "bl\t1 <send>"],
})
fh = S.parse(HOOKS)
took = {"ready": {"main"}, "cmd_a": {"%cmds"}, "cmd_b": {"%cmds"}, "on_click": {"page"}, "on_draw": {"page"}}
page = ["void p(void)\n{\n    lv_add(o, on_click, CLICKED, 0);\n    lv_add(f(a, b),\n           on_draw, DRAW, 0);\n}\n"]


def with_calls(text, task, stack=8192, margin=0, via=()):
    return S.check(HOOKS, task, stack, margin, via, (), fh, None, (), S.read_calls(text, fh, took, page))


def bad_calls(text, why):
    try:
        S.read_calls(text, fh, took, page)
    except SystemExit as e:
        return why in str(e)
    return False


bad, text = S.check(HOOKS, "h_task", 8192, 1024)
ok(bad == 0 and "at most 204 bytes" in text, "the blind spot: without --calls the hook is not seen (%s)" % text)
bad, text = with_calls("", "h_task")
ok(bad == 1 and "calls through a pointer in h_task" in text, "--calls: a pointer not said is refused (%s)" % text)
bad, text = with_calls("h_task: ready  # main sets it\n", "h_task", 8192, 1024)
ok(bad == 1 and "at most %d bytes" % (4 + 8 + 100 + 7104) in text and "h_task > ready > start_job > planner" in text,
   "--calls: the hook followed, too deep with the margin (%s)" % text)
ok(with_calls("h_task: ready\n", "h_task", 8192, 976)[0] == 0 and with_calls("h_task: ready\n", "h_task", 8192, 977)[0] == 1,
   "--calls: the margin to the byte")
bad, text = with_calls("h_task: -\n", "h_task", via=["ready"])
ok("at most %d bytes" % (4 + 200 + 8 + 100 + 7104) in text, "--via of one --calls does not follow: still on top (%s)" % text)
bad, text = with_calls("h_task: ready\n", "h_task", via=["ready"])
ok("at most %d bytes" % (4 + 8 + 100 + 7104) in text, "--via of one --calls follows: once (%s)" % text)
ok("at most 504 bytes" in with_calls("t_task: %cmds\n", "t_task")[1], "--calls: %TABLE, its deepest; bx is a call")
ok("at most 20 bytes" in with_calls("t_task: cmd_a\n", "t_task")[1], "--calls: by name")
ok("at most 504 bytes" in with_calls("t_task: ~md_b\n", "t_task")[1] and
   "at most 504 bytes" in with_calls("~t_ta: cmd_*\n", "t_task")[1], "--calls: ~PART and *")
ok("at most 34 bytes" in with_calls("t_task: =lv_add:2/DRAW\n", "t_task")[1] and
   "at most 1024 bytes" in with_calls("t_task: =lv_add:2\nsend: -\n", "t_task")[1], "--calls: =F:N/TEXT from the source")
try:
    with_calls("send: =lv_add:2\n", "e_task")
    ok(False, "--calls: an event in an event, not said: no bound")
except SystemExit as e:
    ok("recursion" in str(e), "--calls: an event in an event, not said: no bound")
bad, text = with_calls("nest 2\nsend*: =lv_add:2\n", "e_task", 1 << 20)
ok("at most %d bytes" % (4 + 4000 + 20 + 1000 + 20 + 1000 + 20) in text, "--calls: CALLER* and nest 2 (%s)" % text)
bad, text = with_calls("nest 2\nsend*: =lv_add:2\npaint/send: =lv_add:2/DRAW\n", "e_task", 1 << 20)
ok("at most %d bytes" % (4 + 4000 + 20 + 30) in text, "--calls: ABOVE/CALLER: a drawing's own (%s)" % text)
ok(bad_calls("t_task: nobody\n", "nobody") and bad_calls("nobody: cmd_a\n", "nobody:") and
   bad_calls("t_task: %none\n", "%none") and bad_calls("flat: cmd_a\n", "flat:"), "--calls: a name not there is refused")
ok(not bad_calls("t_task: ?nobody cmd_a\n?nobody: cmd_a\n", ""), "--calls: but not with ?")
ok(bad_calls("absent: gone cmd_a\n", "cmd_a now in the program") and not bad_calls("absent: gone\n", ""),
   "--calls: absent: refused once it is there")
at = {n: a for a, n in ((int(ln.split()[0], 16), ln.split("<")[1][:-2]) for ln in HOOKS if ln.endswith(">:"))}
MOVES = HOOKS + ["", "20200000 <setter>:", "20200000:\tmovw\tr3, #%d\t; 0x0" % (at["ready"] & 0xffff),
                 "20200004:\tmov\tr2, #1", "20200008:\tmovt\tr3, #%d\t; 0x0" % (at["ready"] >> 16)]
ok(S.addresses(MOVES, None)[0] == {"ready": {"setter"}}, "an address made by movw and movt: who takes it (%r)"
   % (S.addresses(MOVES, None)[0],))

# the build says every pointer: the online update's planner ran on the
# remote task's stack through card_ready and card_poll, in no list (2026-12-25)
said = (Path(__file__).resolve().parent / "stack_calls.txt").read_text(encoding="utf-8")
ok("--calls ../tools/stack_calls.txt " in mk, "Makefile: STACK_CHECK with --calls")
main_c = (SRC / "app" / "main.c").read_text(encoding="utf-8")
first = re.search(r"remote_task_extend\(\w+, \w+, (\w+)\);", main_c).group(1)
poll = re.search(r"remote_task_poll\((\w+)\);", main_c).group(1)
# (by who gives them, so that a second hook is seen too)
ok(re.search(r"^remote_task: =remote_task_extend:3 =remote_task_poll:1$", said, re.M) is not None, "stack_calls.txt: the remote task's hooks")
ALL = S.Given(S.sources(str(SRC)))
ok(first in ALL.words("remote_task_extend", 3) and poll in ALL.words("remote_task_poll", 1),
   "stack_calls.txt: main.c's %s and %s" % (first, poll))
got = ALL.words("lv_obj_add_event_cb", 2)
ok({"on_beacon", "on_box"} <= got, "a page's touch handlers, given through its key() or box()")
ok(re.search(r"^only gui_task: lv_\*( |$)", said, re.M) is not None, "stack_calls.txt: LVGL is the gui task's")

# what helpers hand on (=F:N), a function no task reaches, whose LVGL is
GIVE = S.Given(["""
/* reg(on_note, 1); */
static void key(obj *o, const char *t, void (*cb)(int)) { other(cb); }
static void key2(obj *o, cb_t cb, int n)
{
    if (n)
        reg(cb, LV_EVENT_CLICKED);
    reg(n ? on_a : on_b, LV_EVENT_DRAW);
}
static void box(obj *o, cb_t cb, int code)
{
    key2(o, cb, 1);
    reg(cb, code);
}
void page(void) { box(0, on_c, 3); key2(0, on_d, 0); key(0, "x", on_e); s.reg(on_f, 1); }
""", "static void key2(cb_t cb) { }\nvoid p(void) { key2(on_g); box(0, on_h, 1); }\n"])
ok({w for w in GIVE.words("reg", 1) if w[:3] == "on_"} == {"on_a", "on_b", "on_c", "on_d", "on_f"},
   "=F:N: through key2() and box(), both sides of ?:, not a comment, not another file's static (%r)" % GIVE.words("reg", 1))
ok({w for w in GIVE.words("reg", 1, "LV_EVENT_DRAW") if w[:3] == "on_"} == {"on_a", "on_b", "on_c", "on_f"},
   "=F:N/LV_EVENT_: a call that does not say which event counts (%r)" % GIVE.words("reg", 1, "LV_EVENT_DRAW"))
ok(GIVE.words("reg", 1, "", within="box") == {"on_c"} and       # (the other file's box() is another one)
   GIVE.words("reg", 1, "", within="page") == {"on_f"}, "=F:N@G: only the calls that stand in G")

# the third review's case: a second hook, 7 kB deep, given to a pointer that has a line
TWO = dis({
    "r_task": ["push\t{lr}", "blx\tr3"],
    "g_task": ["push\t{lr}", "bl\t1 <lv_draw>"],
    "card_poll": ["sub\tsp, sp, #16"],
    "card_poll_rev": ["sub\tsp, sp, #7168"],
    "lv_draw": ["sub\tsp, sp, #40", "bl\t1 <lv_sum>"],
    "lv_sum": ["bx\tlr"],
    "irq": ["bx\tlr"],
    "main": ["bl\t1 <set_poll>"],
    "set_poll": ["bx\tlr"],
})
ft = S.parse(TWO)
held = {"card_poll": {"main"}, "card_poll_rev": {"main"}, "irq": {"start"}}
both = ["void main(void)\n{\n    set_poll(card_poll);\n    if (x)\n        set_poll(card_poll_rev);\n}\n"]


def all_of(text):
    c = S.read_calls(text, ft, held, both)
    return S.check_all(TWO, [("r_task", "r", 2048, "r.c"), ("g_task", "g", 2048, "g.c")], 2048, calls=lambda f: c)


bad, text = all_of("r_task: card_poll\nunreached: irq\n")
ok(bad == 1 and any("FAIL" in t and "no task reaches" in t and "card_poll_rev" in t for t in text),
   "a second hook with a fixed name in the list: refused (%s)" % text)
bad, text = all_of("r_task: =set_poll:1\nunreached: irq\n")
ok(bad == 1 and any("FAIL r " in t and "at most 7172 bytes of 8192" in t for t in text), "=F:N: it is counted (%s)" % text)
bad, text = all_of("r_task: =set_poll:1\n")
ok(any("no task reaches" in t and t.endswith(" irq") for t in text), "an interrupt not in unreached: refused (%s)" % text)
bad, text = all_of("r_task: =set_poll:1\nunreached: irq card_poll\n")
ok(any("unreached, but a task reaches: card_poll" in t for t in text), "unreached, and it is reached: refused (%s)" % text)
bad, text = all_of("r_task: card_poll lv_draw\nunreached: irq card_poll_rev\nonly g_task: lv_*\nany task: lv_sum\n")
ok(bad == 1 and any("only g_task may call lv_draw, but r_task does: r_task > lv_draw" in t for t in text) and
   not any("lv_sum" in t.split(":")[1] for t in text), "only TASK: (%s)" % text)
bad, text = all_of("r_task: card_poll\nunreached: irq card_poll_rev\nonly g_task: lv_*\n")
ok(bad == 0, "only TASK: its own use is right (%s)" % text)
bad, text = all_of("r_task: card_poll lv_sum\nunreached: irq card_poll_rev\nonly g_task: lv_*\nany task: lv_sum\n")
ok(bad == 0, "any task: (%s)" % text)
radio = re.search(r"^radio_poll: (.*)$", said, re.M).group(1).split()
ok(hooks <= set(radio), "stack_calls.txt: radio_poll's: %s" % sorted(hooks - set(radio)))

print("test_stack_depth.py: %d checks, %d failed" % (checks, failed))
sys.exit(1 if failed else 0)
