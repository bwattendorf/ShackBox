#!/usr/bin/env python3
"""Every task that runs shackbox-modes' code has a VFP context, as a test.

    python3 tools/test_task_fp.py [SRC]

shackbox-modes is built hard-float (VFP and NEON; docs/INTEGRATION.md):
any of its functions may use the floating-point registers, even for a
copy or a comparison. FreeRTOS saves a task's VFP registers on a switch
only once the task has said portTASK_USES_FLOATING_POINT()
(rtos/FreeRTOSConfig.h, configUSE_TASK_FPU_SUPPORT 1). A task that runs
library code without it can corrupt the registers of a task that has
one (the voc task's modulators, the decoders) or be corrupted by them.
tools/test_tx_fp.py checks the transmit paths; this checks every task.

Reads the sources (SRC, default src/ next to this folder, without tests/
and sim/); builds and runs nothing. For each task (the function named
first in an xTaskCreate(...) call): the functions it reaches, followed
by name across the files through

  - direct calls, and
  - functions named without a call in a body it reaches (a callback
    handed over, e.g. pskrep_init(.., lend, give_back)),
  - a mode on the ARM named in a body it reaches (a struct dv_mode, as
    dv_fdv: modes.h): every function its initializer names (the voc
    task's and FREEDV.BIN's modem task call them through the struct),

and, for the gui task, everything LVGL calls back (every function named
in lv_obj_add_event_cb(), lv_timer_create() or lv_async_call()). If any
of them calls the library (an sbx_* function), the task function must
say portTASK_USES_FLOATING_POINT() before it calls anything that does.

Following by name is coarse on purpose: two static functions of the same
name are taken as one, which can only add to what a task reaches.
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "src")

checks = 0
failed = 0


def ok(cond, what):
    global checks, failed
    checks += 1
    if not cond:
        failed += 1
        print("FAIL: " + what)


def strip(src):
    """comments and string/char literals blanked, lines kept"""
    out = []
    i, n = 0, len(src)
    while i < n:
        c = src[i]
        if src.startswith("/*", i):
            j = src.find("*/", i + 2)
            j = n if j < 0 else j + 2
            out.append(re.sub(r"[^\n]", " ", src[i:j]))
            i = j
        elif src.startswith("//", i):
            j = src.find("\n", i)
            j = n if j < 0 else j
            out.append(" " * (j - i))
            i = j
        elif c in "\"'":
            j = i + 1
            while j < n and src[j] != c:
                j += 2 if src[j] == "\\" else 1
            out.append(c + " " * (min(j, n) - i - 1) + (c if j < n else ""))
            i = j + 1
        else:
            out.append(c)
            i += 1
    return "".join(out)


FUNC = re.compile(r"^[A-Za-z_][\w \t\*]*?\b([A-Za-z_]\w*)\s*\(([^;{}()]*)\)\s*\{", re.M)
KEYWORDS = {"if", "for", "while", "switch", "return", "sizeof", "do", "else"}
IDENT = re.compile(r"\b([A-Za-z_]\w*)\b(\s*\()?")
LIB_CALL = re.compile(r"\b(?:sbx_|freedv_|codec2_)\w+\s*\(")
LIB_PREFIX = ("sbx_", "freedv_", "codec2_")
# a file-scope "struct dv_mode NAME = { ... };" (modes.h): its functions
DV_MODE = re.compile(r"^(static\s+)?(?:const\s+)?struct\s+dv_mode\s+([A-Za-z_]\w*)\s*=\s*\{", re.M)
GUI_CALLBACKS = re.compile(r"\b(?:lv_obj_add_event_cb\s*\([^,]*,|lv_timer_create\s*\(|lv_async_call\s*\()"
                           r"\s*([A-Za-z_]\w*)")


def functions(s):
    """[(name, is static, body)] of the file's function definitions"""
    out = []
    for m in FUNC.finditer(s):
        name = m.group(1)
        if name in KEYWORDS:
            continue
        i = m.end()
        depth = 1
        while i < len(s) and depth:
            if s[i] == "{":
                depth += 1
            elif s[i] == "}":
                depth -= 1
            i += 1
        head = s[m.start():m.end()]
        out.append((name, re.match(r"\s*static\b", head) is not None, s[m.end():i - 1]))
    return out


def sources():
    for d, ds, fs in os.walk(SRC):
        ds.sort()                       # the same order on every computer (#156)
        rel_d = os.path.relpath(d, SRC)
        if rel_d.split(os.sep)[0] in ("tests", "sim", "third_party"):
            continue
        for f in sorted(fs):
            if f.endswith(".c"):
                yield os.path.join(d, f)


# a function is (file, name); a static one is seen only from its own file,
# another by its name from anywhere (all of that name, if more than one)
bodies = {}                             # (file, name) -> body
local = {}                              # file -> its static names
public = {}                             # name -> [(file, name)] not static
tasks = {}                              # task name -> (file, name)
gui_callbacks = []                      # (file, name) named to LVGL in that file
named = []
for path_ in sources():
    with open(path_, encoding="utf-8", errors="replace") as f:
        s = strip(f.read())
    rel = os.path.relpath(path_, SRC).replace(os.sep, "/")
    local[rel] = set()
    for name, static, body in functions(s):
        key = (rel, name)
        bodies[key] = bodies.get(key, "") + "\n" + body
        if static:
            local[rel].add(name)
        else:
            public.setdefault(name, []).append(key)
    for m in DV_MODE.finditer(s):       # a mode's table: a "body" naming its functions
        j = s.find("};", m.end())
        key = (rel, m.group(2))
        bodies[key] = bodies.get(key, "") + "\n" + s[m.end():j]
        if m.group(1):
            local[rel].add(m.group(2))
        else:
            public.setdefault(m.group(2), []).append(key)
    named += [(rel, m.group(1)) for m in re.finditer(r"\bxTaskCreate\s*\(\s*([A-Za-z_]\w*)", s)]
    gui_callbacks += [(rel, n) for n in GUI_CALLBACKS.findall(s)]


def resolve(rel, name):
    if name in local.get(rel, ()):
        return [(rel, name)]
    return public.get(name, [])


for rel, name in named:
    for key in resolve(rel, name):
        tasks.setdefault(name, key)
task_keys = set(tasks.values())
uses_lib = {key for key, body in bodies.items() if LIB_CALL.search(body)}
edges = {}
for key, body in bodies.items():
    e = set()
    for m in IDENT.finditer(body):
        for to in resolve(key[0], m.group(1)):
            if to != key:
                e.add(to)
    edges[key] = e
gui_roots = {k for rel, n in gui_callbacks for k in resolve(rel, n)}


def reach(roots, task):
    """what @task runs from @roots; another task's function is that task's
    (named in xTaskCreate: it runs there, not here)"""
    seen, todo = {}, [(r, None) for r in roots]
    while todo:
        f, by = todo.pop()
        if f in seen or f not in bodies or (f in task_keys and f != task):
            continue
        seen[f] = by
        todo.extend((g, f) for g in edges[f])
    return seen


def path(seen, f):
    out = [f]
    while seen.get(out[-1]) is not None and len(out) < 12:
        out.append(seen[out[-1]])
    return " <- ".join("%s:%s" % k for k in out)


def fp_first(key):
    """portTASK_USES_FLOATING_POINT() called in @key's body, and nothing
    called before it reaches the library"""
    body = bodies.get(key, "")
    at = re.search(r"\bportTASK_USES_FLOATING_POINT\s*\(", body)
    if at is None:
        return False
    for m in re.finditer(r"\b([A-Za-z_]\w*)\s*\(", body[:at.start()]):
        if m.group(1).startswith("sbx_"):
            return False
        for to in resolve(key[0], m.group(1)):
            if set(reach({to}, key)) & uses_lib:
                return False
    return True


ok(len(tasks) >= 10, "the tasks found (xTaskCreate): %d" % len(tasks))
ok("wifi_task" in tasks and "gui_task" in tasks, "wifi_task and gui_task among the tasks")
with_lib = 0
for task in sorted(tasks):
    key = tasks[task]
    roots = {key} | (gui_roots if task == "gui_task" else set())
    seen = reach(roots, key)
    lib = sorted(set(seen) & uses_lib)
    if not lib:
        continue
    with_lib += 1
    ok(fp_first(key), "%s %s runs shackbox-modes' code without portTASK_USES_FLOATING_POINT() before it (%d "
       "functions, e.g. %s)" % (key[0], task, len(lib), path(seen, lib[0])))
print("test_task_fp: %d tasks, %d run the library" % (len(tasks), with_lib))
print("test_task_fp: %d checks, %d failed" % (checks, failed))
sys.exit(1 if failed else 0)
